# s7shell

Interactive S7 shell and script runner: the soft-PLC runtime console.
Implements the REPL, script execution and `emit-as` tooling; the virtual-PLC
runtime itself lives in `sgrn_plcsim`, the script bindings in `sgrn_s7shell`.

## Role

- **Interactive**: `s7shell` drops into a REPL (`shell.run()`).
- **Scripts**: `s7shell script.as` or `s7shell run script.as` executes
  AngelScript files in order (`runScript`/`runScripts`).
- **Schema**: `-s/--schema` loads an SCL schema file or directory,
  optionally emitting a JSON registry to `-o/--output-dir`.
- **Linter tooling**: `s7shell emit-as|emit-angelscript|dump-as-api|as`
  delegates to `cmd_emit_as` (declaration-only AngelScript headers).
- `-h/--help` prints CLI usage plus the full embedded markdown reference
  (`sgrn/lib/s7shell/README.md`).
- `-m/--man` prints the terminal-formatted user manual and API summary via the shell.

## Usage

```text
s7shell [run] <script.as>... [-s SCHEMA] [-o OUTDIR]
s7shell emit-as [...]        # AngelScript declaration headers
s7shell --help               # CLI usage + embedded markdown reference
s7shell --man                # terminal-formatted manual
```

```bash
s7shell -s schema.scl sim.as
```

Errors print to stderr with a non-zero exit.

## Use cases

- **Interactive PLC exploration**: connect to a real PLC and browse/read/write
  live values from the REPL instead of TIA Portal watch tables.
- **Edge control loops**: `void cycle() { ... }` scripts running against a
  live or virtual PLC (see Init Script below).
- **Simulation harness for integration tests**: the repo's own TS/Python
  suites spawn `s7shell simulation.as` as the process under test
  (`sgrn/lib/s7shell/simulations/` holds ready-made sims).
- **Synthetic data generation**: scripts using `SimEngine` and `Persistence`
  (such as `simulations/generate_dataset.as` and `simulations/simulation.as`)
  produce telemetry archives for the dataset/ML pipeline without PLC hardware.
- **WAL replay and forensics**: `WalReplayer` in scripts (or the `sgrn_replay`
  tool) re-drives recorded archives; `print`/schema commands inspect them.
- **Offline schema work**: load SCL schemas, emit JSON registries and
  AngelScript declaration headers without connecting anywhere.
- **Commissioning and diagnostics**: CPU info, protection, SZL lists, block
  lists, diagnostic buffers, PLC clock sync, hot/cold start and stop.

## Script API surface

AngelScript API available in the REPL, `runScript()` and `./angelscript.as`
(the `./angelscript.as` init script's globals are visible everywhere).
`s7shell --man` prints the terminal reference (`s7shell --help` embeds the full
markdown reference); the areas below mirror `showHelp()`:

- **Siemens types**: `BOOL/SINT/USINT/BYTE/INT/UINT/WORD/DINT/UDINT/DWORD/
LINT/ULINT/LWORD/REAL/LREAL/TIME/LTIME/DATE/TOD/LTOD`.
- **Virtual PLC runtime**: `PlcRuntime@ rt = PlcRuntime()` (empty),
  `PlcRuntime("plant.scl")` (schema on creation);
  `rt.loadSclSchema/JsonSchema/Registry`, `registerDb/registerUdt/addUdtField`,
  `rt.db(n)`, `rt.area(...)`, `rt.address(...)`, `rt.set/get(db, "field.path")`, `getJson`, `setBit`,
  `setReal/setBool/setInt/getReal`, `hasDirty`, `sync/syncDb/dirtySnapshot`,
  `defineTag/tagList/tagTables/tagInfo/hasDirtyTags`, `DBS/UDTS`.
  In `runScript()`, single-line `PlcRuntime("...")` and `loadSclSchema` calls
  are pre-scanned to auto-inject `Db_<Name>@` handles (`rt.PrimaryCoolant`, etc.);
  in the interactive REPL, call `loadSclSchema` (or `-s`) to inject them.
- **S7Server & OpcUaServer** (virtual PLC endpoints):
  `S7Server(rt, bindIp[, port = 102])` and `OpcUaServer(rt[, port = 4840])`
  (when built with OPC support); `start/stop/isRunning/clientsCount`,
  `getCpuStatus` (`S7Server`), `getPort` (`OpcUaServer`). Pattern: runtime →
  server → `S7Client("127.0.0.1", 0, 1, 102, rt)` loopback.
- **S7Client** (PLC connection): `S7Client(ip, rack, slot[, port = 102[, schemaPath|rt]])`;
  `connect/disconnect/reconnect/reconnectOk/reconnectWithRetry/ping`,
  `runtime()`, `loadSclSchema/JsonSchema/Registry`,
  `registerDb/registerUdt/addUdtField`, `hasSchema/hasRegistry`,
  `read(address)/write(address, val)`, `listSymbols/searchSymbols`,
  `db(42)/db("name")`, `area("I"|Area_PE[, db])/address(addr[, size])`,
  `tags()`, `tagGet*/tagPut*`, `connection()`, `schema()`,
  `diagnostics()`, `control()`, `memory()`, `blocks()`, `asyncIo()`,
  `lastOpOk/lastError/lastErrorCode/clearLastError/execTime`,
  `setConnectionType/setPort/connectionType/port`.
- **DataBlock & S7Area**: `get/get(bytes)/get(offset, size)/put`, `put(offset, uint64|array<uint8>)`,
  `dump([offset, size])` (`HexTable@` hex view), `get(path)/put(path, val)`,
  `getReal/getInt/getBool`, `getRetry/putRetry`, `lastOpOk/lastOpError`,
  `lastRequestTime/lastResponseTime`, `db["field.path"]` (`FieldProxy@`),
  `db.path(...)` (`S7PathBatch@`), `toJson/diff/number/name/print`,
  `registerSize/addField` (manual authoring), `hex()` / `cast<HexTable>(db)`;
  `S7Area` (`address/get/put(uint64|array<uint8>)/dump/hex/lastOpOk/lastOpError`)
  enforces overflow/bounds safety and works both online and offline.
- **TagTable**: `get/getReal/getInt/getBool`, `put` (immediate),
  bulk `get()/put()`, retry variants, `lastOpOk/lastOpError`,
  `lastRequestTime/lastResponseTime`, `path(name)`.
- **S7PathBatch** (scoped read handle): `db.path("f")`,
  `put/get/read/toJson`.
- **S7Connection** (low-level tuning): `connectWithTsap/useTsap/
useRackSlot`, `usesTsap/localTsap/remoteTsap`, `get/setParamInt/UInt16`,
  `paramSummary`; `ConnType_PG/OP/BASIC`, `Param_*` constants.
- **Diagnostics**: `client.diagnostics()` → `connectionInfo/status/info/
cpuInfo/pduInfo/isRunning/orderCode/cpInfo/protection/lastError/
lastErrorText/diagnosticBuffer/szl/szlList/listBlocks/listBlocksOfType/blockInfo`.
- **PLC control**: `client.control()` → `hotStart/coldStart/stop/clock/
setClock/syncClockToSystem/setPassword/clearPassword/copyRamToRom/
compress`.
- **Low-level memory**: `client.memory()` → `readArea/writeArea`,
  `readAddress/writeAddress` (e.g. `"DB1.DBX0.0"`), `readTag/writeTag/
tagInfo/decodeTag/listTags`, `readDB/writeDB`, `readMB/writeMB` (merkers),
  `readEB/writeEB` (inputs), `readAB/writeAB` (outputs), `readTM/writeTM`,
  `readCT/writeCT`, `saveHexToFile/loadHexFromFile`; areas `Area_DB/MK/PE/
PA/TM/CT`, word lengths `WL_Bit/Byte/Word/DWord`.
- **PG blocks & Async I/O**: `client.blocks()` (`upload/fullUpload/download/
deleteBlock/dbGet/dbFill/pgBlockInfo/uploadToFile/downloadFromFile/dbGetToFile`,
  `Block_*` constants); `client.asyncIo()` (`reset/beginReadArea/beginReadDB/
beginFullUpload/beginDownload/isDone/wait/lastOpError/resultHex`).
- **Persistence, Simulation & Replay**: `Persistence(rt[, outDir])`,
  `SimParams` + `SimEngine(rt, params)` (`onTick/run/nextNormal`),
  `WalReplayer(path[, rt])` (`speed/run`).
- **Time, Math, Filesystem & Utilities**: `dtl()/get_dtl_now()/now_ms()/
now_time()/now_tod()/formatTime/formatDate/formatTOD/dtlToTimeMs/dtlToTodMs/
setPlcTime/advancePlcTime/resetPlcTime`; `sin/cos/tan/asin/acos/atan/atan2/
sqrt/pow/exp/log/log10/floor/ceil/abs`; `writeFile/appendFile/readFile*/
exists/isfile/isdir/mkdir/remove*/abs*/pwd*/cd/ls*`; `print/prettyJson/
getEnv/rand/sleep/clear/timing/help`.
- **Gateway sync, servers & proxy**: `S7ProxySession(src, hub)` with
  `addMapping/start/stop/running`; `GatewaySync(runtime)` / `GatewayClient(runtime)`
  with `subscribeDb/unsubscribeDb/publishOnDirty/useBinary/connect/sync/
  disconnect/connected/lastError`; `GatewayServer(runtime)`; `Gateway(runtime)`,
  `HttpServer(runtime)`, `WebSocketServer(runtime)` (each supporting
  `setTls(cert, key)` / `clearTls()` / `isTlsEnabled()` for HTTPS/WSS).
- **Outbound HTTP, Cloud Datastore & Async Timers**:
  `HttpClient(baseUrl)` / `HttpResponse` (`get/post/put/patch/del`, bearer/headers,
  timeout, TLS CA/verify); `DatastoreClient` (`connect`, `upload`, `uploadText`,
  `download`, `mkdir`, `list`, `syncDir` for `<dir>/unsynced/` -> `synced/`);
  `Timer` (`setInterval/setTimeout/clearTimer/stopAllTimers` with `TimerCallback`).
- **REPL conveniences**: bare expressions auto-print (`toJson` for
  DataBlock/TagTable/S7PathBatch, `toString` for HexTable/DTL/FieldProxy,
  `info()` for diagnostics, `print()` otherwise); primitives print as-is;
  `auto` handle rewrites, `$NAME` scalar expansion, `!cmd` shell escape.
- **Init script** (`./angelscript.as`, loaded at startup): define shared
  globals/helpers (e.g. a connected `S7Client@ plc` plus `void cycle()`)
  visible in every REPL line and `runScript()`.

## Dependencies

Links `sgrn_core`, `sgrn_s7shell`, `sgrn_utils`, and `cxxopts`.
