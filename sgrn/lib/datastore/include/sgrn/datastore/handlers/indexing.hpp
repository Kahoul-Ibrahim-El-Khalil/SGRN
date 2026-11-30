#pragma once

#include <drogon/drogon.h>
#include <sgrn/datastore/services/indexing.hpp>
#include <sgrn/datastore/utils/IHandler.hpp>

#include <array>

namespace sgrn::datastore::handlers::indexing
{

class IndexingApiHandler : public IHandler<IndexingApiHandler> {
public:
    IndexingApiHandler()
        : IHandler<IndexingApiHandler>(this, kRoutes) {
    }

    drogon::Task<drogon::HttpResponsePtr> handleBootstrap(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleIndexFile(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleIndexPending(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleGetStatus(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleRemoveDocument(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleEvents(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleQueue(drogon::HttpRequestPtr tsp_req);
    drogon::Task<drogon::HttpResponsePtr> handleClearQueue(drogon::HttpRequestPtr tsp_req);

private:
    ::sgrn::datastore::services::indexing::IndexingService indexing_service_;

    inline static const std::array<IHandler<IndexingApiHandler>::RouteConfig, 8> kRoutes = {{
        {"/api/v1/indexing/bootstrap", &IndexingApiHandler::handleBootstrap, {drogon::Post},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::IndexingAuthFilter"}},
        {"/api/v1/indexing/index", &IndexingApiHandler::handleIndexFile, {drogon::Post},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::IndexingAuthFilter"}},
        {"/api/v1/indexing/pending", &IndexingApiHandler::handleIndexPending, {drogon::Post},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::IndexingAuthFilter"}},
        {"/api/v1/indexing/status", &IndexingApiHandler::handleGetStatus, {drogon::Get},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::IndexingAuthFilter"}},
        {"/api/v1/indexing/queue", &IndexingApiHandler::handleQueue, {drogon::Get},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::IndexingAuthFilter"}},
        {"/api/v1/indexing/queue", &IndexingApiHandler::handleClearQueue, {drogon::Delete},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::IndexingAuthFilter"}},
        {"/api/v1/indexing/document", &IndexingApiHandler::handleRemoveDocument, {drogon::Delete},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::IndexingAuthFilter"}},
        {"/api/v1/admin/indexing/events", &IndexingApiHandler::handleEvents, {drogon::Get},
            {"sgrn::datastore::filters::UserAuthFilter", "sgrn::datastore::filters::OrgAdminFilter"}},
    }};
};

} // namespace sgrn::datastore::handlers::indexing
