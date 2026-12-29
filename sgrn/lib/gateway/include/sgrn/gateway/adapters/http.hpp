#pragma once

#include <sgrn/utils/json-dom.hpp>

#include <sgrn/Result.hpp>
#include <sgrn/gateway/adapters/http/types.hpp>
#include <sgrn/gateway/adapters/northbound/NorthboundServer.hpp>
#include <sgrn/gateway/adapters/rate-limit.hpp>
#include <sgrn/gateway/database/GatewayDatabase.hpp>
#include <sgrn/gateway/security/SecurityManager.hpp>
#include <sgrn/gateway/tools/replay-control.hpp>
#include <atomic>
#include <crow.h>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace sgrn::scl
{
class PlcSchemaStore;
struct ModbusVirtualMap;
} // namespace sgrn::scl

namespace sgrn::gateway::twin
{
class PlcMemory;
} // namespace sgrn::gateway::twin

namespace sgrn::gateway::adapters
{
using ::sgrn::gateway::twin::PlcMemory;
using PlcSchemaStore = ::sgrn::scl::PlcSchemaStore;

/**
 * @brief HTTP Adapter for Gateway (northward-facing).
 *
 * Provides HTTP endpoints to query and write to PLC memory:
 *   GET  /data/<path>   — read a field, subtree, or full twin
 *   POST /data/<path>   — write via JSON (partial subtree, atomic merge)
 *   PUT  /data/         — write raw bytes (octet-stream or base64 text/plain)
 *   PUT  /data/?db=&offset=&size=  — same, with explicit addressing
 *
 * Security: each client IP is checked against the same DB-ACL table used by
 * S7ProtocolAdapter.  Unauthorized writes return HTTP 403.
 *
 * Transport: Crow (asio-based). In the full gateway the HTTP routes share one
 * NorthboundServer listener — and therefore one port — with the WebSocket
 * adapter (`/ws`). Standalone start() (used by s7shell's HttpServer binding)
 * brings up a private listener instead.
 */
class HttpAdapter {
public:
    HttpAdapter();
    ~HttpAdapter();

    /**
     * @brief Start the HTTP server.
     * @param t_acls  DB→IP whitelist imported from the gateway config
     *                (same map used by S7ProtocolAdapter).
     * @param t_policy The security policy to use for missing ACL entries.
     */
    sgrn::Result<void> start(const std::string& t_ip, uint16_t t_port, const PlcSchemaStore& t_registry, PlcMemory& t_memory,
        std::shared_ptr<sgrn::gateway::database::GatewayDatabase> tsp_db, std::shared_ptr<::sgrn::gateway::SecurityManager> tsp_security,
        const ::sgrn::scl::ModbusVirtualMap* tp_modbus_map = nullptr, uint16_t t_ws_port = 0);

    /**
     * @brief Store the bound references used by registerRoutes().
     *
     * start() calls this internally; the unified gateway path calls it
     * explicitly before registerRoutes().
     */
    void configure(const PlcSchemaStore& t_registry, PlcMemory& t_memory, std::shared_ptr<sgrn::gateway::database::GatewayDatabase> tsp_db,
        std::shared_ptr<::sgrn::gateway::SecurityManager> tsp_security, const ::sgrn::scl::ModbusVirtualMap* tp_modbus_map = nullptr);

    /**
     * @brief Register all HTTP routes on an externally owned Crow app.
     *
     * Used by the unified gateway path: HTTP and WebSocket routes are
     * registered on the SAME app before its listener starts, so both share
     * one port. The referenced objects (registry/memory/db/...) must outlive
     * the server. Must be called before the app starts listening.
     */
    void registerRoutes(GatewayApp& t_app);

    /// Configure TLS certificate + private key files (used by standalone start()).
    sgrn::Result<void> setTls(const std::string& t_cert_path, const std::string& t_key_path);
    void clearTls();
    bool isTlsEnabled() const noexcept {
        return !tls_cert_path_.empty() && !tls_key_path_.empty();
    }

    void stop();

    /// Optional replay pacing state. Set by GatewayApplication when running
    /// under sgrn_replay; null in normal gateway mode (routes return 404).
    /// Shared_ptr so handler threads never dangle; all fields atomic.
    void setReplayControl(ReplayControlPtr t_control) {
        replay_control_ = std::move(t_control);
    }

    /// Optional HMAC-SHA256 secret for `POST /api/identity/webhook` (`user.signout` / `service.signout`).
    void setWebhookSecret(std::string t_secret) {
        webhook_secret_ = std::move(t_secret);
    }

    /// Record the config, schema, and policy file paths the gateway launched
    /// with so `GET /api/runtime/files` can serve them directly without
    /// requiring a separate Platform config directory.
    void setRuntimePaths(std::string t_config_path, std::string t_schema_path, std::string t_policy_path) {
        config_path_ = std::move(t_config_path);
        schema_path_ = std::move(t_schema_path);
        policy_path_ = std::move(t_policy_path);
    }

    /// Callback invoked when a token is evicted via webhook (used to close matching WebSocket sessions).
    using TokenRevokedFn = std::function<void(const std::string& t_token)>;

    /// Optional registrar for embedded web dashboard assets.
    /// Registered by executables that link `sgrn_gateway_web_assets`
    /// (`gateway`, `sgrn_replay`, `s7shell`), keeping `sgrn_gateway`,
    /// `sgrn_s7shell`, and tests decoupled from `sgrn/web/gateway`.
    using WebAssetsRegistrar = void (*)(GatewayApp&, ReplayControlPtr);
    static void setWebAssetsRegistrar(WebAssetsRegistrar t_registrar) noexcept;
    void setTokenRevokedCallback(TokenRevokedFn t_cb) {
        on_token_revoked_ = std::move(t_cb);
    }

    /// Discrete (TIA-style) tag access for /tags/*. The twin is DB-only, so
    /// tag memory lives wherever a PlcRuntime exists (s7shell bindings hook
    /// these to it); without hookup /tags lists empty and reads 404.
    struct TagEndpointInfo {
        std::string name;
        std::string table;
        std::string type;
        std::string address;
    };
    using TagListFn = std::function<std::vector<TagEndpointInfo>()>;
    using TagReadFn = std::function<sgrn::Result<std::string, std::string>(const std::string& t_name)>;
    using TagWriteFn = std::function<sgrn::Result<void, std::string>(const std::string& t_name, const std::string& t_json)>;
    void setTagAccess(TagListFn t_list, TagReadFn t_read, TagWriteFn t_write) {
        tag_list_ = std::move(t_list);
        tag_read_ = std::move(t_read);
        tag_write_ = std::move(t_write);
    }

    /// Bound references — set by start()/registerRoutes() before any handler runs.
    struct BoundRefs {
        const PlcSchemaStore* registry{nullptr};
        PlcMemory* memory{nullptr};
        std::shared_ptr<sgrn::gateway::database::GatewayDatabase> db;
    };
    const BoundRefs& boundRefs() const {
        return refs_;
    }

private:
    // ── ACL & Identity helpers ──────────────────────────────────────────────
    const sgrn::common::IdentityLookup* resolveRequestIdentity(const http::HttpRequest& t_req) const;
    int authFailureStatus(const http::HttpRequest& t_req) const;
    void logWriteIdentity(const http::HttpRequest& t_req, const std::string& t_target) const;
    bool isAuthorized(const http::HttpRequest& t_req, std::optional<uint16_t> t_db_number = std::nullopt, bool t_is_write = false) const;
    bool isAuthorizedField(
        const http::HttpRequest& t_req, std::optional<uint16_t> t_db_number, const std::string& t_field_path, bool t_is_write) const;

    // ── Local gateway accounts & path visibility authorization ───────────────
    std::optional<database::GatewayDatabase::GatewayUser> resolveGatewayLocalUser(const http::HttpRequest& t_req) const;
    std::string dbNameForNumber(std::optional<uint16_t> t_db_number) const;
    bool isGatewayAdmin(const http::HttpRequest& t_req) const;
    bool isGatewayPathAllowedByName(
        const http::HttpRequest& t_req, const std::string& t_db_name, const std::string& t_field_path, bool t_is_write) const;
    bool isGatewayDbCollectionAllowed(const http::HttpRequest& t_req, const std::string& t_db_name, bool t_is_write) const;
    void filterGatewayReadableValue(
        const http::HttpRequest& t_req, const std::string& t_db_name, sgrn::json::dom::Value& t_node, const std::string& t_prefix) const;
    std::string filterGatewayReadableJson(
        const http::HttpRequest& t_req, const std::string& t_db_name, const std::string& t_prefix, const std::string& t_json) const;
    std::string filterGatewayReadableFullTwin(const http::HttpRequest& t_req, const std::string& t_json) const;

    // ── HTTP Handlers ────────────────────────────────────────────────────────
    // Semantic (schema-aware) endpoints: /data/*
    void handleGetData(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handlePost(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    /// POST /data/ — multi-DB batch write; body is a JSON object keyed by DB name.
    void handlePostMultiDb(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    /// POST /data/<DB>/<field>/<N>[/<rest>] — indexed array-of-struct element replacement (object body).
    void handlePostStructArrayElement(const http::HttpRequest& t_req, http::HttpResponse& t_res, uint16_t t_db_num,
        const std::string& t_field_path, const std::string& t_rest_path, size_t t_index, const std::string& t_url_path,
        sgrn::json::dom::Document& t_document);
    /// POST /data/<DB>/<field>/<N> — scalar/primitive array element replacement (non-object body).
    void handlePostScalarArrayElement(const http::HttpRequest& t_req, http::HttpResponse& t_res, uint16_t t_db_num,
        const std::string& t_field_path, size_t t_index, const std::string& t_url_path, const sgrn::json::dom::Document& t_document);
    /// POST /data/<DB>[/<field>] — leaf collection, authorization, atomic batch write and readback.
    void handlePostLeafField(const http::HttpRequest& t_req, http::HttpResponse& t_res, uint16_t t_db_num, const std::string& t_field_path,
        const std::string& t_url_path, const sgrn::json::dom::Document& t_document);
    void handlePut(const http::HttpRequest& t_req, http::HttpResponse& t_res);

    // Discrete tag endpoints: /tags and /tags/<name> (see tags-handlers.cpp)
    void handleGetTags(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGetTag(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleWriteTag(const http::HttpRequest& t_req, http::HttpResponse& t_res);

    // Raw memory endpoints: /memory/*
    // Binary mode (single DB, raw bytes):
    void handleGetMemoryBinary(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handlePutMemoryBinary(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    // Batch mode (multiple DBs, base64url JSON):
    void handlePutMemoryBatch(const http::HttpRequest& t_req, http::HttpResponse& t_res);

    // Registry and diagnostic endpoints
    void handleGetRegistry(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGetModbusRegistry(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGetRegistryTypes(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGetConnections(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGetDbHistory(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGetDbSessions(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGetDbLogs(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGetEndpoints(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGetPolicy(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGetRuntimeFiles(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handlePutRuntimeFile(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleRollbackRuntimeFile(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    // Independent local gateway auth & path-visibility rules (GatewayDatabase SQLite)
    void handleGatewayAuthMe(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGatewayAuthBootstrap(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGatewayAuthLogin(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGatewayAuthLogout(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGatewayListUsers(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGatewayCreateUser(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGatewayDeleteUser(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGatewayListPathRules(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGatewayCreatePathRule(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGatewayDeletePathRule(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleGetIdentityMe(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handleIdentityWebhook(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void registerWebAssets(GatewayApp& t_app);

    // ── Replay pacing (sgrn_replay only; 404 when replay_control_ == null) ──
    void handleGetReplayStatus(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handlePostReplaySpeed(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handlePostReplayPause(const http::HttpRequest& t_req, http::HttpResponse& t_res);
    void handlePostReplayResume(const http::HttpRequest& t_req, http::HttpResponse& t_res);

    // ── Server internals ─────────────────────────────────────────────────────
    // Standalone listener, used only by start(). The unified gateway path
    // registers routes on an external app instead (registerRoutes()).
    std::unique_ptr<northbound::NorthboundServer> server_;
    std::atomic<bool> running_{false};

    // Live telemetry cache removed (Tier 4: Unified via TreeCacheEngine)

    std::shared_ptr<::sgrn::gateway::SecurityManager> security_manager_;

    // Modbus virtual map for REST discovery
    const ::sgrn::scl::ModbusVirtualMap* modbus_map_{nullptr};

    // Discrete tag access (optional; hooked by runtime owners)
    TagListFn tag_list_;
    TagReadFn tag_read_;
    TagWriteFn tag_write_;

    // Route handlers run against these bound references (no per-request args).
    BoundRefs refs_;

    ReplayControlPtr replay_control_{nullptr};
    std::string webhook_secret_;
    TokenRevokedFn on_token_revoked_;
    std::string tls_cert_path_;
    std::string tls_key_path_;
    std::string config_path_;
    std::string schema_path_;
    std::string policy_path_;
};

} // namespace sgrn::gateway::adapters
