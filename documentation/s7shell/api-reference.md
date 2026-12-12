# `s7shell` Complete Object & Method Reference

Complete AngelScript API reference matching [`registration.cpp`](../../sgrn/lib/s7shell/src/bindings/registration.cpp) and [`AsApiEmitter.cpp`](../../sgrn/lib/scl/src/AsApiEmitter.cpp). Run `s7shell emit-as` to generate an up-to-date `s7shell_api.as` declaration header.

---

## CLI Usage

```text
s7shell [ip] [-r rack] [-s slot] [-p port] [--schema path] [-e expr] [script.as...] [-- scriptArgs...]
```

- `s7shell --help` — Prints the embedded Markdown guide (`sgrn/lib/s7shell/README.md`).
- `s7shell --man` — Prints the ANSI terminal quick-reference (`print.cpp`).
- `s7shell -e '<code>'` — Evaluates an inline AngelScript snippet / `main()` with pre-scan and real exit codes.
- `s7shell emit-as [-s schema.scl] [-o dir]` — Emits AngelScript linter headers (`s7shell_api.as` + schema types).
- `s7shell simulate | record | sync | proxy ...` — Headless CLI subcommands for scripted/CI automation.

---

## Virtual Runtime & Connection Types

### `PlcRuntime`

- Constructors: `PlcRuntime()`, `PlcRuntime(string schemaPathOrInlineScl)`
- Schema & Tags: `loadSclSchema(pathOrScl)`, `loadJsonSchema(path)`, `loadRegistry(path)`, `registerDb(num, size, name = "")`, `registerUdt(name, size)`, `addUdtField(udtName, name, typeStr, offset, count = 1)`, `defineTag(name, type, addr) -> bool`, `hasDirtyTags() -> bool`, `tagList() -> string`, `tagList(table) -> string`, `tagTables() -> string`, `tagInfo(name) -> string`
- Access & Sync: `db(uint16) -> DataBlock@`, `area(int area, uint16 db = 0) -> S7Area@`, `area(string spec) -> S7Area@`, `address(string addr, int size = 0) -> S7Area@`, `hasDirty(uint16 db) -> bool`, `sync()`, `syncDb(uint16 db)`, `dirtySnapshot() -> string`
- Field I/O: `set(db, path, value) -> bool`, `get(db, path) -> string`, `getJson(db) -> string`, `setReal(dotted, val) -> bool`, `setBool(dotted, val) -> bool`, `setInt(dotted, val) -> bool`, `getReal(dotted) -> string`, `setBit(db, byteOffset, bitIndex, val) -> bool`
- Introspection: `DBS()`, `UDTS()`, plus dynamically registered `<DbName>` typed properties.

### `S7Client`

- Constructors: `S7Client(ip, rack, slot, port = 102)`, `S7Client(ip, rack, slot, port, schemaPathOrScl)`, `S7Client(ip, rack, slot, port, PlcRuntime@)`
- Connection: `runtime() -> PlcRuntime@`, `disconnect()`, `isConnected() -> bool`, `reconnect()`, `reconnectOk() -> bool`, `reconnectWithRetry(maxAttempts = 3, delayMs = 500) -> bool`, `ping() -> bool`, `setConnectionType(type)`, `connectionType() -> int`, `setPort(uint16)`, `port() -> uint16`
- Diagnostics & Status: `lastError() -> string`, `lastErrorCode() -> int`, `execTime() -> int`, `lastOpOk() -> bool`, `clearLastError()`
- Schema & Data: `loadSclSchema(pathOrScl)`, `loadJsonSchema(path)`, `loadRegistry(path)`, `registerDb(...)`, `registerUdt(...)`, `addUdtField(...)`, `hasSchema() -> bool`, `hasRegistry() -> bool`, `schema() -> S7SchemaStore@`, `db(uint16|string) -> DataBlock@`, `area(int area, uint16 db = 0) -> S7Area@`, `area(string spec) -> S7Area@`, `address(string addr, int size = 0) -> S7Area@`, `tags() -> TagTable@`, `tagGet(...)`, `tagGetReal(...)`, `tagGetInt(...)`, `tagGetBool(...)`, `tagPut(...)`, `read(target) -> string`, `write(target, val)`, `listSymbols(filter) -> string`, `searchSymbols(query) -> string`
- Facades: `diagnostics() -> S7Diagnostics@`, `control() -> S7PlcControl@`, `memory() -> S7Memory@`, `blocks() -> S7Blocks@`, `asyncIo() -> S7Async@`, `connection() -> S7Connection@`

### `DataBlock`

- Network & Sync: `get() -> DataBlock@`, `get(offset, size = 0) -> HexTable@`, `put()`, `put(path, val)`, `put(offset, uint64 val)`, `put(offset, array<uint8>@ bytes)`, `put(path, val, maxAttempts, delayMs = 500) -> bool`, `getWithRetry(maxAttempts = 3, delayMs = 500) -> bool`, `push() -> bool`
- Low-Level & Hex: `writeBit(byteOffset, bitIndex, val)`, `dump() -> HexTable@`, `dump(offset, size = 0) -> HexTable@`, `hex() -> string`, `toJson() -> string`, `path(name) -> S7PathBatch@`, `field(name) -> FieldProxy@`
- Scalar Shortcuts: `val(path) -> string`, `getReal(path) -> double`, `getInt(path) -> int`, `getBool(path) -> bool`, `set(path, double|int|bool|string)`
- Diagnostics: `dbNumber() -> uint16`, `lastOpOk() -> bool`, `lastOpError() -> string`, `lastRequestTime() -> string`, `lastResponseTime() -> string`

### `S7Area`

- Fluent Area & Address Views: `address(addr, size = 0) -> S7Area@`, `get() -> S7Area@`, `get(offset, size = 0) -> S7Area@`
- Overflow-Safe Writes: `put(uint64 val)`, `put(offset, uint64 val)`, `put(array<uint8>@ bytes)`, `put(offset, array<uint8>@ bytes)`
- Inspection: `dump() -> HexTable@`, `dump(offset, size = 0) -> HexTable@`, `hex() -> string`, `toString() -> string`, `lastOpOk() -> bool`, `lastOpError() -> string`

### `FieldProxy`, `TagTable`, `S7PathBatch`, `HexTable`, `S7SchemaStore`, `DTL`

- **`FieldProxy`**: `get() -> string`, `set(string|double|int|bool)`, `toString() -> string`
- **`TagTable`**: `get() -> TagTable@`, `get(name) -> string`, `getReal(name) -> double`, `getInt(name) -> int`, `getBool(name) -> bool`, `put()`, `put(name, string|double|int|bool)`, retry variants, `path(name) -> S7PathBatch@`, `toJson() -> string`, diagnostics methods
- **`S7PathBatch`**: `path(name) -> S7PathBatch@`, `put(path, string|double|int|bool)`, `get(path) -> string`, `read() -> S7PathBatch@`, `toJson() -> string`
- **`HexTable`**: `print()`, `toString() -> string`
- **`S7SchemaStore`**: `listSymbols(filter = "") -> string`, `searchSymbols(query) -> string`, `dbCount() -> uint`, `udtCount() -> uint`
- **`DTL`**: `toString() -> string`, assignment

---

## Diagnostics, PLC Control, Memory, Blocks, Connection & Async S7

- **`S7Diagnostics`**: `connectionInfo()`, `status()`, `info()`, `cpuInfo()`, `pduInfo()`, `isRunning() -> bool`, `orderCode()`, `cpInfo()`, `protection()`, `lastError() -> int`, `lastErrorText()`, `diagnosticBuffer()`, `szl(id, index = 0)`, `szlList()`, `listBlocks()`, `listBlocksOfType(blockType)`, `blockInfo(blockType, num)`
- **`S7PlcControl`**: `hotStart() -> bool`, `coldStart() -> bool`, `stop() -> bool`, `clock() -> string`, `setClock(...) -> bool`, `syncClockToSystem() -> bool`, `setPassword(pw) -> bool`, `clearPassword() -> bool`, `copyRamToRom(timeoutMs = 3000) -> bool`, `compress(timeoutMs = 3000) -> bool`
- **`S7Memory`**: `readArea` / `writeArea`, `readAddress` / `writeAddress`, `readTag` / `writeTag`, `tagInfo`, `decodeTag`, `listTags`, `readDB` / `writeDB`, `readMB` / `writeMB`, `readEB` / `writeEB`, `readAB` / `writeAB`, `readTM` / `writeTM`, `readCT` / `writeCT`, `saveHexToFile` / `loadHexFromFile`
- **`S7Blocks`**: `upload` / `fullUpload` / `download` / `deleteBlock` / `dbGet` / `dbFill` / `pgBlockInfo` / `uploadToFile` / `downloadFromFile` / `dbGetToFile`
- **`S7Connection`**: `connectWithTsap` / `useTsap` / `useRackSlot` / `usesTsap` / `localTsap` / `remoteTsap` / `getParamInt` / `setParamInt` / `getParamUInt16` / `setParamUInt16` / `paramSummary`
- **`S7Async`**: `reset()`, `beginReadArea`, `beginReadDB`, `beginFullUpload`, `beginDownload`, `isDone()`, `wait(timeoutMs = 5000)`, `lastOpError()`, `resultHex()`

---

## Northbound Servers, Gateways, Proxy, HTTP, Datastore, Timers & Simulation

- **`S7Server`**: `S7Server(PlcRuntime@, bindIp, port = 102)`, `start() -> bool`, `stop()`, `isRunning() -> bool`, `clientsCount() -> int`, `getCpuStatus() -> int`
- **`OpcUaServer`** _(when built with OPC)_: `OpcUaServer(PlcRuntime@, port = 4840)`, `start() -> bool`, `stop()`, `isRunning() -> bool`, `clientsCount() -> int`, `getPort() -> uint16`
- **`Gateway`**: `Gateway(PlcRuntime@)`, `start(ip, port = 8080)`, `stop()`, `isRunning() -> bool`, `broadcast()`, `broadcast(json)`, `setAutoBroadcast(bool)`, `autoBroadcast() -> bool`, `loadPolicy(path)`, `setTls(certPath, keyPath)`, `clearTls()`, `isTlsEnabled() -> bool`
- **`HttpServer`**: `HttpServer(PlcRuntime@)`, `start(ip, port = 8080)`, `stop()`, `isRunning() -> bool`, `loadPolicy(path)`, `setTls(certPath, keyPath)`, `clearTls()`, `isTlsEnabled() -> bool`
- **`WebSocketServer`**: `WebSocketServer(PlcRuntime@)`, `start(ip, port = 9001)`, `stop()`, `isRunning() -> bool`, `broadcast()`, `broadcast(json)`, `setAutoBroadcast(bool)`, `autoBroadcast() -> bool`, `loadPolicy(path)`, `setTls(certPath, keyPath)`, `clearTls()`, `isTlsEnabled() -> bool`
- **`HttpClient`**: `HttpClient(baseUrl)`, `baseUrl() -> string`, `lastError() -> string`, `setHeader(name, value)`, `removeHeader(name)`, `clearHeaders()`, `setBearer(token)`, `setTimeout(timeoutMs)`, `setVerifyTls(bool)`, `setCaCert(caPath)`, `setFollowRedirects(bool)`, `get(path) -> HttpResponse@`, `post(path, body, contentType = "application/json") -> HttpResponse@`, `put(...) -> HttpResponse@`, `patch(...) -> HttpResponse@`, `del(path, body = "", contentType = "application/json") -> HttpResponse@`
- **`HttpResponse`**: `status() -> int`, `ok() -> bool`, `body() -> string`, `error() -> string`, `hasHeader(name) -> bool`, `header(name) -> string`
- **`DatastoreClient`**: `DatastoreClient(url, publicToken, privateToken)`, `DatastoreClient(url, sessionToken)`, `url() -> string`, `lastError() -> string`, `setUserAuth(email, password)`, `setVerifyTls(bool)`, `setCaCert(caPath)`, `setTimeout(timeoutMs)`, `connect() -> bool`, `isConnected() -> bool`, `disconnect()`, `upload(remotePath, localPath) -> bool`, `uploadText(remotePath, content) -> bool`, `download(remotePath, localPath) -> bool`, `mkdir(remotePath) -> bool`, `list(path = "/") -> string`, `syncDir(localDir, remotePrefix = "/telemetry") -> int`
- **`Timer`**: `funcdef void TimerCallback()`, `Timer(TimerCallback@, intervalMs, repeat = true)`, `start()`, `stop()`, `isRunning() -> bool`, `isRepeating() -> bool`, `intervalMs() -> uint`, `count() -> uint64`
- **`GatewaySync` / `GatewayClient`**: `subscribeDb(uint16)`, `unsubscribeDb(uint16)`, `publishOnDirty(bool)`, `useBinary(bool)`, `connect(wsUrl) -> bool`, `sync()`, `disconnect()`, `connected() -> bool`, `lastError() -> string`
- **`GatewayServer`**: `GatewayServer(PlcRuntime@)`, `start(port = 8000) -> bool`, `stop()`, `isRunning() -> bool`, `broadcast()`, `lastError() -> string`
- **`S7ProxySession`**: `S7ProxySession(S7Client@, S7Client@)`, `addMapping(srcDb, dstDb, intervalMs, size = 0)`, `start()`, `stop()`, `running() -> bool`
- **`Persistence`**: `Persistence(PlcRuntime@[, outDir])`, `configure(outDir[, format, mode])`, `start()`, `flush()`, `stop()`, `isActive() -> bool`, `outDir() -> string`
- **`SimParams` & `SimEngine`**: `SimParams()` (`seed`, `timestep_ms`, `duration_s`, `noise_level`, `fault`), `funcdef void SimTickFn(PlcRuntime@, double, uint64)`, `SimEngine(PlcRuntime@, SimParams@)`, `onTick(SimTickFn@)`, `run()`, `nextNormal() -> double`
- **`WalReplayer`**: `WalReplayer(archivePath[, PlcRuntime@])`, `speed(double)`, `speed() -> double`, `run() -> bool`

---

## Global Functions, Typedefs & Constants

- **Siemens Typedefs**: `BOOL`, `SINT`, `USINT`, `BYTE`, `INT`, `UINT`, `WORD`, `DINT`, `UDINT`, `DWORD`, `LINT`, `ULINT`, `LWORD`, `REAL`, `LREAL`, `TIME`, `LTIME`, `DATE`, `TOD`, `LTOD`
- **Area / WordLen / Block / Param Constants**: `Area_DB`, `Area_MK`, `Area_PE`, `Area_PA`, `Area_I`, `Area_Q`, `Area_M`, `Area_TM`, `Area_CT`, `WL_Bit`, `WL_Byte`, `WL_Word`, `WL_DWord`, `Block_OB`, `Block_DB`, `Block_SDB`, `Block_FC`, `Block_SFC`, `Block_FB`, `Block_SFB`, `ConnType_PG`, `ConnType_OP`, `ConnType_BASIC`, `Param_RemotePort`, `Param_PingTimeout`, `Param_SendTimeout`, `Param_RecvTimeout`, `Param_WorkInterval`, `Param_SrcTSap`, `Param_PDURequest`, `Param_BSendTimeout`, `Param_BRecvTimeout`
- **Timers**: `setInterval(cb, intervalMs) -> Timer@`, `setTimeout(cb, delayMs) -> Timer@`, `clearTimer(timer)`, `stopAllTimers()`
- **Harness & Assertions**: `funcdef bool CondFn()`, `funcdef void TestFn()`, `assert(cond[, msg])`, `assertTrue(cond[, msg])`, `assertFalse(cond[, msg])`, `assertEq(actual, expected[, msg])` (`int64`, `uint64`, `string`, `bool`), `assertNear(actual, expected, eps = 0.0001[, msg])`, `fail([msg])`, `exit(code = 0)`, `waitUntil(CondFn@, timeoutMs = 5000, pollMs = 20) -> bool`, `waitForShutdown()`, `runTest(name, TestFn@) -> bool`, `args() -> array<string>@`, `argCount() -> uint`, `arg(idx) -> string`
- **Utilities & Time**: `print(...)`, `prettyJson(json)`, `sleep(ms)`, `rand()`, `clear()`, `timing(bool)`, `help()`, `getEnv(name)`, `get_dtl_now()`, `dtl()`, `dtl(iso)`, `now_ms()`, `now_time()`, `now_tod()`, `formatTime(ms)`, `formatDate(days)`, `formatTOD(ms)`, `dtlToTimeMs(ts)`, `dtlToTodMs(ts)`, `setPlcTime(...)`, `advancePlcTime(ms)`, `resetPlcTime()`
- **Math (`float` & `double`)**: `sin`, `cos`, `tan`, `asin`, `acos`, `atan`, `atan2`, `sqrt`, `pow`, `exp`, `log`, `log10`, `floor`, `ceil`, `abs`
- **Filesystem**: `writeFile`, `appendFile`, `readFile`, `readFileStr`, `exists`, `isfile`, `isdir`, `mkdir`, `remove`, `remove_all`, `abs`, `absStr`, `pwd`, `pwdStr`, `cd`, `ls`, `lsStr`
