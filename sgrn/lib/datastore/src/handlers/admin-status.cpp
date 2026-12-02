// admin-status.cpp — Status, endpoint discovery and meta-probe sessions..
#include "admin-common.hpp"

#include <sgrn/datastore/core/orm-glaze.hpp>
#include <sgrn/datastore/wire/admin.hpp>
#include <sgrn/utils/json-serialization.hpp>

#include <optional>

namespace sgrn::datastore::handlers::admin::detail
{
struct StatusResponse {
    std::string status;
    std::string version;
    std::string timestamp;
};

struct EndpointsResponse {
    std::vector<std::string> endpoints;
};

struct SessionRevokedAuditDetails {
    std::string token_prefix;
};

struct SessionRevokedResponse {
    std::string revoked_session;
};

struct SessionOwnerOrganisations {
    std::optional<std::string> user_org;
    std::optional<std::string> service_org;
};

using ActiveSessionResponse = ::sgrn::datastore::admin::ActiveSession;
} // namespace sgrn::datastore::handlers::admin::detail

namespace sgrn::datastore::handlers::admin
{
using namespace drogon;

Task<HttpResponsePtr> AdminApiHandler::handleGetStatus(HttpRequestPtr tsp_req) {
    detail::StatusResponse status{
        .status = "operational",
        .version = "1.0.0",
        .timestamp = trantor::Date::now().toFormattedString(false),
    };
    co_return createTypedResponse(tsp_req, status, k200OK);
}

Task<HttpResponsePtr> AdminApiHandler::handleGetIndexingJobs(HttpRequestPtr tsp_req) {
    try {
        const bool platform = sgrn::datastore::isPlatformAdmin(tsp_req);
        const std::string org = platform ? "" : sgrn::datastore::getSessionOrganisation(tsp_req);
        Result<drogon::orm::DbClientPtr, BackendError> db = sgrn::datastore::core::getDbClient();
        if (db.hasError())
            co_return createTypedResponse(
                tsp_req, BackendErrorResponse{db.error().message, k500InternalServerError, "AdminApi"}, k500InternalServerError);
        drogon::orm::Result rows =
            co_await db.value()->execSqlCoro("SELECT j.id, j.job_type, j.file_id, j.status, j.attempts, j.available_at::text, "
                                             "j.locked_at::text, j.last_error, j.created_at::text, j.completed_at::text "
                                             "FROM indexing.jobs j JOIN storage.files f ON f.id = j.file_id "
                                             "LEFT JOIN core.users u ON u.id = f.user_id "
                                             "LEFT JOIN core.automated_services a ON a.id = f.automated_service_id "
                                             "LEFT JOIN core.domains d ON d.id = f.domain_id "
                                             "WHERE ($1::text = '' OR coalesce(u.organisation,a.organisation,d.organisation) = $1::text) "
                                             "ORDER BY j.id DESC LIMIT 200",
                org);
        Json::Value out(Json::arrayValue);
        for (const drogon::orm::Row& row : rows) {
            Json::Value item;
            item["id"] = row["id"].as<int64_t>();
            item["job_type"] = row["job_type"].as<std::string>();
            item["file_id"] = row["file_id"].as<int64_t>();
            item["status"] = row["status"].as<std::string>();
            item["attempts"] = row["attempts"].as<int>();
            item["last_error"] = row["last_error"].isNull() ? "" : row["last_error"].as<std::string>();
            out.append(item);
        }
        // Json::Value is already serialized by Drogon; avoid routing this
        // dynamic admin payload through Glaze's always-inline template path.
        auto response = drogon::HttpResponse::newHttpJsonResponse(out);
        response->setStatusCode(k200OK);
        co_return response;
    } catch (const std::exception& ex) {
        co_return createTypedResponse(
            tsp_req, BackendErrorResponse{ex.what(), k500InternalServerError, "AdminApi"}, k500InternalServerError);
    }
}

Task<HttpResponsePtr> AdminApiHandler::handleGetEndpoints(HttpRequestPtr tsp_req) {
    // Basic discovery - could be expanded to list all registered routes
    detail::EndpointsResponse endpoints{{
        "/api/v1/admin/status",
        "/api/v1/admin/users",
        "/api/v1/admin/metaprobe/sessions",
        "/api/v1/admin/storage/overview",
        "/api/v1/admin/storage/orphans",
        "/api/v1/admin/storage/orphans/purge",
        "/api/v1/admin/storage/search",
        "/api/v1/admin/system/config",
        "/api/v1/admin/storage/formats",
        "/api/v1/admin/quotas",
        "/api/v1/admin/permissions",
        "/api/v1/admin/analytics/overview",
        "/api/v1/admin/analytics/breakdown",
    }};
    co_return createTypedResponse(tsp_req, endpoints.endpoints, k200OK);
}

Task<HttpResponsePtr> AdminApiHandler::handleGetMetaProbeSessions(HttpRequestPtr tsp_req) {
    try {
        const std::vector<sgrn::datastore::session::ActiveSession> sessions =
            co_await sgrn::datastore::session::SessionStore::instance().getActiveSessions();
        const std::string session_org = sgrn::datastore::getSessionOrganisation(tsp_req);
        const bool is_platform = sgrn::datastore::isPlatformAdmin(tsp_req);

        std::vector<detail::ActiveSessionResponse> response;
        response.reserve(sessions.size());
        for (const sgrn::datastore::session::ActiveSession& session : sessions) {
            if (!is_platform && !session_org.empty() && session.organisation != session_org) {
                continue;
            }
            response.push_back({session.token, session.user_id, session.automated_service_id, session.ip, session.created_at,
                session.expires_at, session.actor_type, session.actor_name});
        }
        co_return createTypedResponse(tsp_req, response, k200OK);
    } catch (const std::exception& e) {
        ADMIN_ERROR_LOG("Failed to get live sessions: {}", e.what());
        co_return createTypedResponse(BackendErrorResponse{AdminApiError::DbError});
    }
}

// DELETE /api/v1/admin/metaprobe/sessions/{token} — terminate one live
// session. Org admins may only revoke sessions of their own organisation;
// platform admins any. The victim instance evicts via the shared
// core.session_notify_queue 'revoke' action, exactly like bulk revocations.
Task<HttpResponsePtr> AdminApiHandler::handleRevokeSession(HttpRequestPtr tsp_req, std::string t_id) {
    try {
        const detail::RequestContext ctx = detail::requestContext(tsp_req);
        const bool is_platform = sgrn::datastore::isPlatformAdmin(tsp_req);
        const std::string token = sgrn::utils::strings::trim(std::move(t_id));
        if (token.empty()) {
            co_return createTypedResponse(BackendErrorResponse{AdminApiError::InvalidPayload});
        }

        Result<drogon::orm::DbClientPtr, BackendError> db_res = sgrn::datastore::core::getDbClient();
        if (db_res.hasError()) {
            co_return createTypedResponse(BackendErrorResponse{db_res.error()});
        }
        drogon::orm::DbClientPtr db = db_res.value();

        static constexpr char kSessionOwnerOrganisationsQuery[] =
            "SELECT s.token::text, u.organisation AS user_org, a.organisation AS service_org "
            "FROM core.sessions s "
            "LEFT JOIN core.users u ON u.id = s.user_id "
            "LEFT JOIN core.automated_services a ON a.id = s.automated_service_id "
            "WHERE s.token = $1::uuid AND s.terminated_at IS NULL";
        drogon::orm::Result res = co_await sgrn::datastore::core::execSqlCoroVec(db, kSessionOwnerOrganisationsQuery, {token});
        if (res.empty()) {
            co_return createTypedResponse(BackendErrorResponse{AdminApiError::InvalidUserId});
        }
        const detail::SessionOwnerOrganisations owner =
            sgrn::orm::fromRow<detail::SessionOwnerOrganisations, kSessionOwnerOrganisationsQuery>(res[0]);
        const std::string owner_org = owner.user_org.value_or(owner.service_org.value_or(""));
        if (!is_platform && owner_org != ctx.organisation) {
            // missing OR other tenant — same answer
            co_return createTypedResponse(BackendErrorResponse{AdminApiError::InvalidUserId});
        }

        // revokeSession stamps terminated_at, evicts the local RAM copy,
        // fires the user.signout webhook and broadcasts the 'revoke' action
        // so every cluster instance drops the token.
        co_await sgrn::datastore::session::SessionStore::instance().revokeSession(token, "admin_revoked");

        co_await sgrn::datastore::audit::AuditLogger::log(db, ctx.organisation, "user", ctx.actor_id, ctx.actor_name, "session.revoked",
            "session", token, tsp_req->getPeerAddr().toIp(), detail::SessionRevokedAuditDetails{token.substr(0, 8)}, "success");

        co_return createTypedResponse(tsp_req, detail::SessionRevokedResponse{token}, k200OK);
    } catch (const std::exception& e) {
        ADMIN_ERROR_LOG("Failed to revoke session: {}", e.what());
        co_return createTypedResponse(
            BackendErrorResponse{std::string("Failed to revoke session: ") + e.what(), k400BadRequest, "AdminApi"});
    }
}

} // namespace sgrn::datastore::handlers::admin
