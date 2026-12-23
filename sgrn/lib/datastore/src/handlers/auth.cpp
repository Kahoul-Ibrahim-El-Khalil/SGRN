#include <sgrn/datastore/handlers/auth.hpp>

#include <drogon/drogon.h>
#include <sgrn/datastore/error/ApiErrors.hpp>
#include <sgrn/datastore/filters/admin.hpp>
#include <sgrn/datastore/services/auth.hpp>
#include <sgrn/datastore/session/SessionStore.hpp>
#include <sgrn/datastore/utils/helpers.hpp>
#include <sgrn/datastore/utils/respond.hpp>
#include <sgrn/datastore/utils/safe-access.hpp>
#include <sgrn/datastore/wire/auth.hpp>

#ifdef DEBUG_AUTH_HANDLER
#define DEBUG_LOG(...) SGRN_DEBUG("AuthHandler", __VA_ARGS__)
#define INFO_LOG(...) SGRN_INFO("AuthHandler", __VA_ARGS__)
#define WARN_LOG(...) SGRN_WARN("AuthHandler", __VA_ARGS__)
#define ERROR_LOG(...) SGRN_ERROR("AuthHandler", __VA_ARGS__)
#else
#define DEBUG_LOG(...) ((void)0)
#define INFO_LOG(...) ((void)0)
#define WARN_LOG(...) ((void)0)
#define ERROR_LOG(...) ((void)0)
#endif

namespace sgrn::datastore::handlers::auth
{
using namespace drogon;

using namespace sgrn::datastore::auth;

namespace detail
{

struct AutomatedServiceSessionResponse {
    int32_t automated_service_id{0};
    std::optional<SessionUserInfo> automated_service;
    std::optional<int64_t> session_id;
};
} // namespace detail
using namespace detail;

Task<HttpResponsePtr> AuthApiHandler::handleSignIn(HttpRequestPtr tsp_req) {
    Result<SignInRequest, std::string> req_res = parseTypedRequest<SignInRequest>(tsp_req);
    if (req_res.hasError() || req_res->email.empty() || req_res->password.empty()) {
        co_return sgrn::createTypedResponse(BackendErrorResponse{AuthApiError::InvalidPayload});
    }

    SignInRequest req = std::move(req_res.value());
    co_return co_await performSignInProcess(tsp_req, std::move(req.email), std::move(req.password));
}

Task<HttpResponsePtr> AuthApiHandler::handleSignOut(HttpRequestPtr tsp_req) {
    std::optional<std::string> token_opt = getSgrnToken(tsp_req);
    if (!token_opt.has_value()) {
        co_return HttpResponse::newRedirectionResponse("/");
    }

    try {
        const std::string token = std::move(token_opt.value());
        // Revoke session: evicts from RAM cache, deletes from core.sessions, broadcasts NOTIFY
        co_await sgrn::datastore::session::SessionStore::instance().revokeSession(token);
        co_return HttpResponse::newRedirectionResponse("/");
    } catch (const std::exception& e) {
        ERROR_LOG("Signout error: {}", e.what());
        co_return HttpResponse::newRedirectionResponse("/");
    }
}

Task<HttpResponsePtr> AuthApiHandler::handleUpdatePassword(HttpRequestPtr tsp_req) {
    Result<UpdatePasswordRequest, std::string> req_res = parseTypedRequest<UpdatePasswordRequest>(tsp_req);
    if (req_res.hasError() || req_res->old_password.empty() || req_res->new_password.empty()) {
        co_return sgrn::createTypedResponse(BackendErrorResponse{AuthApiError::InvalidPayload});
    }

    UpdatePasswordRequest req = std::move(req_res.value());

    // Extract email from request attributes (set by AuthFilter)
    std::string email;
    if (tsp_req->attributes()->find("auth_context")) {
        email = tsp_req->attributes()->get<filters::AuthContext>("auth_context").user.email;
    } else if (tsp_req->attributes()->find("session_claims")) {
        email = tsp_req->attributes()->get<SessionClaims>("session_claims").user.email;
    }

    co_return co_await sgrn::datastore::handlers::auth::updatePassword(
        tsp_req, std::move(email), std::move(req.old_password), std::move(req.new_password));
}

Task<HttpResponsePtr> AuthApiHandler::handleAutomatedServiceSignIn(drogon::HttpRequestPtr tsp_req) {
    Result<ServiceSignInRequest, std::string> req_res = parseTypedRequest<ServiceSignInRequest>(tsp_req);
    if (req_res.hasError() || req_res->token.empty() || req_res->secret.empty()) {
        co_return createTypedResponse(BackendErrorResponse{AuthApiError::InvalidPayload});
    }

    const ServiceSignInRequest& req = req_res.value();
    const std::string& token = req.token;
    const std::string& secret = req.secret;

    INFO_LOG("AuthApiHandler::handleAutomatedServiceSignIn — token prefix '{:.8}'", token);

    co_return co_await sgrn::datastore::handlers::auth::performAutomatedServiceSignInProcess(tsp_req, token, secret);
}

Task<HttpResponsePtr> AuthApiHandler::handleAutomatedServiceSignOut(HttpRequestPtr tsp_req) {
    // AutomatedServiceAuthFilter has already validated the typed session claims.
    const int32_t automated_service_id = tsp_req->getAttributes()->get<int32_t>("automated_service_id");

    INFO_LOG("AuthApiHandler::handleAutomatedServiceSignOut — automated_service_id={}", automated_service_id);

    std::optional<std::string> token_opt = getBearerToken(tsp_req);
    if (token_opt.has_value() == false) {
        co_return createTypedResponse(BackendErrorResponse{AuthApiError::MissingSessionToken});
    }
    const std::string& token = token_opt.value();

    try {
        // Revoke session: stamps terminated_at='logout', evicts RAM, fires service.signout webhook, sends NOTIFY.
        co_await sgrn::datastore::session::SessionStore::instance().revokeSession(token, "logout");

        co_return createTypedResponse(tsp_req, MessageResponse{"Session terminated successfully"}, k200OK);

    } catch (const std::exception& ex) {
        ERROR_LOG("AuthApiHandler::handleAutomatedServiceSignOut error: {}", ex.what());
        co_return createTypedResponse(BackendErrorResponse{GenericApiError::InternalServerError});
    }
}

Task<HttpResponsePtr> AuthApiHandler::handleGetAutomatedServiceSession(HttpRequestPtr tsp_req) {
    // AutomatedServiceAuthFilter has already validated the typed session claims.
    const int32_t automated_service_id = tsp_req->getAttributes()->get<int32_t>("automated_service_id");

    const SessionClaims& claims = tsp_req->getAttributes()->get<SessionClaims>("session_claims");
    std::optional<int64_t> session_id = claims.session_id != 0 ? std::optional<int64_t>(claims.session_id) : std::nullopt;
    co_return createTypedResponse(tsp_req, AutomatedServiceSessionResponse{automated_service_id, claims.user, session_id}, k200OK);
}

Task<HttpResponsePtr> AuthApiHandler::handleIntrospect(HttpRequestPtr tsp_req) {
    std::optional<std::string> token_opt = getBearerToken(tsp_req);
    if (!token_opt.has_value()) {
        co_return createTypedResponse(BackendErrorResponse{AuthApiError::MissingSessionToken});
    }

    const std::string& token = token_opt.value();
    if (!isValidUuidToken(token)) {
        co_return createTypedResponse(BackendErrorResponse{AuthApiError::SessionInvalid});
    }

    std::optional<SessionClaims> session_opt = co_await sgrn::datastore::session::SessionStore::instance().getSession(token);
    if (!session_opt.has_value()) {
        co_return createTypedResponse(BackendErrorResponse{AuthApiError::SessionExpired});
    }

    const SessionClaims& claims = session_opt.value();
    const bool is_service =
        (claims.actor_type == "automated_service" || claims.actor_type == "service" || claims.user.automated_service_id.has_value());

    IntrospectResponse resp;
    if (is_service) {
        resp.id = claims.user.automated_service_id.value_or(claims.user.id);
        resp.email = !claims.user.email.empty() ? claims.user.email : claims.user.name;
        resp.organisation = claims.user.organisation;
        resp.domain = claims.user.domain;
        resp.admin_level = 0;
        resp.is_platform_admin = false;
        resp.actor_type = "service";
        resp.expires_at = claims.expires_at;
    } else {
        filters::AdminLevel level = static_cast<filters::AdminLevel>(claims.user.admin_level);
        if (claims.user.id > 0) {
            level = co_await filters::AdminLevelCache::instance().resolveAdminLevel(
                claims.user.id, claims.user.organisation, std::nullopt, claims.user.email);
        }
        const bool platform = claims.user.is_platform_admin || level == filters::AdminLevel::PLATFORM ||
                              sgrn::datastore::auth::emailIsConfiguredPlatformAdmin(claims.user.email);
        int32_t admin_lvl = static_cast<int32_t>(level);
        if (platform && admin_lvl < static_cast<int32_t>(filters::AdminLevel::PLATFORM)) {
            admin_lvl = static_cast<int32_t>(filters::AdminLevel::PLATFORM);
        }
        resp.id = claims.user.id;
        resp.email = claims.user.email;
        resp.organisation = claims.user.organisation;
        resp.domain = claims.user.domain;
        resp.admin_level = admin_lvl;
        resp.is_platform_admin = platform;
        resp.actor_type = "user";
        resp.expires_at = claims.expires_at;
    }

    co_return createTypedResponse(tsp_req, resp, k200OK);
}
} // namespace sgrn::datastore::handlers::auth

#undef DEBUG_LOG
#undef INFO_LOG
#undef WARN_LOG
#undef ERROR_LOG
