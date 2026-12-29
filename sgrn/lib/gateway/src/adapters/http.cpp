#include <sgrn/utils/json-dom.hpp>
/*sgrn/gateway/adapters/http/http.cpp*/
#include <fmt/core.h>
#include <sgrn/common/path-utils.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/gateway/adapters/http.hpp>
#include <sgrn/gateway/adapters/rate-limit.hpp>
#include <sgrn/gateway/common/SecurityHelper.hpp>
#include <sgrn/gateway/core/TelemetryBroker.hpp>
#include <sgrn/gateway/core/snapshot.hpp>
#include <sgrn/gateway/database/GatewayDatabase.hpp>
#include <sgrn/gateway/twin/PlcMemory.hpp>
#include <sgrn/gateway/twin/TypeDictionary.hpp>
#include <sgrn/scl/schema/PlcSchemaStore.hpp>
#include <sgrn/utils/hashing.hpp>
#include <sgrn/utils/json-serialization.hpp>
#include <chrono>
#include <openssl/crypto.h>

using sgrn::gateway::common::SecurityHelper;
namespace sgrn::gateway::adapters
{

namespace
{

struct ReplayStatusResponse {
    double speed;
    bool paused;
    bool unpaced;
    uint64_t frames;
    int64_t ts;
};

struct ApiErrorResponse {
    std::string error;
};

} // namespace

namespace
{

void setJsonError(auto& t_response, std::string t_message) {
    auto json = sgrn::json::write(ApiErrorResponse{std::move(t_message)});
    if (json.hasError()) {
        t_response.status = 500;
        t_response.set_content(R"JSON({"error":"failed to serialize error response"})JSON", "application/json");
        return;
    }
    t_response.set_content(json.value(), "application/json");
}

} // namespace

namespace
{
std::string trimPath(std::string_view t_input) {
    size_t begin = 0;
    size_t end = t_input.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(t_input[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(t_input[end - 1])))
        --end;
    return std::string(t_input.substr(begin, end - begin));
}

std::string normalizeRulePrefix(std::string_view t_input) {
    std::string out = trimPath(t_input);
    while (!out.empty() && out.back() == '/')
        out.pop_back();
    if (out.empty())
        return {};
    if (out.front() != '/')
        out.insert(out.begin(), '/');
    for (char& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool pathHasPrefix(const std::string& t_prefix, const std::string& t_path) {
    if (t_prefix.empty())
        return false;
    if (t_path.size() < t_prefix.size())
        return false;
    if (t_path.compare(0, t_prefix.size(), t_prefix) != 0)
        return false;
    return t_path.size() == t_prefix.size() || t_path[t_prefix.size()] == '/';
}

std::string normalizedPath(std::string_view t_input) {
    std::string out = trimPath(t_input);
    while (!out.empty() && out.front() == '/')
        out.erase(out.begin());
    while (!out.empty() && out.back() == '/')
        out.pop_back();
    for (char& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool ruleMatchesPath(const std::string& t_rule_prefix, const std::string& t_db_name, const std::string& t_field_path) {
    const std::string db = normalizedPath(t_db_name);
    const std::string field = normalizedPath(t_field_path);
    std::vector<std::string> candidates;
    if (!db.empty()) {
        std::string base = "/data/" + db;
        if (!field.empty())
            base += "/" + field;
        candidates.push_back(base);
        if (!field.empty()) {
            candidates.push_back("/" + db + "/" + field);
            candidates.push_back("/" + field);
        }
    } else if (!field.empty()) {
        candidates.push_back("/" + field);
        candidates.push_back("/data/" + field);
    }
    for (const auto& candidate : candidates) {
        if (pathHasPrefix(t_rule_prefix, candidate))
            return true;
    }
    return false;
}

bool ruleMayAffectDb(const std::string& t_rule_prefix, const std::string& t_db_name) {
    const std::string db = normalizedPath(t_db_name);
    if (db.empty())
        return true;
    const std::string data_base = "/data/" + db;
    const std::string plain_base = "/" + db;
    if (pathHasPrefix(t_rule_prefix, data_base))
        return true;
    if (t_rule_prefix == data_base || t_rule_prefix.compare(0, data_base.size() + 1, data_base + "/") == 0)
        return true;
    if (pathHasPrefix(t_rule_prefix, plain_base))
        return true;
    if (t_rule_prefix == plain_base || t_rule_prefix.compare(0, plain_base.size() + 1, plain_base + "/") == 0)
        return true;
    if (t_rule_prefix == "/data")
        return true;
    if (t_rule_prefix.compare(0, 6, "/data/") == 0) {
        const size_t slash = t_rule_prefix.find('/', 6);
        const std::string rule_db = t_rule_prefix.substr(6, slash == std::string::npos ? std::string::npos : slash - 6);
        return rule_db == db;
    }
    // Rules scoped only to another DB path are irrelevant; field-only or
    // ambiguous prefixes conservatively affect every DB.
    return true;
}

bool ruleAllows(const database::GatewayDatabase::PathRule& t_rule, bool t_is_write, bool t_has_local_user, int64_t t_local_user_id,
    bool t_identity_authenticated) {
    if (t_is_write && t_rule.access != "write")
        return false;
    if (t_rule.visibility == "public")
        return true;
    if (t_rule.user_id == 0)
        return t_has_local_user || t_identity_authenticated;
    return t_has_local_user && t_local_user_id == t_rule.user_id;
}
} // namespace

HttpAdapter::HttpAdapter() = default;

HttpAdapter::~HttpAdapter() {
    stop();
}

sgrn::Result<void> HttpAdapter::setTls(const std::string& t_cert_path, const std::string& t_key_path) {
    RETURN_ERROR_IF(running_.load(std::memory_order_acquire), "HttpAdapter: cannot configure TLS while running");
    if (auto r = northbound::NorthboundServer::validateTlsFiles(t_cert_path, t_key_path); r.hasError()) {
        return r;
    }
    tls_cert_path_ = t_cert_path;
    tls_key_path_ = t_key_path;
    return {};
}

void HttpAdapter::clearTls() {
    if (!running_.load(std::memory_order_acquire)) {
        tls_cert_path_.clear();
        tls_key_path_.clear();
    }
}

sgrn::Result<void> HttpAdapter::start(const std::string& t_ip, uint16_t t_port, const PlcSchemaStore& t_registry, PlcMemory& t_memory,
    std::shared_ptr<sgrn::gateway::database::GatewayDatabase> tsp_db, std::shared_ptr<::sgrn::gateway::SecurityManager> tsp_security,
    const ::sgrn::scl::ModbusVirtualMap* tp_modbus_map, uint16_t /*t_ws_port*/) {
    // NOTE: t_ws_port is accepted for source compatibility but ignored: since
    // the Crow migration the WebSocket endpoint (`/ws`) shares this same HTTP
    // listener instead of living on a separate port.
    RETURN_ERROR_IF(running_.load(std::memory_order_acquire), "HttpAdapter: already running");

    configure(t_registry, t_memory, std::move(tsp_db), std::move(tsp_security), tp_modbus_map);

    // Tier 4: No longer subscribing to TelemetryBroker for REST.
    // TreeCacheEngine handles lazy caching of the semantic tree.

    server_ = std::make_unique<northbound::NorthboundServer>();
    if (isTlsEnabled()) {
        if (auto r = server_->setTls(tls_cert_path_, tls_key_path_); r.hasError()) {
            server_.reset();
            return fmt::format("HttpAdapter: {}", r.error());
        }
    }
    registerRoutes(server_->app());
    if (auto r = server_->start(t_ip, t_port); r.hasError()) {
        server_.reset();
        return fmt::format("HttpAdapter: {}", r.error());
    }
    running_.store(true, std::memory_order_release);
    return {};
}

void HttpAdapter::configure(const PlcSchemaStore& t_registry, PlcMemory& t_memory,
    std::shared_ptr<sgrn::gateway::database::GatewayDatabase> tsp_db, std::shared_ptr<::sgrn::gateway::SecurityManager> tsp_security,
    const ::sgrn::scl::ModbusVirtualMap* tp_modbus_map) {
    security_manager_ = std::move(tsp_security);
    modbus_map_ = tp_modbus_map;
    refs_.registry = &t_registry;
    refs_.memory = &t_memory;
    refs_.db = std::move(tsp_db);
}

void HttpAdapter::registerRoutes(GatewayApp& t_app) {
    /**
     * REST API Documentation
     * ──────────────────────
     *
     * SEMANTIC OPERATIONS (schema-aware, field-level):
     * [GET] /data
     *   Returns the current full state of the PLC (all DBs).
     *
     * [GET] /data/{DbName}
     *   Returns the full state of a specific DB (e.g. /data/ReactorCore).
     *
     * [GET] /data/{DbName}/{Path}
     *   Returns the state of a specific struct, array, or leaf field
     *   (e.g. /data/ReactorCore/rods/[0]/position).
     *
     * [POST] /data/{DbName}
     *   Atomic merge-write: updates specified fields in a DB.
     *   Payload: JSON object of fields and values.
     *
     * [POST] /data/{DbName}/{Path}
     *   Updates a specific field (read-modify-write for array elements).
     *   Payload: JSON value (scalar or nested object).
     *
     * [PUT] /data/{DbName}/{Path}
     *   Full replacement of a field with JSON value.
     *   Payload: JSON value (replaces entire field).
     *
     * DISCRETE TAGS (TIA-style tag tables; needs runtime hookup, else empty):
     * [GET] /tags
     *   Tag table listing: [{"name","table","type","address"}].
     *
     * [GET] /tags/{name}
     *   Current tag value as JSON (404 unknown).
     *
     * [POST] /tags/{name}  /  [PUT] /tags/{name}
     *   Write JSON value (raw scalars accepted; UDT partials merge).
     *
     * RAW MEMORY OPERATIONS (byte-level, direct DB access via /memory/\*):
     *
     * [GET] /registry
     *   Returns the full schema of all loaded datablocks.
     *
     * [GET] /registry/types
     *   Returns custom User Data Types (UDTs) used in the schema.
     *
     * [GET] /registry/modbus
     *   Returns the Modbus virtual mapping configuration if enabled.
     *
     * [GET] /memory/db/{db}/offset/{offset}/size/{size}
     *   Reads raw bytes from a single DB (binary/octet-stream response).
     *   Single DB constraint ensures correct C++ struct casting (S7 semantics).
     *
     * [PUT] /memory/db/{db}/offset/{offset}/size/{size}
     *   Writes raw bytes to a single DB (binary/octet-stream request+response).
     *   Response echoes written bytes (S7 confirmation semantics).
     *
     * [PUT] /memory/batch
     *   Writes to multiple DBs in a single atomic batch (JSON array, base64url).
     *   Request: [{"db":..., "offset":..., "size":..., "data":"<base64url>"},...]
     *   Response: [{"db":..., "offset":..., "size":..., "written":"<base64url>"},...]
     *   All-or-nothing: if any span fails, entire batch is rolled back (nothing written).
     *   Uses PlcMemory batch span API for efficient locking (one lock per unique DB).
     *
     * [GET] /endpoints
     *   Returns available API endpoints for external clients (OPC-UA, Modbus, WS).
     *
     * Historical & Diagnostic routes:
     * [GET] /connections, /db/history, /db/sessions, /db/logs
     */

    // Small local helper: translate HttpRequest -> handler -> crow::response.
    auto serve = [this](const crow::request& t_crow_req, std::string t_captured,
                     void (HttpAdapter::*t_handler)(const http::HttpRequest&, http::HttpResponse&)) {
        http::HttpRequest req = http::fromCrowRequest(t_crow_req, std::move(t_captured));
        http::HttpResponse res;
        (this->*t_handler)(req, res);
        crow::response crow_res;
        http::applyToCrowResponse(res, crow_res);
        http::applyCors(crow_res, t_crow_req);
        return crow_res;
    };

    // ── Registry ─────────────────────────────────────────────────────────────
    CROW_ROUTE(t_app, "/registry/types")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetRegistryTypes); });

    CROW_ROUTE(t_app, "/registry/modbus")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetModbusRegistry); });

    CROW_ROUTE(t_app, "/registry")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetRegistry); });

    // ── Semantic data API (Crow <path> captures the remainder incl. '/') ────
    CROW_ROUTE(t_app, "/data/<path>")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "POST"_method, "PUT"_method, "OPTIONS"_method)([serve](const crow::request& t_req, std::string t_sub) {
            if (t_req.method == "POST"_method)
                return serve(t_req, std::move(t_sub), &HttpAdapter::handlePost);
            if (t_req.method == "PUT"_method)
                return serve(t_req, std::move(t_sub), &HttpAdapter::handlePut);
            return serve(t_req, std::move(t_sub), &HttpAdapter::handleGetData);
        });
    // Bare /data and /data/ (full-twin read / multi-DB merge-write).
    // NOTE: only /data/ is registered: Crow auto-serves the slashless form
    // with a 301 redirect to /data/ (registering both collides in the trie).
    auto data_root = [serve](const crow::request& t_req) {
        if (t_req.method == "POST"_method)
            return serve(t_req, "", &HttpAdapter::handlePost);
        if (t_req.method == "PUT"_method)
            return serve(t_req, "", &HttpAdapter::handlePut);
        return serve(t_req, "", &HttpAdapter::handleGetData);
    };

    CROW_ROUTE(t_app, "/data/")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "POST"_method, "PUT"_method, "OPTIONS"_method)(data_root);

    // ── Discrete tags (TIA-style; see tags-handlers.cpp) ────────────────────
    //   GET  /tags            — tag table listing (name/table/type/address)
    //   GET  /tags/<name>     — current value as JSON (404 unknown)
    //   POST /tags/<name>     — write JSON value (UDT partials merge)
    //   PUT  /tags/<name>     — same write path as POST
    CROW_ROUTE(t_app, "/tags")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetTags); });
    CROW_ROUTE(t_app, "/tags/<string>")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "POST"_method, "PUT"_method, "OPTIONS"_method)([serve](const crow::request& t_req, std::string t_sub) {
            if (t_req.method == "POST"_method || t_req.method == "PUT"_method)
                return serve(t_req, std::move(t_sub), &HttpAdapter::handleWriteTag);
            return serve(t_req, std::move(t_sub), &HttpAdapter::handleGetTag);
        });

    // ── Raw Memory API ───────────────────────────────────────────────────────
    CROW_ROUTE(t_app, "/memory/db/<path>")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "PUT"_method, "OPTIONS"_method)([serve](const crow::request& t_req, std::string t_sub) {
            if (t_req.method == "PUT"_method)
                return serve(t_req, std::move(t_sub), &HttpAdapter::handlePutMemoryBinary);
            return serve(t_req, std::move(t_sub), &HttpAdapter::handleGetMemoryBinary);
        });
    CROW_ROUTE(t_app, "/memory/batch")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("PUT"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handlePutMemoryBatch); });

    // ── Diagnostics ──────────────────────────────────────────────────────────
    CROW_ROUTE(t_app, "/connections")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetConnections); });
    CROW_ROUTE(t_app, "/db/history")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetDbHistory); });
    CROW_ROUTE(t_app, "/db/sessions")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetDbSessions); });
    CROW_ROUTE(t_app, "/db/logs")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetDbLogs); });
    CROW_ROUTE(t_app, "/endpoints")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetEndpoints); });

    // ── Security policy & identity introspection ─────────────────────────────
    CROW_ROUTE(t_app, "/api/policy")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetPolicy); });

    CROW_ROUTE(t_app, "/api/runtime/files")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "PUT"_method, "OPTIONS"_method)([serve](const crow::request& t_req) {
            if (t_req.method == crow::HTTPMethod::Put)
                return serve(t_req, "", &HttpAdapter::handlePutRuntimeFile);
            return serve(t_req, "", &HttpAdapter::handleGetRuntimeFiles);
        });

    CROW_ROUTE(t_app, "/api/runtime/files/rollback")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("POST"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleRollbackRuntimeFile); });

    // ── Independent local gateway accounts & path-visibility rules ───────────
    CROW_ROUTE(t_app, "/api/gateway/auth/me")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGatewayAuthMe); });
    CROW_ROUTE(t_app, "/api/gateway/auth/bootstrap")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("POST"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGatewayAuthBootstrap); });
    CROW_ROUTE(t_app, "/api/gateway/auth/login")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("POST"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGatewayAuthLogin); });
    CROW_ROUTE(t_app, "/api/gateway/auth/logout")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("POST"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGatewayAuthLogout); });
    CROW_ROUTE(t_app, "/api/gateway/users")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "POST"_method, "OPTIONS"_method)([serve](const crow::request& t_req) {
            if (t_req.method == crow::HTTPMethod::Post)
                return serve(t_req, "", &HttpAdapter::handleGatewayCreateUser);
            return serve(t_req, "", &HttpAdapter::handleGatewayListUsers);
        });
    CROW_ROUTE(t_app, "/api/gateway/users/<string>")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("DELETE"_method, "OPTIONS"_method)([serve](const crow::request& t_req, std::string t_id) {
            return serve(t_req, std::move(t_id), &HttpAdapter::handleGatewayDeleteUser);
        });
    CROW_ROUTE(t_app, "/api/gateway/path-rules")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "POST"_method, "OPTIONS"_method)([serve](const crow::request& t_req) {
            if (t_req.method == crow::HTTPMethod::Post)
                return serve(t_req, "", &HttpAdapter::handleGatewayCreatePathRule);
            return serve(t_req, "", &HttpAdapter::handleGatewayListPathRules);
        });
    CROW_ROUTE(t_app, "/api/gateway/path-rules/<string>")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("DELETE"_method, "OPTIONS"_method)([serve](const crow::request& t_req, std::string t_id) {
            return serve(t_req, std::move(t_id), &HttpAdapter::handleGatewayDeletePathRule);
        });

    CROW_ROUTE(t_app, "/api/identity/me")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetIdentityMe); });

    CROW_ROUTE(t_app, "/api/identity/webhook")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("POST"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleIdentityWebhook); });

    // ── Replay pacing (sgrn_replay only; handlers 404 without control) ──────
    CROW_ROUTE(t_app, "/replay/status")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("GET"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handleGetReplayStatus); });
    CROW_ROUTE(t_app, "/replay/speed")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("POST"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handlePostReplaySpeed); });
    CROW_ROUTE(t_app, "/replay/pause")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("POST"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handlePostReplayPause); });
    CROW_ROUTE(t_app, "/replay/resume")
        .CROW_MIDDLEWARES(t_app, RateLimitMiddleware)
        .methods("POST"_method, "OPTIONS"_method)(
            [serve](const crow::request& t_req) { return serve(t_req, "", &HttpAdapter::handlePostReplayResume); });

    registerWebAssets(t_app);
}

void HttpAdapter::stop() {
    if (!running_.exchange(false, std::memory_order_acq_rel))
        return;
    if (server_)
        server_->stop();
    server_.reset();
}

void HttpAdapter::handleGetPolicy(const http::HttpRequest&, http::HttpResponse& t_res) {
    if (security_manager_) {
        t_res.set_content(security_manager_->policyToJson(), "application/json");
    } else {
        t_res.set_content(R"({"rules":[],"total":0,"mode":"relaxed"})", "application/json");
    }
}

void HttpAdapter::handleGetReplayStatus(const http::HttpRequest&, http::HttpResponse& t_res) {
    if (!replay_control_) {
        t_res.status = 404;
        setJsonError(t_res, "replay control unavailable");
        return;
    }
    const double speed = replay_control_->speed.load(std::memory_order_relaxed);
    const bool paused = replay_control_->paused.load(std::memory_order_relaxed);
    const bool unpaced = replay_control_->unpaced.load(std::memory_order_relaxed);
    const int64_t ts = replay_control_->cur_ts.load(std::memory_order_relaxed);
    const uint64_t frames = replay_control_->frames.load(std::memory_order_relaxed);
    const auto response = sgrn::json::write(ReplayStatusResponse{speed, paused, unpaced, frames, ts});
    if (response.hasError()) {
        t_res.status = 500;
        t_res.set_content(R"JSON({"error":"failed to serialize replay status"})JSON", "application/json");
        return;
    }
    t_res.set_content(response.value(), "application/json");
}

void HttpAdapter::handlePostReplaySpeed(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!replay_control_) {
        t_res.status = 404;
        setJsonError(t_res, "replay control unavailable");
        return;
    }
    sgrn::json::dom::Document doc;
    if (doc.parse(t_req.body.c_str()).hasParseError() || !doc.is_object() || !doc.hasMember("speed")) {
        t_res.status = 400;
        setJsonError(t_res, "expected JSON body with speed field");
        return;
    }
    const auto& v = doc["speed"];
    if (v.is_string() && std::string_view(v.getString()) == "unpaced") {
        replay_control_->unpaced.store(true, std::memory_order_relaxed);
    } else if (v.is_number()) {
        const double speed = v.getDouble();
        if (!(speed > 0) || speed > 1e9) {
            t_res.status = 400;
            setJsonError(t_res, "speed must be a positive number");
            return;
        }
        replay_control_->unpaced.store(false, std::memory_order_relaxed);
        replay_control_->speed.store(speed, std::memory_order_relaxed);
    } else {
        t_res.status = 400;
        setJsonError(t_res, "speed must be a number or unpaced");
        return;
    }
    handleGetReplayStatus(t_req, t_res);
}

void HttpAdapter::handlePostReplayPause(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!replay_control_) {
        t_res.status = 404;
        setJsonError(t_res, "replay control unavailable");
        return;
    }
    replay_control_->paused.store(true, std::memory_order_relaxed);
    handleGetReplayStatus(t_req, t_res);
}

void HttpAdapter::handlePostReplayResume(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!replay_control_) {
        t_res.status = 404;
        setJsonError(t_res, "replay control unavailable");
        return;
    }
    replay_control_->paused.store(false, std::memory_order_relaxed);
    handleGetReplayStatus(t_req, t_res);
}

// ── Identity, ACL & Audit helpers ───────────────────────────────────────────

std::optional<database::GatewayDatabase::GatewayUser> HttpAdapter::resolveGatewayLocalUser(const http::HttpRequest& t_req) const {
    if (t_req.local_session_checked) {
        if (!t_req.local_session_valid)
            return std::nullopt;
        return database::GatewayDatabase::GatewayUser{t_req.local_user_id, t_req.local_username, t_req.local_user_role, "local", 0};
    }
    t_req.local_session_checked = true;

    if (!refs_.db)
        return std::nullopt;
    const std::string token = t_req.bearerToken();
    if (token.empty())
        return std::nullopt;
    const auto res = refs_.db->findSessionUser(token);
    if (res.hasError() || !res.value().has_value())
        return std::nullopt;

    const auto& user = *res.value();
    t_req.local_session_valid = true;
    t_req.local_user_id = user.id;
    t_req.local_username = user.username;
    t_req.local_user_role = user.role;
    return user;
}

const sgrn::common::IdentityLookup* HttpAdapter::resolveRequestIdentity(const http::HttpRequest& t_req) const {
    if (t_req.resolved_identity.has_value()) {
        return &(*t_req.resolved_identity);
    }
    if (const auto local = resolveGatewayLocalUser(t_req)) {
        sgrn::common::ResolvedIdentity id;
        id.id = static_cast<int32_t>(local->id);
        id.email = local->username;
        id.actor_type = "user";
        id.admin_level = local->role == "admin" ? 3 : (local->role == "operator" ? 1 : 0);
        id.is_platform_admin = local->role == "admin";
        id.authenticated = true;
        t_req.resolved_identity = sgrn::common::IdentityLookup{sgrn::common::IdentityStatus::Authenticated, id};
        return &(*t_req.resolved_identity);
    }
    if (!security_manager_) {
        return nullptr;
    }
    t_req.resolved_identity = security_manager_->resolveIdentity(t_req.bearerToken());
    return &(*t_req.resolved_identity);
}

int HttpAdapter::authFailureStatus(const http::HttpRequest& t_req) const {
    if (t_req.resolved_identity.has_value()) {
        if (t_req.resolved_identity->status == sgrn::common::IdentityStatus::Invalid) {
            return 401;
        }
        if (t_req.resolved_identity->status == sgrn::common::IdentityStatus::Unavailable) {
            return 503;
        }
    }
    return 403;
}

void HttpAdapter::logWriteIdentity(const http::HttpRequest& t_req, const std::string& t_target) const {
    const auto* ident = resolveRequestIdentity(t_req);
    const std::string actor = sgrn::common::formatIdentityForLog(ident, t_req.remote_ip);
    SGRN_INFO_LOG("[write] {} target={}", actor, t_target);
    if (refs_.db) {
        (void)refs_.db->logEvent("write", t_req.remote_ip, actor + " target=" + t_target);
    }
}

void HttpAdapter::handleGetIdentityMe(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    const bool local_session = resolveGatewayLocalUser(t_req).has_value();
    const std::string provider = local_session ? "local"
                                 : (security_manager_ && security_manager_->identityProvider())
                                     ? security_manager_->identityProvider()->providerName()
                                     : "local";
    const auto* lookup = resolveRequestIdentity(t_req);
    const auto status = lookup ? lookup->status : sgrn::common::IdentityStatus::Anonymous;

    if (status == sgrn::common::IdentityStatus::Invalid) {
        t_res.status = 401;
        setJsonError(t_res, "invalid or expired token");
        return;
    }
    if (status == sgrn::common::IdentityStatus::Unavailable) {
        t_res.status = 503;
        setJsonError(t_res, "identity provider unavailable");
        return;
    }

    sgrn::json::dom::StringBuffer sb;
    sgrn::json::dom::Writer<sgrn::json::dom::StringBuffer> w(sb);
    w.startObject();
    w.key("provider");
    w.string(provider.c_str());
    w.key("authenticated");
    const bool authed = lookup && lookup->identity.has_value() && lookup->identity->authenticated;
    w.boolean(authed);
    if (authed) {
        const auto& id = *lookup->identity;
        w.key("id");
        w.int32(id.id);
        w.key("email");
        w.string(id.email.c_str());
        w.key("organisation");
        w.string(id.organisation.c_str());
        w.key("domain");
        w.string(id.domain.c_str());
        w.key("admin_level");
        w.int32(id.admin_level);
        w.key("is_platform_admin");
        w.boolean(id.is_platform_admin);
        w.key("actor_type");
        w.string(id.actor_type.c_str());
        w.key("expires_at");
        w.string(id.expires_at.c_str());
    }
    w.endObject();
    t_res.set_content(sb.getString(), "application/json");
}

void HttpAdapter::handleIdentityWebhook(const http::HttpRequest& t_req, http::HttpResponse& t_res) {
    if (!security_manager_ || !security_manager_->identityProvider() ||
        security_manager_->identityProvider()->providerName() != "datastore") {
        t_res.status = 404;
        setJsonError(t_res, "identity webhook unavailable in local mode");
        return;
    }

    if (!webhook_secret_.empty()) {
        const std::string sig = t_req.get_header_value("X-SGRN-Signature");
        const auto expected = sgrn::utils::computeHmacSha256(webhook_secret_, t_req.body, sgrn::utils::HashEncoding::hex);
        if (sig.empty() || expected.hasError() || sig.size() != expected.value().size() ||
            CRYPTO_memcmp(sig.data(), expected.value().data(), sig.size()) != 0) {
            t_res.status = 401;
            setJsonError(t_res, "invalid webhook signature");
            return;
        }
    }

    sgrn::json::dom::Document doc;
    if (doc.parse(t_req.body.c_str()).hasParseError() || !doc.is_object()) {
        t_res.status = 400;
        setJsonError(t_res, "expected JSON webhook envelope");
        return;
    }

    std::string event;
    if (doc.hasMember("event") && doc["event"].is_string()) {
        event = doc["event"].getString();
    } else if (const std::string hdr_ev = t_req.get_header_value("X-SGRN-Event"); !hdr_ev.empty()) {
        event = hdr_ev;
    }

    std::string token;
    if (doc.hasMember("data") && doc["data"].is_object() && doc["data"].hasMember("token") && doc["data"]["token"].is_string()) {
        token = doc["data"]["token"].getString();
    } else if (doc.hasMember("token") && doc["token"].is_string()) {
        token = doc["token"].getString();
    }

    if ((event == "user.signout" || event == "service.signout") && !token.empty()) {
        security_manager_->evictIdentity(token);
        if (on_token_revoked_) {
            on_token_revoked_(token);
        }
        SGRN_INFO_LOG("[identity] Evicted token via '{}' webhook", event);
    }

    t_res.set_content(R"({"ok":true})", "application/json");
}

std::string HttpAdapter::dbNameForNumber(std::optional<uint16_t> t_db_number) const {
    if (!t_db_number.has_value() || !refs_.registry)
        return {};
    const auto res = refs_.registry->getDb(*t_db_number);
    return (!res.hasError() && res.value()) ? res.value()->db_name : std::string{};
}

bool HttpAdapter::isGatewayAdmin(const http::HttpRequest& t_req) const {
    if (const auto local = resolveGatewayLocalUser(t_req)) {
        return local->role == "admin";
    }
    const auto* ident = resolveRequestIdentity(t_req);
    if (!ident || !ident->identity.has_value() || !ident->identity->authenticated)
        return false;
    return ident->identity->is_platform_admin || ident->identity->admin_level >= 3;
}

bool HttpAdapter::isGatewayPathAllowedByName(
    const http::HttpRequest& t_req, const std::string& t_db_name, const std::string& t_field_path, bool t_is_write) const {
    if (!refs_.db)
        return true;

    const auto local = resolveGatewayLocalUser(t_req);
    if (local && t_is_write && local->role == "viewer")
        return false;

    const auto rules_res = refs_.db->listPathRules();
    if (rules_res.hasError())
        return false;
    const auto& rules = rules_res.value();
    if (rules.empty())
        return true;
    if (isGatewayAdmin(t_req))
        return true;

    const auto* ident = resolveRequestIdentity(t_req);
    const bool ident_auth = ident && ident->identity.has_value() && ident->identity->authenticated;

    const database::GatewayDatabase::PathRule* best = nullptr;
    size_t best_len = 0;
    bool best_user_specific = false;
    for (const auto& rule : rules) {
        const std::string prefix = normalizeRulePrefix(rule.path_prefix);
        if (prefix.empty() || !ruleMatchesPath(prefix, t_db_name, t_field_path))
            continue;
        const bool user_specific = rule.user_id != 0 && local && local->id == rule.user_id;
        if (!best || prefix.size() > best_len || (prefix.size() == best_len && user_specific && !best_user_specific)) {
            best = &rule;
            best_len = prefix.size();
            best_user_specific = user_specific;
        }
    }
    if (!best)
        return true;
    return ruleAllows(*best, t_is_write, local.has_value(), local ? local->id : 0, ident_auth);
}

bool HttpAdapter::isGatewayDbCollectionAllowed(const http::HttpRequest& t_req, const std::string& t_db_name, bool t_is_write) const {
    if (!refs_.db || t_db_name.empty())
        return true;

    const auto local = resolveGatewayLocalUser(t_req);
    if (local && t_is_write && local->role == "viewer")
        return false;

    const auto rules_res = refs_.db->listPathRules();
    if (rules_res.hasError())
        return false;
    const auto& rules = rules_res.value();
    if (rules.empty())
        return true;
    if (isGatewayAdmin(t_req))
        return true;

    const auto* ident = resolveRequestIdentity(t_req);
    const bool ident_auth = ident && ident->identity.has_value() && ident->identity->authenticated;
    const int64_t local_id = local ? local->id : 0;

    for (const auto& rule : rules) {
        const std::string prefix = normalizeRulePrefix(rule.path_prefix);
        if (prefix.empty() || !ruleMayAffectDb(prefix, t_db_name))
            continue;
        if (!ruleAllows(rule, t_is_write, local.has_value(), local_id, ident_auth))
            return false;
    }
    return true;
}

void HttpAdapter::filterGatewayReadableValue(
    const http::HttpRequest& t_req, const std::string& t_db_name, sgrn::json::dom::Value& t_node, const std::string& t_prefix) const {
    if (!refs_.db || isGatewayAdmin(t_req))
        return;
    const auto rules_res = refs_.db->listPathRules();
    if (rules_res.hasError() || rules_res.value().empty())
        return;
    if (t_node.is_object()) {
        std::vector<std::string> to_remove;
        for (auto it = t_node.memberBegin(); it != t_node.memberEnd(); ++it) {
            std::string name(it->name.getString(), it->name.getStringLength());
            const std::string child = t_prefix.empty() ? name : t_prefix + "/" + name;
            if (!isGatewayPathAllowedByName(t_req, t_db_name, child, false)) {
                to_remove.push_back(std::move(name));
                continue;
            }
            auto child_value = t_node[name];
            filterGatewayReadableValue(t_req, t_db_name, child_value, child);
        }
        for (const auto& key : to_remove)
            t_node.removeMember(key);
    } else if (t_node.is_array()) {
        // Path rules address schema fields, not array indices: keep the
        // enclosing field path while descending into each element.
        for (sgrn::json::dom::SizeType i = 0; i < t_node.size(); ++i) {
            auto child_value = t_node[i];
            filterGatewayReadableValue(t_req, t_db_name, child_value, t_prefix);
        }
    }
}

std::string HttpAdapter::filterGatewayReadableJson(
    const http::HttpRequest& t_req, const std::string& t_db_name, const std::string& t_prefix, const std::string& t_json) const {
    if (!refs_.db || isGatewayAdmin(t_req))
        return t_json;
    const auto rules_res = refs_.db->listPathRules();
    if (rules_res.hasError() || rules_res.value().empty())
        return t_json;
    sgrn::json::dom::Document doc;
    if (doc.parse(t_json.c_str()).hasParseError())
        return "{}";
    filterGatewayReadableValue(t_req, t_db_name, doc, t_prefix);
    sgrn::json::dom::StringBuffer sb;
    sgrn::json::dom::Writer<sgrn::json::dom::StringBuffer> writer(sb);
    doc.accept(writer);
    return sb.getString();
}

std::string HttpAdapter::filterGatewayReadableFullTwin(const http::HttpRequest& t_req, const std::string& t_json) const {
    if (!refs_.db || isGatewayAdmin(t_req))
        return t_json;
    const auto rules_res = refs_.db->listPathRules();
    if (rules_res.hasError() || rules_res.value().empty())
        return t_json;
    sgrn::json::dom::Document doc;
    if (doc.parse(t_json.c_str()).hasParseError() || !doc.is_object())
        return "{}";

    std::vector<std::string> to_remove;
    std::vector<std::string> allowed;
    for (auto it = doc.memberBegin(); it != doc.memberEnd(); ++it) {
        std::string name(it->name.getString(), it->name.getStringLength());
        if (!isGatewayPathAllowedByName(t_req, name, "", false)) {
            to_remove.push_back(std::move(name));
            continue;
        }
        allowed.push_back(std::move(name));
    }
    for (const auto& name : allowed) {
        auto child = doc[name];
        filterGatewayReadableValue(t_req, name, child, "");
    }
    for (const auto& key : to_remove)
        doc.removeMember(key);

    sgrn::json::dom::StringBuffer sb;
    sgrn::json::dom::Writer<sgrn::json::dom::StringBuffer> writer(sb);
    doc.accept(writer);
    return sb.getString();
}

bool HttpAdapter::isAuthorized(const http::HttpRequest& t_req, std::optional<uint16_t> t_db_number, bool t_is_write) const {
    const std::string db_name = dbNameForNumber(t_db_number);
    if (!isGatewayDbCollectionAllowed(t_req, db_name, t_is_write))
        return false;
    RETURN_IF(!security_manager_, true);

    const auto* ident = resolveRequestIdentity(t_req);
    return security_manager_->authorizeHttp(t_req.remote_ip, t_req.get_header_value("Origin"), t_req.headerNames(), t_db_number, ident);
}

bool HttpAdapter::isAuthorizedField(
    const http::HttpRequest& t_req, std::optional<uint16_t> t_db_number, const std::string& t_field_path, bool t_is_write) const {
    // Schema-level #READ_ONLY beats policy: a read-only signal rejects
    // semantic writes regardless of ACLs. Unknown/unresolvable paths fall
    // through to the SecurityManager (fail-open, as before). Raw
    // /memory/* writes are byte-level S7 semantics and stay DB-ACL only.
    if (t_is_write && t_db_number.has_value() && refs_.registry) {
        RETURN_IF(auto loc = refs_.registry->findField(*t_db_number, t_field_path);
            loc.has_value() && loc->field && loc->field->is_read_only, false);
    }
    if (!isGatewayPathAllowedByName(t_req, dbNameForNumber(t_db_number), t_field_path, t_is_write))
        return false;
    RETURN_IF(!security_manager_, true);

    const auto* ident = resolveRequestIdentity(t_req);
    std::vector<std::string> header_names = t_req.headerNames();
    std::string client_ip = t_req.remote_ip;
    std::string origin = t_req.get_header_value("Origin");

    // Delegate to the shared SecurityHelper for field-level read/write auth.
    // This keeps the authorization semantics consistent with the WebSocket facade.
    auto res = t_is_write ? SecurityHelper::authorizeWrite(*security_manager_, security::Protocol::HTTP, client_ip, t_db_number,
                                t_field_path, origin, header_names, ident)
                          : SecurityHelper::authorizeRead(*security_manager_, security::Protocol::HTTP, client_ip, t_db_number,
                                t_field_path, origin, header_names, ident);
    return !res.hasError();
}

} // namespace sgrn::gateway::adapters
