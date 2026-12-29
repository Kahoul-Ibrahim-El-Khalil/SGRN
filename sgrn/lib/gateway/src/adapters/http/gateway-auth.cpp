/*sgrn/lib/gateway/src/adapters/http/gateway-auth.cpp*/
#include <sgrn/gateway/adapters/http.hpp>
#include <sgrn/gateway/database/GatewayDatabase.hpp>
#include <sgrn/utils/encoding.hpp>
#include <sgrn/utils/json-dom.hpp>
#include <sgrn/utils/time.hpp>
#include <functional>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <optional>
#include <string>

namespace sgrn::gateway::adapters
{

namespace
{
std::string hashGatewayPassword(const std::string& t_password) {
    unsigned char salt[16];
    RAND_bytes(salt, sizeof(salt));
    unsigned char dk[32];
    PKCS5_PBKDF2_HMAC(t_password.data(), static_cast<int>(t_password.size()), salt, sizeof(salt), 100000, EVP_sha256(), sizeof(dk), dk);
    return sgrn::utils::encoding::toHex(salt, sizeof(salt)) + ":" + sgrn::utils::encoding::toHex(dk, sizeof(dk));
}

bool verifyGatewayPassword(const std::string& t_password, const std::string& t_stored) {
    const auto sep = t_stored.find(':');
    if (sep == std::string::npos)
        return false;
    const auto salt = sgrn::utils::encoding::fromHex(std::string_view(t_stored).substr(0, sep));
    const auto expected = sgrn::utils::encoding::fromHex(std::string_view(t_stored).substr(sep + 1));
    if (!salt || !expected || salt->empty() || expected->size() != 32)
        return false;
    unsigned char dk[32];
    if (PKCS5_PBKDF2_HMAC(t_password.data(), static_cast<int>(t_password.size()), salt->data(), static_cast<int>(salt->size()), 100000,
            EVP_sha256(), sizeof(dk), dk) != 1)
        return false;
    return CRYPTO_memcmp(dk, expected->data(), sizeof(dk)) == 0;
}

std::string generateGatewayToken() {
    unsigned char buf[32];
    RAND_bytes(buf, sizeof(buf));
    return sgrn::utils::encoding::toHex(buf, sizeof(buf));
}

std::optional<database::GatewayDatabase::GatewayUser> resolveGatewayLocalUser(
    const database::GatewayDatabaseSptr& tsp_db, const http::HttpRequest& t_req) {
    if (!tsp_db)
        return std::nullopt;
    const std::string token = t_req.bearerToken();
    if (token.empty())
        return std::nullopt;
    const auto res = tsp_db->findSessionUser(token);
    if (res.hasError() || !res.value().has_value())
        return std::nullopt;
    return *res.value();
}

bool isLoopback(const std::string& t_ip) {
    return t_ip == "127.0.0.1" || t_ip == "::1" || t_ip == "::ffff:127.0.0.1";
}

void sendError(http::HttpResponse& t_res, int t_status, const std::string& t_msg) {
    t_res.status = t_status;
    sgrn::json::Value err = sgrn::json::object();
    err["error"] = t_msg;
    t_res.set_content(sgrn::json::write(err).value_or(R"({"error":"request failed"})"), "application/json");
}

bool requireGatewayAdmin(const database::GatewayDatabaseSptr& tsp_db, const std::shared_ptr<::sgrn::gateway::SecurityManager>& tsp_sec,
    const http::HttpRequest& t_req, http::HttpResponse& t_res,
    const std::function<const sgrn::common::IdentityLookup*(const http::HttpRequest&)>& t_resolve) {
    if (const auto local_user = resolveGatewayLocalUser(tsp_db, t_req)) {
        if (local_user->role == "admin")
            return true;
        sendError(t_res, 403, "gateway admin role required");
        return false;
    }
    if (tsp_sec && tsp_sec->identityProvider()) {
        const auto* lookup = t_resolve(t_req);
        if (lookup && lookup->identity.has_value() && lookup->identity->authenticated) {
            if (lookup->identity->is_platform_admin || lookup->identity->admin_level >= 3)
                return true;
            sendError(t_res, 403, "administrator permission required");
            return false;
        }
    }
    if (!tsp_db) {
        sendError(t_res, 503, "gateway database unavailable");
        return false;
    }
    const auto count_res = tsp_db->countUsers();
    if (!count_res.hasError() && count_res.value() == 0 && isLoopback(t_req.remote_ip))
        return true;
    sendError(t_res, 401, "gateway administrator authentication required");
    return false;
}

sgrn::json::Value userToJson(const database::GatewayDatabase::GatewayUser& t_u) {
    sgrn::json::Value obj = sgrn::json::object();
    obj["id"] = t_u.id;
    obj["username"] = t_u.username;
    obj["role"] = t_u.role;
    obj["source"] = t_u.source;
    obj["created_at"] = t_u.created_at;
    return obj;
}

sgrn::json::Value pathRuleToJson(const database::GatewayDatabase::PathRule& t_r) {
    sgrn::json::Value obj = sgrn::json::object();
    obj["id"] = t_r.id;
    obj["path_prefix"] = t_r.path_prefix;
    obj["visibility"] = t_r.visibility;
    obj["user_id"] = t_r.user_id;
    obj["access"] = t_r.access;
    obj["created_at"] = t_r.created_at;
    return obj;
}
} // namespace

void HttpAdapter::handleGatewayAuthMe(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    sgrn::json::Value out = sgrn::json::object();
    bool has_users = false;
    if (refs_.db) {
        if (const auto c = refs_.db->countUsers(); !c.hasError())
            has_users = c.value() > 0;
    }
    out["initialized"] = has_users;
    out["db_available"] = static_cast<bool>(refs_.db);
    if (const auto u = resolveGatewayLocalUser(t_req)) {
        out["authenticated"] = true;
        out["user"] = userToJson(*u);
    } else {
        out["authenticated"] = false;
    }
    t_res.set_content(sgrn::json::write(out).value_or("{}"), "application/json");
}

void HttpAdapter::handleGatewayAuthBootstrap(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!refs_.db)
        return sendError(t_res, 503, "gateway database unavailable");
    const auto count_res = refs_.db->countUsers();
    if (count_res.hasError())
        return sendError(t_res, 500, count_res.error());
    if (count_res.value() > 0)
        return sendError(t_res, 409, "gateway admin account is already initialized");

    const auto parsed = sgrn::json::parseValue(t_req.body);
    const auto* u_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "username");
    const auto* p_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "password");
    if (!u_val || !u_val->is_string() || !p_val || !p_val->is_string() || u_val->get_string().empty() || p_val->get_string().size() < 6)
        return sendError(t_res, 400, "username and password (min 6 chars) are required");

    const auto created = refs_.db->createUser(u_val->get_string(), hashGatewayPassword(p_val->get_string()), "admin", "local");
    if (created.hasError())
        return sendError(t_res, 400, created.error());

    const std::string token = generateGatewayToken();
    (void)refs_.db->createSession(token, created.value().id, sgrn::utils::time::nowMilliseconds() + 7LL * 24 * 3600 * 1000);
    sgrn::json::Value out = sgrn::json::object();
    out["token"] = token;
    out["user"] = userToJson(created.value());
    t_res.status = 201;
    t_res.set_content(sgrn::json::write(out).value_or("{}"), "application/json");
}

void HttpAdapter::handleGatewayAuthLogin(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!refs_.db)
        return sendError(t_res, 503, "gateway database unavailable");
    const auto parsed = sgrn::json::parseValue(t_req.body);
    const auto* u_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "username");
    const auto* p_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "password");
    if (!u_val || !u_val->is_string() || !p_val || !p_val->is_string())
        return sendError(t_res, 400, "username and password are required");

    const auto found = refs_.db->findUserByUsername(u_val->get_string());
    if (found.hasError() || !found.value().has_value() || !verifyGatewayPassword(p_val->get_string(), found.value()->password_hash))
        return sendError(t_res, 401, "invalid credentials");

    const std::string token = generateGatewayToken();
    (void)refs_.db->createSession(token, found.value()->user.id, sgrn::utils::time::nowMilliseconds() + 7LL * 24 * 3600 * 1000);
    sgrn::json::Value out = sgrn::json::object();
    out["token"] = token;
    out["user"] = userToJson(found.value()->user);
    t_res.set_content(sgrn::json::write(out).value_or("{}"), "application/json");
}

void HttpAdapter::handleGatewayAuthLogout(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    const std::string token = t_req.bearerToken();
    if (refs_.db && !token.empty())
        (void)refs_.db->deleteSession(token);
    t_res.set_content(R"({"ok":true})", "application/json");
}

void HttpAdapter::handleGatewayListUsers(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!requireGatewayAdmin(
            refs_.db, security_manager_, t_req, t_res, [this](const http::HttpRequest& r) { return resolveRequestIdentity(r); }))
        return;
    const auto res = refs_.db->listUsers();
    if (res.hasError())
        return sendError(t_res, 500, res.error());
    sgrn::json::Value arr = sgrn::json::array();
    for (const auto& u : res.value())
        sgrn::json::append(arr, userToJson(u));
    sgrn::json::Value out = sgrn::json::object();
    out["users"] = std::move(arr);
    t_res.set_content(sgrn::json::write(out).value_or("{}"), "application/json");
}

void HttpAdapter::handleGatewayCreateUser(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!requireGatewayAdmin(
            refs_.db, security_manager_, t_req, t_res, [this](const http::HttpRequest& r) { return resolveRequestIdentity(r); }))
        return;
    const auto parsed = sgrn::json::parseValue(t_req.body);
    const auto* u_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "username");
    const auto* p_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "password");
    const auto* r_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "role");
    const auto* s_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "source");
    if (!u_val || !u_val->is_string() || !p_val || !p_val->is_string() || u_val->get_string().empty() || p_val->get_string().size() < 6)
        return sendError(t_res, 400, "username and password (min 6 chars) are required");

    const std::string role = (r_val && r_val->is_string()) ? r_val->get_string() : "viewer";
    if (role != "admin" && role != "operator" && role != "viewer")
        return sendError(t_res, 400, "role must be 'admin', 'operator', or 'viewer'");

    const std::string source = (s_val && s_val->is_string() && s_val->get_string() == "datastore") ? "datastore" : "local";
    const auto created = refs_.db->createUser(u_val->get_string(), hashGatewayPassword(p_val->get_string()), role, source);
    if (created.hasError())
        return sendError(t_res, 400, created.error());
    t_res.status = 201;
    t_res.set_content(sgrn::json::write(userToJson(created.value())).value_or("{}"), "application/json");
}

void HttpAdapter::handleGatewayDeleteUser(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!requireGatewayAdmin(
            refs_.db, security_manager_, t_req, t_res, [this](const http::HttpRequest& r) { return resolveRequestIdentity(r); }))
        return;
    int64_t id = 0;
    try {
        id = std::stoll(t_req.path);
    } catch (...) {
        return sendError(t_res, 400, "invalid user id");
    }
    const auto res = refs_.db->deleteUser(id);
    if (res.hasError())
        return sendError(t_res, 500, res.error());
    t_res.set_content(R"({"deleted":true})", "application/json");
}

void HttpAdapter::handleGatewayListPathRules(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!requireGatewayAdmin(
            refs_.db, security_manager_, t_req, t_res, [this](const http::HttpRequest& r) { return resolveRequestIdentity(r); }))
        return;
    const auto res = refs_.db->listPathRules();
    if (res.hasError())
        return sendError(t_res, 500, res.error());
    sgrn::json::Value arr = sgrn::json::array();
    for (const auto& r : res.value())
        sgrn::json::append(arr, pathRuleToJson(r));
    sgrn::json::Value out = sgrn::json::object();
    out["rules"] = std::move(arr);
    t_res.set_content(sgrn::json::write(out).value_or("{}"), "application/json");
}

void HttpAdapter::handleGatewayCreatePathRule(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!requireGatewayAdmin(
            refs_.db, security_manager_, t_req, t_res, [this](const http::HttpRequest& r) { return resolveRequestIdentity(r); }))
        return;
    const auto parsed = sgrn::json::parseValue(t_req.body);
    const auto* path_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "path_prefix");
    const auto* vis_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "visibility");
    const auto* uid_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "user_id");
    const auto* acc_val = parsed.hasError() ? nullptr : sgrn::json::find(parsed.value(), "access");
    if (!path_val || !path_val->is_string() || path_val->get_string().empty())
        return sendError(t_res, 400, "path_prefix is required");

    const std::string visibility = (vis_val && vis_val->is_string()) ? vis_val->get_string() : "private";
    if (visibility != "public" && visibility != "private")
        return sendError(t_res, 400, "visibility must be 'public' or 'private'");

    const std::string access = (acc_val && acc_val->is_string()) ? acc_val->get_string() : "read";
    if (access != "read" && access != "write")
        return sendError(t_res, 400, "access must be 'read' or 'write'");

    int64_t user_id = 0;
    if (uid_val && uid_val->is_number())
        user_id = static_cast<int64_t>(uid_val->as<double>());

    const auto created = refs_.db->createPathRule(path_val->get_string(), visibility, user_id, access);
    if (created.hasError())
        return sendError(t_res, 500, created.error());
    t_res.status = 201;
    t_res.set_content(sgrn::json::write(pathRuleToJson(created.value())).value_or("{}"), "application/json");
}

void HttpAdapter::handleGatewayDeletePathRule(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!requireGatewayAdmin(
            refs_.db, security_manager_, t_req, t_res, [this](const http::HttpRequest& r) { return resolveRequestIdentity(r); }))
        return;
    int64_t id = 0;
    try {
        id = std::stoll(t_req.path);
    } catch (...) {
        return sendError(t_res, 400, "invalid rule id");
    }
    const auto res = refs_.db->deletePathRule(id);
    if (res.hasError())
        return sendError(t_res, 500, res.error());
    t_res.set_content(R"({"deleted":true})", "application/json");
}

} // namespace sgrn::gateway::adapters
