#include <sgrn/datastore/handlers/search.hpp>

#include <sgrn/datastore/error/ApiErrors.hpp>
#include <sgrn/datastore/utils/respond.hpp>
#include <sgrn/datastore/wire/auth.hpp>

#include <charconv>
#include <optional>
#include <string>

namespace sgrn::datastore::handlers::search
{

using namespace drogon;
using ::sgrn::datastore::services::search::SearchActor;
using ::sgrn::datastore::services::search::SearchQuery;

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
    auto val = tsp_req->getOptionalParameter<std::string>(t_name);
    if (!val.has_value() || val->empty()) {
        return std::nullopt;
    }
    IntT out = 0;
    const auto* begin = val->data();
    const auto* end = val->data() + val->size();
    auto [ptr, ec] = std::from_chars(begin, end, out);
    if (ec != std::errc{} || ptr != end) {
        return std::nullopt;
    }
    return out;
}

} // namespace

Task<HttpResponsePtr> SearchApiHandler::handleSearch(HttpRequestPtr tsp_req) {
    auto actor_opt = extractActor(tsp_req);
    if (!actor_opt) {
        co_return createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized});
    }

    SearchQuery q;
    q.query = tsp_req->getOptionalParameter<std::string>("q").value_or("");
    q.organisation = tsp_req->getOptionalParameter<std::string>("organisation");
    q.domain = tsp_req->getOptionalParameter<std::string>("domain");
    q.directory_id = parseIntParam<int64_t>(tsp_req, "directory_id");
    q.path_prefix = tsp_req->getOptionalParameter<std::string>("path");
    q.file_id = parseIntParam<int64_t>(tsp_req, "file_id");
    q.extension = tsp_req->getOptionalParameter<std::string>("extension");
    q.mode = tsp_req->getOptionalParameter<std::string>("mode").value_or("fts");
    if (auto lim = parseIntParam<int32_t>(tsp_req, "limit")) {
        q.limit = *lim;
    }
    if (auto off = parseIntParam<int32_t>(tsp_req, "offset")) {
        q.offset = *off;
    }

    auto res = co_await search_service_.searchDocuments(*actor_opt, q);
    if (res.hasError()) {
        co_return createTypedResponse(BackendErrorResponse{res.error()});
    }
    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

Task<HttpResponsePtr> SearchApiHandler::handleSearchPost(HttpRequestPtr tsp_req) {
    auto actor_opt = extractActor(tsp_req);
    if (!actor_opt) {
        co_return createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized});
    }

    SearchQuery q;
    if (!tsp_req->body().empty()) {
        auto err = glz::read_json(q, tsp_req->body());
        if (err) {
            co_return createTypedResponse(BackendErrorResponse{"Invalid JSON search request body", k400BadRequest});
        }
    }

    auto res = co_await search_service_.searchDocuments(*actor_opt, q);
    if (res.hasError()) {
        co_return createTypedResponse(BackendErrorResponse{res.error()});
    }
    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

Task<HttpResponsePtr> SearchApiHandler::handleGetDocument(HttpRequestPtr tsp_req) {
    auto actor_opt = extractActor(tsp_req);
    if (!actor_opt) {
        co_return createTypedResponse(BackendErrorResponse{"No valid hydrated session found", k401Unauthorized});
    }

    auto file_id_opt = parseIntParam<int64_t>(tsp_req, "file_id");
    if (!file_id_opt || *file_id_opt <= 0) {
        co_return createTypedResponse(BackendErrorResponse{"Missing or invalid 'file_id'", k400BadRequest});
    }

    auto res = co_await search_service_.getDocumentContent(*actor_opt, *file_id_opt);
    if (res.hasError()) {
        co_return createTypedResponse(BackendErrorResponse{res.error()});
    }
    co_return createTypedResponse(res.value(), negotiateFormat(tsp_req));
}

} // namespace sgrn::datastore::handlers::search
