#include <fmt/core.h>
#include <sgrn/common/endian-helper.hpp>
#include <sgrn/common/event-helper.hpp>
#include <sgrn/common/path-utils.hpp>
#include <sgrn/debug.hpp>
#include <sgrn/gateway/adapters/websocket/WebSocketAdapter.hpp>
#include <sgrn/gateway/common/SchemaResolver.hpp>
#include <sgrn/gateway/common/SecurityHelper.hpp>
#include <sgrn/gateway/core/GlobalContext.hpp>
#include <sgrn/gateway/core/TelemetryBroker.hpp>
#include <sgrn/gateway/twin/LeafDictionary.hpp>
#include <sgrn/utils/json-dom.hpp>
#include <sgrn/utils/strings.hpp>
#include <sgrn/utils/time.hpp>
#include <asio/steady_timer.hpp>
#include <cctype>
#include <optional>
#include <stdexcept>
#include <string>

#include <algorithm>
#include <limits>

using namespace sgrn::gateway::core;
using namespace sgrn::gateway::common;
using namespace sgrn::common;
using sgrn::common::endian_helper::storeToBuffer;
using sgrn::gateway::SecurityManagerSptr;
using sgrn::gateway::core::EventType;
using sgrn::gateway::core::TelemetryBroker;
using sgrn::gateway::core::TelemetryEvent;
using sgrn::scl::PlcSchemaStore;
namespace sgrn::gateway::adapters::websocket
{

WebSocketAdapter::WebSocketAdapter() = default;
WebSocketAdapter::~WebSocketAdapter() {
    stop();
}

void WebSocketAdapter::configure(SecurityManagerSptr tsp_security_manager, const PlcSchemaStore* tp_registry,
    std::function<std::string()> t_full_snapshot_provider, BinaryReadFn t_binary_read_fn, BinaryWriteFn t_binary_write_fn) {
    security_manager_ = std::move(tsp_security_manager);
    registry_ = tp_registry;
    full_snapshot_provider_ = std::move(t_full_snapshot_provider);
    binary_read_fn_ = std::move(t_binary_read_fn);
    binary_write_fn_ = std::move(t_binary_write_fn);
}

void WebSocketAdapter::setAreaWriteFn(AreaWriteFn t_fn) {
    std::lock_guard<std::mutex> lk(area_write_mutex_);
    area_write_fn_ = std::move(t_fn);
}

sgrn::Result<void> WebSocketAdapter::setTls(const std::string& t_cert_path, const std::string& t_key_path) {
    RETURN_ERROR_IF(running_.load(std::memory_order_acquire), "WebSocketAdapter: cannot configure TLS while running");
    if (auto r = northbound::NorthboundServer::validateTlsFiles(t_cert_path, t_key_path); r.hasError()) {
        return r;
    }
    tls_cert_path_ = t_cert_path;
    tls_key_path_ = t_key_path;
    return {};
}

void WebSocketAdapter::clearTls() {
    if (!running_.load(std::memory_order_acquire)) {
        tls_cert_path_.clear();
        tls_key_path_.clear();
    }
}

sgrn::Result<void> WebSocketAdapter::start(const std::string& t_ip, uint16_t t_port, SecurityManagerSptr tsp_security_manager,
    const PlcSchemaStore* tp_registry, std::function<std::string()> t_full_snapshot_provider, BinaryReadFn t_binary_read_fn,
    BinaryWriteFn t_binary_write_fn) {
    RETURN_ERROR_IF(running_.load(std::memory_order_acquire), "WebSocketAdapter: already running");
    configure(std::move(tsp_security_manager), tp_registry, std::move(t_full_snapshot_provider), std::move(t_binary_read_fn),
        std::move(t_binary_write_fn));

    server_ = std::make_unique<northbound::NorthboundServer>();
    if (isTlsEnabled()) {
        if (auto r = server_->setTls(tls_cert_path_, tls_key_path_); r.hasError()) {
            server_.reset();
            return fmt::format("WebSocketAdapter: {}", r.error());
        }
    }
    registerRoutes(server_->app());
    if (auto r = server_->start(t_ip, t_port); r.hasError()) {
        server_.reset();
        return fmt::format("WebSocket server failed to listen: {}", r.error());
    }
    running_.store(true, std::memory_order_release);

    broker_sub_id_ = TelemetryBroker::instance().subscribe([this](const TelemetryEvent& t_event) { handleTelemetryEvent(t_event); });
    return {};
}

void WebSocketAdapter::registerRoutes(GatewayApp& t_app) {
    // Subscribe to the broker on first registration so telemetry flows even
    // on the unified path (which never calls start()). Idempotent.
    if (broker_sub_id_ == 0) {
        broker_sub_id_ = TelemetryBroker::instance().subscribe([this](const TelemetryEvent& t_event) { handleTelemetryEvent(t_event); });
    }
    if (!timer_started_.exchange(true, std::memory_order_acq_rel) && revalidate_interval_s_ > 0) {
        scheduleRevalidationTick();
    }

    struct HandshakeInfo {
        std::string ip;
        std::string origin;
        std::vector<std::string> headers;
        std::string bearer_token;
        sgrn::common::IdentityLookup identity;
    };

    CROW_WEBSOCKET_ROUTE(t_app, "/ws")
        .onaccept([this](const crow::request& t_req, std::optional<crow::response>& t_res, void** tp_userdata) {
            std::vector<std::string> header_names;
            std::string origin;
            std::string bearer_token;
            for (const auto& [k, v] : t_req.headers) {
                header_names.push_back(k);
                std::string lower_k;
                lower_k.reserve(k.size());
                for (unsigned char ch : k) {
                    lower_k.push_back(static_cast<char>(std::tolower(ch)));
                }
                if (lower_k == "origin")
                    origin = v;
                else if (lower_k == "authorization") {
                    if (auto tok = sgrn::common::extractBearerToken(v)) {
                        bearer_token = *tok;
                    }
                }
            }
            if (bearer_token.empty()) {
                if (char* qtok = t_req.url_params.get("token")) {
                    bearer_token = qtok;
                }
            }

            sgrn::common::IdentityLookup identity_lookup;
            if (security_manager_) {
                identity_lookup = security_manager_->resolveIdentity(bearer_token);
                if (identity_lookup.status == sgrn::common::IdentityStatus::Invalid) {
                    SGRN_WARN_LOG("WebSocket connection from {} rejected: invalid/expired token", t_req.remote_ip_address);
                    t_res = crow::response(401);
                    return;
                }
                if (identity_lookup.status == sgrn::common::IdentityStatus::Unavailable) {
                    SGRN_WARN_LOG("WebSocket connection from {} rejected: identity provider unavailable", t_req.remote_ip_address);
                    t_res = crow::response(503);
                    return;
                }
                // Common SecurityHelper for connection authorization.
                // Rejecting here fails the handshake instead of closing
                // right after it (the old post-Open close()).
                auto auth = SecurityHelper::authorizeConnection(
                    *security_manager_, security::Protocol::WebSocket, t_req.remote_ip_address, std::nullopt, origin, &identity_lookup);
                if (auth.hasError()) {
                    SGRN_WARN_LOG("WebSocket connection from {} denied", t_req.remote_ip_address);
                    t_res = crow::response(403);
                    return;
                }
            }
            // Stash handshake context for onopen()/per-message auth. Freed in
            // onclose(); Crow never touches it. (If the TCP connection dies
            // between accept and open, one small struct leaks — negligible
            // and unavoidable without a pre-open teardown hook.)
            *tp_userdata = new HandshakeInfo{
                t_req.remote_ip_address, std::move(origin), std::move(header_names), std::move(bearer_token), std::move(identity_lookup)};
        })
        .onopen([this](crow::websocket::connection& t_conn) {
            auto* p_info = static_cast<HandshakeInfo*>(t_conn.userdata());
            std::string ip = p_info ? p_info->ip : t_conn.get_remote_ip();
            std::string origin = p_info ? p_info->origin : "";
            std::vector<std::string> headers = p_info ? p_info->headers : std::vector<std::string>{};
            std::string bearer_token = p_info ? p_info->bearer_token : "";
            sgrn::common::IdentityLookup identity = p_info ? p_info->identity : sgrn::common::IdentityLookup{};

            // The client is NOT registered in clients_ until the seed frames
            // below are queued, guaranteeing that the delta stream
            // (TelemetryBroker) never reaches the client before its initial
            // state frame.

            // Seed the freshly-connected client with the current full plant
            // state before any DeltaSnapshot can be forwarded. After a
            // gateway restart this is the persisted ("reclaimed") twin, so
            // a viewer never sees an empty process image until the PLC
            // happens to push a delta.
            //
            // NOTE: sends happen before registration on purpose (wire order:
            // full snapshot → dictionary → deltas). The sends post into
            // Crow's io_context; registration right after pins the order
            // because both run through the same per-connection write queue.
            if (full_snapshot_provider_) {
                std::string initial = full_snapshot_provider_();
                if (!initial.empty() && initial != "{}")
                    t_conn.send_text(initial);
            }

            // Push the leaf dictionary once at connect time so clients
            // that opt into dictionary mode can decode flat id-keyed
            // payloads before the first batch arrives.
            if (dict_ && !dict_->path_by_id.empty()) {
                sgrn::json::dom::StringBuffer dsb;
                sgrn::json::dom::Writer<sgrn::json::dom::StringBuffer> dw(dsb);
                dw.startObject();
                dw.key("type");
                dw.string("dictionary");
                dw.key("leaves");
                dw.startArray();
                for (size_t id = 0; id < dict_->path_by_id.size(); ++id) {
                    const auto& path = dict_->path_by_id[id];
                    dw.startObject();
                    dw.key("id");
                    dw.uint32(static_cast<uint32_t>(id));
                    dw.key("path");
                    dw.string(path.c_str(), static_cast<sgrn::json::dom::SizeType>(path.size()));
                    dw.endObject();
                }
                dw.endArray();
                dw.endObject();
                t_conn.send_text(dsb.getString());
            }

            // The handshake request headers are stashed in userdata at accept
            // time (see onaccept above) — Crow does not retain them on the
            // connection itself.
            std::lock_guard<std::mutex> lk(clients_mutex_);
            ClientContext ctx;
            ctx.ip = std::move(ip);
            ctx.origin = std::move(origin);
            ctx.headers = std::move(headers);
            ctx.bearer_token = std::move(bearer_token);
            ctx.identity = std::move(identity);
            ctx.last_validated = std::chrono::steady_clock::now();
            clients_[&t_conn] = std::move(ctx);
        })
        .onmessage([this](crow::websocket::connection& t_conn, const std::string& t_data, bool t_is_binary) {
            if (t_is_binary)
                handleBinaryMessage(t_conn, t_data);
            else
                handleClientMessage(t_conn, t_data);
        })
        .onclose([this](crow::websocket::connection& t_conn, const std::string&, uint16_t) {
            delete static_cast<HandshakeInfo*>(t_conn.userdata());
            t_conn.userdata(nullptr);
            std::lock_guard<std::mutex> lk(clients_mutex_);
            clients_.erase(&t_conn);
        })
        .onerror([](crow::websocket::connection&, const std::string&) {
            // Transport-level error; the connection is torn down by Crow and
            // onclose() performs the bookkeeping.
        });
}

void WebSocketAdapter::stop() {
    if (alive_flag_) {
        alive_flag_->store(false, std::memory_order_release);
        alive_flag_ = std::make_shared<std::atomic<bool>>(true);
    }
    timer_started_.store(false, std::memory_order_release);
    if (broker_sub_id_ != 0) {
        TelemetryBroker::instance().unsubscribe(broker_sub_id_);
        broker_sub_id_ = 0;
    }
    if (server_)
        server_->stop();
    server_.reset();
    running_.store(false, std::memory_order_release);
    // NOTE: on the unified path there is no owned server_; the shared
    // listener is stopped by its owner (GatewayApplication). Client entries
    // belonging to it are dropped by Crow's own onclose during shutdown.
    std::lock_guard<std::mutex> lk(clients_mutex_);
    clients_.clear();
}

void WebSocketAdapter::evictToken(const std::string& t_token) {
    if (t_token.empty()) {
        return;
    }
    std::vector<crow::websocket::connection*> to_close;
    {
        std::lock_guard<std::mutex> lk(clients_mutex_);
        for (auto it = clients_.begin(); it != clients_.end();) {
            if (it->second.bearer_token == t_token) {
                to_close.push_back(it->first);
                it = clients_.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (auto* conn : to_close) {
        if (conn) {
            try {
                conn->close("Session revoked");
            } catch (...) {
            }
        }
    }
}

void WebSocketAdapter::revalidateSessions() {
    if (!security_manager_) {
        return;
    }
    struct Probe {
        crow::websocket::connection* conn;
        std::string token;
        std::string ip;
        std::string origin;
    };
    std::vector<Probe> probes;
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lk(clients_mutex_);
        for (const auto& [conn, ctx] : clients_) {
            if (!ctx.bearer_token.empty() &&
                (revalidate_interval_s_ == 0 || std::chrono::duration_cast<std::chrono::seconds>(now - ctx.last_validated).count() >=
                                                    static_cast<int64_t>(revalidate_interval_s_))) {
                probes.push_back({conn, ctx.bearer_token, ctx.ip, ctx.origin});
            }
        }
    }
    if (probes.empty()) {
        return;
    }

    std::vector<crow::websocket::connection*> to_close;
    for (const auto& p : probes) {
        auto lookup = security_manager_->resolveIdentity(p.token);
        const bool invalid =
            (lookup.status == sgrn::common::IdentityStatus::Invalid || lookup.status == sgrn::common::IdentityStatus::Unavailable);
        const bool policy_ok = !invalid && !SecurityHelper::authorizeConnection(
                                               *security_manager_, security::Protocol::WebSocket, p.ip, std::nullopt, p.origin, &lookup)
                                                .hasError();

        std::lock_guard<std::mutex> lk(clients_mutex_);
        auto it = clients_.find(p.conn);
        if (it == clients_.end()) {
            continue;
        }
        if (invalid || !policy_ok) {
            to_close.push_back(p.conn);
            clients_.erase(it);
        } else {
            it->second.identity = std::move(lookup);
            it->second.last_validated = std::chrono::steady_clock::now();
        }
    }
    for (auto* conn : to_close) {
        if (conn) {
            try {
                conn->close("Session expired or revoked");
            } catch (...) {
            }
        }
    }
}

bool WebSocketAdapter::ensureClientSessionValid(crow::websocket::connection& t_conn) {
    if (!security_manager_) {
        return true;
    }
    std::string token;
    std::string ip;
    std::string origin;
    {
        std::lock_guard<std::mutex> lk(clients_mutex_);
        auto it = clients_.find(&t_conn);
        if (it == clients_.end()) {
            return false;
        }
        if (it->second.bearer_token.empty()) {
            return true;
        }
        const auto now = std::chrono::steady_clock::now();
        if (revalidate_interval_s_ > 0 && std::chrono::duration_cast<std::chrono::seconds>(now - it->second.last_validated).count() <
                                              static_cast<int64_t>(revalidate_interval_s_)) {
            return true;
        }
        token = it->second.bearer_token;
        ip = it->second.ip;
        origin = it->second.origin;
    }

    auto lookup = security_manager_->resolveIdentity(token);
    const bool invalid =
        (lookup.status == sgrn::common::IdentityStatus::Invalid || lookup.status == sgrn::common::IdentityStatus::Unavailable);
    const bool policy_ok = !invalid && !SecurityHelper::authorizeConnection(
                                           *security_manager_, security::Protocol::WebSocket, ip, std::nullopt, origin, &lookup)
                                            .hasError();

    {
        std::lock_guard<std::mutex> lk(clients_mutex_);
        auto it = clients_.find(&t_conn);
        if (it == clients_.end()) {
            return false;
        }
        if (!invalid && policy_ok) {
            it->second.identity = std::move(lookup);
            it->second.last_validated = std::chrono::steady_clock::now();
            return true;
        }
        clients_.erase(it);
    }
    try {
        t_conn.close("Session expired or revoked");
    } catch (...) {
    }
    return false;
}

void WebSocketAdapter::logWriteIdentity(
    const std::string& t_ip, const sgrn::common::IdentityLookup& t_ident, const std::string& t_target) const {
    const std::string actor = sgrn::common::formatIdentityForLog(&t_ident, t_ip);
    SGRN_INFO_LOG("[write] {} target={}", actor, t_target);
    if (write_log_cb_) {
        write_log_cb_(t_ip, actor + " target=" + t_target);
    }
}

void WebSocketAdapter::scheduleRevalidationTick() {
    if (revalidate_interval_s_ == 0) {
        return;
    }
    auto alive = alive_flag_;
    auto timer = std::make_shared<asio::steady_timer>(GlobalContext::instance().io_context(), std::chrono::seconds(revalidate_interval_s_));
    timer->async_wait([this, alive, timer](const asio::error_code& t_ec) {
        if (t_ec || !alive || !alive->load(std::memory_order_acquire)) {
            return;
        }
        revalidateSessions();
        scheduleRevalidationTick();
    });
}

void WebSocketAdapter::sendText(crow::websocket::connection& t_conn, const std::string& t_payload) {
    try {
        t_conn.send_text(t_payload);
    } catch (const std::exception& e) {
        SGRN_WARN_LOG("WebSocket send failed: {}", e.what());
    } catch (...) {
        SGRN_WARN_LOG("WebSocket send failed with unknown error");
    }
}

void WebSocketAdapter::sendBinary(crow::websocket::connection& t_conn, const void* tp_data, size_t t_size) {
    try {
        t_conn.send_binary(std::string(static_cast<const char*>(tp_data), t_size));
    } catch (const std::exception& e) {
        SGRN_WARN_LOG("WebSocket binary send failed: {}", e.what());
    } catch (...) {
        SGRN_WARN_LOG("WebSocket binary send failed with unknown error");
    }
}

} // namespace sgrn::gateway::adapters::websocket
