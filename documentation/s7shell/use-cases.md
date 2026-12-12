# `s7shell` Use Cases

All 16 core workflows covered by `s7shell`, spanning commissioning, simulation, low-level inspection, southbound/northbound bridging, outbound REST, cloud Datastore sync, TLS serving, and ML data pipelines.

---

## Engineering & Commissioning

### 1. Interactive REPL Commissioning

Connect to a live PLC, load an SCL DB schema, inspect decoded values, and force fields interactively with bare-expression auto-printing and `$NAME` global variable expansion:

```as
plc.loadSclSchema("plant.scl");
plc.Cooling.get();
plc.Cooling.temp_pv = 42.5;
plc.Cooling.put("pump_on", "true");
plc.Cooling.dump(0, 16);
```

### 2. Soft PLC / Hardware-in-the-Loop (HIL) Simulation

Create an in-memory PLC twin (`PlcRuntime`) and serve S7 TCP clients (`S7Server`) while scripts drive physics in real time (`setInterval`) or offline (`SimEngine`):

```as
PlcRuntime@ rt = PlcRuntime("tank.scl");
S7Server@ s7 = S7Server(rt, "0.0.0.0", 102);
s7.start();
```

### 3. Single-File Inline Schema + Behavior

Embed the SCL `TYPE` / `DATA_BLOCK` definition inside a `const string` heredoc (`"""..."""`) in the same `.as` script that defines control and physics logic, so models are self-contained and strongly typed without external `.scl` files. See [live_reactor_hil.as](../../sgrn/lib/s7shell/simulations/live_reactor_hil.as).

### 4. Symbolic Tag Table Control (`I` / `Q` / `M`)

Import TIA Portal XML tag tables and read/write typed discrete I/O points via `plc.tags()` or `plc.tagPut(...)` / `plc.tagGetReal(...)` with automatic retry helpers.

### 5. PDU-Optimised Batch Extraction (`S7PathBatch`)

Coalesce scattered field reads/writes across large DataBlocks into minimal S7 PDU transactions using `db.path(...)`:

```as
S7PathBatch@ batch = plc.db(1).path("Motor1.SpeedRPM").path("Motor1.CurrentAmps").path("Motor2.SpeedRPM");
batch.read();
print(batch.toJson());
```

### 6. Low-Level Hex Inspection & Overflow-Safe Raw Writes (`S7Area` & `DataBlock`)

Inspect and mutate arbitrary byte ranges on `DB`, `I` (`PE`), `Q` (`PA`), `M` (`MK`), `TM`, and `CT` online or offline using typed multi-radix literals (`0x...`, `0b...`, `0o...`, `0d...`) and explicit byte arrays (`{0xFA, 0x17}`):

```as
plc.area("I").address("IB0", 12).get().dump();
plc.area(Area_Q).put(0, 0b10101010);
plc.db(10).put(0, {0xDE, 0xAD, 0xBE, 0xEF});
```

See [raw_io_safety_interlock.as](../../sgrn/lib/s7shell/simulations/raw_io_safety_interlock.as).

### 7. Diagnostic Inspection (`S7Diagnostics`)

Inspect CPU state, SZL lists, protection level, order code, diagnostic buffer, block catalog, and negotiated PDU size directly from REPL or scripts (`plc.diagnostics().info()`).

### 8. PG Block Backup & Asynchronous I/O (`S7Blocks` & `S7Async`)

Back up PLC blocks to disk (`uploadToFile`, `dbGetToFile`), restore them (`downloadFromFile`), or run non-blocking area reads/uploads via `client.asyncIo()`.

### 9. TSAP Connection Tuning & PLC Control (`S7Connection` & `S7PlcControl`)

Use ISO-on-TCP TSAP addressing (`connectWithTsap`, `useTsap`) for CP cards or routers, tune timeouts/PDU size (`setParamInt`), synchronize PLC clocks (`syncClockToSystem`), and issue `hotStart()` / `coldStart()` / `stop()`.

---

## Gateways, Proxying, TLS & Cloud Connectivity

### 10. Multi-Protocol Edge Node (S7 + OPC UA + HTTP + WebSocket + Dashboard)

Run `S7Server`, `OpcUaServer`, and unified `Gateway` against one shared `PlcRuntime` so any write from S7, OPC UA, HTTP REST, or `/ws` stays coherent across all protocols and updates the embedded Web Dashboard at `/`.

### 11. TLS-Secured Edge Server (`Gateway`, `HttpServer`, `WebSocketServer`)

Protect REST, WebSocket streams (`/ws`), and the embedded dashboard with PEM certificate chains and private keys (`setTls(certPath, keyPath)` -> `https://` + `wss://`) combined with gateway-compatible ACL scripts (`loadPolicy("security.as")`).

### 12. Outbound HTTP/HTTPS Webhook & API Client (`HttpClient`)

Push alerts, incidents, or JSON payloads from periodic timers or alarm hooks directly to external REST APIs and webhooks using OpenSSL-enabled `HttpClient` (Bearer tokens, custom headers, timeouts, CA cert verification).

### 13. Cloud Storage & WAL Sync (`DatastoreClient`)

Authenticate against SGRN Datastore (service tokens, session token, or email/password), upload snapshots (`upload`, `uploadText`), manage remote Drive directories (`mkdir`, `list`), and automatically drain `<dir>/unsynced/` WAL archives into `<dir>/synced/` via `syncDir(...)`. See [edge_iot_telemetry.as](../../sgrn/lib/s7shell/simulations/edge_iot_telemetry.as).

### 14. Federated Twin Uplink (`GatewaySync` / `GatewayClient`)

Subscribe to local DB changes on a `PlcRuntime` and stream binary or JSON delta updates upstream to a hub `Gateway` WebSocket endpoint while receiving downstream control writes.

### 15. Edge Proxy: Legacy PLC to Hub PLC (`S7ProxySession`)

Bridge non-adjacent S7 PLCs or isolate legacy controllers by polling `srcClient` DB ranges on fixed intervals and mirroring them onto `dstClient`.

---

## Automation, Simulation & ML Workflows

### 16. Multi-Rate Async Automation (`Timer`, `setInterval`, `setTimeout`)

Coordinate fast process physics (20–25 Hz), medium telemetry aggregation (1 Hz), scheduled fault injection (`setTimeout`), and periodic cloud WAL sync without manual sleep loops or blocking callers. See [multi_rate_orchestrator.as](../../sgrn/lib/s7shell/simulations/multi_rate_orchestrator.as).

### 17. Deterministic Synthetic Dataset Generation & Replay (`SimEngine` + `Persistence` + `WalReplayer`)

Generate thousands of simulated ticks faster than real time into Zstd-compressed `.bin.zst` WAL chunks compatible with `sgrn_dataset` and `sgrn_replay`, then replay them back into a `PlcRuntime` at configurable speeds.
