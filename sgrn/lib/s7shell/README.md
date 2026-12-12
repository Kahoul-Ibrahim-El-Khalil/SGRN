# S7 Automation Shell (`s7shell`)

`s7shell` is a high-performance, programmable interactive environment and scripting engine for Siemens S7 PLC automation.

---

## Utility of the Software

In industrial automation environments (such as water treatment, power, and manufacturing plants), interacting with Siemens S7 PLCs typically requires specialized proprietary software (e.g., TIA Portal) or custom C++/C# compilation.

`s7shell` bridges this gap by providing an **interpreted scripting shell** powered by **AngelScript**, combined with a **Schema-Driven Virtual Machine** that automatically registers complex PLC structures as native script variables.

---

### Use Case 1 — Interactive REPL Commissioning

Connect directly to a live PLC in seconds. Inspect registers, force outputs, and diagnose network connectivity without a TIA Portal installation.

```bash
$ s7shell
s7> S7Client@ plc = S7Client("192.168.1.10", 0, 1);
s7> plc.loadSclSchema("plant.scl");
s7> plc.db(1).get()          // fetch DB1 from PLC, auto-print as JSON
{
  "motor": { "speed": 1450.0, "temp": 72.3, "running": true },
  "setpoint": 1500.0
}
s7> plc.PrimaryCoolant       // typed property shorthand (schema required)
{ "temp_pv": 85.0, "on": true }
s7> plc.diagnostics().cpuInfo()
```

---

### Use Case 2 — Soft PLC / Hardware-in-the-Loop

Spin up a virtual S7-300 on port 102. SCADA systems and HMI panels connect to `s7shell` exactly as they would to a real PLC. Drive the simulation from a script.

```as
// hil_tank.as — Tank-fill HIL simulation
PlcRuntime@ rt = PlcRuntime();
rt.loadSclSchema("tank.scl");

S7Server@ srv = S7Server(rt, "0.0.0.0");
srv.start();
print("Soft PLC listening on port 102 — " + srv.clientsCount() + " clients");

// Simulate tank filling at 0.5 L/s
double level = 0.0;
while (srv.isRunning()) {
    level = level + 0.05;          // 0.05 L per 100 ms tick
    if (level > 100.0) level = 0.0;

    rt.set(1, "tank.level",     "" + level);
    rt.set(1, "tank.valve_in",  level < 80.0 ? "true" : "false");
    rt.set(1, "tank.valve_out", level > 90.0 ? "true" : "false");
    sleep(100);
}
srv.stop();
```

Run headless: `s7shell hil_tank.as`

---

### Use Case 3 — Symbolic Tag Table Control

Load a JSON tag registry to interact with Inputs (`PE`), Outputs (`PA`), and Memory Markers (`MK`) by name — no manual address arithmetic.

```as
// tags.as — monitor sensors, force an actuator
S7Client@ plc = S7Client("192.168.1.10", 0, 1);
plc.loadRegistry("plant_tags.json");

TagTable@ tags = plc.tags();
tags.get();   // fetch all registered tags from PLC

print("Pressure:  " + tags.get("pressure_pv"));
print("Valve 1:   " + tags.get("valve_1"));
print("Run mode:  " + tags.get("run_mode"));

// Override — force valve open
tags.put("valve_1", true);
print("Valve 1 forced open.");
```

---

### Use Case 4 — PDU-Optimised Batch Extraction

Read dozens of scattered fields in the fewest possible PDU round-trips using `S7BatchEngine`. Siemens limits a single PDU to 19 items; `S7BatchEngine` chunks automatically.

```as
// batch_read.as — extract 60 fields across 3 DBs in optimal batches
S7Client@ plc = S7Client("192.168.1.10", 0, 1);
plc.loadSclSchema("plant.scl");

// Bulk-fetch entire DBs
DataBlock@ db1 = plc.db(1).get();
DataBlock@ db2 = plc.db(2).get();
DataBlock@ db3 = plc.db(3).get();

// Decode symbolically
print("Motor speed:     " + db1.get("motor.speed"));
print("Coolant temp:    " + db2.get("coolant.temp_pv"));
print("Pump flow rate:  " + db3.get("pump.flow_L_s"));

// Or dump everything as JSON for offline analysis
print(db1.toJson());
```

---

### Use Case 5 — Diagnostic Inspection

Audit a PLC without opening TIA Portal. Dump the diagnostic buffer, inspect SZL tables, and verify CPU state.

```as
// diagnostics.as
S7Client@ plc = S7Client("192.168.1.10", 0, 1);

print(plc.diagnostics().cpuInfo());
print(plc.diagnostics().status());
print(plc.diagnostics().diagnosticBuffer(20));   // last 20 entries

// List all blocks loaded in PLC memory
print(plc.diagnostics().listBlocks());

// Low-level SZL read (System Status List)
print(plc.diagnostics().szl(0x0131, 0x0001));
```

---

### Use Case 6 — Headless Live Recording

Continuously record all DB changes to a compressed WAL archive. Only changed byte regions are written — idle polls produce zero bytes.

```as
// record.as — run with: s7shell record.as
PlcRuntime@ rt = PlcRuntime();
rt.loadSclSchema("plant.scl");
S7Client@ plc = S7Client("192.168.1.10", 0, 1, 102, rt);

if (!plc.isConnected()) {
    print("Connection failed: " + plc.lastError());
    return;
}

Persistence@ pers = Persistence(rt, "./archive/");
pers.configure("./archive/", "binary", "changes_with_timestamp");
pers.start();

int64 start = now_ms();
int64 duration_ms = 3600 * 1000;   // 1 hour

while (now_ms() - start < duration_ms) {
    plc.db(1).get();
    plc.db(2).get();
    sleep(500);
}

pers.stop();
print("Archive written to " + pers.outDir());
```

---

### Use Case 7 — GatewaySync Live State Introspection

Attach to a running SGRN Gateway over WebSocket. The local `PlcRuntime` stays in sync with the live plant state — no additional load on the PLC network.

```as
// gateway_watch.as
PlcRuntime@ rt = PlcRuntime("plant.scl");
GatewaySync@ sync = GatewaySync(rt);
sync.subscribeDb(1);
sync.subscribeDb(2);
sync.connect("ws://192.168.1.1:8080/ws");

// Live values update in rt as Gateway pushes deltas
while (true) {
    print("Motor speed: " + rt.get(1, "motor.speed"));
    print("Coolant:     " + rt.get(2, "coolant.temp_pv"));
    sleep(1000);
}
```

---

### Use Case 8 — Remote Write Injection via Gateway

Read live state from the Gateway, apply a correction, and publish the delta
back through the same WebSocket session to safely write to the physical PLC.

```as
// override.as — raise motor setpoint by 50 RPM via Gateway
PlcRuntime@ rt = PlcRuntime("plant.scl");
GatewaySync@ sync = GatewaySync(rt);
sync.publishOnDirty(true);      // outbound dirty regions → Gateway WebSocket
sync.useBinary(true);           // optional: raw, low-latency RuntimeSync frames
sync.connect("ws://192.168.1.1:8080/ws");

sleep(500);   // allow initial sync frame to arrive

double current_sp = 0.0;
// parse current_sp from rt...

rt.set(1, "motor.setpoint", "" + (current_sp + 50.0));
// markDirty fires → GatewaySync publishes delta → Gateway writes to PLC
```

---

### Use Case 9 — Watchdog / Automated Plant Response

Monitor live telemetry and trigger protective actions if a threshold is breached. No polling load on the PLC — the Gateway pushes changes.

```as
// watchdog.as
PlcRuntime@ rt = PlcRuntime("plant.scl");
GatewaySync@ sync = GatewaySync(rt);
sync.publishOnDirty(true);
sync.useBinary(true);
sync.connect("ws://192.168.1.1:8080/ws");

int trip_count = 0;

while (true) {
    sleep(200);

    double temp = 0.0;
    // parse temp from rt.get(1, "coolant.temp_pv") ...

    if (temp > 95.0) {
        print("[WATCHDOG] Over-temperature! " + temp + " °C — tripping pump.");
        rt.set(1, "pump.running", "false");   // write trips via Gateway
        trip_count++;
        if (trip_count >= 3) {
            print("[WATCHDOG] 3 consecutive trips — raising alarm.");
            rt.set(1, "alarm.high_temp", "true");
        }
    } else {
        trip_count = 0;
    }
}
```

---

### Use Case 10 — Edge Proxy: legacy PLC → Hub PLC

Run `s7shell` on an edge device with no cloud connectivity. Poll a legacy S7-300 and forward deltas to a hub S7-400 without storing anything centrally.

```as
// proxy.as
S7Client@ legacy = S7Client("10.0.0.5",  0, 2);   // legacy S7-300
S7Client@ hub    = S7Client("10.0.0.1",  0, 1);   // hub S7-400

S7ProxySession@ proxy = S7ProxySession(legacy, hub);
proxy.addMapping(1, 10, 500, 512);   // legacy DB1 → hub DB10, 500 ms, 512 bytes
proxy.addMapping(2, 11, 500, 256);   // legacy DB2 → hub DB11
proxy.start();

print("Proxy running. Press Ctrl-C to stop.");
while (true) { sleep(10000); }
```

---

### Use Case 11 — Low-Level Hex Inspection & Overflow-Safe Raw Writes (`S7Area` & `DataBlock`)

Inspect raw DB slices and discrete I/O areas (`%I`, `%Q`, `%M`) without a schema, and write numeric literals (`0x...`, `0b...`, `0o...`, `0d...`) or byte arrays with automatic bounds and width overflow protection. Works against both live PLCs and offline `PlcRuntime` instances.

```as
// raw_inspect.as
PlcRuntime@ rt = PlcRuntime();
rt.registerDb(1, 32, "RawDB");
rt.defineTag("status_word", "WORD", "%IW0");

// Raw DataBlock byte-range write + fetch + hex dump
DataBlock@ db1 = rt.db(1);
db1.put(0, 0xABC12);              // big-endian minimal 3 bytes: 0A BC 12 at offset 0..2
db1.put(8, {0xDE, 0xAD, 0xBE});   // explicit byte array at offset 8..10
print(db1.get(0, 12).dump().toString());
print(db1.dump(8, 4).toString()); // pure slice view (no extra read)

// Fluent S7Area access on discrete inputs (%I / Area_PE / Area_I)
S7Area@ inputs = rt.area("I");
inputs.put(0, 0b10110);           // binary literal -> 0x16 at %IB0
inputs.address("IW0").put(0d19232); // decimal literal -> 0x4B 0x20 (big-endian WORD)
print(inputs.get(0, 4).dump().toString());

// Overflow safety: writing > 0xFF into a 1-byte target fails cleanly without truncating
inputs.address("IB0").put(0x1FF);
if (!inputs.lastOpOk()) {
    print("Blocked overflow: " + inputs.lastOpError());
}
```

---

### Use Case 12 — Multi-Protocol Edge Node (S7 + OPC UA + HTTP REST + WebSocket)

Expose one shared `PlcRuntime` simultaneously as an S7 Soft PLC (`102`), an OPC UA server (`4840`, when built with OPC support), an HTTP REST API (`8080/data/`, `/tags/`, `/registry`), and a WebSocket flat-delta stream (`8080/ws`) while archiving changes to WAL.

```as
// edge_node.as
PlcRuntime@ rt = PlcRuntime("plant.scl");

S7Server@ s7 = S7Server(rt, "0.0.0.0", 102);
s7.start();

OpcUaServer@ ua = OpcUaServer(rt, 4840);
ua.start();

Gateway@ gw = Gateway(rt);
gw.loadPolicy("security.as");
gw.start("0.0.0.0", 8080);

Persistence@ pers = Persistence(rt, "./wal/");
pers.start();

print("Edge node active: S7:102, OPC-UA:" + ua.getPort() + ", HTTP/WS:8080");
while (s7.isRunning() && gw.isRunning()) {
    sleep(1000);
}
```

---

### Use Case 13 — PG Block Backup & Asynchronous I/O (`S7Blocks` & `S7Async`)

Back up a PLC Data Block to a hex file on disk and perform non-blocking area reads while a control loop continues running.

```as
// blocks_and_async.as
S7Client@ plc = S7Client("192.168.1.10", 0, 1);
if (!plc.isConnected()) {
    print("Offline: " + plc.lastError());
    return;
}

// Back up DB1 to disk via PG block upload
S7Blocks@ blk = plc.blocks();
if (blk.dbGetToFile(1, "./backups/db1.hex")) {
    print("Saved DB1 backup.");
}

// Start an asynchronous read of DB2 bytes 0..63
S7Async@ async = plc.asyncIo();
async.beginReadDB(2, 0, 64);
while (!async.isDone()) {
    sleep(5);
}
if (async.lastOpError() == 0) {
    print("Async DB2 hex: " + async.resultHex());
}
```

---

### Use Case 14 — TSAP Connection Tuning & PLC Control (`S7Connection` & `S7PlcControl`)

Configure Snap7 transport parameters and TSAP addressing (common on LOGO! / S7-200 / CP cards), then sync the PLC clock.

```as
// tsap_and_control.as
S7Client@ plc = S7Client("192.168.1.20", 0, 1);
S7Connection@ conn = plc.connection();
conn.setParamInt(Param_PDURequest, 480);
conn.setParamInt(Param_RecvTimeout, 3000);

if (conn.connectWithTsap("192.168.1.20", 0x0100, 0x0200)) {
    print(conn.paramSummary());
    S7PlcControl@ ctrl = plc.control();
    ctrl.syncClockToSystem();
    print("PLC clock synced: " + ctrl.clock());
}
```

---

### Use Case 15 — Custom Physics Simulation & Replay (`SimEngine` + `WalReplayer`)

Generate deterministic synthetic telemetry with Gaussian noise (`nextNormal()`) and replay the resulting `.bin.zst` archive back into a live `PlcRuntime` + `Gateway`.

```as
// sim_and_replay.as
SimEngine@ g_sim;

void onStep(PlcRuntime@ r, double t_s, uint64 step) {
    double speed = 1450.0 + 15.0 * sin(t_s) + 2.5 * g_sim.nextNormal();
    r.setReal("DbTelemetry.Motor1.SpeedRPM", speed);
}

void main() {
    PlcRuntime@ rt = PlcRuntime("plant.scl");
    Persistence@ pers = Persistence(rt, "./sim_wal/");
    pers.configure("./sim_wal/", "binary", "full_tree_with_anchor");
    pers.start();

    SimParams@ p = SimParams();
    p.seed = 4219;
    p.duration_s = 60;
    p.timestep_ms = 100;

    @g_sim = SimEngine(rt, p);
    g_sim.onTick(@onStep);
    g_sim.run();
    pers.stop();

    // Replay into a fresh runtime served over HTTP/WS
    PlcRuntime@ twin = PlcRuntime("plant.scl");
    Gateway@ gw = Gateway(twin);
    gw.start("127.0.0.1", 8080);

    WalReplayer@ rep = WalReplayer("./sim_wal/unsynced/run_latest.bin.zst", twin);
    rep.speed(2.0); // 2x realtime
    rep.run();
}
```

### Use Case 16 — Standalone Edge IoT Agent (HTTPS + Datastore Sync + Async Timers + TLS Gateway)

Run an autonomous edge daemon cleanly separated from the `gateway` binary: serve TLS-encrypted HTTP/WS locally, schedule periodic sampling and cloud uploads with async timers, forward alerts to external webhooks, and drain local WAL archives into SGRN Datastore:

```as
PlcRuntime@ g_rt;
S7Client@ g_plc;
HttpClient@ g_webhook;
DatastoreClient@ g_ds;

void pollAndSync() {
    g_plc.PrimaryCoolant.get();
    if (g_rt.PrimaryCoolant.getFloat("temp_pv") > 95.0f) {
        g_webhook.post("/alerts", "{\"temp\":" + g_rt.PrimaryCoolant.get("temp_pv") + "}");
    }
    g_ds.syncDir("./edge_wal", "/plant-a/wal");
}

void main() {
    @g_rt = PlcRuntime("plant.scl");
    @g_plc = S7Client("192.168.0.10", 0, 1, 102, g_rt);

    Persistence@ pers = Persistence(g_rt, "./edge_wal");
    pers.start();

    Gateway@ gw = Gateway(g_rt);
    gw.setTls("./certs/edge.crt", "./certs/edge.key");
    gw.start("0.0.0.0", 8443); // https://...:8443 and wss://...:8443/ws

    @g_webhook = HttpClient("https://hooks.example.com");
    g_webhook.setBearer(getEnv("WEBHOOK_TOKEN"));
    g_webhook.setTimeout(3000);

    @g_ds = DatastoreClient("https://datastore.example.com", getEnv("DS_PUB"), getEnv("DS_PRIV"));
    g_ds.connect();

    Timer@ ticker = setInterval(pollAndSync, 2000);
    sleep(60000);

    stopAllTimers();
    pers.flush();
    pers.stop();
    gw.stop();
}
```

---

## Integration Runtime CLI

`s7shell` serves as a **lightweight industrial integration runtime** (similar to Bun or Node.js, but tailored for PLC & Gateway automation glue code).

```bash
# 1. Execute an AngelScript integration script directly
s7shell integration.as
s7shell run integration.as

# 2. Launch interactive REPL session
s7shell

# 3. Emit built-in AngelScript Linter & IDE completion headers
s7shell emit-as ./generated/
```

### CLI Reference

| Command / Flag               | Example                         | Description                                                                                                                             |
| ---------------------------- | ------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------- |
| `s7shell`                    | `s7shell`                       | Launch interactive REPL session                                                                                                         |
| `s7shell [script.as...]`     | `s7shell main.as`               | Execute AngelScript file(s) in order                                                                                                    |
| `s7shell run [script.as...]` | `s7shell run main.as`           | Explicit execution subcommand (Bun-like)                                                                                                |
| `-f, --file <script.as>`     | `s7shell -f a.as -f b.as`       | AngelScript file(s) to execute in order                                                                                                 |
| `-s, --schema <path>`        | `s7shell -s plant.scl main.as`  | Pre-load an SCL/JSON/XML schema file or directory before execution                                                                      |
| `-o, --output-dir <dir>`     | `s7shell -s plant.scl -o ./out` | Write compiled `registry.json` when `-s` is given                                                                                       |
| `s7shell emit-as [dir]`      | `s7shell emit-as ./generated/`  | Emit `s7shell_api.as` header for IDEs/linters (aliases: `emit-angelscript`, `dump-as-api`, `as`; supports `-o, --output`, `-h, --help`) |
| `-h, --help`                 | `s7shell --help`                | Print CLI usage and the full embedded markdown reference                                                                                |
| `-m, --man`                  | `s7shell --man`                 | Print terminal-formatted (ANSI) user manual and API summary                                                                             |

---

## Architecture

```mermaid
graph TD
    A[AngelScript Engine / REPL] --> B[SchemaVM Registry]
    B -->|Dynamic Registration| C[ScriptDataBlock / UDTs]
    B -->|Field Mapping| D[s7codec Library]
    A --> E[PlcRuntime]
    E --> F[S7Client / S7Server / GatewayBinding]
    E -->|Dirty Region Observer| P[PersistenceBridge]
    P -->|TelemetryEvent| TB[TelemetryBroker]
    TB --> PS[PersistenceService WAL Archive]
    F -->|Protocol bindings| H[Physical PLC / Gateway / External Clients]
    A --> G[S7BatchEngine]
    G -->|PDU Chunking 19 Items| E
```

### 1. Schema-Driven Virtual Machine (`SchemaVM`)

Exposes complex S7 Data Blocks (DBs) and User-Defined Types (UDTs) directly to the scripting engine.

- **Metadata Parsing**: Parses `.scl` or `.json` schema definitions.
- **Dynamic RefTypes**: Registers DB structures as native AngelScript reference types.
- **Virtual Property Accessors**: Automatically generates getters and setters for all fields (supporting nested structures, arrays, and primitive types). Getters/setters perform on-the-fly network-buffer decoding/encoding with correct endianness via `s7codec`.

### 2. PDU-Aware Batch Engine (`S7BatchEngine`)

Siemens S7 communication relies on PDUs (Protocol Data Units), which impose limits on the size and number of variables in a single network request.

- **Transparent Chunking**: `S7BatchEngine` transparently aggregates multiple reads or writes and chunks them into optimal 19-item transactions, protecting the user from PDU boundary concerns.

### 3. Symbolic Tag Table (`PlcTagTable`)

Manages sparse symbolic tags (inputs, outputs, memory markers, DB tags) loaded from JSON registries, aligning symbolic names to raw PLC addresses (`DB`, `MK`, `PA`, `PE`).

### 4. Runtime-Centered Bindings (`PlcRuntime`)

`PlcRuntime` is the single owner of schema, memory, tag tables, DB providers and dirty-region state. Every protocol endpoint attaches to a runtime in one of two roles:

- **Client binding:** initiates a connection to a target while using the runtime as local state, e.g. `S7Client(ip, rack, slot, port, rt)`.
- **Server binding:** listens for external clients and exposes a local runtime, e.g. `S7Server(rt)`.
- **Persistence binding:** attaches `PersistenceBridge` to record dirty regions via `TelemetryBroker` to WAL.
- **HTTP binding:** exposes `PlcMemory` and schema as a REST API via the gateway's `HttpAdapter`.
- **WebSocket binding:** streams live delta frames to WebSocket clients via the gateway's `WebSocketAdapter` subscribing to `TelemetryBroker`.

```
Script write / db.get() / SimEngine
       │ markDirtyDiff
       ▼
  TelemetryBroker::instance()
       ├── PersistenceService  → .bin.zst WAL archive
       └── WebSocketAdapter    → JSON delta frames to WS clients

  PlcMemory (always current)
       └── HttpAdapter         → REST GET/POST /data/<path>
```

---

## Scripting & REPL API

Start the REPL using:

```bash
$ ./s7shell
```

_Tip: Entering a bare object expression in the REPL prints it automatically. Primitives (int, float, bool) print as-is._

### Siemens Types

Native representation for all standard types:
`BOOL`, `SINT`, `USINT`, `BYTE`, `INT`, `UINT`, `WORD`, `DINT`, `UDINT`, `DWORD`, `LINT`, `ULINT`, `LWORD`, `REAL`, `LREAL`, `TIME` (ms), `LTIME` (ns), `DATE` (days), `TOD` (ms), `LTOD` (ns).

### Global Utilities, Time, Math & Filesystem

#### Core & Shell Utilities

```as
print("hello")                  // also overloaded for float, double, int, uint, bool, int64, uint64
string pretty = prettyJson(s)   // indent valid JSON; returns input unchanged if not JSON
sleep(500)                      // block script thread for N milliseconds (wall-clock, real wait)
int r = rand()                  // pseudo-random integer
string env = getEnv("PLC_IP")   // read an environment variable (empty string if unset)
clear()                         // clear terminal screen (REPL)
timing(true)                    // toggle per-line execution timing in REPL
help()                          // print terminal API manual (same as --man)
```

#### Time, Date & PLC Clock

```as
DTL@ ts = dtl()                              // current PlcSimClock timestamp
DTL@ ts2 = dtl("2026-01-01 12:00:00.000000000")
DTL myDtl;                                   // default factory initializes to current clock
string iso = ts.toString()                   // quoted timestamp string
string iso2 = get_dtl_now()                  // quoted current PlcSimClock DTL string

int64 ms = now_ms()                          // PlcSimClock ms since Unix epoch
int t = now_time()                           // S7 TIME (ms since midnight)
uint tod = now_tod()                         // S7 TOD (ms since midnight)
string s1 = formatTime(t)                    // "T#Xh_Xm_Xs_Xms"
string s2 = formatDate(days)                 // "DATE#YYYY-MM-DD" (days since 1990-01-01)
string s3 = formatTOD(tod)                   // "TOD#HH:MM:SS.mmm"
int t_ms = dtlToTimeMs(ts)
uint tod_ms = dtlToTodMs(ts)

setPlcTime(2026, 6, 1, 12, 0, 0)             // freeze/set PlcSimClock local time
advancePlcTime(1000)                         // advance PlcSimClock by delta_ms
resetPlcTime()                               // return PlcSimClock to wall-clock time
```

#### Math Functions

All trigonometric, exponential, and rounding functions provide both `double` and `float` overloads (`abs` also provides `int abs(int)`):

`sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2(y, x)`, `sqrt`, `pow(base, exp)`, `exp`, `log`, `log10`, `floor`, `ceil`, `abs`.

#### Filesystem Utilities

```as
bool writeFile(path, content)    bool appendFile(path, content)
string readFileStr(path)         void readFile(path)           // readFile prints contents
bool exists(path)                bool isfile(path)             bool isdir(path)
bool mkdir(path)                 bool remove(path)             bool remove_all(path)
string absStr(path)              void abs(path)
string pwdStr()                  void pwd()                    bool cd(path)
string lsStr(path = "")          void ls(path = "")
```

### Virtual PLC Runtime (`PlcRuntime`)

```as
PlcRuntime@ rt = PlcRuntime()                       // empty, load schema later
PlcRuntime@ rt = PlcRuntime("plant.scl")            // load SCL schema on creation
rt.loadSclSchema(path) / rt.loadJsonSchema(path) / rt.loadRegistry(path)
rt.registerDb(num, size, name = "")                 // manual DB authoring
rt.registerUdt(name, size)
rt.addUdtField(udtName, fieldName, typeStr, offset, count = 1)

DataBlock@ db = rt.db(1)                            // loopback DataBlock@ handle on this runtime
S7Area@ area = rt.area("I")                         // fluent discrete/DB area view (or rt.address("IB0", 12))
rt.set(db, "field.path", "value_json")              // write field by symbolic JSON value
rt.get(db, "field.path")                            // read field → JSON string
rt.getJson(db)                                      // dump full DB as JSON
rt.setBit(db, byte_offset, bit_index, bool)         // raw bit write

// Dotted-path convenience API ("DbName.Field.Sub"):
rt.setReal("DbTelemetry.Motor1.SpeedRPM", 1450.0)
rt.setBool("DbTelemetry.Motor1.Running", true)
rt.setInt("DbTelemetry.Motor1.CycleCount", 42)
string v = rt.getReal("DbTelemetry.Motor1.SpeedRPM")

// Sync & dirty-region tracking:
rt.hasDirty(db)                                     // check if DB has dirty regions
rt.sync() / rt.syncDb(db)                           // re-fire dirty observers (dual-mode broadcast)
rt.dirtySnapshot()                                  // nested delta JSON for dirty DBs ("{}" when clean)

// Discrete tags (%I / %Q / %M):
rt.defineTag("start_btn", "BOOL", "%I0.0")          // manual discrete tag row (scalar or UDT)
rt.hasDirtyTags()
rt.tagList() / rt.tagList("Inputs") / rt.tagTables() / rt.tagInfo("start_btn")

// Introspection:
rt.DBS()                                            // print formatted Data Block layout table
rt.UDTS()                                           // print formatted UDT layout table
```

> **Schema Pre-Scanning vs REPL**: When running a script (`s7shell script.as`), a single-line `PlcRuntime@ rt = PlcRuntime("plant.scl")` or `<var>.loadSclSchema("plant.scl")` is pre-scanned before compilation so typed `Db_<Name>@` globals (`<Name>`, `db<N>`, `<var>_<Name>`) are automatically injected. In the interactive REPL, `PlcRuntime("plant.scl")` only loads the schema into `rt` — call `rt.loadSclSchema(path)` (or start with `s7shell -s plant.scl`) to trigger global handle injection.

### Persistence & WAL Recording (`Persistence`)

Bridges `PlcRuntime` dirty-region observers into the canonical `TelemetryBroker` → `PersistenceService` pipeline, producing WAL archives **identical** in format to those recorded from a real S7 adapter.

#### How it works internally

Every time a Data Block region changes — whether from a **field write in a script**, a `SimEngine` tick, or a **live `db.get()`** call that fetches new bytes from a physical PLC — `PlcRuntime` fires a dirty-region notification. `PersistenceBridge` subscribes to those notifications, serialises the changed byte range as a `TelemetryEvent` (DeltaSnapshot), and publishes it to `TelemetryBroker`. `PersistenceService` consumes these events and writes them into a compressed WAL archive (`.bin.zst` or `.jsonl.zst`) under `<out_dir>/unsynced/`.

**What triggers a dirty event:**

- **Script write** (`db.put(field, val)` / typed property assignment): fires immediately on the changed bytes.
- **`db.get()` with a runtime attached**: after fetching fresh bytes from the PLC, the new snapshot is diffed byte-by-byte against the previous one; only the changed regions are fired as dirty events.
- **`SimEngine.run()`**: each tick applies state mutations that internally call write paths.

```
Script write / SimEngine tick
       │ write path → markDirtyDiff(db, offset, before, after)
       ▼
  PlcRuntime (dirty observer list)
       │
       ▼
  PersistenceBridge.onDirty()
       │ reads region from PlcMemory → TelemetryEvent{DeltaSnapshot}
       ▼
  TelemetryBroker  ←── same broker used by the real S7 Gateway adapters
       │
       ▼
  PersistenceService
       │
       ▼
  <out_dir>/unsynced/run_<timestamp>.bin.zst


db.get() from a live PLC
       │ fetch PDU bytes from PLC via TCP
       ▼
  diff new snapshot vs previous snapshot
       │ changed regions → markDirtyDiff(db, 0, old_buf, new_buf, size)
       ▼                (same observer pipeline as above)
  PersistenceBridge → TelemetryBroker → PersistenceService → .bin.zst
```

#### API reference

| Method      | Signature                         | Description                                                                  |
| ----------- | --------------------------------- | ---------------------------------------------------------------------------- |
| Constructor | `Persistence(rt)`                 | Attach to a runtime; output defaults to `"."`                                |
| Constructor | `Persistence(rt, outDir)`         | Attach and set output directory immediately                                  |
| `configure` | `configure(outDir)`               | Set output dir; format & mode default to `binary` / `changes_with_timestamp` |
| `configure` | `configure(outDir, format, mode)` | Full control over format and archival mode                                   |
| `start`     | `start()`                         | Begin recording — registers the dirty observer                               |
| `flush`     | `flush()`                         | Force WAL rotation (finalise current archive, open a fresh one)              |
| `stop`      | `stop()`                          | Stop recording — unregisters observer and finalises the archive              |
| `isActive`  | `isActive() → bool`               | True between `start()` and `stop()`                                          |
| `outDir`    | `outDir() → string`               | Returns the configured output directory                                      |

**Format values**: `"binary"` (compact `.bin.zst`, default) · `"jsonl"` (human-readable `.jsonl.zst`)

**Mode values**:

| Mode                       | Description                                                           |
| -------------------------- | --------------------------------------------------------------------- |
| `"changes_with_timestamp"` | Records only changed byte regions + timestamp (default, most compact) |
| `"full_tree"`              | Writes the full DB snapshot on every tick                             |
| `"full_tree_with_anchor"`  | `changes_with_timestamp` + periodic full-tree anchor frames           |

---

#### Example 1 — Record a live PLC session

Poll a physical S7 PLC at 500 ms, record all changes to a compressed `.bin.zst` WAL archive.
Every `db.get()` diffs the fresh bytes against the previous snapshot; **only changed regions** flow into the archive — identical polls produce zero bytes of output.

```as
// ─── Setup ─────────────────────────────────────────────────────────────────
PlcRuntime@ rt = PlcRuntime();
rt.loadSclSchema("plant.scl");          // load schema so DB sizes are known

// Attach S7Client to the shared runtime so get() can drive markDirtyDiff
S7Client@ client = S7Client("192.168.1.10", 0, 1, 102, rt);

if (!client.isConnected()) {
    print("[record] Connection failed: " + client.lastError());
    return;
}

// ─── Start Persistence ─────────────────────────────────────────────────────
Persistence@ pers = Persistence(rt, "./records/");
pers.configure("./records/", "binary", "changes_with_timestamp");
pers.start();
print("[record] Archiving to " + pers.outDir());

// ─── Poll loop — 500 ms × 1200 ticks = 10 minutes ──────────────────────────
for (int i = 0; i < 1200; i++) {
    client.db(1).get();   // fetch DB1 → diff vs last snapshot → dirty events → WAL
    client.db(2).get();   // fetch DB2

    if (i % 120 == 0)     // progress print every minute
        print("[record] tick " + i + " / 1200");

    sleep(500);           // sleep(ms) — built-in global, real wall-clock wait
}

// ─── Finalise ───────────────────────────────────────────────────────────────
pers.stop();
print("[record] Done. Archive: " + pers.outDir() + "/unsynced/");
```

#### Example 2 — Synthetic dataset with `SimEngine`

```as
// Generate a 1-hour bearing-degradation dataset, fully reproducible.
SimParams@ p  = SimParams();
p.seed        = 4219;
p.duration_s  = 3600;
p.timestep_ms = 100;
p.noise_level = 0.02;
p.fault       = "bearing_degradation";

PlcRuntime@  rt   = PlcRuntime("plant.scl");
Persistence@ pers = Persistence(rt, "./datasets/bearing/");
pers.configure("./datasets/bearing/", "binary", "changes_with_timestamp");
pers.start();

SimEngine@ sim = SimEngine(rt, p);
sim.run();      // advances PlcSimClock — no real-time waiting

pers.stop();   // ./datasets/bearing/unsynced/run_<ts>.bin.zst
```

#### Example 3 — Periodic WAL rotation with `flush()`

Use `flush()` to cut the WAL into smaller per-hour segments without stopping the session. Useful for long-running soft PLCs or proxy sessions.

```as
PlcRuntime@ rt     = PlcRuntime("plant.scl");
S7Client@   client = S7Client("192.168.1.10", 0, 1, 102, rt);

Persistence@ pers = Persistence(rt, "./archive/");
pers.configure("./archive/", "binary", "full_tree_with_anchor");
pers.start();

// Record for 8 hours, flushing a new WAL file every hour
for (int hour = 0; hour < 8; hour++) {
    for (int tick = 0; tick < 7200; tick++) {   // 7200 × 500 ms = 1 h
        client.db(1).get();
        sleep(500);
    }
    pers.flush();   // close current .bin.zst, open the next one
    print("Hour " + hour + " archived to " + pers.outDir());
}

pers.stop();
```

#### Example 4 — Human-readable JSONL archive

Use `"jsonl"` format when you want to inspect raw frames with `jq` or load them into a DataFrame without the replay tool.

```as
PlcRuntime@  rt   = PlcRuntime("plant.scl");
Persistence@ pers = Persistence(rt, "./debug/");
pers.configure("./debug/", "jsonl", "changes_with_timestamp");
pers.start();

// Manual mutation in REPL / script — every set() call triggers a frame
rt.set(1, "motor.speed",  "1450.0");
rt.set(1, "motor.temp",   "72.3");
rt.set(1, "motor.running","true");

pers.stop();   // ./debug/unsynced/run_<ts>.jsonl.zst
// zstdcat ./debug/unsynced/run_*.jsonl.zst | jq .
```

### 🎲 Deterministic Simulation Engine (`SimParams` & `SimEngine`)

Programmatic, **deterministic** synthetic data generator for ML dataset creation and hardware-in-the-loop testing.
The engine drives a `PlcRuntime` through a reproducible sequence of state mutations governed by a PRNG seed, an optional noise amplitude, and a named fault scenario. It advances the `PlcSimClock` internally so that `Persistence` timestamps are consistent with wall-clock semantics without real waiting.

```as
// ─── Configure simulation parameters ───────────────────────────────────────
SimParams@ p = SimParams();
p.seed        = 4219;                   // PRNG seed — same seed ⟹ same dataset
p.duration_s  = 3600;                   // simulated horizon (seconds)
p.timestep_ms = 100;                    // tick resolution (milliseconds)
p.noise_level = 0.02;                   // fractional Gaussian noise added to outputs
p.fault       = "bearing_degradation";  // named fault scenario (empty ⟹ nominal)

// ─── Wire Persistence pipeline ─────────────────────────────────────────────
PlcRuntime@ rt   = PlcRuntime("plant.scl");
Persistence@ pers = Persistence(rt, "./dataset/");
pers.configure("./dataset/", "binary", "changes_with_timestamp");
pers.start();

// ─── Run (blocking) ────────────────────────────────────────────────────────
SimEngine@ sim = SimEngine(rt, p);
sim.run();      // ticks PlcSimClock; every dirty region is captured by Persistence

pers.flush();   // rotate WAL / write anchor frame
pers.stop();    // finalise .bin.zst archive
```

#### `SimParams` properties

| Property      | Type     | Description                                                                                |
| ------------- | -------- | ------------------------------------------------------------------------------------------ |
| `seed`        | `uint64` | PRNG seed. Equal seeds produce identical output.                                           |
| `duration_s`  | `uint32` | Simulated duration in seconds.                                                             |
| `timestep_ms` | `uint32` | Clock advancement per tick in ms (default `100`).                                          |
| `noise_level` | `double` | Fractional Gaussian noise amplitude (default `0.0`).                                       |
| `fault`       | `string` | Named fault scenario (e.g. `"bearing_degradation"`, `"pump_cavitation"`). Empty ⟹ nominal. |

#### `SimEngine` & `SimTickFn`

```as
funcdef void SimTickFn(PlcRuntime@ rt, double t_s, uint64 step_idx);
```

| Method                   | Description                                                        |
| ------------------------ | ------------------------------------------------------------------ |
| `SimEngine(rt, params)`  | Construct bound to a `PlcRuntime` and a `SimParams`.               |
| `onTick(SimTickFn@ fn)`  | Register per-step AngelScript physics callback.                    |
| `run()`                  | Execute simulation loop until `duration_s` is exhausted. Blocking. |
| `nextNormal() -> double` | Sample standard normal noise from the seeded PRNG.                 |

### Typed ML workflow without a PLC

The schema is the contract shared by simulation, persistence, replay, and
inference. A data-generation script can write typed schema properties directly,
record a binary WAL, and hand it to `sgrn_dataset` or the Python ML package:

```as
PlcRuntime@ rt = PlcRuntime("plant.scl");
Persistence@ archive = Persistence(rt, "./runs/bearing/");
archive.configure("./runs/bearing/", "binary", "changes_with_timestamp");
archive.start();

// The schema scanner exposes typed DB/UDT handles, so the model never uses
// byte offsets or stringly-typed PLC addresses.
void tick(PlcRuntime@ rt, double t_s, uint64 step) {
    db_telemetry.Motor1.SpeedRPM = float(1450.0 + 20.0 * sin(t_s));
    db_telemetry.Motor1.Bearing.Temperature = float(70.0 + 3.0 * sin(t_s / 10.0));
    db_telemetry.Motor1.Bearing.HealthScore = float(100.0 - t_s / 60.0);
}

SimParams@ p = SimParams();
p.seed = 4219; p.duration_s = 3600; p.timestep_ms = 100;
SimEngine@ sim = SimEngine(rt, p);
sim.onTick(@tick);
sim.run();
archive.stop();
```

For online inference, attach `GatewaySync` to the same schema, subscribe to
the required DBs, and consume the typed runtime state in the script. Use
`useBinary(true)` when outbound inference/control writes should use raw state
ranges with minimal serialization overhead; inbound telemetry remains available
through the existing JSON delta stream and binary DB subscriptions.

---

### WAL Archive Replayer (`WalReplayer`)

Rate-controlled playback of binary (`.bin.zst`) or JSONL (`.jsonl.zst`) WAL archives into a live `PlcRuntime` digital twin. Useful for replaying previously recorded or generated datasets through additional processing pipelines.

```as
// ─── Basic replay at 2× realtime ──────────────────────────────────────────
WalReplayer@ replayer = WalReplayer("pump_run.bin.zst");
replayer.speed(2.0);   // 2× realtime; use 0.0 for as-fast-as-possible
replayer.run();

// ─── Replay into a shared runtime for further processing ──────────────────
PlcRuntime@ rt        = PlcRuntime("plant.scl");
WalReplayer@ replayer = WalReplayer("bearing_fault.bin.zst");
replayer.speed(1.0);
replayer.run();   // frames are applied back into rt
```

#### `WalReplayer` methods

| Method                  | Description                                                       |
| ----------------------- | ----------------------------------------------------------------- |
| `WalReplayer(path)`     | Open a `.bin.zst` or `.jsonl.zst` archive.                        |
| `WalReplayer(path, rt)` | Open an archive and replay frames into an existing `PlcRuntime@`. |
| `speed(multiplier)`     | Set playback rate (1.0 = realtime, 0.0 = no throttle).            |
| `speed() -> double`     | Return the current playback rate multiplier.                      |
| `run() -> bool`         | Start playback. Blocking until archive is exhausted.              |

### Virtual PLC Server (`S7Server`)

Provides a Soft PLC behavior serving the shared `PlcRuntime` to incoming S7 connections.

```as
S7Server@ srv = S7Server(rt, "0.0.0.0", 102)   // port defaults to 102
bool ok = srv.start()
srv.stop()
srv.isRunning() / srv.clientsCount() / srv.getCpuStatus()
```

### Virtual OPC UA Server (`OpcUaServer`)

When built with OPC UA support (`SGRN_HAS_OPC`), exposes `PlcRuntime` DBs and discrete tags (`Tags` folder) over OPC UA:

```as
OpcUaServer@ ua = OpcUaServer(rt, 4840)        // port defaults to 4840
bool ok = ua.start()
ua.stop()
ua.isRunning() / ua.clientsCount() / ua.getPort()
```

### PLC Connection (`S7Client`)

```as
S7Client@ client = S7Client(ip, rack, slot, port = 102)
S7Client@ client = S7Client(ip, rack, slot, port, "plant.scl")  // load SCL schema on creation
S7Client@ client = S7Client(ip, rack, slot, port, rt)           // attach to shared PlcRuntime

PlcRuntime@ rt = client.runtime()
S7SchemaStore@ sch = client.schema()                            // sch.print()
client.loadSclSchema(path) / client.loadJsonSchema(path) / client.loadRegistry(path)
client.registerDb(num, size, name = "") / client.registerUdt(name, size) / client.addUdtField(...)
client.hasSchema() / client.hasRegistry()

client.isConnected() / client.ping() / client.disconnect() / client.reconnect()
client.reconnectOk() / client.reconnectWithRetry(maxAttempts = 3, delayMs = 500)
client.lastError() / client.lastErrorCode() / client.lastOpOk() / client.clearLastError()
client.execTime()                                               // ms last PDU/job took (-1 if unavailable)
client.setConnectionType(ConnType_PG) / client.setPort(102)
client.connectionType() / client.port()

client.read(address) / client.write(address, val)               // unschematized access (write returns void)
client.listSymbols(filter) / client.searchSymbols(query)

DataBlock@ db = client.db(42) / client.db("DBName")
S7Area@ area  = client.area("I") / client.area(Area_PE) / client.address("IB0", 12)
TagTable@ tags = client.tags()
client.tagGet(name) / client.tagGetReal(name) / client.tagGetInt(name) / client.tagGetBool(name)
client.tagPut(name, val)                                        // string, double, int, or bool

S7Diagnostics@ diag = client.diagnostics()
S7PlcControl@ ctrl  = client.control()
S7Memory@ mem       = client.memory()
S7Blocks@ blk       = client.blocks()
S7Async@ async      = client.asyncIo()
S7Connection@ conn  = client.connection()
```

### Typed Property Accessors (Soft PLC & Field PLC)

After loading a schema, all DBs become available as **typed properties** on `PlcRuntime` or `S7Client`:

```as
rt.PrimaryCoolant.get("temp_pv")
client.PrimaryCoolant.put("on", "true")

// In the REPL, bare expressions trigger an automatic memory readout
s7> client.PrimaryCoolant
{
  "temp_pv": 85.0,
  "on": true
}
```

### DataBlock & TagTable API

```as
// DataBlock
db.get() / db.get(bytes) / db.get(offset, size) // fetch whole DB, [0..bytes), or [offset..offset+size)
db.put()                                        // flush dirty segments to PLC
db.put(offset, 0xABC12)                         // raw big-endian integer write (0x/0b/0o/0d, bounds-checked)
db.put(offset, {0xAB, 0xCD})                    // raw array<uint8> write (bounds-checked)
db.dump() / db.dump(offset, size = 0)           // pure HexTable@ hex+ASCII view of shadow / fetched slice
db.get(path) / db.put(path, val)                // single field: network fetch / shadow + trip (string/double/int/bool/DTL@)
db.getReal(path) / db.getInt(path) / db.getBool(path)
db.getRetry(path, maxRetries = 3) / db.putRetry(path, val, maxRetries = 3)
db.lastOpOk() / db.lastOpError()
db.lastRequestTime() / db.lastResponseTime()    // wall-clock DTL@ trip stamps
db["field.path"]  → FieldProxy@                 // opIndex shorthand
db.path("field.path")  → S7PathBatch@           // fluent access
db.toJson() / db.diff() / db.number() / db.name() / db.print()
db.registerSize(bytes) / db.addField(name, type, offset, count = 1)
HexTable@ hex = db.hex()                        // or cast<HexTable>(db); hex.print() / hex.toString()

// TagTable
TagTable@ tags = client.tags();
tags.get() / tags.put()                         // refresh all / flush dirty
tags.get(name) / tags.getReal(name) / tags.getInt(name) / tags.getBool(name)
tags.put(name, val)                             // string, double, int, or bool
tags.getRetry(name, maxRetries = 3) / tags.putRetry(name, val, maxRetries = 3)
tags.lastOpOk() / tags.lastOpError()
tags.lastRequestTime() / tags.lastResponseTime()
tags.path(name)  → S7PathBatch@
```

> **Discrete Tags (`#TAG_TABLE`)**: Discrete tags (`%I` inputs, `%Q` outputs, `%M/%MW/%MD` merkers) declared via `#TAG_TABLE` in SCL or `rt.defineTag(name, type, addr)` share a single runtime-owned backing across `TagTable`, `S7Client.tagGet/tagPut`, `S7Server`, HTTP `/tags/<name>`, OPC UA `Tags`, and `GatewaySync` (`write_area` uplink). Areas auto-size up to 64 KiB; `T`/`C` areas, string types, and tag arrays are not backed yet.

### FieldProxy API (field-level get/put + structured assignment)

```as
FieldProxy@ f = db["axis"];
f.get() / f.put(val)                      // network fetch / shadow + trip, at f's path
f.put()                                   // flush dirty (whole-DB ranges, like db.put())
f.lastOpOk() / f.lastOpError()            // error flags (parent DB state)
f["member"] / f[0]                        // chain into sub-structs / array elements

// Staged assignment (shadow + dirty, push with put()):
f = 1.5;  f = true;                       // scalars (all int widths, float/double, bool, string, DTL)
array<double>@ sp = {10.0, 20.0, 30.0, 40.0};
db["speeds"] = sp;                        // fixed arrays need exactly count elements
dictionary@ ax = {{"pos", 1.5}, {"enabled", true}};
db["axis"] = ax;                          // struct dicts merge: missing members preserved
array<dictionary@>@ rows = {{{"pos", 3.0}}, {{"pos", 4.0}}};
db["axes"] = rows;                        // arrays of UDTs; nesting recurses
```

Assignment encodes straight from script objects to field bytes (no JSON
round-trip). Use a typed temporary for nested literals — inline
`{{...}, {...}}` is ambiguous to the AngelScript compiler:
`array<dictionary@>@ rows = {...}; db["axes"] = rows;`
Struct dicts merge over existing bytes (partial update); fixed-size arrays
require exactly `count` elements — assign full-length values (zeros to clear).

### Endianness scoping

Endianness is file/block scoped, never per-field: an optional top-level
`#BIG_ENDIAN` / `#LITTLE_ENDIAN` sets the file default, a directive after
`DATA_BLOCK` / `TYPE` overrides it for that scope, and UDT members inherit
the instantiating block's scope. The twin arena holds block-endian bytes;
every reader (typed properties, get/toJson, HTTP, OPC-UA, flat deltas)
decodes with block endianness, and the S7 server / S7 put-commit paths swap
to big-endian at the wire boundary (S7 wire order is always big-endian),
including DTL (year + nanosecond) and LDT/LDTL. DateTime is fixed BCD byte
order and needs no swap. Caveats: string headers are not swapped at the S7
boundary; Modbus register mapping assumes big-endian arena bytes.

### S7PathBatch (Fluent Batched Access)

```as
S7PathBatch@ b = db.path("field.path");   // also tags.path(name)
b.put()                       // flush staged writes to the PLC
b.get()                       // refresh from the PLC
b.read()                      // current value → string
b.toJson()                    // JSON representation
```

### Diagnostics, PLC Control, Connection, Memory, Blocks & Async I/O

```as
// Diagnostics (S7Diagnostics)
S7Diagnostics@ d = client.diagnostics();
d.connectionInfo() / d.lastError() / d.lastErrorText() / d.pduInfo()
d.status() / d.isRunning() / d.cpuInfo() / d.orderCode() / d.cpInfo() / d.info()
d.diagnosticBuffer(count = 10) / d.szl(id, index) / d.szlList()
d.listBlocks() / d.listBlocksOfType(blockType) / d.blockInfo(blockType, num)
d.protection()

// PLC Control (S7PlcControl)
S7PlcControl@ ctrl = client.control();
ctrl.hotStart() / ctrl.coldStart() / ctrl.stop()
ctrl.clock() / ctrl.setClock(y, m, d, h, min, s) / ctrl.syncClockToSystem()
ctrl.setPassword(pw) / ctrl.clearPassword()
ctrl.copyRamToRom(timeout_ms) / ctrl.compress(timeout_ms)

// Low-level Connection Tuning (S7Connection)
S7Connection@ conn = client.connection();
conn.connectWithTsap(ip, localTsap, remoteTsap)
conn.useTsap(localTsap, remoteTsap) / conn.useRackSlot()
conn.usesTsap() / conn.localTsap() / conn.remoteTsap()
conn.getParamInt(param) / conn.setParamInt(param, val)
conn.getParamUInt16(param) / conn.setParamUInt16(param, val)
conn.paramSummary()

// Fluent Area & Address Inspection (S7Area — works online & offline)
S7Area@ inArea = client.area("I");              // or Area_I / Area_PE / "Q" / "M" / "DB1"
inArea.address("IB0", 12).get().dump()          // fetch IB0..IB11 and return HexTable@ hex view
client.area(Area_PE).get(0, 12).dump()          // fetch PE bytes 0..11 and return HexTable@
client.address("MW10", 8).get().dump()          // direct address shorthand -> get() -> dump()
inArea.get(0, 16).dump(4, 8)                    // fetch 0..15, slice hex view for bytes 4..11
inArea.put(0xABC12)                             // numeric literal (0x/0b/0o/0d, overflow-checked)
inArea.put(0, 0d19232)                          // write big-endian bytes at byte offset 0
inArea.put({0xAB, 0xC1, 0x02})                  // write array<uint8> at current address/offset
inArea.put(10, {0xFF, 0x00})                    // write array<uint8> at byte offset 10
string raw = inArea.hex()                       // flat hex string of last get()
inArea.lastOpOk() / inArea.lastOpError()

// Low-level Memory (S7Memory)
S7Memory@ m = client.memory();
m.readArea(Area_DB, db, start, size, WL_Byte) / m.writeArea(Area_DB, db, start, hex, WL_Byte)
m.readAddress(address, size = 0) / m.writeAddress(address, hex)
m.readTag(name) / m.writeTag(name, hex) / m.tagInfo(name) / m.decodeTag(name, hex) / m.listTags()
m.readDB(db, start, size) / m.writeDB(db, start, hex)
m.readMB(start, size) / m.writeMB(start, hex)
m.readEB(start, size) / m.writeEB(start, hex)
m.readAB(start, size) / m.writeAB(start, hex)
m.readTM(start, count) / m.writeTM(start, count, hex)
m.readCT(start, count) / m.writeCT(start, count, hex)
m.saveHexToFile(path, hex) / m.loadHexFromFile(path)

// PG Block Transfer (S7Blocks)
S7Blocks@ blk = client.blocks();
blk.upload(Block_DB, num, max_size = 65536) / blk.fullUpload(Block_DB, num, max_size = 65536)
blk.download(num, hex) / blk.deleteBlock(Block_DB, num)
blk.dbGet(db, max_size = 65536) / blk.dbFill(db, fillChar) / blk.pgBlockInfo(hex)
blk.uploadToFile(Block_DB, num, path, full = true) / blk.downloadFromFile(num, path) / blk.dbGetToFile(db, path)

// Asynchronous I/O (S7Async)
S7Async@ async = client.asyncIo();
async.reset()
async.beginReadArea(Area_DB, db, start, size, WL_Byte) / async.beginReadDB(db, start, size)
async.beginFullUpload(Block_DB, num, max_size = 65536) / async.beginDownload(num, hex)
async.isDone() / async.wait(timeout_ms = 5000) / async.lastOpError() / async.resultHex()
```

#### Global Constants

- **Areas**: `Area_DB`, `Area_MK` (`Area_M`), `Area_PE` (`Area_I`), `Area_PA` (`Area_Q`), `Area_TM`, `Area_CT`
- **Word Lengths**: `WL_Bit`, `WL_Byte`, `WL_Word`, `WL_DWord`
- **Block Types**: `Block_OB`, `Block_DB`, `Block_SDB`, `Block_FC`, `Block_SFC`, `Block_FB`, `Block_SFB`
- **Connection Types**: `ConnType_PG`, `ConnType_OP`, `ConnType_BASIC`
- **Connection Parameters**: `Param_RemotePort`, `Param_PingTimeout`, `Param_SendTimeout`, `Param_RecvTimeout`, `Param_WorkInterval`, `Param_SrcTSap`, `Param_PDURequest`, `Param_BSendTimeout`, `Param_BRecvTimeout`

---

### IDE & Tooling Support (`sclc emit-angelscript`)

Generate declaration-only `.as` header files for code completion and linter integration in editors:

```bash
# Generate schema surface (DB globals / UDT classes) from SCL schema
sclc as plant.scl -o generated/                 # → schema.as

# Include built-in S7Shell API declarations (PlcRuntime, Persistence, SimEngine, etc.)
sclc as plant.scl -o generated/ --include-shell-api   # → + s7shell_api.as

# Complete ambient header (native API + schema surface) for IDE language servers
sclc as plant.scl -o generated/ --include-predefined  # → as.predefined
```

> `--include-predefined` and `--include-shell-api` are **mutually exclusive**:
> both would declare the native API surface into the same directory.
> Generated files are declaration-only, for IDE autocompletion/linting. They are
> never loaded by the AngelScript runtime.

---

## Embedded Proxy & Gateway Bindings

### Proxy (`S7ProxySession`)

Mirror DBs from a field PLC to a hub PLC via periodic polling (suppresses redundant traffic through dirty-change detection).

```as
S7ProxySession@ proxy = S7ProxySession(srcClient, hubClient);
proxy.addMapping(1, 1, 100, 512); // srcDB=1 → dstDB=1, 100ms interval, 512 bytes (size defaults to 0 = auto)
proxy.start();
bool active = proxy.running();
proxy.stop();
```

### Gateway Sync (`GatewaySync` / `GatewayClient`) & `GatewayServer`

Attaches a runtime to an SGRN Gateway. Inbound deltas and outbound writes use
the same WebSocket session. `useBinary(true)` selects compact versioned
`SGRW` RuntimeSync frames; the default JSON `write` command is easier to inspect and remains
compatible with script/debug tooling. Discrete tags (`%I/%Q/%M`) publish uplink via JSON `write_area` commands (with HTTP `POST /tags/<name>` fallback).

`GatewayClient` is a registered alias of `GatewaySync` with the identical method set. `GatewayServer` exposes a lightweight WebSocket sync server on a single port (`start(port = 8000)`, `stop()`, `isRunning()`, `broadcast()`, `lastError()`).

```as
PlcRuntime@ rt = PlcRuntime("schema.scl");
GatewaySync@ sync = GatewaySync(rt);
sync.subscribeDb(1);
sync.unsubscribeDb(2);
sync.publishOnDirty(true);
sync.useBinary(true);
sync.connect("ws://192.168.1.1:8080/ws");
sync.sync();
if (sync.connected()) { ... }
print(sync.lastError());
sync.disconnect();
```

### HTTP REST Server (`HttpServer`)

Reuses the gateway's `HttpAdapter` directly to expose live `PlcRuntime` memory and SCL schema over HTTP REST.

```as
PlcRuntime@ rt = PlcRuntime("plant.scl");
HttpServer@ http = HttpServer(rt);
http.start("0.0.0.0", 8080);   // listen on port 8080

// REST Endpoints:
// GET  http://localhost:8080/data/             -> full digital twin JSON
// GET  http://localhost:8080/data/motor.speed  -> "1450.0"
// POST http://localhost:8080/data/motor.speed  body: {"value": 1500}
// GET  http://localhost:8080/tags/<name>       -> discrete tag read (POST to write)
// GET  http://localhost:8080/registry          -> SCL schema registry JSON

http.loadPolicy("security.as");  // optional ACL security policy script
http.stop();
```

#### `HttpServer` Methods

| Method         | Signature                   | Description                                                                      |
| -------------- | --------------------------- | -------------------------------------------------------------------------------- |
| Constructor    | `HttpServer(rt)`            | Attach to a `PlcRuntime`                                                         |
| `start`        | `start(ip, port = 8080)`    | Start listening for REST requests                                                |
| `stop`         | `stop()`                    | Stop the server                                                                  |
| `isRunning`    | `isRunning() -> bool`       | Returns `true` if server is active                                               |
| `loadPolicy`   | `loadPolicy(path)`          | Load gateway-compatible security policy script                                   |
| `setTls`       | `setTls(certPath, keyPath)` | Enable HTTPS using PEM certificate chain and private key (call before `start()`) |
| `clearTls`     | `clearTls()`                | Clear TLS configuration when stopped                                             |
| `isTlsEnabled` | `isTlsEnabled() -> bool`    | Returns `true` if TLS cert and key are configured                                |

---

### Unified Runtime Gateway (`Gateway`)

`Gateway` is the preferred way to expose a scripted `PlcRuntime`. It mounts
the HTTP REST adapter and the WebSocket adapter on one shared listener, so a
simulation, data generator, or inference experiment can use the same runtime
through either protocol without a real PLC or a separate gateway process.

```as
PlcRuntime@ rt = PlcRuntime("plant.scl");
Gateway@ gateway = Gateway(rt);

// Optional: use the same policy format as the full gateway.
gateway.loadPolicy("security.as");
gateway.start("0.0.0.0", 8080);

// HTTP: http://localhost:8080/data/, /tags/<name>, and /registry
// WS:   ws://localhost:8080/ws (flat leaf-id deltas + {"type":"dictionary"})
// gateway.broadcast();
// gateway.broadcast("{\"event\":\"experiment-started\"}");
```

#### `Gateway` Methods

| Method             | Signature                   | Description                                                                          |
| ------------------ | --------------------------- | ------------------------------------------------------------------------------------ |
| Constructor        | `Gateway(rt)`               | Attach to a `PlcRuntime`                                                             |
| `start`            | `start(ip, port = 8080)`    | Start HTTP and WebSocket on one listener                                             |
| `stop`             | `stop()`                    | Stop the shared listener                                                             |
| `isRunning`        | `isRunning() -> bool`       | Returns `true` if the gateway is active                                              |
| `broadcast`        | `broadcast()`               | Push flat leaf-id delta for dirty DBs/tags, or full twin when clean                  |
| `broadcast`        | `broadcast(jsonStr)`        | Push an arbitrary JSON message to WS clients                                         |
| `setAutoBroadcast` | `setAutoBroadcast(enable)`  | Enable/disable automatic delta push on `markDirty` (default `true`)                  |
| `autoBroadcast`    | `autoBroadcast() -> bool`   | Query whether auto-broadcast is enabled                                              |
| `loadPolicy`       | `loadPolicy(path)`          | Load a gateway-compatible security policy script                                     |
| `setTls`           | `setTls(certPath, keyPath)` | Enable HTTPS/WSS using PEM certificate chain and private key (call before `start()`) |
| `clearTls`         | `clearTls()`                | Clear TLS configuration when stopped                                                 |
| `isTlsEnabled`     | `isTlsEnabled() -> bool`    | Returns `true` if TLS cert and key are configured                                    |

`HttpServer` and `WebSocketServer` remain available when a script needs an
individual adapter, but new scripts should generally use `Gateway`.

---

### WebSocket Live Stream Server (`WebSocketServer`)

Reuses the gateway's `WebSocketAdapter` directly. Subscribes to `PlcRuntime` dirty observers and `TelemetryBroker::instance()` so every dirty region automatically broadcasts as flat leaf-id JSON delta frames to all connected WebSocket clients.

```as
PlcRuntime@ rt = PlcRuntime("plant.scl");
WebSocketServer@ ws = WebSocketServer(rt);
ws.start("0.0.0.0", 9001);   // listen on port 9001

// WS clients get full digital twin snapshot + dictionary on connect, then live deltas.
ws.broadcast();
ws.broadcast("{\"alert\":\"manual override active\"}");

ws.stop();
```

#### `WebSocketServer` Methods

| Method             | Signature                   | Description                                                                    |
| ------------------ | --------------------------- | ------------------------------------------------------------------------------ |
| Constructor        | `WebSocketServer(rt)`       | Attach to a `PlcRuntime`                                                       |
| `start`            | `start(ip, port = 9001)`    | Start WebSocket server and subscribe to runtime dirty observers                |
| `stop`             | `stop()`                    | Stop the WebSocket server                                                      |
| `isRunning`        | `isRunning() -> bool`       | Returns `true` if server is active                                             |
| `broadcast`        | `broadcast()`               | Push flat leaf-id delta for dirty DBs/tags, or full twin when clean            |
| `broadcast`        | `broadcast(jsonStr)`        | Push arbitrary JSON payload to all connected WS clients                        |
| `setAutoBroadcast` | `setAutoBroadcast(enable)`  | Enable/disable automatic delta push on `markDirty` (default `true`)            |
| `autoBroadcast`    | `autoBroadcast() -> bool`   | Query whether auto-broadcast is enabled                                        |
| `loadPolicy`       | `loadPolicy(path)`          | Load gateway-compatible security policy script                                 |
| `setTls`           | `setTls(certPath, keyPath)` | Enable WSS using PEM certificate chain and private key (call before `start()`) |
| `clearTls`         | `clearTls()`                | Clear TLS configuration when stopped                                           |
| `isTlsEnabled`     | `isTlsEnabled() -> bool`    | Returns `true` if TLS cert and key are configured                              |

---

### Outbound HTTP/HTTPS Client (`HttpClient` & `HttpResponse`)

Wraps OpenSSL-enabled `cpp-httplib` for outbound REST calls, webhooks, and health probes directly from AngelScript:

```as
HttpClient@ api = HttpClient("https://ingest.example.com");
api.setBearer(getEnv("API_TOKEN"));
api.setTimeout(5000);
api.setCaCert("./certs/ca.pem");

HttpResponse@ res = api.post("/v1/events", "{\"event\":\"trip\"}");
if (!res.ok()) {
    print("HTTP failure status=" + res.status() + " err=" + res.error());
} else {
    print("Server replied: " + res.body() + " reqId=" + res.header("X-Request-Id"));
}
```

### SGRN Datastore Sync (`DatastoreClient`)

Wraps `sgrn::datastore::client::DatastoreClient` & `StorageClient` for authenticated cloud storage uploads, downloads, Drive listing, and automatic `<dir>/unsynced/` -> `<dir>/synced/` WAL draining:

```as
DatastoreClient@ ds = DatastoreClient("https://datastore.example.com", getEnv("DS_PUB"), getEnv("DS_PRIV"));
if (ds.connect()) {
    int count = ds.syncDir("./wal", "/plant-a/wal");
    print("Synced " + count + " WAL segment(s): " + ds.list("/plant-a/wal"));
}
```

### Async Timers (`Timer`, `setInterval`, `setTimeout`)

Schedule background periodic (`setInterval`) or one-shot (`setTimeout`) AngelScript callbacks without busy loops. All timer callbacks on an engine are serialized under a per-engine execution mutex and cleanly stopped before module teardown or exit:

```as
void heartbeat() { print("tick at " + now_ms()); }
Timer@ t = setInterval(heartbeat, 1000);
setTimeout(stopAllTimers, 5500);
sleep(6000);
```

---

### Standalone Micro-Gateway Example

Combine `S7Server`, the unified `Gateway`, and `Persistence` in a single script to turn `s7shell` into a complete, standalone gateway environment:

```as
// Complete standalone Micro-Gateway in s7shell
PlcRuntime@ rt = PlcRuntime("plant.scl");

// 1. Soft PLC server for S7 clients
S7Server@ s7 = S7Server(rt, "0.0.0.0");
s7.start();

// 2. HTTP REST + WebSocket gateway on the same port
Gateway@ gateway = Gateway(rt);
gateway.start("0.0.0.0", 8080);

// 3. WAL Recorder
Persistence@ pers = Persistence(rt, "./wal/");
pers.start();

print("[MicroGateway] Running S7:102, HTTP:8080, WS:8080/ws");
```

---

## REPL Features & Initialization Scripts

- **Auto-print**: Bare object expressions auto-call `toJson()` (pretty-printed via `prettyJson()` for `DataBlock`, `TagTable`, `S7PathBatch`), `toString()` (`HexTable`, `DTL`, `FieldProxy`), `info()` (`S7Diagnostics`), or `print()` (other objects); primitives print as-is.
- **`auto` handle rewrite**: Top-level REPL declarations like `auto plc = S7Client(...)` or `auto hex = cast<HexTable>(db)` rewrite `auto` to the concrete handle type (`Type@`).
- **Shell `$VAR` expansion**: `$NAME` / `${NAME}` in any REPL line expands scalar global variables (`string`, `bool`, integer widths, `float`, `double`); `$$` produces a literal `$`.
- **Meta-commands**: Prefix a shell command with `!` (e.g. `!ls`) to run it via the system shell, or type a `.as` file path / `./path` to execute that script.
- **Persistent history**: Readline command history is stored in `~/.s7shell_history`.

### Init Script (`./angelscript.as`)

If you place an `angelscript.as` script in your working directory, it is automatically evaluated on startup. You can define global client instances and helper routines in it:

```as
// angelscript.as
PlcRuntime@ rt = PlcRuntime("plant.scl");
S7Client@ plc = S7Client("192.168.1.10", 0, 1, 102, rt);

void cycle() {
    // some simulation logic
}
```

All variables and functions defined here are available in every REPL session and `runScript()`.

---

## Dynamic `SchemaVM` Types & Script Execution

- **Generated `Db_<Name>` & UDT types**: Loading a schema registers one AngelScript ref type per UDT (`<UdtName>`) and per Data Block (`Db_<Name>`).
  - `Db_<Name>` exposes typed property getters/setters for every field, plus `get()`, `put()`, `put(path, val)`, `lastRequestTime()`, `lastResponseTime()`, `toJson()`, `diff()`, `print()`, `number()`, `name()`, `opIndex(path)`, `hex()`, and `cast<HexTable>`.
  - Bi-directional casts connect `DataBlock@` ↔ `Db_<Name>@` (`cast<Db_Motor>(plc.db(1))`, `cast<DataBlock>(Motor)`) and `FieldProxy@` ↔ `<UdtName>@`.
  - Use `DataBlock@` (`plc.db(n)` / `rt.db(n)` or `cast<DataBlock>(...)`) for `get(bytes)`, `get(offset, size)`, `put(offset, ...)`, `dump()`, `getRetry`/`putRetry`, `getReal`/`getInt`/`getBool`, `lastOpOk`/`lastOpError`, `path()`, `registerSize()`, and `addField()`.
- **Generated `TagTable` properties**: Each tag is exposed as a typed property on `TagTable` (plus a `snake_case` alias when the tag name uses CamelCase). Scalar tags read/write native types; UDT tags expose JSON strings.
- **Script pre-scanner & module behavior (`runScript`)**:
  - Supports `#include "file.as"` and `import "file.as";` (rewritten to `#include`), as well as `"""heredoc"""` string literals and `const string` path variables in `PlcRuntime(...)` / `loadSclSchema(...)` / `loadJsonSchema(...)`.
  - Injects `<Name>`, `db<N>`, and `<var>_<Name>` `Db_<Name>@` globals into the script preamble, and executes `void main()` if defined (otherwise loads globals/functions into module `"main"`).
- **Standard AngelScript add-ons**: Built-in `string`, `array<T>`, and `dictionary` types are registered by default.

---

## Complete Object & Method Reference

### `PlcRuntime`

- **Constructors**: `PlcRuntime()`, `PlcRuntime(string schemaPath)`
- **Schema & Tags**: `loadSclSchema(path)`, `loadJsonSchema(path)`, `loadRegistry(path)`, `registerDb(num, size, name = "")`, `registerUdt(name, size)`, `addUdtField(udtName, name, typeStr, offset, count = 1)`, `defineTag(name, type, addr) -> bool`, `hasDirtyTags() -> bool`, `tagList() -> string`, `tagList(table) -> string`, `tagTables() -> string`, `tagInfo(name) -> string`
- **Data Access & Introspection**: `db(uint16) -> DataBlock@`, `area(int area, uint16 db = 0) -> S7Area@`, `area(string spec) -> S7Area@`, `address(string addr, int size = 0) -> S7Area@`, `set(db, path, valueJson) -> bool`, `get(db, path) -> string`, `getJson(db) -> string`, `setReal(dotted, double) -> bool`, `setBool(dotted, bool) -> bool`, `setInt(dotted, int64) -> bool`, `getReal(dotted) -> string`, `setBit(db, byteOffset, bitIndex, bool) -> bool`, `hasDirty(db) -> bool`, `sync()`, `syncDb(db)`, `dirtySnapshot() -> string`, `DBS()`, `UDTS()`

### `S7Client`

- **Constructors**: `S7Client(ip, rack, slot, port = 102)`, `S7Client(ip, rack, slot, port, schemaPath)`, `S7Client(ip, rack, slot, port, PlcRuntime@)`
- **Connection & Diagnostics**: `runtime() -> PlcRuntime@`, `isConnected() -> bool`, `ping() -> bool`, `disconnect()`, `reconnect()`, `reconnectOk() -> bool`, `reconnectWithRetry(maxAttempts = 3, delayMs = 500) -> bool`, `lastError() -> string`, `lastErrorCode() -> int`, `execTime() -> int`, `lastOpOk() -> bool`, `clearLastError()`, `setConnectionType(int)`, `setPort(uint16)`, `connectionType() -> int`, `port() -> uint16`
- **Schema & Data**: `loadSclSchema(path)`, `loadJsonSchema(path)`, `loadRegistry(path)`, `registerDb(num, size, name = "")`, `registerUdt(name, size)`, `addUdtField(udtName, name, typeStr, offset, count = 1)`, `hasSchema() -> bool`, `hasRegistry() -> bool`, `schema() -> S7SchemaStore@`, `db(uint16) -> DataBlock@`, `db(name) -> DataBlock@`, `area(int area, uint16 db = 0) -> S7Area@`, `area(string spec) -> S7Area@`, `address(string addr, int size = 0) -> S7Area@`, `tags() -> TagTable@`, `tagGet(name) -> string`, `tagGetReal(name) -> double`, `tagGetInt(name) -> int`, `tagGetBool(name) -> bool`, `tagPut(name, string|double|int|bool)`, `read(target) -> string`, `write(target, val)`, `listSymbols(filter) -> string`, `searchSymbols(query) -> string`
- **Facades**: `diagnostics() -> S7Diagnostics@`, `control() -> S7PlcControl@`, `memory() -> S7Memory@`, `blocks() -> S7Blocks@`, `asyncIo() -> S7Async@`, `connection() -> S7Connection@`

### `DataBlock`

- **Fetch / Flush / Dump**: `get() -> DataBlock@`, `get(uint bytes) -> DataBlock@`, `get(uint offset, uint size) -> DataBlock@`, `put()`, `dump() -> HexTable@`, `dump(uint offset, uint size = 0) -> HexTable@`, `hex() -> HexTable@`
- **Raw Writes (Bounds-Checked)**: `put(uint offset, uint64 val)` (big-endian minimal 1–8 bytes), `put(uint offset, const array<uint8> &in bytes)`
- **Symbolic Field Access**: `get(path) -> string`, `getReal(path) -> double`, `getInt(path) -> int`, `getBool(path) -> bool`, `put(path, string|double|int|bool|DTL@)`, `getRetry(path, maxRetries = 3) -> string`, `putRetry(path, string|double|int|bool, maxRetries = 3) -> bool`, `opIndex(path) -> FieldProxy@`, `path(path) -> S7PathBatch@`
- **Status, Schema & Inspection**: `lastOpOk() -> bool`, `lastOpError() -> string`, `lastRequestTime() -> DTL@`, `lastResponseTime() -> DTL@`, `number() -> uint16`, `name() -> string`, `toJson() -> string`, `diff() -> string`, `print()`, `registerSize(uint)`, `addField(name, type, offset, count = 1)`

### `S7Area`

- **Target & I/O**: `address(string addr, int size = 0) -> S7Area@`, `get() -> S7Area@`, `get(uint offset, uint size = 0) -> S7Area@`
- **Overflow-Safe Writes**: `put(uint64 val)`, `put(uint offset, uint64 val)`, `put(const array<uint8> &in bytes)`, `put(uint offset, const array<uint8> &in bytes)` (accepts `0x...`, `0b...`, `0o...`, `0d...` numeric literals or byte arrays; rejects values that overflow fixed targets or area bounds)
- **Views & Status**: `dump() -> HexTable@`, `dump(uint offset, uint size = 0) -> HexTable@`, `hex() -> string`, `toString() -> string`, `lastOpOk() -> bool`, `lastOpError() -> string`

### `FieldProxy`

- **Assignments (`=`)**: `float`, `double`, `int`, `uint`, `int8`, `uint8`, `int16`, `uint16`, `int64`, `uint64`, `bool`, `string`, `DTL@`, `array<int|uint|int64|uint64|float|double|bool|string|dictionary@>@`, `dictionary@`
- **Casts (`opCast` / `opImplCast`)**: `float`, `double`, `int`, `uint`, `int8`, `uint8`, `int16`, `uint16`, `int64`, `uint64`, `bool`, `string`
- **Indexing & Network**: `opIndex(string) -> FieldProxy@`, `opIndex(int) -> FieldProxy@`, `print()`, `get() -> string`, `put()`, `put(string|double|int|bool|DTL@)`, `lastOpOk() -> bool`, `lastOpError() -> string`

### `TagTable`, `S7PathBatch`, `HexTable`, `S7SchemaStore`, `DTL`

- **`TagTable`**: `get()`, `put()`, `get(name) -> string`, `getReal(name) -> double`, `getInt(name) -> int`, `getBool(name) -> bool`, `put(name, string|double|int|bool)`, `getRetry(name, maxRetries = 3) -> string`, `putRetry(name, string|double|int|bool, maxRetries = 3) -> bool`, `path(name) -> S7PathBatch@`, `lastOpOk() -> bool`, `lastOpError() -> string`, `lastRequestTime() -> DTL@`, `lastResponseTime() -> DTL@`
- **`S7PathBatch`**: `read() -> string`, `put()`, `get()`, `toJson() -> string`
- **`HexTable`**: `print()`, `toString() -> string`
- **`S7SchemaStore`**: `print()`
- **`DTL`**: `DTL()`, `opAssign(DTL)`, `toString() -> string`

### `S7Diagnostics`, `S7PlcControl`, `S7Memory`, `S7Blocks`, `S7Connection`, `S7Async`

- **`S7Diagnostics`**: `connectionInfo() -> string`, `lastError() -> int`, `lastErrorText() -> string`, `pduInfo() -> string`, `status() -> string`, `isRunning() -> bool`, `cpuInfo() -> string`, `orderCode() -> string`, `cpInfo() -> string`, `info() -> string`, `diagnosticBuffer(count = 10) -> string`, `szl(id, index) -> string`, `szlList() -> string`, `listBlocks() -> string`, `listBlocksOfType(blockType) -> string`, `blockInfo(blockType, blockNumber) -> string`, `protection() -> string`
- **`S7PlcControl`**: `hotStart()`, `coldStart()`, `stop()`, `clock() -> string`, `setClock(y, m, d, h, min, s)`, `syncClockToSystem()`, `setPassword(pw)`, `clearPassword()`, `copyRamToRom(timeoutMs)`, `compress(timeoutMs)`
- **`S7Memory`**: `readArea(area, db, start, size, wordLen = WL_Byte) -> string`, `writeArea(area, db, start, hex, wordLen = WL_Byte)`, `readAddress(addr, size = 0) -> string`, `writeAddress(addr, hex)`, `readTag(name) -> string`, `writeTag(name, hex)`, `tagInfo(name) -> string`, `decodeTag(name, hex) -> string`, `listTags() -> string`, `readDB/writeDB`, `readMB/writeMB`, `readEB/writeEB`, `readAB/writeAB`, `readTM/writeTM`, `readCT/writeCT`, `saveHexToFile(path, hex) -> bool`, `loadHexFromFile(path) -> string`
- **`S7Blocks`**: `upload(blockType, num, maxSize = 65536) -> string`, `fullUpload(blockType, num, maxSize = 65536) -> string`, `download(num, hex)`, `deleteBlock(blockType, num)`, `dbGet(db, maxSize = 65536) -> string`, `dbFill(db, fillChar)`, `pgBlockInfo(hex) -> string`, `uploadToFile(blockType, num, path, full = true) -> bool`, `downloadFromFile(num, path) -> bool`, `dbGetToFile(db, path) -> bool`
- **`S7Connection`**: `connectWithTsap(ip, local, remote) -> bool`, `useTsap(local, remote)`, `useRackSlot()`, `usesTsap() -> bool`, `localTsap() -> uint16`, `remoteTsap() -> uint16`, `getParamInt(param) -> int`, `setParamInt(param, val)`, `getParamUInt16(param) -> uint16`, `setParamUInt16(param, val)`, `paramSummary() -> string`
- **`S7Async`**: `reset()`, `beginReadArea(area, db, start, size, wordLen = WL_Byte) -> bool`, `beginReadDB(db, start, size) -> bool`, `beginFullUpload(blockType, num, maxSize = 65536) -> bool`, `beginDownload(num, hex) -> bool`, `isDone() -> bool`, `wait(timeoutMs = 5000) -> bool`, `lastOpError() -> int`, `resultHex() -> string`

### Servers, Gateways, Proxy, Persistence, Simulation & Replay

- **`S7Server`**: `S7Server(PlcRuntime@, bindIp, port = 102)`, `start() -> bool`, `stop()`, `isRunning() -> bool`, `clientsCount() -> int`, `getCpuStatus() -> int`
- **`OpcUaServer`** (when built with OPC support): `OpcUaServer(PlcRuntime@, port = 4840)`, `start() -> bool`, `stop()`, `isRunning() -> bool`, `clientsCount() -> int`, `getPort() -> uint16`
- **`Gateway`**: `Gateway(PlcRuntime@)`, `start(ip, port = 8080)`, `stop()`, `isRunning() -> bool`, `broadcast()`, `broadcast(json)`, `setAutoBroadcast(bool)`, `autoBroadcast() -> bool`, `loadPolicy(path)`, `setTls(certPath, keyPath)`, `clearTls()`, `isTlsEnabled() -> bool`
- **`HttpServer`**: `HttpServer(PlcRuntime@)`, `start(ip, port = 8080)`, `stop()`, `isRunning() -> bool`, `loadPolicy(path)`, `setTls(certPath, keyPath)`, `clearTls()`, `isTlsEnabled() -> bool`
- **`WebSocketServer`**: `WebSocketServer(PlcRuntime@)`, `start(ip, port = 9001)`, `stop()`, `isRunning() -> bool`, `broadcast()`, `broadcast(json)`, `setAutoBroadcast(bool)`, `autoBroadcast() -> bool`, `loadPolicy(path)`, `setTls(certPath, keyPath)`, `clearTls()`, `isTlsEnabled() -> bool`
- **`HttpClient`**: `HttpClient(baseUrl)`, `baseUrl() -> string`, `lastError() -> string`, `setHeader(name, value)`, `removeHeader(name)`, `clearHeaders()`, `setBearer(token)`, `setTimeout(timeoutMs)`, `setVerifyTls(bool)`, `setCaCert(caPath)`, `setFollowRedirects(bool)`, `get(path) -> HttpResponse@`, `post(path, body, contentType = "application/json") -> HttpResponse@`, `put(path, body, contentType = "application/json") -> HttpResponse@`, `patch(path, body, contentType = "application/json") -> HttpResponse@`, `del(path, body = "", contentType = "application/json") -> HttpResponse@`
- **`HttpResponse`**: `status() -> int`, `ok() -> bool`, `body() -> string`, `error() -> string`, `hasHeader(name) -> bool`, `header(name) -> string`
- **`DatastoreClient`**: `DatastoreClient(url, publicToken, privateToken)`, `DatastoreClient(url, sessionToken)`, `url() -> string`, `lastError() -> string`, `setUserAuth(email, password)`, `setVerifyTls(bool)`, `setCaCert(caPath)`, `setTimeout(timeoutMs)`, `connect() -> bool`, `isConnected() -> bool`, `disconnect()`, `upload(remotePath, localPath) -> bool`, `uploadText(remotePath, content) -> bool`, `download(remotePath, localPath) -> bool`, `mkdir(remotePath) -> bool`, `list(path = "/") -> string`, `syncDir(localDir, remotePrefix = "/telemetry") -> int`
- **`Timer`**: `funcdef void TimerCallback()`, `Timer(TimerCallback@, intervalMs, repeat = true)`, `start()`, `stop()`, `isRunning() -> bool`, `isRepeating() -> bool`, `intervalMs() -> uint`, `count() -> uint64`
- **`GatewaySync` / `GatewayClient`**: `GatewaySync(PlcRuntime@)` / `GatewayClient(PlcRuntime@)`, `subscribeDb(uint16)`, `unsubscribeDb(uint16)`, `publishOnDirty(bool)`, `useBinary(bool)`, `connect(wsUrl) -> bool`, `sync()`, `disconnect()`, `connected() -> bool`, `lastError() -> string`
- **`GatewayServer`**: `GatewayServer(PlcRuntime@)`, `start(port = 8000) -> bool`, `stop()`, `isRunning() -> bool`, `broadcast()`, `lastError() -> string`
- **`S7ProxySession`**: `S7ProxySession(S7Client@, S7Client@)`, `addMapping(srcDb, dstDb, intervalMs, size = 0)`, `start()`, `stop()`, `running() -> bool`
- **`Persistence`**: `Persistence(PlcRuntime@)`, `Persistence(PlcRuntime@, outDir)`, `configure(outDir)`, `configure(outDir, format, mode)`, `start()`, `flush()`, `stop()`, `isActive() -> bool`, `outDir() -> string`
- **`SimParams` & `SimEngine`**: `SimParams()` (`seed`, `timestep_ms`, `duration_s`, `noise_level`, `fault`), `funcdef void SimTickFn(PlcRuntime@, double, uint64)`, `SimEngine(PlcRuntime@, SimParams@)`, `onTick(SimTickFn@)`, `run()`, `nextNormal() -> double`
- **`WalReplayer`**: `WalReplayer(archivePath)`, `WalReplayer(archivePath, PlcRuntime@)`, `speed(double)`, `speed() -> double`, `run() -> bool`

### Global Functions, Typedefs & Constants

- **Siemens Typedefs**: `BOOL`, `SINT`, `USINT`, `BYTE`, `INT`, `UINT`, `WORD`, `DINT`, `UDINT`, `DWORD`, `LINT`, `ULINT`, `LWORD`, `REAL`, `LREAL`, `TIME`, `LTIME`, `DATE`, `TOD`, `LTOD`
- **Constants**: `Area_DB`, `Area_MK`, `Area_PE`, `Area_PA`, `Area_I`, `Area_Q`, `Area_M`, `Area_TM`, `Area_CT`, `WL_Bit`, `WL_Byte`, `WL_Word`, `WL_DWord`, `Block_OB`, `Block_DB`, `Block_SDB`, `Block_FC`, `Block_SFC`, `Block_FB`, `Block_SFB`, `ConnType_PG`, `ConnType_OP`, `ConnType_BASIC`, `Param_RemotePort`, `Param_PingTimeout`, `Param_SendTimeout`, `Param_RecvTimeout`, `Param_WorkInterval`, `Param_SrcTSap`, `Param_PDURequest`, `Param_BSendTimeout`, `Param_BRecvTimeout`
- **Globals**: `print(...)`, `prettyJson(json)`, `sleep(ms)`, `rand()`, `clear()`, `timing(bool)`, `help()`, `getEnv(name)`, `setInterval(cb, intervalMs) -> Timer@`, `setTimeout(cb, delayMs) -> Timer@`, `clearTimer(timer)`, `stopAllTimers()`, harness (`funcdef bool CondFn()`, `funcdef void TestFn()`, `assert(cond[, msg])`, `assertTrue`, `assertFalse`, `assertEq`, `assertNear`, `fail([msg])`, `exit(code = 0)`, `waitUntil(CondFn@, timeoutMs = 5000, pollMs = 20) -> bool`, `waitForShutdown()`, `runTest(name, TestFn@) -> bool`, `args()`, `argCount()`, `arg(idx)`), `get_dtl_now()`, `dtl()`, `dtl(iso)`, `now_ms()`, `now_time()`, `now_tod()`, `formatTime(ms)`, `formatDate(days)`, `formatTOD(ms)`, `dtlToTimeMs(ts)`, `dtlToTodMs(ts)`, `setPlcTime(...)`, `advancePlcTime(ms)`, `resetPlcTime()`, math (`sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `sqrt`, `pow`, `exp`, `log`, `log10`, `floor`, `ceil`, `abs`), filesystem (`writeFile`, `appendFile`, `readFile`, `readFileStr`, `exists`, `isfile`, `isdir`, `mkdir`, `remove`, `remove_all`, `abs`, `absStr`, `pwd`, `pwdStr`, `cd`, `ls`, `lsStr`)
