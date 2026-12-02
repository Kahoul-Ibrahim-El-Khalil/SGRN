#include <sgrn/datastore/handlers/indexing.hpp>

#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/datastore/error/ApiErrors.hpp>
#include <sgrn/datastore/services/indexing-events.hpp>
#include <sgrn/datastore/utils/respond.hpp>
#include <sgrn/datastore/utils/safe-access.hpp>
#include <sgrn/datastore/wire/auth.hpp>

#include <algorithm>
#include <charconv>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace sgrn::datastore::handlers::indexing
{

using namespace drogon;
using ::sgrn::datastore::services::indexing::BatchIndexResult;
using ::sgrn::datastore::services::indexing::BootstrapResult;
using ::sgrn::datastore::services::indexing::IndexedDocumentSummary;
using ::sgrn::datastore::services::indexing::IndexingActor;
using ::sgrn::datastore::services::indexing::IndexingScope;
using ::sgrn::datastore::services::indexing::IndexingStatusResponse;

namespace
{

struct BootstrapRequest {
    std::optional<std::string> organisation;
    std::optional<std::string> domain;
    std::optional<int64_t> directory_id;
    std::optional<std::string> path_prefix;
    std::optional<int64_t> file_id;
};

struct IndexFileRequest {
    int64_t file_id{0};
    bool force{false};
};

struct IndexPendingRequest {
    std::optional<std::string> organisation;
    std::optional<std::string> domain;
    std::optional<int64_t> directory_id;
    std::optional<std::string> path_prefix;
    std::optional<int64_t> file_id;
    int32_t limit{25};
};

struct RemoveDocumentResponse {
    bool removed{false};
    int64_t file_id{0};
};

// Raw typed columns mapped directly via sgrn::orm::fromResult (no DB-side JSON).
// Explicit ::bigint casts match int64_t binary binds on cursor/limit.
inline constexpr const char kQueueQuery[] =
    "SELECT j.id, j.file_id, d.full_path, d.domain, d.organisation, f.domain_id, f.user_id, f.automated_service_id, "
    "j.status, j.attempts, coalesce(j.last_error,'') AS last_error, "
    "j.created_at::text AS created_at, j.available_at::text AS available_at, "
    "j.locked_at::text AS locked_at, j.completed_at::text AS completed_at "
    "FROM indexing.jobs j JOIN indexing.documents d ON d.file_id=j.file_id JOIN storage.files f ON f.id=j.file_id "
    "WHERE ($1::boolean OR d.organisation=$2) AND ($3='' OR j.status=$3) AND ($4='' OR d.domain=$4) AND ($5::bigint=0 OR j.id<$5::bigint) "
    "ORDER BY j.id DESC LIMIT $6::bigint";

struct QueueJobRow {
    int64_t id{0};
    int64_t file_id{0};
    std::string full_path;
    std::string domain;
    std::string organisation;
    std::optional<int32_t> domain_id;
    std::optional<int32_t> user_id;
    std::optional<int32_t> automated_service_id;
    std::string status;
    int32_t attempts{0};
    std::string last_error;
    std::string created_at;
    std::string available_at;
    std::optional<std::string> locked_at;
    std::optional<std::string> completed_at;
};

struct QueueJob {
    int64_t id{0};
    int64_t file_id{0};
    std::string full_path;
    std::string domain;
    std::string status;
    int32_t attempts{0};
    std::string last_error;
    std::string created_at;
    std::string available_at;
    std::string locked_at;
    std::string completed_at;
};

struct QueueResponse {
    std::vector<QueueJob> jobs;
    int64_t next_cursor{0};
};

struct ClearQueueResponse {
    int64_t deleted_count{0};
};

std::optional<IndexingActor> extractActor(const HttpRequestPtr& tsp_req) {
    if (!tsp_req->attributes()->find("hydrated_access")) {
        return std::nullopt;
    }
    return tsp_req->attributes()->get<IndexingActor>("hydrated_access");
}

template <typename IntT>
std::optional<IntT> parseIntParam(const HttpRequestPtr& tsp_req, const std::string& t_name) {
    std::optional<std::string> val = tsp_req->getOptionalParameter<std::string>(t_name);
    if (!val.has_value() || val->empty()) {
        return std::nullopt;
    }
    IntT out = 0;
    const char* begin = val->data();
    const char* end = val->data() + val->size();
    auto [ptr, ec] = std::from_chars(begin, end, out);
    if (ec != std::errc{} || ptr != end) {
        return std::nullopt;
    }
    return out;
}

} // namespace

Task<HttpResponsePtr> IndexingApiHandler::handleBootstrap(HttpRequestPtr tsp_req) {
    std::optional<IndexingActor> actor_opt = extractActor(tsp_req);
    if (!actor_opt) {
        co_return createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized});
    }

    BootstrapRequest req_body;
    if (!tsp_req->body().empty()) {
        glz::error_ctx err = glz::read_json(req_body, tsp_req->body());
        if (err) {
            co_return createTypedResponse(BackendErrorResponse{"Invalid JSON request body", k400BadRequest});
        }
    }

    IndexingScope scope;
    scope.organisation =
        req_body.organisation.has_value() ? req_body.organisation : tsp_req->getOptionalParameter<std::string>("organisation");
    scope.domain = req_body.domain.has_value() ? req_body.domain : tsp_req->getOptionalParameter<std::string>("domain");
    scope.directory_id = req_body.directory_id.has_value() ? req_body.directory_id : parseIntParam<int64_t>(tsp_req, "directory_id");
    scope.path_prefix = req_body.path_prefix.has_value() ? req_body.path_prefix : tsp_req->getOptionalParameter<std::string>("path");
    scope.file_id = req_body.file_id.has_value() ? req_body.file_id : parseIntParam<int64_t>(tsp_req, "file_id");

    Result<BootstrapResult, BackendError> res = co_await indexing_service_.bootstrapDocuments(*actor_opt, scope);
    if (res.hasError()) {
        co_return createTypedResponse(BackendErrorResponse{res.error()});
    }
    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

Task<HttpResponsePtr> IndexingApiHandler::handleIndexFile(HttpRequestPtr tsp_req) {
    std::optional<IndexingActor> actor_opt = extractActor(tsp_req);
    if (!actor_opt) {
        co_return createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized});
    }

    IndexFileRequest req_body;
    if (!tsp_req->body().empty()) {
        glz::error_ctx err = glz::read_json(req_body, tsp_req->body());
        if (err) {
            co_return createTypedResponse(BackendErrorResponse{"Invalid JSON request body", k400BadRequest});
        }
    }

    if (req_body.file_id <= 0) {
        if (std::optional<int64_t> q_id = parseIntParam<int64_t>(tsp_req, "file_id")) {
            req_body.file_id = *q_id;
        }
    }
    if (req_body.file_id <= 0) {
        co_return createTypedResponse(BackendErrorResponse{"Missing or invalid 'file_id'", k400BadRequest});
    }

    Result<IndexedDocumentSummary, BackendError> res = co_await indexing_service_.indexFile(*actor_opt, req_body.file_id, req_body.force);
    if (res.hasError()) {
        co_return createTypedResponse(BackendErrorResponse{res.error()});
    }
    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

Task<HttpResponsePtr> IndexingApiHandler::handleIndexPending(HttpRequestPtr tsp_req) {
    std::optional<IndexingActor> actor_opt = extractActor(tsp_req);
    if (!actor_opt) {
        co_return createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized});
    }

    IndexPendingRequest req_body;
    if (!tsp_req->body().empty()) {
        glz::error_ctx err = glz::read_json(req_body, tsp_req->body());
        if (err) {
            co_return createTypedResponse(BackendErrorResponse{"Invalid JSON request body", k400BadRequest});
        }
    }

    IndexingScope scope;
    scope.organisation =
        req_body.organisation.has_value() ? req_body.organisation : tsp_req->getOptionalParameter<std::string>("organisation");
    scope.domain = req_body.domain.has_value() ? req_body.domain : tsp_req->getOptionalParameter<std::string>("domain");
    scope.directory_id = req_body.directory_id.has_value() ? req_body.directory_id : parseIntParam<int64_t>(tsp_req, "directory_id");
    scope.path_prefix = req_body.path_prefix.has_value() ? req_body.path_prefix : tsp_req->getOptionalParameter<std::string>("path");
    scope.file_id = req_body.file_id.has_value() ? req_body.file_id : parseIntParam<int64_t>(tsp_req, "file_id");

    Result<BatchIndexResult, BackendError> res = co_await indexing_service_.indexPending(*actor_opt, scope, req_body.limit);
    if (res.hasError()) {
        co_return createTypedResponse(BackendErrorResponse{res.error()});
    }
    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

Task<HttpResponsePtr> IndexingApiHandler::handleEvents(HttpRequestPtr tsp_req) {
    if (!extractActor(tsp_req)) {
        co_return createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized});
    }

    auto response = HttpResponse::newAsyncStreamResponse(
        [](ResponseStreamPtr stream) {
            auto* response_stream = stream.get();
            if (!response_stream->send("event: ready\ndata: {\"type\":\"connected\"}\n\n")) {
                response_stream->close();
                return;
            }
            ::sgrn::datastore::services::indexing::IndexingEventHub::instance().subscribe(response_stream);
            // The async response owns the stream for its lifetime. Heartbeats
            // are sent by queue events; idle clients reconnect on timeout.
        },
        true);
    response->setContentTypeString("text/event-stream");
    response->addHeader("Cache-Control", "no-cache, no-transform");
    response->addHeader("X-Accel-Buffering", "no");
    co_return response;
}

Task<HttpResponsePtr> IndexingApiHandler::handleGetStatus(HttpRequestPtr tsp_req) {
    std::optional<IndexingActor> actor_opt = extractActor(tsp_req);
    if (!actor_opt) {
        co_return createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized});
    }

    IndexingScope scope;
    scope.organisation = tsp_req->getOptionalParameter<std::string>("organisation");
    scope.domain = tsp_req->getOptionalParameter<std::string>("domain");
    scope.directory_id = parseIntParam<int64_t>(tsp_req, "directory_id");
    scope.path_prefix = tsp_req->getOptionalParameter<std::string>("path");
    scope.file_id = parseIntParam<int64_t>(tsp_req, "file_id");

    Result<IndexingStatusResponse, BackendError> res = co_await indexing_service_.getStatus(*actor_opt, scope);
    if (res.hasError()) {
        co_return createTypedResponse(BackendErrorResponse{res.error()});
    }
    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

Task<HttpResponsePtr> IndexingApiHandler::handleQueue(HttpRequestPtr tsp_req) {
    std::optional<IndexingActor> actor_opt = extractActor(tsp_req);
    if (!actor_opt || !actor_opt->hasAnyIndexCapability())
        co_return createTypedResponse(BackendErrorResponse{"Indexing capability required", k403Forbidden});
    try {
        Result<drogon::orm::DbClientPtr, BackendError> db_res = ::sgrn::datastore::core::getDbClient();
        if (db_res.hasError())
            co_return createTypedResponse(BackendErrorResponse{db_res.error()});
        const std::string status = tsp_req->getParameter("status");
        const std::string domain = tsp_req->getParameter("domain");
        const int64_t limit = std::clamp(parseIntParam<int64_t>(tsp_req, "limit").value_or(50L), 1L, 200L);
        const int64_t cursor = parseIntParam<int64_t>(tsp_req, "cursor").value_or(0L);
        const bool elevated =
            actor_opt->is_platform_admin || static_cast<uint8_t>(actor_opt->admin_level) >= static_cast<uint8_t>(filters::AdminLevel::ORG);
        drogon::orm::Result result =
            co_await db_res.value()->execSqlCoro(kQueueQuery, elevated, actor_opt->organisation, status, domain, cursor, limit);
        std::vector<QueueJobRow> fetched = sgrn::orm::fromResult<QueueJobRow, kQueueQuery>(result);
        QueueResponse out;
        out.jobs.reserve(fetched.size());
        for (QueueJobRow& row : fetched) {
            if (!elevated && !actor_opt->canAccessFile(row.organisation, row.domain, row.domain_id, row.full_path, row.user_id,
                                 row.automated_service_id, false)) {
                continue;
            }
            out.jobs.push_back(QueueJob{
                .id = row.id,
                .file_id = row.file_id,
                .full_path = std::move(row.full_path),
                .domain = std::move(row.domain),
                .status = std::move(row.status),
                .attempts = row.attempts,
                .last_error = std::move(row.last_error),
                .created_at = std::move(row.created_at),
                .available_at = std::move(row.available_at),
                .locked_at = std::move(row.locked_at).value_or(""),
                .completed_at = std::move(row.completed_at).value_or(""),
            });
        }
        out.next_cursor = fetched.empty() ? 0 : fetched.back().id;
        co_return createTypedResponse(out, negotiateFormat(tsp_req));
    } catch (const std::exception& ex) {
        co_return createTypedResponse(BackendErrorResponse{ex.what(), k500InternalServerError});
    }
}

Task<HttpResponsePtr> IndexingApiHandler::handleClearQueue(HttpRequestPtr tsp_req) {
    std::optional<IndexingActor> actor_opt = extractActor(tsp_req);
    if (!actor_opt || !actor_opt->hasAnyIndexCapability())
        co_return createTypedResponse(BackendErrorResponse{"Indexing capability required", k403Forbidden});

    const std::string status = tsp_req->getParameter("status");
    if (!status.empty() && status != "completed" && status != "failed" && status != "cancelled" && status != "all") {
        co_return createTypedResponse(
            BackendErrorResponse{"Invalid 'status' (expected completed, failed, cancelled, or all)", k400BadRequest});
    }
    const bool include_pending = tsp_req->getParameter("include_pending") == "true" || status == "all";
    const bool elevated =
        actor_opt->is_platform_admin || static_cast<uint8_t>(actor_opt->admin_level) >= static_cast<uint8_t>(filters::AdminLevel::ORG);
    const int32_t svc_id = actor_opt->automated_service_id.value_or(0);

    try {
        Result<drogon::orm::DbClientPtr, BackendError> db_res = ::sgrn::datastore::core::getDbClient();
        if (db_res.hasError())
            co_return createTypedResponse(BackendErrorResponse{db_res.error()});

        static constexpr char kClearQueueQuery[] =
            "DELETE FROM indexing.jobs j "
            "USING indexing.documents d, storage.files f "
            "WHERE d.file_id = j.file_id AND f.id = j.file_id "
            "  AND j.status <> 'running' "
            "  AND (($1 = '' AND (j.status IN ('completed', 'failed', 'cancelled') OR ($2::boolean AND j.status = 'pending'))) "
            "       OR ($1 = 'all' AND j.status IN ('completed', 'failed', 'cancelled', 'pending')) "
            "       OR ($1 <> '' AND $1 <> 'all' AND j.status = $1)) "
            "  AND ($3::boolean OR (d.organisation = $4 AND ($5::boolean OR f.user_id = $6::int OR ($7::int > 0 AND "
            "f.automated_service_id = $7::int))))";

        const std::string effective_status = (status == "all") ? "all" : status;
        drogon::orm::Result res = co_await db_res.value()->execSqlCoro(kClearQueueQuery, effective_status, include_pending,
            actor_opt->is_platform_admin, actor_opt->organisation, elevated, actor_opt->user_id, svc_id);
        co_return createTypedResponse(ClearQueueResponse{static_cast<int64_t>(res.affectedRows())}, negotiateFormat(tsp_req));
    } catch (const std::exception& ex) {
        co_return createTypedResponse(BackendErrorResponse{ex.what(), k500InternalServerError});
    }
}

Task<HttpResponsePtr> IndexingApiHandler::handleRemoveDocument(HttpRequestPtr tsp_req) {
    std::optional<IndexingActor> actor_opt = extractActor(tsp_req);
    if (!actor_opt) {
        co_return createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized});
    }

    std::optional<int64_t> file_id_opt = parseIntParam<int64_t>(tsp_req, "file_id");
    if (!file_id_opt || *file_id_opt <= 0) {
        co_return createTypedResponse(BackendErrorResponse{"Missing or invalid 'file_id'", k400BadRequest});
    }

    Result<bool, BackendError> res = co_await indexing_service_.removeDocument(*actor_opt, *file_id_opt);
    if (res.hasError()) {
        co_return createTypedResponse(BackendErrorResponse{res.error()});
    }
    co_return createTypedResponse(RemoveDocumentResponse{res.value(), *file_id_opt}, negotiateFormat(tsp_req));
}

} // namespace sgrn::datastore::handlers::indexing
