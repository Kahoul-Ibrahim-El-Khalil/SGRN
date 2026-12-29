#include <sgrn/gateway/adapters/rate-limit.hpp>
#include <sgrn/gateway/gateway.hpp>
#include <sgrn/gateway/security/DatastoreIdentityProvider.hpp>

#include <sgrn/scl/schema/SchemaSerializer.hpp>
#include <algorithm>
#include <fstream>

using sgrn::Result;
namespace fs = std::filesystem;
using sgrn::utils::filesystem::expandUserPath;
namespace sgrn::gateway
{
Result<void, std::string> GatewayApplication::loadConfig(int t_argc, char** tp_argv) {
    // If headless mode is already configured, skip config file loading
    if (headless_mode_) {
        return {};
    }

    // Check for --generate-config in args (for backward compat)
    for (int i = 1; i < t_argc; ++i) {
        std::string arg = tp_argv[i];
        if (arg == "--generate-config") {
            std::string config_out = "gateway.json";
            if (i + 1 < t_argc && tp_argv[i + 1][0] != '-') {
                config_out = tp_argv[i + 1];
            }
            if (sgrn::utils::filesystem::writeStringToFile(config_out, sgrn::gateway::config::example)) {
                fmt::print("Successfully generated default config at {}\n", config_out);
                exit(EXIT_SUCCESS);
            } else {
                return fmt::format("Failed to write default config to {}", config_out);
            }
        }
    }

    // Find positional config file (first non-flag argument after program name)
    std::string config_path_str;
    for (int i = 1; i < t_argc; ++i) {
        std::string arg = tp_argv[i];
        if (arg[0] != '-') {
            config_path_str = arg;
            break;
        }
    }

    if (config_path_str.empty()) {
        return "Usage: gateway -c <config.json> [--schema schema.scl] [--policy policy.as] [--gui] [--headless] [--http-port PORT] "
               "[--ws-port PORT]";
    }

    const fs::path config_path = expandUserPath(config_path_str);

    RETURN_IF(
        !fs::exists(config_path) || !fs::is_regular_file(config_path), fmt::format("Config File does not exist: {}", config_path.string()));

    auto config_res = parseNodeConfig(config_path.string());
    if (config_res.hasError()) {
        return fmt::format("Config Loading SclError: {}", config_res.error());
    }
    config_ = std::move(config_res.value());
    config_path_ = config_path.string();

    return {};
}

void GatewayApplication::enablePassiveReplayMode() {
    passive_replay_mode_ = true;
}

void GatewayApplication::enableGuiMode() {
    gui_mode_ = true;
}

void GatewayApplication::enableHeadlessMode(uint16_t t_http_port, uint16_t t_ws_port) {
    headless_mode_ = true;
    headless_http_port_ = t_http_port;
    headless_ws_port_ = t_ws_port;
    passive_replay_mode_ = true;
    config_ = GatewayConfig{};
    config_.http = config::HttpConfig{.ip = "0.0.0.0", .port = t_http_port};
    config_.websocket = config::WebSocketConfig{.ip = "0.0.0.0", .port = t_ws_port};
    config_.persistence.enabled = false;
    config_.cache_json_north = true;
    SGRN_INFO_LOG("Headless mode: HTTP :{} with WebSocket at /ws on the same port", t_http_port);
}

void GatewayApplication::setHeadlessReplayConfig(const std::string& t_schema_path, uint16_t t_http_port, uint16_t t_ws_port) {
    enableHeadlessMode(t_http_port, t_ws_port);
    if (!t_schema_path.empty()) {
        schema_override_ = t_schema_path;
    }
}

void GatewayApplication::setSchemaOverride(const std::string& t_schema) {
    schema_override_ = t_schema;
}

void GatewayApplication::setPolicyOverride(const std::string& t_policy) {
    policy_override_ = t_policy;
}

Result<void, std::string> GatewayApplication::loadSchema() {
    if (passive_replay_mode_) {
        SGRN_INFO_LOG("Passive replay mode: deferring schema load until archive extraction");
        return {};
    }

    std::string reg_arg;
    if (!schema_override_.empty()) {
        reg_arg = expandUserPath(schema_override_);
    } else {
        const bool has_reg = !config_.schema_file.empty();
        const bool has_dir = !config_.symbols_dir.empty();
        if (!has_reg && !has_dir) {
            return "No schema specified. "
                   "Pass -s/--schema <file.scl> on the command line, "
                   "or set \"schema\" / \"symbols_dir\" in gateway.json.";
        }
        reg_arg = expandUserPath(has_reg ? config_.schema_file : config_.symbols_dir);
    }

    auto symbolic_store_res =
        fs::is_directory(reg_arg) ? PlcSchemaStore::loadFromDirectory(reg_arg) : PlcSchemaStore::loadFromFile(reg_arg);

    if (symbolic_store_res.hasError()) {
        return fmt::format("Registry load failed: {}", toString(symbolic_store_res.error()));
    }
    schema_path_ = reg_arg;

    if (!symbolic_store_res.value().warnings().empty()) {
        bool has_critical = false;
        for (const auto& w : symbolic_store_res.value().warnings()) {
            if (w.find("unresolved") != std::string::npos || w.find("Conflict") != std::string::npos) {
                has_critical = true;
                SGRN_ERROR_LOG("CRITICAL — symbol parsing error: {}", w);
            } else {
                SGRN_WARN_LOG("Symbol Registry: {}", w);
            }
        }
        if (has_critical) {
            return "Gateway cannot start due to critical schema inconsistencies.";
        }
    }
    for (uint16_t db : config_.declared_db_numbers) {
        auto r = symbolic_store_res.value().getDb(db);
        if (!r.has_value() || !r.value()) {
            return fmt::format("DB{} declared but not in registry", db);
        }
    }
    symbolic_store_ = std::move(symbolic_store_res.value());
    return {};
}

Result<void, std::string> GatewayApplication::initSecurity() {
    // Always construct the SecurityManager, even in Relaxed mode — every
    // protocol adapter (S7, HTTP, WebSocket, Modbus, OPC-UA, EtherNet/IP)
    // holds a non-owning-in-spirit shared_ptr<SecurityManager> and calls
    // straight into it with no null check. Skipping construction here
    // leaves that pointer null and segfaults on the first authorized
    // request, regardless of what authorize*() would have returned.
    security_manager_ = std::make_shared<sgrn::gateway::SecurityManager>();
    // The port object shares ownership of the manager, mirroring how the
    // adapters themselves hold it. (Re)created here — not member-initialized
    // — because this reseats security_manager_ after construction.
    security_policy_ = std::make_shared<sgrn::gateway::adapters::ports::GatewaySecurityPolicy>(security_manager_);

    if (!policy_script_.empty()) {
        if (auto r = security_manager_->loadPolicyScript(policy_script_); r.hasError()) {
            return fmt::format("Failed to load policy script '{}': {}", policy_script_, r.error());
        }
        policy_path_ = policy_script_;
    } else if (!config_.security_script.empty()) {
        if (auto r = security_manager_->loadPolicyScript(config_.security_script); r.hasError()) {
            SGRN_WARN_LOG("Policy script '{}' failed: {} — falling back to legacy ACL", config_.security_script, r.error());
        } else {
            policy_path_ = config_.security_script;
        }
    }

    security_manager_->setPolicy(config_.security_policy);
    for (const auto& [db, ip] : config_.db_acls) {
        security_manager_->setAllowedIp(db, ip);
    }

    if (sgrn::utils::strings::toLower(config_.identity.provider) == "datastore") {
        config::IdentityConfig id_cfg = config_.identity;
        if (id_cfg.datastore_url.empty() && config_.datastore.has_value()) {
            id_cfg.datastore_url = config_.datastore->url;
        }
        security_manager_->setIdentityProvider(std::make_shared<security::DatastoreIdentityProvider>(std::move(id_cfg)));
        SGRN_INFO_LOG("Identity provider: datastore (unreachable_policy={})", config_.identity.unreachable_policy);
    } else {
        SGRN_INFO_LOG("Identity provider: local");
    }
    return {};
}
Result<void, std::string> GatewayApplication::initTwin() {
    if (passive_replay_mode_) {
        SGRN_INFO_LOG("Passive replay mode: deferring twin initialization until archive schema extraction");
        // Still need to create PlcState and attach to server, but defer registry loading
        server_.attachState(plc_state_);
        srv_ctx_.server = &server_;
        return {};
    }

    server_.setCacheEnabled(config_.cache_json_north);
    server_.attachState(plc_state_);
    if (auto r = server_.loadRegistry(symbolic_store_); r.hasError()) {
        return fmt::format("Server memory config failed: {}", toString(r.error()));
    }

    // A schema (re)load may have turned fields into symbolic enums — drop any
    // cached pre-rebuild JSON blobs so the first read re-serializes fresh.
    sgrn::gateway::core::TreeCacheEngine::instance().clear();

    if (server_.state()) {
        auto recovery_res = sgrn::gateway::core::recoverStateFromArchives(config_.state_dir, *server_.state(), symbolic_store_);
        if (recovery_res.hasError()) {
            SGRN_WARN_LOG("Recovery skipped: {}", recovery_res.error());
        } else {
            SGRN_INFO_LOG("Restored {} leaf values from {} ({} skipped)", recovery_res.value().leaves_restored,
                recovery_res.value().archive_used, recovery_res.value().leaves_skipped);
        }
    }

    srv_ctx_.server = &server_;

    return {};
}

Result<void, std::string> GatewayApplication::initThreading() {
    const uint16_t light = std::clamp(config_.light_threads, kMinThreads, kMaxThreads);
    const uint16_t heavy = std::clamp(config_.heavy_threads, kMinThreads, kMaxThreads);
    if (light != config_.light_threads || heavy != config_.heavy_threads)
        SGRN_WARN_LOG("Threading config out of range, clamped to light={} heavy={}", light, heavy);

    sgrn::gateway::core::GlobalContext::instance().run(light, light);

    heavy_pool_ = std::make_unique<asio::thread_pool>(static_cast<size_t>(heavy));
    light_work_.emplace(asio::make_work_guard(light_ctx_));
    light_thread_ = std::thread([this]() { light_ctx_.run(); });

    server_.processor()->setContexts(&light_ctx_, heavy_pool_.get());

    return {};
}

Result<void, std::string> GatewayApplication::wireTelemetry() {
    // ── Leaf-level updates (for UI/REST caching) ──────────────────────────
    // These are individual field updates published as LeafUpdate events.
    // TreeCacheEngine subscribes to these to invalidate cached JSON paths.
    server_.processor()->setOnFieldUpdate([](const sgrn::gateway::twin::FieldUpdateNotification& note) {
        TelemetryEvent ev;
        ev.type = sgrn::gateway::core::EventType::LeafUpdate;
        ev.db = note.db;
        ev.path = note.path;
        ev.json_value = std::make_shared<std::string>(note.json_value);
        ev.typed_leaf = note.typed_leaf;
        ev.timestamp = note.timestamp;
        TelemetryBroker::instance().publish(std::move(ev));
    });

    // ── Dirty path handler (for WebSocket/Persistence/Backend) ─────────────
    // When a dirty path is detected, this handler:
    //   1. Publishes individual LeafUpdate events for each dirty leaf
    //   2. Generates a DeltaSnapshot JSON for the dirty path
    //   3. Publishes a DeltaSnapshot event to the TelemetryBroker
    //
    // ARCHITECTURAL NOTE: The DeltaSnapshot JSON is broadcast to ALL subscribers
    // (WebSocketAdapter, PersistenceService, DatastoreBridge, OPC-UA). Each subscriber
    // receives a shared_ptr to the SAME string. They may parse it independently.
    // This is an intentional trade-off for loose coupling.
    //
    // The JSON is serialized ONCE here by PlcState::getDeltaSnapshot(), then:
    //   - WebSocket (firehose): sends directly, zero-copy, ~0μs overhead
    //   - WebSocket (field-filtered): parses once, filters, re-serializes
    //   - Persistence: parses, filters by namespace, re-serializes fields, compresses
    //   - DatastoreBridge: parses, batches, compresses
    //   - OPC-UA: parses, converts to OPC-UA types
    //
    // If multiple subscribers need to inspect the JSON, it may be parsed multiple
    // times. This is acceptable because:
    //   - Each subscriber runs on its own thread pool (light vs heavy)
    //   - Compression dominates the cost (~500μs vs ~200μs for parsing)
    //   - Batching amortizes the overhead across many fields
    server_.processor()->setDirtyHandler([this](std::vector<uint16_t> dirty_dbs) {
        // Publish individual leaf updates for TreeCacheEngine and other subscribers.
        for (const auto& db_num : dirty_dbs) {
            for (auto& note : server_.collectTypedDirtyLeaves(db_num)) {
                TelemetryEvent leaf;
                leaf.type = sgrn::gateway::core::EventType::LeafUpdate;
                leaf.db = note.db;
                leaf.path = note.path;
                leaf.typed_leaf = std::move(note.typed_leaf);
                leaf.timestamp = note.timestamp;
                TelemetryBroker::instance().publish(std::move(leaf));
            }
        }

        // Generate ONE DeltaSnapshot for all dirty DBs.
        // When a LeafDictionary is available (dictionary mode active), emit a
        // flat numeric-keyed snapshot directly: {"<leaf_id>": value, ...}.
        // This removes flattenNestedTree() from the WebSocket hot path entirely.
        // When no dictionary is configured (legacy/firehose mode), fall back to
        // the nested form: {"ReactorCore": {"field": value}}.
        const bool dict_ready = !leaf_dict_.path_to_id.empty();
        std::string snapshot =
            dict_ready ? server_.getDeltaSnapshotFlat(leaf_dict_.path_to_id, dirty_dbs) : server_.getDeltaSnapshot(dirty_dbs);
        if (snapshot.empty() || snapshot == "{}") {
            return;
        }

        TelemetryEvent ev;
        ev.type = sgrn::gateway::core::EventType::DeltaSnapshot;
        ev.json_value = std::make_shared<std::string>(std::move(snapshot));
        ev.timestamp = sgrn::utils::time::nowMilliseconds();
        ev.is_flat = dict_ready; // tells WebSocket adapter to skip flattenNestedTree
        // Per-DB list for the binary WAL writer: a DeltaSnapshot leaves `db`
        // at 0, so without this the binary frame path never runs for it.
        ev.dirty_dbs = dirty_dbs;

        // Build dirty_paths from DB numbers (reverse lookup to names for TreePath).
        for (const auto& db_num : dirty_dbs) {
            const auto* seg = server_.state()->findSegmentById(db_num);
            if (seg) {
                for (const auto& [name, entry] : server_.state()->segments()) {
                    if (entry.get() == seg) {
                        ev.dirty_paths.push_back(TreePath::fromDotted(name));
                        break;
                    }
                }
            }
        }
        TelemetryBroker::instance().publish(std::move(ev));
    });

    return {};
}

Result<void, std::string> GatewayApplication::initInfrastructure() {
    node_db_ = std::make_shared<sgrn::gateway::database::GatewayDatabase>();
    if (auto res = node_db_->initialize(config_.state_dir); res.hasError()) {
        return fmt::format("Failed to initialize GatewayDatabase in {}: {}", config_.state_dir, res.error());
    }

    srv_ctx_.node_db = node_db_;

    // Build the shared LeafDictionary once from the schema store.
    // Both PersistenceService and WebSocketAdapter reuse this single
    // instance so ID assignment never drifts between the two consumers.
    leaf_dict_ = sgrn::gateway::twin::LeafDictionary::buildFrom(symbolic_store_);

    persistence_service_ = std::make_unique<sgrn::gateway::database::PersistenceService>(heavy_pool_.get());
    // In passive replay mode the twin is driven from an archive: never write
    // new WAL files for replayed data.
    if (config_.persistence.enabled && !passive_replay_mode_) {
        persistence_service_->setLeafDictionary(leaf_dict_);
        // Full-DB pull reader: binary frames are whole-segment snapshots
        // (see FullDbReadFn) — event typed payloads are per-leaf slices.
        auto read_db = [this](uint16_t t_db) -> sgrn::Result<std::vector<uint8_t>, std::string> {
            const auto* p_seg = plc_state_.findSegmentById(t_db);
            if (!p_seg)
                return fmt::format("PersistenceService: DB{} not in twin memory", t_db);
            std::vector<uint8_t> buf(p_seg->size);
            if (auto r = server_.readDbMemory(t_db, 0, p_seg->size, buf.data()); !r)
                return std::string(sgrn::gateway::twin::toString(r.error()));
            return buf;
        };
        if (auto res = persistence_service_->configure(
                config_.persistence, config_.state_dir, node_db_, symbolic_store_.toJson(), &symbolic_store_, std::move(read_db));
            res.hasError()) {
            return fmt::format("PersistenceService configuration failed: {}", res.error());
        }
    }

    // The bridge uploads persistence WAL files to the cloud backend. With no
    // persistence in passive replay mode there is nothing to upload.
    if (config_.datastore.has_value() && !passive_replay_mode_) {
        bridge_.emplace(heavy_pool_.get());
        bridge_->setReconnectBase(config_.reconnect_ms);
        std::string reg_arg = fs::is_directory(config_.symbols_dir) ? config_.symbols_dir : config_.schema_file;
        if (auto res = bridge_->configure(*config_.datastore, config_.state_dir, reg_arg, node_db_); res.hasError()) {
            return fmt::format("DatastoreBridge configuration failed: {}", res.error());
        }
    }

    return {};
}

sgrn::Result<PlcSchemaStore, std::string> GatewayApplication::extractSchemaFromArchive() {
    // Find the most recent archive in state_dir
    fs::path state_path = expandUserPath(config_.state_dir);
    if (!fs::exists(state_path) || !fs::is_directory(state_path)) {
        return Error(fmt::format("State directory does not exist: {}", state_path.string()));
    }

    std::vector<fs::path> archives;
    for (const auto& entry : fs::recursive_directory_iterator(state_path)) {
        if (entry.is_regular_file() && entry.path().extension() == ".bin.zst") {
            archives.push_back(entry.path());
        }
    }

    if (archives.empty()) {
        return Error(fmt::format("No binary WAL archives found in {}", state_path.string()));
    }

    // Sort by modification time, newest first
    std::sort(archives.begin(), archives.end(),
        [](const fs::path& a, const fs::path& b) { return fs::last_write_time(a) > fs::last_write_time(b); });

    const fs::path& latest_archive = archives[0];
    SGRN_INFO_LOG("Extracting schema from archive: {}", latest_archive.string());

    // Read and decompress archive
    std::ifstream file(latest_archive, std::ios::binary);
    if (!file.is_open()) {
        return Error("cannot open archive file");
    }
    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    file.close();

    std::string raw;
    if (content.size() >= 4 && content[0] == 'S' && content[1] == 'G' && content[2] == 'R' && content[3] == 'N') {
        raw = std::move(content);
    } else {
        auto dec_res = sgrn::utils::compression::decompressStringZstd(content);
        if (dec_res.hasError())
            return Error(fmt::format("decompress failed: {}", dec_res.error()));
        raw = std::move(dec_res).value();
    }

    if (raw.size() < 10 || raw[0] != 'S' || raw[1] != 'G' || raw[2] != 'R' || raw[3] != 'N')
        return Error("not a binary WAL archive");

    database::BinaryWalHeader header;
    auto header_status = database::checkBinaryWalHeader(raw, header);
    if (header_status != database::BinaryHeaderStatus::kOk) {
        return Error("corrupt binary header or unsupported version");
    }

    if (header.schema_len == 0) {
        return Error("archive has no embedded schema");
    }

    const std::string_view payload(raw.data() + 10, header.schema_len);
    PlcSchemaStore schema_store;

    if (sgrn::scl::isBinarySchemaPayload(payload)) {
        auto store_res = sgrn::scl::PlcSchemaStore::loadFromBinary(payload);
        if (store_res.hasError())
            return Error("unparseable embedded schema");
        schema_store = std::move(store_res).value();
    } else {
        auto deserialize_res = sgrn::scl::SchemaSerializer::deserialize(schema_store, payload);
        if (deserialize_res.hasError())
            return Error(fmt::format("schema deserialize failed: {}", toString(deserialize_res.error())));
    }

    return schema_store;
}

Result<void, std::string> GatewayApplication::initTwinFromArchive(const PlcSchemaStore& t_schema) {
    symbolic_store_ = t_schema;

    server_.setCacheEnabled(config_.cache_json_north);
    if (auto r = server_.loadRegistry(symbolic_store_); r.hasError()) {
        return fmt::format("Server memory config failed: {}", toString(r.error()));
    }

    sgrn::gateway::core::TreeCacheEngine::instance().clear();

    if (server_.state()) {
        auto recovery_res = sgrn::gateway::core::recoverStateFromArchives(config_.state_dir, *server_.state(), symbolic_store_);
        if (recovery_res.hasError()) {
            SGRN_WARN_LOG("Recovery skipped: {}", recovery_res.error());
        } else {
            SGRN_INFO_LOG("Restored {} leaf values from {} ({} skipped)", recovery_res.value().leaves_restored,
                recovery_res.value().archive_used, recovery_res.value().leaves_skipped);
        }
    }

    srv_ctx_.server = &server_;

    return {};
}

Result<void, std::string> GatewayApplication::startAdapters() {

    if (config_.s7.has_value()) {
        s7_adapter_.emplace(memory_port_, security_policy_);
        // S7 wire order is big-endian; the adapter converts spans for
        // little-endian blocks using the compiled schema (dbs_ node storage
        // is stable, so the returned pointers stay valid).
        s7_adapter_->setSchemaProvider([this](uint16_t t_db) -> const ::sgrn::scl::DbSchema* {
            auto res = schema().getDb(t_db);
            return res.hasError() ? nullptr : res.value();
        });
        s7_adapter_->setMaxClientsConfig(config_.s7->max_clients);
        s7_adapter_->setPduSizeConfig(config_.s7->pdu_size);

        if (auto r = s7_adapter_->bindToPlcMemory(); r.hasError()) {
            return fmt::format("S7 Adapter memory bind failed: {}", toString(r.error()));
        }

        startAdapter("S7 Adapter", config_.s7->port, [this]() { return s7_adapter_->start(config_.s7->ip, config_.s7->port); });

        s7_adapter_->setEventsCallback(sgrn::gateway::adapters::s7::onServerEvent, &srv_ctx_);
    } else if (config_.opcua.has_value() || config_.modbus.has_value() || config_.ethernetip.has_value()) {
        SGRN_WARN_LOG("Gateway is starting WITHOUT an S7 southbound server; S7 clients will not be able to connect, other southbound "
                      "adapters remain active.");
    } else {
        SGRN_WARN_LOG("Gateway is starting without any southbound adapters. It will act as a northbound-only server.");
    }

    if (config_.opcua.has_value()) {
        opc_adapter_.emplace();
        startAdapter("OPC-UA Adapter", config_.opcua->port,
            [this]() { return opc_adapter_->start(config_.opcua->ip, config_.opcua->port, symbolic_store_, server_, security_manager_); });
    }

    if (config_.modbus.has_value()) {
        modbus_adapter_.emplace(memory_port_, security_policy_);
        startAdapter("Modbus Adapter", config_.modbus->port,
            [this]() { return modbus_adapter_->start(config_.modbus->ip, config_.modbus->port, symbolic_store_); });
    }

    if (config_.ethernetip.has_value()) {
        eip_adapter_.emplace(memory_port_, security_policy_);
        startAdapter("EtherNet/IP Adapter", config_.ethernetip->port,
            [this]() { return eip_adapter_->start(config_.ethernetip->ip, config_.ethernetip->port, symbolic_store_); });
    }

    if (config_.http.has_value() || config_.websocket.has_value()) {
        // ── Unified northbound listener ──────────────────────────────────
        // HTTP and WebSocket share one Crow app / asio loop / TCP port; the
        // WebSocket endpoint lives at /ws on the HTTP listener. The listener
        // binds the HTTP endpoint when present, else the WebSocket endpoint.
        const std::string nb_ip = config_.http.has_value() ? config_.http->ip : config_.websocket->ip;
        const uint16_t nb_port = config_.http.has_value() ? config_.http->port : config_.websocket->port;
        if (config_.http.has_value() && config_.websocket.has_value() && config_.websocket->port != config_.http->port) {
            SGRN_INFO_LOG("WebSocket shares the HTTP listener on {}:{} — the configured websocket port {} is not bound separately; "
                          "connect to ws://{}:{}/ws.",
                nb_ip, nb_port, config_.websocket->port, nb_ip, nb_port);
        }

        if (config_.http.has_value()) {
            http_adapter_.emplace();
            sgrn::gateway::adapters::RateLimitMiddleware::configure(
                config_.http->rate_limit_max_requests, config_.http->rate_limit_window_s);
            auto vmap = modbus_adapter_ ? &modbus_adapter_->virtualMap() : nullptr;
            http_adapter_->configure(symbolic_store_, server_, node_db_, security_manager_, vmap);
            http_adapter_->setRuntimePaths(config_path_, schema_path_, policy_path_);
            if (!config_.identity.webhook_secret.empty()) {
                http_adapter_->setWebhookSecret(config_.identity.webhook_secret);
            }
            if (replay_control_)
                http_adapter_->setReplayControl(replay_control_);
            http_adapter_->registerRoutes(northbound_server_.app());
        }

        if (config_.websocket.has_value()) {
            ws_facade_.emplace();
            ws_facade_->setLeafDictionary(leaf_dict_);
            ws_facade_->setRevalidateIntervalSeconds(config_.identity.ws_revalidate_interval_s);
            if (node_db_) {
                auto db_ptr = node_db_;
                ws_facade_->setWriteLogCallback(
                    [db_ptr](const std::string& t_ip, const std::string& t_details) { (void)db_ptr->logEvent("write", t_ip, t_details); });
            }
            if (http_adapter_) {
                http_adapter_->setTokenRevokedCallback([this](const std::string& t_token) {
                    if (ws_facade_) {
                        ws_facade_->evictToken(t_token);
                    }
                });
            }
            // Seed every connecting client with the current full plant state
            // (which includes the state recovered from disk at boot), so the
            // WebSocket stream reclaims the twin's initial state instead of
            // showing an empty image until the first PLC delta.
            ws_facade_->configure(
                security_manager_, &symbolic_store_, [this]() { return server_.getDigitalTwinJsonString(); },
                [this](uint16_t db, size_t offset, size_t size, uint8_t* out) -> Result<void, std::string> {
                    if (auto r = server_.readDbMemory(db, offset, size, out); !r) {
                        return std::string(toString(r.error()));
                    }
                    return {};
                },
                [this](uint16_t db, size_t offset, size_t size, const uint8_t* data) -> Result<void, std::string> {
                    if (auto r = server_.writeDbMemory(db, offset, size, data); !r) {
                        return std::string(toString(r.error()));
                    }
                    return {};
                });
            ws_facade_->registerRoutes(northbound_server_.app());
        }

        // One listener backs every enabled northbound protocol; a single
        // increment keeps the "no protocols enabled" check below meaningful.
        startAdapter("Northbound (HTTP+WebSocket)", nb_port, [this, nb_ip, nb_port]() { return northbound_server_.start(nb_ip, nb_port); });
    }

    if (active_protocols_ == 0) {
        return fmt::format("No network protocols are enabled in the configuration! At least one protocol (S7, HTTP, OPC-UA, etc.) "
                           "must be enabled to start.");
    }

    return {};
}

void GatewayApplication::feedInitialAnchor() {
    std::string full_snapshot = server_.getDigitalTwinJsonString();
    if (!full_snapshot.empty() && full_snapshot != "{}") {
        // PersistenceService is the sole writer - it handles both local persistence
        // and creates the files that DatastoreBridge will later upload.
        if (persistence_service_ && persistence_service_->isActive()) {
            persistence_service_->ingestFullTree(full_snapshot);
        }
    }
}

void GatewayApplication::run() {
    std::promise<void> shutdown_promise;
    auto shutdown_future = shutdown_promise.get_future();

    asio::signal_set signals(light_ctx_, SIGINT, SIGTERM);
    signals.async_wait([&](auto, int signal_number) {
        SGRN_WARN_LOG("Shutdown signal received ({}).", signal_number);
        shutdown_promise.set_value();
    });

#ifdef SIGHUP
    // Handle SIGHUP for hot-reloading policy script
    // Note: Using a shared pointer to keep signals alive if needed, but since it's on stack in run(),
    // it lives as long as the run loop does.
    auto hup_signals = std::make_shared<asio::signal_set>(light_ctx_, SIGHUP);
    std::function<void(std::error_code, int)> hup_handler;
    hup_handler = [this, hup_signals, &hup_handler](std::error_code ec, int) {
        if (ec)
            return;
        SGRN_INFO_LOG("SIGHUP received. Reloading policy script...");
        if (security_manager_) {
            std::string script_path = !policy_script_.empty() ? policy_script_ : config_.security_script;
            if (!script_path.empty()) {
                if (auto r = security_manager_->loadPolicyScript(script_path); r.hasError()) {
                    SGRN_ERROR_LOG("Failed to reload policy script: {}", r.error());
                } else {
                    SGRN_INFO_LOG("Policy script successfully reloaded.");
                }
            }
        }
        hup_signals->async_wait(hup_handler);
    };
    hup_signals->async_wait(hup_handler);
#endif

    if (gui_mode_ && config_.http.has_value()) {
        std::string http_url = fmt::format("http://127.0.0.1:{}/", config_.http->port);
        SGRN_INFO_LOG("Launching Native Desktop GUI Window for Gateway at {}", http_url);

#if defined(_WIN32)
        // Windows Desktop GUI launch (msedge app mode, chrome app mode, or default browser)
        std::string win_cmd =
            fmt::format("start msedge --app=\"{}\" || start chrome --app=\"{}\" || start \"\" \"{}\"", http_url, http_url, http_url);
        ::system(win_cmd.c_str());
#elif defined(__APPLE__)
        // macOS Desktop GUI launch
        std::string mac_cmd =
            fmt::format("open -n -a \"Google Chrome\" --args --app=\"{}\" 2>/dev/null || open \"{}\"", http_url, http_url);
        ::system(mac_cmd.c_str());
#else
        // Linux Desktop GUI launch
        std::string gui_cmd;
        const bool is_root = (::geteuid() == 0);
        const char* sudo_user = ::getenv("SUDO_USER");
        const char* display_env = ::getenv("DISPLAY");
        const char* xauth_env = ::getenv("XAUTHORITY");

        std::string env_prefix;
        if (display_env)
            env_prefix += fmt::format("DISPLAY=\"{}\" ", display_env);
        if (xauth_env)
            env_prefix += fmt::format("XAUTHORITY=\"{}\" ", xauth_env);

        std::string profile_dir = fmt::format("/tmp/sgrn_gui_{}_{}", config_.http->port, is_root && sudo_user ? sudo_user : "user");

        if (is_root && sudo_user) {
            if (::system(fmt::format("chown -R {}:{} {} 2>/dev/null || true", sudo_user, sudo_user, profile_dir).c_str()) != 0) {
                // best-effort
            }
            if (::system("which chromium > /dev/null 2>&1") == 0) {
                gui_cmd = fmt::format("sudo -u {} {}chromium --app=\"{}\" --user-data-dir=\"{}\" --disable-infobars "
                                      "--no-default-browser-check --test-type > /dev/null 2>&1 &",
                    sudo_user, env_prefix, http_url, profile_dir);
            } else if (::system("which firefox > /dev/null 2>&1") == 0) {
                gui_cmd = fmt::format("sudo -u {} {}firefox --new-window \"{}\" > /dev/null 2>&1 &", sudo_user, env_prefix, http_url);
            } else {
                gui_cmd = fmt::format("sudo -u {} {}xdg-open \"{}\" > /dev/null 2>&1 &", sudo_user, env_prefix, http_url);
            }
        } else {
            if (::system("which chromium > /dev/null 2>&1") == 0) {
                gui_cmd = fmt::format("{}chromium --app=\"{}\" --user-data-dir=\"{}\" --disable-infobars --no-default-browser-check "
                                      "--test-type > /dev/null 2>&1 &",
                    env_prefix, http_url, profile_dir);
            } else if (::system("which firefox > /dev/null 2>&1") == 0) {
                gui_cmd = fmt::format("{}firefox --new-window \"{}\" > /dev/null 2>&1 &", env_prefix, http_url);
            } else {
                gui_cmd = fmt::format("{}xdg-open \"{}\" > /dev/null 2>&1 &", env_prefix, http_url);
            }
        }
        if (::system(gui_cmd.c_str()) != 0) {
            // best-effort
        }
#endif
    }

    shutdown_future.wait();
}

void GatewayApplication::shutdown() {
    if (shutdown_done_.exchange(true, std::memory_order_acq_rel))
        return;
    SGRN_WARN_LOG("Shutting down...");

    // ── Phase 1: Stop inbound sources so no new dirty signals are generated ──
    // Northbound (HTTP/WS) first — in-flight handlers borrow adapters.
    northbound_server_.stop();
    if (modbus_adapter_.has_value()) {
        modbus_adapter_->stop();
    }
    // GlobalContext hosts S7/EIP adapter I/O loops; stop those southbound
    // sources before we disarm the command processor.
    GlobalContext::instance().stop();

    // ── Phase 2: Disarm PlcCommandProcessor ──────────────────────────────────
    // Null out both context pointers *before* draining the light thread.
    // signalDirty() / repostDirtyPass() check for null before posting, so
    // no new tasks will be enqueued on light_ctx_ or heavy_pool_ after this.
    server_.processor()->stop();

    // ── Phase 3: Drain the light context ─────────────────────────────────────
    // Reset the work guard and stop the context so run() returns. Any
    // processDirty() task already queued will execute but post nothing new
    // (processor is disarmed). Join to guarantee light_ctx_ is fully drained.
    light_work_.reset();
    light_ctx_.stop();
    if (light_thread_.joinable()) {
        light_thread_.join();
    }

    // ── Phase 4: Drain the heavy pool ────────────────────────────────────────
    // All dirty_callback_ lambdas that were posted before Phase 2 have either
    // already completed or are still running. stop()+join() waits for them.
    // No new tasks will be posted (light_ctx_ is dead, processor is disarmed).
    if (heavy_pool_) {
        heavy_pool_->stop();
        heavy_pool_->join();
    }

    // ── Phase 5: Stop PersistenceService ─────────────────────────────────────
    // By now heavy_pool_ is fully drained: pending_tasks_ is zero and no new
    // tasks can be posted. stop() finalises the open WAL archive and renames
    // it synchronously (heavy pool is gone, the fallback inline path runs).
    if (persistence_service_) {
        persistence_service_->stop();
    }

    SGRN_INFO_LOG("Done.");
}

GatewayApplication::~GatewayApplication() {
    // shutdown() is idempotent: this only takes effect when the application
    // never got that far (e.g. an initialize() failure after initThreading()
    // left light_thread_ joinable, which would otherwise terminate()).
    shutdown();
}

} // namespace sgrn::gateway
