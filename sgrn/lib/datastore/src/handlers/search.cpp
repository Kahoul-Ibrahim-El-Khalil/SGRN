#include <sgrn/datastore/handlers/search.hpp>

#include <sgrn/datastore/audit/AuditLogger.hpp>
#include <sgrn/datastore/core/db.hpp>
#include <sgrn/datastore/error/ApiErrors.hpp>
#include <sgrn/datastore/filters/types.hpp>
#include <sgrn/datastore/utils/respond.hpp>
#include <sgrn/datastore/utils/safe-access.hpp>
#include <sgrn/datastore/wire/auth.hpp>
#include <sgrn/datastore/wire/indexing.hpp>

#include <arpa/inet.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <optional>
#include <string>

namespace sgrn::datastore::handlers::search
{

using namespace drogon;
using ::sgrn::datastore::indexing::SearchExportAuditRequest;
using ::sgrn::datastore::indexing::SearchExportAuditResponse;
using ::sgrn::datastore::services::search::DownloadedFile;
using ::sgrn::datastore::services::search::ExportAuditTotals;
using ::sgrn::datastore::services::search::IndexedDocumentContent;
using ::sgrn::datastore::services::search::SearchActor;
using ::sgrn::datastore::services::search::SearchQuery;
using ::sgrn::datastore::services::search::SearchResponse;
using ::sgrn::datastore::services::search::SemanticChunkContent;

struct BatchChunkRequest {
    std::vector<int64_t> chunk_ids;
};

namespace
{

std::optional<SearchActor> extractActor(const HttpRequestPtr& tsp_req) {
    if (!tsp_req->attributes()->find("hydrated_access")) {
        return std::nullopt;
    }
    return tsp_req->attributes()->get<SearchActor>("hydrated_access");
}

template <typename IntT>
std::optional<IntT> parseIntParam(const HttpRequestPtr& tsp_req, const std::string& t_name) {
    std::optional<std::string> val = tsp_req->getOptionalParameter<std::string>(t_name);

    RETURN_IF(!val.has_value() || val->empty(), std::nullopt);

    IntT out = 0;
    const char* begin = val->data();
    const char* end = val->data() + val->size();
    auto [ptr, ec] = std::from_chars(begin, end, out);

    RETURN_IF(ec != std::errc{} || ptr != end, std::nullopt);
    return out;
}

// ─── Audit trail ──────────────────────────────────────────────────────────────
// Every byte of file content that leaves through Search is written to the
// tamper-evident core.audit_logs chain of the organisation that owns the data:
//   search.file.downloaded       original bytes delivered          (success)
//   search.text.exported         full extracted text delivered     (success)
//   search.file.download_rejected / search.text.export_rejected    (failure)
//   search.export.completed      one browser-reported summary per bundle,
//                                reconciled against the rows above
// Rows from one bundle share details.export_id (X-Export-Id request header).
// Content-bearing responses fail closed: no audit row, no bytes.
// The 1 MiB viewer preview (GET /search/document without full=1) is not audited.

// core.audit_logs only accepts these two statuses (postgres/schemas/audit_logs.sql).
constexpr const char* kAuditSuccess = "success";
constexpr const char* kAuditFailure = "failure";

constexpr size_t kMaxExportQueryChars = 512;
constexpr int32_t kMaxExportCounter = 100000;

struct AuditIdentity {
    std::string organisation; // the actor's own organisation
    std::string actor_type;   // "user" | "automated_service"
    std::optional<int32_t> actor_id;
    std::string actor_name;
};

struct SearchFileAuditDetails {
    std::string domain;
    std::string full_path;
    std::string mime_type;
    int64_t bytes{0};
    std::optional<std::string> export_id;
    std::optional<std::string> reason;
};

struct SearchExportAuditDetails {
    bool client_reported{true};
    bool reconciled{false};
    int64_t server_events{0};
    int64_t server_bytes{0};
    SearchExportAuditRequest report;
};

SearchFileAuditDetails rejectionDetails(const std::optional<std::string>& t_export_id, const std::string& t_reason) {
    SearchFileAuditDetails details;
    details.export_id = t_export_id;
    details.reason = t_reason;
    return details;
}

AuditIdentity auditIdentity(const HttpRequestPtr& t_req, const SearchActor& t_actor) {
    AuditIdentity who;
    who.organisation = t_actor.organisation;
    who.actor_type = "user";
    who.actor_id = t_actor.user_id;
    who.actor_name = "user:" + std::to_string(t_actor.user_id);

    if (t_req->attributes()->find("auth_context")) {
        const ::sgrn::datastore::filters::AuthContext& auth =
            t_req->attributes()->get<::sgrn::datastore::filters::AuthContext>("auth_context");
        if (!auth.user.organisation.empty()) {
            who.organisation = auth.user.organisation;
        }
        if (auth.automated_service_id.has_value()) {
            who.actor_type = "automated_service";
            who.actor_id = *auth.automated_service_id;
            who.actor_name = auth.user.email.empty() ? "service:" + std::to_string(*auth.automated_service_id) : auth.user.email;
        } else {
            who.actor_id = auth.user.id;
            if (!auth.user.email.empty()) {
                who.actor_name = auth.user.email;
            }
        }
    }
    return who;
}

// Behind nginx every TCP peer is loopback, so existing rows record 127.0.0.1.
// nginx overwrites X-Real-IP with $remote_addr (configs/nginx/proxy_params), so the
// header is trusted only when the peer itself is loopback and the value parses as an IP.
std::string clientIp(const HttpRequestPtr& t_req) {
    const std::string peer = t_req->getPeerAddr().toIp();
    if (peer == "127.0.0.1" || peer == "::1") {
        const std::string real = t_req->getHeader("x-real-ip");
        in_addr a4{};
        in6_addr a6{};
        if (!real.empty() && real.size() <= 45 &&
            (inet_pton(AF_INET, real.c_str(), &a4) == 1 || inet_pton(AF_INET6, real.c_str(), &a6) == 1)) {
            return real;
        }
    }
    return peer;
}

std::optional<std::string> sanitizeExportId(const std::string& t_raw) {
    if (t_raw.size() < 8 || t_raw.size() > 64) {
        return std::nullopt;
    }
    const bool ok =
        std::all_of(t_raw.begin(), t_raw.end(), [](char t_c) { return std::isalnum(static_cast<unsigned char>(t_c)) || t_c == '-'; });
    return ok ? std::optional<std::string>{t_raw} : std::nullopt;
}

// Arguments are taken by value: a coroutine must not hold references to caller temporaries across a suspension.
template <typename Details>
Task<bool> appendAudit(HttpRequestPtr t_req, AuditIdentity t_who, std::string t_organisation, std::string t_action,
    std::string t_target_type, std::string t_target_id, Details t_details, std::string t_status) {

    Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();

    CO_RETURN_IF(db_res.hasError(), false);

    co_return co_await ::sgrn::datastore::audit::AuditLogger::log(db_res.value(), std::move(t_organisation), t_who.actor_type,
        t_who.actor_id, t_who.actor_name, std::move(t_action), std::move(t_target_type), std::move(t_target_id), clientIp(t_req), t_details,
        std::move(t_status));
}

} // namespace

Task<HttpResponsePtr> SearchApiHandler::handleSearch(HttpRequestPtr tsp_req) {
    std::optional<SearchActor> actor_opt = extractActor(tsp_req);

    CO_RETURN_IF(!actor_opt.has_value(), createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized}));

    SearchQuery q;
    q.query = tsp_req->getOptionalParameter<std::string>("q").value_or("");
    q.organisation = tsp_req->getOptionalParameter<std::string>("organisation");
    q.domain = tsp_req->getOptionalParameter<std::string>("domain");
    q.directory_id = parseIntParam<int64_t>(tsp_req, "directory_id");
    q.path_prefix = tsp_req->getOptionalParameter<std::string>("path");
    q.file_id = parseIntParam<int64_t>(tsp_req, "file_id");
    q.extension = tsp_req->getOptionalParameter<std::string>("extension");
    q.mode = tsp_req->getOptionalParameter<std::string>("mode").value_or("fts");
    q.embedding = tsp_req->getOptionalParameter<std::string>("embedding");
    if (std::optional<int32_t> lim = parseIntParam<int32_t>(tsp_req, "limit")) {
        q.limit = *lim;
    }
    if (std::optional<int32_t> off = parseIntParam<int32_t>(tsp_req, "offset")) {
        q.offset = *off;
    }

    Result<SearchResponse, BackendError> res = co_await search_service_.searchDocuments(*actor_opt, q);

    CO_RETURN_IF(res.hasError(), createTypedResponse(BackendErrorResponse{res.error()}));

    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

Task<HttpResponsePtr> SearchApiHandler::handleSearchPost(HttpRequestPtr tsp_req) {
    std::optional<SearchActor> actor_opt = extractActor(tsp_req);

    CO_RETURN_IF(!actor_opt.has_value(), createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized}));

    SearchQuery q;
    if (!tsp_req->body().empty()) {
        glz::error_ctx err = glz::read_json(q, tsp_req->body());
        CO_RETURN_IF(err, createTypedResponse(BackendErrorResponse{"Invalid JSON search request body", k400BadRequest}));
    }

    Result<SearchResponse, BackendError> res = co_await search_service_.searchDocuments(actor_opt.value(), q);

    CO_RETURN_IF(res.hasError(), createTypedResponse(BackendErrorResponse{res.error()}));

    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

Task<HttpResponsePtr> SearchApiHandler::handleGetDocument(HttpRequestPtr tsp_req) {
    std::optional<SearchActor> actor_opt = extractActor(tsp_req);

    CO_RETURN_IF(!actor_opt.has_value(), createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized}));

    std::optional<int64_t> file_id_opt = parseIntParam<int64_t>(tsp_req, "file_id");

    CO_RETURN_IF(
        !file_id_opt || *file_id_opt <= 0, createTypedResponse(BackendErrorResponse{"Missing or invalid 'file_id'", k400BadRequest}));

    // `full=1` lifts the 1 MiB viewer truncation so exports carry the whole extracted text.
    const std::string full_raw = tsp_req->getOptionalParameter<std::string>("full").value_or("");
    const bool full = (full_raw == "1" || full_raw == "true");

    const AuditIdentity who = auditIdentity(tsp_req, *actor_opt);
    const std::optional<std::string> export_id = sanitizeExportId(tsp_req->getHeader("x-export-id"));

    Result<IndexedDocumentContent, BackendError> res = co_await search_service_.getDocumentContent(*actor_opt, *file_id_opt, full);
    if (res.hasError()) {
        if (full && res.error().kind == BackendErrorKind::Auth) {
            co_await appendAudit(tsp_req, who, who.organisation, "search.text.export_rejected", "file", std::to_string(*file_id_opt),
                rejectionDetails(export_id, res.error().message), kAuditFailure);
        }
        co_return createTypedResponse(BackendErrorResponse{res.error()});
    }

    if (full) {
        // Fail closed: the text only leaves once its audit row is committed.
        const bool audited = co_await appendAudit(tsp_req, who, res->organisation.empty() ? who.organisation : res->organisation,
            "search.text.exported", "file", std::to_string(res->file_id),
            SearchFileAuditDetails{.domain = res->domain,
                .full_path = res->full_path,
                .mime_type = res->mime_type.value_or(""),
                .bytes = static_cast<int64_t>(res->content_text.size()),
                .export_id = export_id,
                .reason = std::nullopt},
            kAuditSuccess);
        CO_RETURN_IF(
            !audited, createTypedResponse(BackendErrorResponse{"Audit log unavailable; export withheld", k500InternalServerError}));
    }
    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

Task<HttpResponsePtr> SearchApiHandler::handleGetChunk(HttpRequestPtr tsp_req) {
    std::optional<SearchActor> actor_opt = extractActor(tsp_req);
    CO_RETURN_IF(!actor_opt.has_value(), createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized}));
    std::optional<int64_t> chunk_id = parseIntParam<int64_t>(tsp_req, "chunk_id");
    CO_RETURN_IF(!chunk_id || *chunk_id <= 0, createTypedResponse(BackendErrorResponse{"Missing or invalid 'chunk_id'", k400BadRequest}));
    Result<SemanticChunkContent, BackendError> res = co_await search_service_.getSemanticChunk(*actor_opt, *chunk_id);
    CO_RETURN_IF(res.hasError(), createTypedResponse(BackendErrorResponse{res.error()}));
    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

Task<HttpResponsePtr> SearchApiHandler::handleGetChunks(HttpRequestPtr tsp_req) {
    std::optional<SearchActor> actor_opt = extractActor(tsp_req);
    CO_RETURN_IF(!actor_opt.has_value(), createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized}));
    BatchChunkRequest request;
    if (tsp_req->body().empty() || glz::read_json(request, tsp_req->body()))
        co_return createTypedResponse(BackendErrorResponse{"Invalid JSON chunk batch request", k400BadRequest});
    std::sort(request.chunk_ids.begin(), request.chunk_ids.end());
    request.chunk_ids.erase(std::unique(request.chunk_ids.begin(), request.chunk_ids.end()), request.chunk_ids.end());
    CO_RETURN_IF(request.chunk_ids.empty() || request.chunk_ids.size() > 64,
        createTypedResponse(BackendErrorResponse{"chunk_ids must contain between 1 and 64 ids", k400BadRequest}));
    Result<std::vector<SemanticChunkContent>, BackendError> res = co_await search_service_.getSemanticChunks(*actor_opt, request.chunk_ids);
    CO_RETURN_IF(res.hasError(), createTypedResponse(BackendErrorResponse{res.error()}));
    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

Task<HttpResponsePtr> SearchApiHandler::handleDownloadOriginal(HttpRequestPtr tsp_req) {
    std::optional<SearchActor> actor_opt = extractActor(tsp_req);
    CO_RETURN_IF(!actor_opt, createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized}));

    std::optional<int64_t> file_id_opt = parseIntParam<int64_t>(tsp_req, "file_id");

    CO_RETURN_IF(
        !file_id_opt || *file_id_opt <= 0, createTypedResponse(BackendErrorResponse{"Missing or invalid 'file_id'", k400BadRequest}));

    const AuditIdentity who = auditIdentity(tsp_req, *actor_opt);
    const std::optional<std::string> export_id = sanitizeExportId(tsp_req->getHeader("x-export-id"));

    Result<DownloadedFile, BackendError> res = co_await search_service_.downloadOriginal(*actor_opt, *file_id_opt);
    if (res.hasError()) {
        if (res.error().kind == BackendErrorKind::Auth) {
            co_await appendAudit(tsp_req, who, who.organisation, "search.file.download_rejected", "file", std::to_string(*file_id_opt),
                rejectionDetails(export_id, res.error().message), kAuditFailure);
        }
        co_return createTypedResponse(BackendErrorResponse{res.error()});
    }

    // Fail closed: the bytes only leave once the audit row is committed.
    const bool audited = co_await appendAudit(tsp_req, who, res->organisation.empty() ? who.organisation : res->organisation,
        "search.file.downloaded", "file", std::to_string(res->file_id),
        SearchFileAuditDetails{.domain = res->domain,
            .full_path = res->full_path,
            .mime_type = res->mime_type,
            .bytes = static_cast<int64_t>(res->bytes.size()),
            .export_id = export_id,
            .reason = std::nullopt},
        kAuditSuccess);
    if (!audited) {
        co_return createTypedResponse(BackendErrorResponse{"Audit log unavailable; download withheld", k500InternalServerError});
    }

    std::string name = res->name;
    // SEC: strip CR, LF, NUL and double-quote to prevent header injection (same rule as the Drive download).
    name.erase(std::remove_if(name.begin(), name.end(), [](char t_c) { return t_c == '\r' || t_c == '\n' || t_c == '\0' || t_c == '"'; }),
        name.end());

    HttpResponsePtr resp = HttpResponse::newHttpResponse();
    resp->setStatusCode(k200OK);
    resp->setContentTypeString(res->mime_type);
    resp->addHeader("Content-Disposition", "attachment; filename=\"" + name + "\"");
    // Size of the reassembled plain bytes; clients compare it to the received length to catch truncation.
    resp->addHeader("X-Original-Size", std::to_string(res->bytes.size()));
    resp->addHeader("Cache-Control", "private, no-store");
    resp->setBody(std::move(res->bytes));
    co_return resp;
}

Task<HttpResponsePtr> SearchApiHandler::handleExportAudit(HttpRequestPtr tsp_req) {
    std::optional<SearchActor> actor_opt = extractActor(tsp_req);
    CO_RETURN_IF(!actor_opt, createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized}));

    SearchExportAuditRequest report;
    CO_RETURN_IF(tsp_req->body().empty(), createTypedResponse(BackendErrorResponse{"Missing export audit report body", k400BadRequest}));

    glz::error_ctx err = glz::read_json(report, tsp_req->body());

    CO_RETURN_IF(err, createTypedResponse(BackendErrorResponse{"Invalid JSON export audit report", k400BadRequest}));

    const std::optional<std::string> export_id = sanitizeExportId(report.export_id);
    const auto counter_ok = [](int64_t t_v) { return t_v >= 0 && t_v <= kMaxExportCounter; };
    const bool sane = export_id.has_value() && report.query.size() <= kMaxExportQueryChars &&
                      (report.mode == "fts" || report.mode == "trigram") && counter_ok(report.total_hits) &&
                      counter_ok(report.requested_hits) && counter_ok(report.events_received) && counter_ok(report.files_included) &&
                      counter_ok(report.files_failed) && report.bytes_received >= 0;

    CO_RETURN_IF(!sane, createTypedResponse(BackendErrorResponse{"Invalid export audit report", k400BadRequest}));

    const AuditIdentity who = auditIdentity(tsp_req, *actor_opt);

    // The per-file rows are the authoritative record; the summary only adds context and a reconciliation flag.
    Result<ExportAuditTotals, BackendError> totals =
        co_await search_service_.summarizeExport(who.actor_type, who.actor_id.value_or(0), *export_id);

    CO_RETURN_IF(totals.hasError(), createTypedResponse(BackendErrorResponse{totals.error()}));

    SearchExportAuditDetails details;
    details.client_reported = true;
    details.server_events = totals->events;
    details.server_bytes = totals->bytes;
    details.reconciled = (totals->events == static_cast<int64_t>(report.events_received));
    details.report = std::move(report);

    const bool audited = co_await appendAudit(
        tsp_req, who, who.organisation, "search.export.completed", "search_export", *export_id, details, kAuditSuccess);

    CO_RETURN_IF(
        !audited, createTypedResponse(BackendErrorResponse{"Audit log unavailable; export summary not recorded", k500InternalServerError}));

    co_return createTypedResponse(
        SearchExportAuditResponse{true, details.reconciled, details.server_events, details.server_bytes}, negotiateFormat(tsp_req));
}

} // namespace sgrn::datastore::handlers::search
