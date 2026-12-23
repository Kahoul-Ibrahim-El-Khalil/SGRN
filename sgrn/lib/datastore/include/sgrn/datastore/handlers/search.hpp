#pragma once

#include <drogon/drogon.h>
#include <sgrn/datastore/services/search.hpp>
#include <sgrn/datastore/utils/IHandler.hpp>

#include <array>

namespace sgrn::datastore::handlers::search
{

class SearchApiHandler : public IHandler<SearchApiHandler> {
public:
    SearchApiHandler()
        : IHandler<SearchApiHandler>(this, kRoutes) {
    }

    drogon::Task<drogon::HttpResponsePtr> handleSearch(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleSearchPost(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleGetDocument(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleGetChunk(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleGetChunks(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleDownloadOriginal(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleExportAudit(drogon::HttpRequestPtr tsp_req);

private:
    ::sgrn::datastore::services::search::SearchService search_service_;

    inline static const std::array<IHandler<SearchApiHandler>::RouteConfig, 7> kRoutes = {{
        {"/api/v1/search", &SearchApiHandler::handleSearch, {drogon::Get},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::SearchAuthFilter"}},
        {"/api/v1/search", &SearchApiHandler::handleSearchPost, {drogon::Post},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::SearchAuthFilter"}},
        {"/api/v1/search/document", &SearchApiHandler::handleGetDocument, {drogon::Get},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::SearchAuthFilter"}},
        {"/api/v1/search/chunk", &SearchApiHandler::handleGetChunk, {drogon::Get},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::SearchAuthFilter"}},
        {"/api/v1/search/chunks", &SearchApiHandler::handleGetChunks, {drogon::Post},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::SearchAuthFilter"}},
        {"/api/v1/search/document/file", &SearchApiHandler::handleDownloadOriginal, {drogon::Get},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::SearchAuthFilter"}},
        {"/api/v1/search/export/audit", &SearchApiHandler::handleExportAudit, {drogon::Post},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::SearchAuthFilter"}},
    }};
};

} // namespace sgrn::datastore::handlers::search
