# `s7shell` Simulation Scenarios & Examples

Annotated examples showcasing `s7shell` simulation scripts in [sgrn/lib/s7shell/simulations/](../../sgrn/lib/s7shell/simulations/README.md) alongside practical CLI and REPL snippets.

---

## Included Simulation Scenarios

### 1. Real-Time Reactor HIL Twin (`live_reactor_hil.as`)

**File:** [live_reactor_hil.as](../../sgrn/lib/s7shell/simulations/live_reactor_hil.as)

Combines **inline SCL schema definition**, **strongly-typed thermal physics**, **20 Hz async timer stepping**, **S7Server + Gateway (HTTP/WS + Dashboard)**, optional **TLS**, and **Persistence WAL**:

```bash
# Default unprivileged ports (S7 :1102, HTTP/WS Dashboard :8080, 12s run)
s7shell sgrn/lib/s7shell/simulations/live_reactor_hil.as

# Custom ports, duration, and TLS certificate pair
S7_PORT=1502 GW_PORT=8443 EDGE_DURATION_MS=30000 \
  EDGE_TLS_CERT=./certs/edge.crt EDGE_TLS_KEY=./certs/edge.key \
  s7shell sgrn/lib/s7shell/simulations/live_reactor_hil.as
```

While running, interact live via HTTP or the Web Dashboard (`http://127.0.0.1:8080/`):

```bash
# Inspect live reactor state
curl http://127.0.0.1:8080/data/ReactorDB

# Raise setpoint remotely while 20 Hz simulation adapts heater & flow
curl -X POST http://127.0.0.1:8080/data/OperatorCmd \
  -H 'Content-Type: application/json' \
  -d '{"target_temperature": 205.0}'
```

---

### 2. Autonomous Edge IoT Agent (`edge_iot_telemetry.as`)

**File:** [edge_iot_telemetry.as](../../sgrn/lib/s7shell/simulations/edge_iot_telemetry.as)

Shows `s7shell` acting as an autonomous IoT runtime cleanly decoupled from the `gateway` daemon:

- Defines `TankFarm` inline and allocates hysteresis intake/drain pump dynamics at 5 Hz (`setInterval`).
- Records `.bin.zst` WAL chunks via `Persistence`.
- Probes its own local REST API (HTTP or HTTPS) every second using `HttpClient`.
- Posts JSON events to `WEBHOOK_URL` (`HttpClient.setBearer` + `post`) when configured.
- Syncs local WAL archives into SGRN Datastore (`DatastoreClient.syncDir`) every 3 s when `DS_URL`, `DS_PUB`, and `DS_PRIV` are configured.

```bash
# Run locally with self-probing REST + WAL
s7shell sgrn/lib/s7shell/simulations/edge_iot_telemetry.as

# Enable external HTTPS webhook + Datastore cloud sync
WEBHOOK_URL=https://hooks.example.com WEBHOOK_TOKEN=secret \
  DS_URL=https://datastore.example.com DS_PUB=pub_xxx DS_PRIV=priv_xxx \
  s7shell sgrn/lib/s7shell/simulations/edge_iot_telemetry.as
```

---

### 3. Low-Level Raw I/O Safety Interlock (`raw_io_safety_interlock.as`)

**File:** [raw_io_safety_interlock.as](../../sgrn/lib/s7shell/simulations/raw_io_safety_interlock.as)

Demonstrates how raw byte/bit operations (`S7Area`, `DataBlock`) and typed SCL structs share one `PlcMemory`:

- Writes multi-radix integers (`0xA55A`, `0b00000011`, `0b10101010`) and explicit byte arrays (`{0xFA, 0x17}`) with automatic overflow checking.
- Reads back slices via `inputs.get(0, 2).hex()` and renders live formatted hex tables with `db10.dump(0, 12).toString()` and `outputs.get(0, 4).dump().toString()`.

```bash
s7shell sgrn/lib/s7shell/simulations/raw_io_safety_interlock.as
```

---

### 4. Multi-Rate Production Line Orchestrator (`multi_rate_orchestrator.as`)

**File:** [multi_rate_orchestrator.as](../../sgrn/lib/s7shell/simulations/multi_rate_orchestrator.as)

Uses the shared factory schema [schema.scl](../../sgrn/lib/s7shell/simulations/schema.scl) with multiple independent timers:

- 25 Hz (`setInterval(..., 40)`): updates `DbTelemetry.Motor1`, `Motor2`, and `Pump1` strongly-typed `UdtMotorState` proxies.
- 1 Hz (`setInterval(..., 1000)`): prints summary telemetry and calls `Gateway.broadcast()`.
- Fault scheduling via `setTimeout(@injectBearingFault, 3000)` and `setTimeout(@clearFault, 6500)`.

```bash
s7shell sgrn/lib/s7shell/simulations/multi_rate_orchestrator.as
```

---

### 5. Automated HIL Test Harness Suite (`hil_harness_suite.as`)

**File:** [hil_harness_suite.as](../../sgrn/lib/s7shell/simulations/hil_harness_suite.as)

Combines inline `snake_case` SCL, `runTest()`, `waitUntil()`, `assert*`, `S7Server`, `Gateway`, `HttpClient`, and `S7Area` byte verification, exiting `0` only if all tests and background timers pass:

```bash
s7shell sgrn/lib/s7shell/simulations/hil_harness_suite.as -- 1103 8083
```

---

### 6. Deterministic Synthetic Dataset Pipeline (`simulation.as` & `train_synthetic.py`)

**Files:** [simulation.as](../../sgrn/lib/s7shell/simulations/simulation.as), [train_synthetic.py](../../sgrn/lib/s7shell/simulations/train_synthetic.py)

Uses `SimEngine` (rather than wall-clock `Timer`) to simulate 30 minutes of noisy motor degradation in <2 seconds and write Zstd WAL archives ready for `sgrn_dataset` / `sgrn_replay`:

```bash
s7shell sgrn/lib/s7shell/simulations/simulation.as
sgrn_replay -a ./datasets/synthetic/state/unsynced/*/*.bin.zst -s sgrn/lib/s7shell/simulations/schema.scl
```

---

## Single-File Inline Schema Best Practices

Keep these rules in mind when putting SCL and AngelScript logic in one file (see [`runScript.cpp`](../../sgrn/lib/s7shell/src/s7shell/runScript.cpp)):

1. **Store inline SCL in a `const string` heredoc**, then pass that variable name to `PlcRuntime(kSchema)` on a single line at global scope:
   ```as
   const string kSchema = """
   DATA_BLOCK "Mixer" DB1
   VERSION : 0.1
   VAR
       speed   : Real #UNIT("rpm");
       running : Bool;
   END_VAR
   BEGIN
   END_DATA_BLOCK
   """;

   PlcRuntime@ g_rt = PlcRuntime(kSchema);
   ```
   _(Passing the variable avoids the pre-scanner's `PlcRuntime(...)` regex hitting `)` inside inline SCL text, and keeping the declaration on a single line lets the pre-scanner bind `Mixer` directly to `g_rt`.)_
2. **Avoid `//` comments inside the inline SCL heredoc** (`/* ... */` or `(* ... *)` SCL comments are safer) so comment stripping during pre-scan never alters the extracted SCL string.
3. **Always stop background timers before exit** with `stopAllTimers()` (and note `s7shell` also calls `stopTimersForEngine` before discarding `"main"`).

---

## Interactive REPL & One-Liner Snippets

```bash
# Quick HTTPS client GET one-liner
s7shell -e 'HttpClient@ c = HttpClient("https://httpbin.org"); print(c.get("/get").status());'

# Dump DB1 raw bytes from a live PLC
s7shell 192.168.0.10 -r 0 -s 1 -e 'plc.db(1).dump(0, 32).print();'

# Interactive REPL with preloaded schema and local HTTP/WS gateway
s7shell -s sgrn/lib/s7shell/simulations/schema.scl
# Inside REPL:
# s7> Gateway@ gw = Gateway(plc.runtime()); gw.start("0.0.0.0", 8080);
# s7> DbTelemetry.LineActive = true;
```
