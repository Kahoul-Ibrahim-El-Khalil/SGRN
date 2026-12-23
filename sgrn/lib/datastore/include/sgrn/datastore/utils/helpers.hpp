/*sgrn/core/utils/helpers.hpp*/
#pragma once
#include <drogon/HttpAppFramework.h>
#include <drogon/HttpTypes.h>
#include <sgrn/Result.hpp>
#include <sgrn/datastore/BackendError.hpp>
#include <sgrn/datastore/filters/types.hpp>
#include <sgrn/datastore/utils/respond.hpp>
#include <sgrn/datastore/utils/safe-access.hpp>
#include <sgrn/datastore/wire/auth.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/types/HttpResponseCallback.hpp>
#include <sgrn/utils/jsoncpp.hpp>
#include <sgrn/utils/strings.hpp>
#include <charconv> // ADDED: Required for std::from_chars
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>

namespace sgrn
{
constexpr const char kSGRNSessionTokenFieldIdentifier[] = "Authorization";

static std::string db_client_connection_error_message = "Failed to connect to DB client";
static std::string db_error = "Database error";

static std::string http_session_retrieval_error_message = "Failed to retrieve HTTP session";

inline drogon::SessionPtr getDrogonSession(const drogon::HttpRequestPtr& tsp_arg_req, HttpResponseCallback& tsp_arg_callback) {
    auto p_session = tsp_arg_req->getSession();
    if (!p_session) {
        tsp_arg_callback(
            createTypedResponse(datastore::BackendErrorResponse{http_session_retrieval_error_message, drogon::k500InternalServerError}));
        return nullptr;
    }
    return p_session;
}

inline Result<drogon::orm::DbClientPtr, datastore::BackendError> getDrogonDbClient() {
    return sgrn::datastore::core::getDbClient();
}

inline void respondWithDbError(const drogon::orm::DrogonDbException& t_e, const HttpResponseCallback& tsp_arg_callback) {
    std::string err_msg = fmt::format("Database Error: {} - {}", db_error, t_e.base().what());
    tsp_arg_callback(createTypedResponse(datastore::BackendErrorResponse{err_msg, drogon::k500InternalServerError}));
}

inline std::optional<std::string> getBearerToken(const drogon::HttpRequestPtr& tsp_http_req) {
    // 1. Try case-insensitive header lookup
    std::string auth_header = tsp_http_req->getHeader("Authorization");
    RETURN_IF(auth_header.empty(), auth_header = tsp_http_req->getHeader("authorization"));

    RETURN_IF(auth_header.empty(), std::nullopt);

    // 2. Check for "Bearer " prefix (case-insensitive)
    const std::string bearer_prefix = "Bearer ";
    if (auth_header.size() > bearer_prefix.size()) {
        // Case-insensitive check for "Bearer "
        bool match = true;
        for (size_t i = 0; i < bearer_prefix.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(auth_header[i])) != std::tolower(static_cast<unsigned char>(bearer_prefix[i]))) {
                match = false;
                break;
            }
        }

        if (match) {
            // Trim whitespace from token
            std::string token = auth_header.substr(bearer_prefix.size());
            // Basic trim
            token.erase(0, token.find_first_not_of(" \t"));
            token.erase(token.find_last_not_of(" \t") + 1);
            if (token.empty())
                return std::nullopt;
            return token;
        }
    }

    return std::nullopt;
}

inline std::optional<std::string> getSgrnToken(const drogon::HttpRequestPtr& tsp_http_req) {
    return getBearerToken(tsp_http_req);
}

inline bool isValidUuidToken(std::string_view t_token) noexcept {
    if (t_token.length() != 36)
        return false;
    for (size_t i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (t_token[i] != '-')
                return false;
        } else {
            const char c = t_token[i];
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
                return false;
            }
        }
    }
    return true;
}

template <typename T>
inline std::optional<T> extractParameterNumericalValue(const drogon::HttpRequestPtr& tsp_http_req, const std::string& t_parameter_name) {
    static_assert(std::is_integral_v<T>, "T must be an integral type");

    const std::string value_str = tsp_http_req->getParameter(t_parameter_name);

    RETURN_IF(value_str.empty(), std::nullopt);
    T value{};
    const char* p_begin = value_str.data();
    const char* p_end = value_str.data() + value_str.size();

    auto [ptr, ec] = std::from_chars(p_begin, p_end, value);

    // Parsing failed or extra characters exist
    if (ec != std::errc{} || ptr != p_end) {
        return std::nullopt;
    }

    return value;
}

template <typename T>
inline std::optional<T> extractHeaderNumericalValue(const drogon::HttpRequestPtr& tsp_req, const std::string& t_header) {
    static_assert(std::is_integral_v<T>, "T must be an integral type");

    // FIXED: Changed from getParameter to getHeader
    const std::string value_str = tsp_req->getHeader(t_header);

    RETURN_IF(value_str.empty(), std::nullopt);
    T value{};
    const char* p_begin = value_str.data();
    const char* p_end = value_str.data() + value_str.size();

    auto [ptr, ec] = std::from_chars(p_begin, p_end, value);

    RETURN_IF(ec != std::errc{} || ptr != p_end, std::nullopt);

    return value;
}

inline Result<std::string, datastore::BackendError> extractRequiredParam(const drogon::HttpRequestPtr& tsp_req, const std::string& t_name) {
    std::string value = tsp_req->getParameter(t_name);

    RETURN_ERROR_IF(value.empty(),
        datastore::BackendError(datastore::BackendErrorKind::Generic, "Application", "Missing required parameter: " + t_name));

    return value;
}

inline std::optional<std::string> extractOptionalParam(const drogon::HttpRequestPtr& tsp_req, const std::string& t_name) {
    std::string value = tsp_req->getParameter(t_name);

    RETURN_IF(value.empty(), std::nullopt);
    return value;
}

// ADDED: Security utility to prevent path traversal attacks
inline bool isValidStorageKey(std::string_view t_key) {
    // Reject path traversal attempts
    RETURN_IF(t_key.find("..") != std::string_view::npos, false);

    RETURN_IF(t_key.find("//") != std::string_view::npos, false);

    RETURN_IF(t_key.starts_with("/"), false);

    RETURN_IF(t_key.empty(), false);

    return true;
}

namespace datastore::auth
{

inline bool emailIsConfiguredPlatformAdmin(const std::string& t_email_raw) {
    const std::string email = sgrn::utils::strings::toLower(sgrn::utils::strings::trim(t_email_raw));
    RETURN_IF(email.empty(), false);

    if (const char* env = std::getenv("SGRN_SYSTEM_ADMIN_EMAILS")) {
        std::string values(env);
        size_t start = 0;
        while (start <= values.size()) {
            const size_t comma = values.find(',', start);
            const std::string item = sgrn::utils::strings::toLower(
                sgrn::utils::strings::trim(values.substr(start, comma == std::string::npos ? std::string::npos : comma - start)));

            RETURN_IF(!item.empty() && item == email, true);
            if (comma == std::string::npos)
                break;
            start = comma + 1;
        }
    }
    try {
        const auto& cfg = drogon::app().getCustomConfig();
        if (cfg.isMember("security") && cfg["security"].isMember("system_admin_emails")) {
            const auto& value = cfg["security"]["system_admin_emails"];
            auto matches = [&](const Json::Value& v) {
                return v.isString() && sgrn::utils::strings::toLower(sgrn::utils::strings::trim(v.asString())) == email;
            };
            if (value.isArray())
                for (const auto& item : value)
                    if (matches(item)) {
                        return true;
                    }
            if (matches(value))
                return true;
        }
    } catch (...) {
    }
    return false;
}

inline const filters::AuthContext* getAuthContext(const drogon::HttpRequestPtr& tsp_req) {
    RETURN_IF(!tsp_req || !tsp_req->attributes()->find("auth_context"), nullptr);

    return &tsp_req->attributes()->get<filters::AuthContext>("auth_context");
}

inline bool isPlatformAdmin(const drogon::HttpRequestPtr& tsp_req) {
    RETURN_IF(!tsp_req, false);

    if (tsp_req->attributes()->find("auth_context")) {
        const auto& auth = tsp_req->attributes()->get<filters::AuthContext>("auth_context");
        return auth.user.is_platform_admin;
    }

    RETURN_IF(!tsp_req->attributes()->find("session_claims"), false);
    const auto& claims = tsp_req->attributes()->get<::sgrn::datastore::auth::SessionClaims>("session_claims");

    RETURN_IF(tsp_req->attributes()->find("is_platform_admin"), tsp_req->attributes()->get<bool>("is_platform_admin"));

    return emailIsConfiguredPlatformAdmin(claims.user.email);
}

inline std::string getSessionOrganisation(const drogon::HttpRequestPtr& tsp_req) {
    RETURN_IF(!tsp_req, "");

    if (tsp_req->attributes()->find("auth_context")) {
        const auto& auth = tsp_req->attributes()->get<filters::AuthContext>("auth_context");
        if (!auth.user.organisation.empty()) {
            return auth.user.organisation;
        }
    }
    RETURN_IF(!tsp_req->attributes()->find("session_claims"), "");

    return tsp_req->attributes()->get<::sgrn::datastore::auth::SessionClaims>("session_claims").user.organisation;
}

} // namespace datastore::auth

namespace datastore
{
inline const filters::AuthContext* getAuthContext(const drogon::HttpRequestPtr& tsp_req) {
    return auth::getAuthContext(tsp_req);
}

inline bool isPlatformAdmin(const drogon::HttpRequestPtr& tsp_req) {
    return auth::isPlatformAdmin(tsp_req);
}

inline std::string getSessionOrganisation(const drogon::HttpRequestPtr& tsp_req) {
    return auth::getSessionOrganisation(tsp_req);
}
} // namespace datastore

inline const datastore::filters::AuthContext* getAuthContext(const drogon::HttpRequestPtr& tsp_req) {
    return datastore::auth::getAuthContext(tsp_req);
}

inline bool isPlatformAdmin(const drogon::HttpRequestPtr& tsp_req) {
    return datastore::auth::isPlatformAdmin(tsp_req);
}

inline std::string getSessionOrganisation(const drogon::HttpRequestPtr& tsp_req) {
    return datastore::auth::getSessionOrganisation(tsp_req);
}

} // namespace sgrn
