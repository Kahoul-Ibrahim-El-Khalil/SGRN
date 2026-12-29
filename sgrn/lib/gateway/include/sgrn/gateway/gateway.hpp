#include <sgrn/Result.hpp>
#include <sgrn/datastore/client/Client.hpp>
#include <sgrn/gateway/adapters/ethernetip/EipAdapter.hpp>
#include <sgrn/gateway/adapters/http.hpp>
#include <sgrn/gateway/adapters/modbus/ModbusAdapter.hpp>
#include <sgrn/gateway/adapters/northbound/NorthboundServer.hpp>
#include <sgrn/gateway/adapters/opcua.hpp>
#include <sgrn/gateway/adapters/ports/TwinPorts.hpp>
#include <sgrn/gateway/adapters/s7/S7ProtocolAdapter.hpp>
#include <sgrn/gateway/adapters/s7/callbacks.hpp>
#include <sgrn/gateway/adapters/websocket/WebSocketAdapter.hpp>
#include <sgrn/gateway/config/gateway.hpp>
#include <sgrn/gateway/core/GlobalContext.hpp>
#include <sgrn/gateway/core/RecoveryEngine.hpp>
#include <sgrn/gateway/core/ServerContext.hpp>
#include <sgrn/gateway/core/TelemetryBroker.hpp>
#include <sgrn/gateway/core/TreeCacheEngine.hpp>
#include <sgrn/gateway/core/snapshot.hpp>
#include <sgrn/gateway/database/GatewayDatabase.hpp>
#include <sgrn/gateway/database/PersistenceService.hpp>
#include <sgrn/gateway/datastore/DatastoreBridge.hpp>
#include <sgrn/gateway/tools/replay-control.hpp>
#include <sgrn/gateway/twin/DbSnapshot.hpp>
#include <sgrn/gateway/twin/LeafDictionary.hpp>
#include <sgrn/gateway/twin/PlcCommandProcessor.hpp>
#include <sgrn/gateway/twin/field-update.hpp>
#include <sgrn/gateway/twin/utils.hpp>
#include <sgrn/scl/schema/PlcSchemaStore.hpp>
#include <sgrn/scl/schema/SchemaSerializer.hpp>
#include <sgrn/utils/app.hpp>
#include <sgrn/utils/compression.hpp>
#include <sgrn/utils/filesystem.hpp>
#include <sgrn/utils/strings.hpp>
#include <sgrn/utils/threading.hpp>
#include <sgrn/utils/time.hpp>

#include <fmt/core.h>
#include <fmt/ranges.h>
#include <sgrn/debug.hpp>
#include <asio.hpp>
#include <asio/thread_pool.hpp>
#include <stdexcept>
#include <string>

#include <atomic>
#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace sgrn::gateway
{
using namespace sgrn::gateway::twin;
using namespace sgrn::gateway::adapters::websocket;
using namespace ::sgrn::scl;
using namespace sgrn::gateway::config;
using namespace sgrn::gateway::backend;
using namespace sgrn::gateway::core;

/// Thread-count bounds for the configurable pools (see GatewayConfig::
/// light_threads/heavy_threads). Single-threaded floors keep every pipeline
/// functional; the ceiling guards against absurd configs.
constexpr uint16_t kMinThreads = 1;
constexpr uint16_t kMaxThreads = 64;

class GatewayApplication {
public:
    GatewayApplication() = default;
    /// Never throws-terminate: joins the light thread even if shutdown() was
    /// never called (e.g. initialize() failed after initThreading()).
    ~GatewayApplication();

    sgrn::Result<void, std::string> loadConfig(int t_argc, char** tp_argv);
    void enablePassiveReplayMode();
    void enableGuiMode();
    void enableHeadlessMode(uint16_t t_http_port = 8080, uint16_t t_ws_port = 8081);
    void setSchemaOverride(const std::string& t_schema);
    void setPolicyOverride(const std::string& t_policy);
    /// Bypass loadConfig() entirely: build a minimal in-memory GatewayConfig
    /// with HTTP (t_http_port) and WebSocket adapters only. The WebSocket
    /// endpoint (`/ws`) shares the HTTP listener, so t_ws_port is recorded
    /// but not bound separately.
    /// Persistence, cloud upload, and all southbound adapters stay disabled.
    /// Must be called instead of loadConfig(), before loadSchema().
    void setHeadlessReplayConfig(const std::string& t_schema_path, uint16_t t_http_port = 8080, uint16_t t_ws_port = 8081);
    sgrn::Result<void, std::string> loadSchema();
    sgrn::Result<void, std::string> initSecurity();
    sgrn::Result<void, std::string> initTwin();
    sgrn::Result<void, std::string> initThreading();

    // Passive replay mode: extract schema from archive and initialize twin
    sgrn::Result<sgrn::scl::PlcSchemaStore, std::string> extractSchemaFromArchive();
    sgrn::Result<void, std::string> initTwinFromArchive(const sgrn::scl::PlcSchemaStore& t_schema);

    sgrn::Result<void, std::string> wireTelemetry();
    sgrn::Result<void, std::string> initInfrastructure();
    sgrn::Result<void, std::string> startAdapters();
    void feedInitialAnchor();
    void run();
    void shutdown();

    /// Direct access to the digital-twin memory (e.g. sgrn_replay writes
    /// decoded archive frames straight into the twin).
    PlcMemory& memory() {
        return server_;
    }
    const PlcMemory& memory() const {
        return server_;
    }

    /// Read-only access to the compiled schema (e.g. sgrn_replay resolves
    /// archived leaf paths to fields for raw-memory writes).
    const sgrn::scl::PlcSchemaStore& schema() const {
        return symbolic_store_;
    }

    /// Configured HTTP (dashboard) port, or 0 when the HTTP adapter is off.
    uint16_t httpPort() const {
        return config_.http.has_value() ? config_.http->port : 0;
    }

    /// Optional replay pacing state for sgrn_replay. When set before
    /// startAdapters(), the HTTP adapter serves /replay/* from it.
    /// Null in normal gateway mode. Shared_ptr: handler threads never dangle.
    void setReplayControl(ReplayControlPtr t_control) {
        replay_control_ = std::move(t_control);
    }
    ReplayControlPtr replayControl() const {
        return replay_control_;
    }

private:
    template <typename StarterFunc>
    bool startAdapter(const char* name, uint16_t port, StarterFunc starter) {
        try {
            auto res = starter();
            if (res.hasError()) {
                std::string err_msg;
                if constexpr (std::is_same_v<std::decay_t<decltype(res.error())>, std::string>) {
                    err_msg = res.error();
                } else if constexpr (requires { res.error().string(); }) {
                    err_msg = res.error().string();
                } else if constexpr (requires { res.error().message_; }) {
                    err_msg = res.error().message_;
                } else if constexpr (requires { res.error().message; }) {
                    err_msg = res.error().message;
                } else if constexpr (requires { toString(res.error()); }) {
                    // Adapter-scoped error enums (http/modbus/ethernetip/errors.hpp,
                    // opcua/errors.hpp) each ship their own toString() translator.
                    err_msg = toString(res.error());
                } else {
                    err_msg = "Unknown error";
                }
                SGRN_ERROR_LOG("{} failed to start on port {}: {}", name, port, err_msg);
                return false;
            }
            active_protocols_++;
            return true;
        } catch (const std::exception& e) {
            SGRN_ERROR_LOG("{} failed to bind port {}: {}", name, port, e.what());
            return false;
        }
    }

    GatewayConfig config_;
    bool gui_mode_{false};
    bool headless_mode_{false};
    uint16_t headless_http_port_{8080};
    uint16_t headless_ws_port_{8081};
    /// When set via enablePassiveReplayMode(), the gateway serves replayed
    /// state but never touches the persistence pipeline: initInfrastructure()
    /// skips PersistenceService and the DatastoreBridge, while startAdapters()
    /// still brings up the northbound servers (HTTP/GUI, WebSocket, OPC-UA,
    /// S7, Modbus, EtherNet/IP) so clients can read/stream the replayed twin.
    /// Used by sgrn_replay, which drives the twin from an archive.
    bool passive_replay_mode_{false};
    /// Makes shutdown() idempotent: the destructor also calls it, so an
    /// initialize() failure after initThreading() still joins threads.
    std::atomic<bool> shutdown_done_{false};
    std::string schema_override_;
    std::string policy_override_;
    std::string policy_script_;
    std::string config_path_;
    std::string schema_path_;
    std::string policy_path_;

    sgrn::scl::PlcSchemaStore symbolic_store_;
    sgrn::gateway::twin::PlcState plc_state_;
    sgrn::gateway::twin::PlcMemory server_;
    sgrn::gateway::core::ServerContext srv_ctx_;
    sgrn::gateway::twin::LeafDictionary leaf_dict_; ///< shared dictionary for persistence + live channels

    asio::io_context light_ctx_;
    std::optional<asio::executor_work_guard<asio::io_context::executor_type>> light_work_;
    std::thread light_thread_;
    std::unique_ptr<asio::thread_pool> heavy_pool_;

    std::shared_ptr<sgrn::gateway::database::GatewayDatabase> node_db_;
    std::unique_ptr<sgrn::gateway::database::PersistenceService> persistence_service_;
    std::optional<sgrn::gateway::backend::DatastoreBridge> bridge_;
    std::shared_ptr<sgrn::gateway::SecurityManager> security_manager_;

    // Boundary ports: thin twin/security-backed implementations of the
    // sgrn::common port interfaces, injected into the southbound protocol
    // adapters below. memory_port_ borrows server_ (a stable value member).
    // security_policy_ is (re)created in initSecurity() right after the
    // manager — it must NOT snapshot security_manager_ at construction time
    // because initSecurity() reseats that pointer afterwards.
    adapters::ports::TwinMemoryPort memory_port_{server_};
    std::shared_ptr<adapters::ports::GatewaySecurityPolicy> security_policy_;

    std::optional<sgrn::gateway::adapters::s7::S7ProtocolAdapter> s7_adapter_;
    std::optional<sgrn::gateway::adapters::OpcUaAdapter> opc_adapter_;
    std::optional<sgrn::gateway::adapters::modbus::ModbusAdapter> modbus_adapter_;
    std::optional<sgrn::gateway::adapters::ethernetip::EipAdapter> eip_adapter_;
    std::optional<sgrn::gateway::adapters::HttpAdapter> http_adapter_;
    std::optional<sgrn::gateway::adapters::websocket::WebSocketAdapter> ws_facade_;
    /// Runtime replay pacing state (sgrn_replay only, else null).
    ReplayControlPtr replay_control_{nullptr};
    // Single northbound listener: HTTP routes and the WebSocket `/ws` route
    // share one Crow app, one asio event loop, and one port. Declared last so
    // it stops (and joins) before the adapters whose handlers it may still be
    // running — those only hold references while registered.
    sgrn::gateway::adapters::northbound::NorthboundServer northbound_server_;

    uint8_t active_protocols_{0};
};
} // namespace sgrn::gateway
