#include <sgrn/s7shell/S7Shell.hpp>
#include <sgrn/utils/compression.hpp>
#include <sgrn/utils/json-dom.hpp>
#include <doc_assets.hpp>
#include <string>
#include <string_view>

#include <fmt/color.h>
#include <fmt/format.h>
#include <sgrn/s7shell/SchemaVM.hpp>
#include <sgrn/s7shell/bindings/registration.hpp>
#include <sgrn/scl/schema/PlcSchemaStore.hpp>
#include <sgrn/utils/filesystem.hpp>
#include <sgrn/utils/strings.hpp>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#ifndef _WIN32
#include <readline/readline.h>
#endif
#include <regex>
#include <scriptbuilder/scriptbuilder.h>
#include <scripthelper/scripthelper.h>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace sgrn::s7shell::shell
{

void S7Shell::printHelp() const {
    showHelp();
}

std::string S7Shell::getPrompt() const {
    return "s7> ";
}

// ─────────────────────────────────────────────────────────────────────────────
// Auto-print for REPL.
//
// Probe order: toJson() (pretty) → toString() → info() → print()
// Uses simple flat-call syntax (no outer block) to avoid the `{}` collision
// with AngelScript compound-statement braces.
// ─────────────────────────────────────────────────────────────────────────────

bool tryAutoPrint(asIScriptEngine* tp_engine, asIScriptModule* tp_mod, asIScriptContext* tp_ctx, const std::string& t_expr) {
    // Each probe: PLACEHOLDER is replaced with the expression.
    // toJson result is routed through prettyJson() before printing.
    static const std::pair<const char*, const char*> k_probes[] = {
        {"toJson", "print(prettyJson((PLACEHOLDER).toJson()) + \"\\n\");"},
        {"toString", "print((PLACEHOLDER).toString() + \"\\n\");"},
        {"info", "print((PLACEHOLDER).info());"},
        {"print", "(PLACEHOLDER).print();"},
        {"direct", "print(\"\" + (PLACEHOLDER) + \"\\n\");"}, // primitives: int/float/bool/etc.
    };
    for (auto& [label, tpl] : k_probes) {
        std::string stmt = std::string(tpl);
        const std::string ph = "PLACEHOLDER";
        stmt.replace(stmt.find(ph), ph.size(), t_expr);

        sgrn::scripting::g_suppress_errors = true;
        int r = ExecuteString(tp_engine, stmt.c_str(), tp_mod, tp_ctx);
        sgrn::scripting::g_suppress_errors = false;

        if (r == asEXECUTION_FINISHED)
            return true;

        if (r == asEXECUTION_EXCEPTION) {
            fmt::print(stderr, fg(fmt::color::red), "Exception: {}\n", tp_ctx->GetExceptionString());
            return true;
        }
        // Compilation error → try next probe
    }
    return false;
}

static constexpr std::string_view kHelpText =
    "\033[1;36mSiemens Types:\033[0m\n"
    "  BOOL, SINT, USINT, BYTE, INT, UINT, WORD, DINT, UDINT, DWORD\n"
    "  LINT, ULINT, LWORD, REAL, LREAL\n"
    "  TIME (ms), LTIME (ns), DATE (days), TOD (ms), LTOD (ns)\n\n"

    "\033[1;36mVirtual PLC Runtime:\033[0m\n"
    "  PlcRuntime@ rt = PlcRuntime()                       // empty, load schema later\n"
    "  PlcRuntime@ rt = PlcRuntime(\"plant.scl\")            // load SCL schema on creation\n"
    "  rt.loadSclSchema(path) / rt.loadJsonSchema(path) / rt.loadRegistry(path)\n"
    "  rt.registerDb(num, size, name = \"\")  /  rt.registerUdt(name, size)\n"
    "  rt.addUdtField(udtName, fieldName, typeStr, offset, count = 1)\n"
    "  DataBlock@ db = rt.db(db)                           // loopback DataBlock@ handle\n"
    "  S7Area@ a = rt.area(\"I\") / rt.area(Area_PE) / rt.address(\"IB0\", 12)\n"
    "  rt.set(db, \"field.path\", \"value_json\")              // write field by symbolic path\n"
    "  rt.get(db, \"field.path\")                            // read field \u2192 JSON string\n"
    "  rt.getJson(db)                                      // dump full DB as JSON\n"
    "  rt.setBit(db, byte_offset, bit, bool)               // raw bit write\n"
    "  rt.setReal(\"Db.Field\", val) / rt.setBool(...) / rt.setInt(...) / rt.getReal(\"Db.Field\")\n"
    "  rt.hasDirty(db)                                     // check if any dirty regions\n"
    "  rt.sync() / rt.syncDb(db)                           // re-fire dirty observers (dual-mode)\n"
    "  rt.dirtySnapshot()                                  // delta JSON for dirty DBs (\"{}\" when clean)\n"
    "  rt.DBS() / rt.UDTS()                                // print schema DB / UDT layout tables\n"
    "\033[90m  Note: in scripts (s7shell script.as), single-line `PlcRuntime@ rt = PlcRuntime(\"plant.scl\")`\n"
    "  is pre-scanned and auto-injects Db_<Name>@ handles; in the interactive REPL, call\n"
    "  rt.loadSclSchema(path) (or pass -s plant.scl) to inject typed handles.\033[0m\n\n"

    "\033[1;36mS7Server (Virtual PLC Server):\033[0m\n"
    "  S7Server@ srv = S7Server(rt, \"0.0.0.0\", 102)   // bind runtime (port defaults to 102)\n"
    "  srv.start() \u2192 bool / srv.stop()                // lifecycle\n"
    "  srv.isRunning() / srv.clientsCount() / srv.getCpuStatus()\n\n"

    "\033[1;36mOpcUaServer (Virtual OPC UA Server, when built with OPC support):\033[0m\n"
    "  OpcUaServer@ ua = OpcUaServer(rt, 4840)        // port defaults to 4840\n"
    "  ua.start() \u2192 bool / ua.stop()\n"
    "  ua.isRunning() / ua.clientsCount() / ua.getPort()\n\n"

    "\033[1;36mS7Client (PLC Connection):\033[0m\n"
    "  S7Client@ client = S7Client(ip, rack, slot, port = 102)\n"
    "  S7Client@ client = S7Client(ip, rack, slot, port, schemaPath)\n"
    "  S7Client@ client = S7Client(ip, rack, slot, port, rt)  // attach to shared runtime\n"
    "  client.runtime() \u2192 PlcRuntime@ / client.schema() \u2192 S7SchemaStore@ (sch.print())\n"
    "  client.loadSclSchema(path) / client.loadJsonSchema(path) / client.loadRegistry(path)\n"
    "  client.registerDb(num, size, name = \"\") / client.registerUdt(name, size) / client.addUdtField(...)\n"
    "  client.hasSchema() / client.hasRegistry()\n"
    "  client.isConnected() / client.ping() / client.disconnect() / client.reconnect()\n"
    "  client.reconnectOk() / client.reconnectWithRetry(maxAttempts = 3, delayMs = 500)\n"
    "  client.lastError() / client.lastErrorCode() / client.lastOpOk() / client.clearLastError()\n"
    "  client.execTime()  // ms the last PDU/job took on the wire (-1 if unavailable)\n"
    "  client.setConnectionType(t) / client.setPort(p) / client.connectionType() / client.port()\n"
    "  client.read(address) / client.write(address, val)  // void write(...)\n"
    "  client.listSymbols(filter) / client.searchSymbols(query)\n"
    "  DataBlock@ db = client.db(42) / client.db(\"DBName\")\n"
    "  S7Area@ a = client.area(\"I\") / client.area(Area_PE) / client.address(\"IB0\", 12)\n"
    "  TagTable@ tags = client.tags() / client.tagGet(name) / client.tagPut(name, val)\n"
    "  client.diagnostics() / client.control() / client.memory() / client.blocks() / client.asyncIo() / client.connection()\n\n"

    "\033[1;36mDataBlock:\033[0m\n"
    "  db.get() / db.get(bytes) / db.get(offset, size) / db.put()  // fetch/flush whole DB or byte range\n"
    "  db.put(offset, 0xABC12) / db.put(offset, {0xAB, 0xCD})      // safe raw big-endian / byte-array write\n"
    "  db.dump() / db.dump(offset, size = 0)  \u2192 HexTable@  // pure hex+ASCII view of shadow/fetched range\n"
    "  db.get(path) / db.put(path, val)          // single field: network fetch / shadow + trip\n"
    "  db.getReal(path) / db.getInt(path) / db.getBool(path)\n"
    "  db.getRetry(path, maxRetries = 3) / db.putRetry(path, val, maxRetries = 3)\n"
    "  db.lastOpOk() / db.lastOpError()\n"
    "  db.lastRequestTime() / db.lastResponseTime()  // wall-clock DTL trip stamps\n"
    "  db[\"field.path\"]  \u2192 FieldProxy@             // opIndex shorthand\n"
    "  FieldProxy f = db[\"a.b\"] \u2192 f.get() / f.put(v) / f.put()  // field-level net ops\n"
    "  f = {1.0, 2.0} / f = {{\"x\", 1}}               // array / struct-dict assign\n"
    "  db.path(\"field.path\")  \u2192 S7PathBatch@       // see S7PathBatch below\n"
    "  db.toJson() / db.diff() / db.number() / db.name() / db.print()\n"
    "  db.registerSize(bytes) / db.addField(name, type, offset, arrayLen = 1)  // manual schema authoring\n"
    "  db.hex() / cast<HexTable>(db)  \u2192  hex.print() / hex.toString()\n"
    "  get() fetches from the network into shadow; put(path, val) writes shadow\n"
    "  + trips; put() flushes dirty to the server; db.field is live + typed\n"
    "  Offline get()/put() serve the twin shadow; on a dropped link (vs never-\n"
    "  connected virtual use) lastOpOk() is false + NotConnected \u2014 stale reads\n"
    "  never pass silently; check the flags before trusting the value\n\n"

    "\033[1;36mTagTable (symbol-table access):\033[0m\n"
    "  TagTable@ tags = client.tags();\n"
    "  tags.get(name) / tags.getReal(name) / tags.getInt(name) / tags.getBool(name)\n"
    "  tags.put(name, val)                         // shadow + network trip, immediate\n"
    "  tags.put() / tags.get()                     // flush dirty / refresh all\n"
    "  tags.getRetry(name, maxRetries = 3) / tags.putRetry(name, val, maxRetries = 3)\n"
    "  tags.lastOpOk() / tags.lastOpError()\n"
    "  tags.lastRequestTime() / tags.lastResponseTime()  // wall-clock DTL trip stamps\n"
    "  tags.path(name)  \u2192 S7PathBatch@ (read/get/put/toJson)\n"
    "  client.tagGet(name) / client.tagGetReal(name) / client.tagGetInt(name) / client.tagGetBool(name)\n"
    "  client.tagPut(name, val)                    // string / double / int / bool\n"
    "  tags.tag_name is live + typed (bool/int/float/double/string)\n\n"

    "\033[1;36mDiscrete Tags (TIA-style #TAG_TABLE):\033[0m\n"
    "  Tags are discrete addressed objects (%I inputs, %Q outputs, %M/%MW/%MD\n"
    "  merkers) \u2014 not DataBlocks (DBs stay DATA_BLOCK syntax; DB rows in tag\n"
    "  tables are rejected). Declare them in SCL:\n"
    "    #TAG_TABLE \"Inputs and Outputs\"\n"
    "    [ on : BOOL @ %I0.0, motor : \"Motor\" @ %MB100, ]\n"
    "  rt.defineTag(name, type, addr)                 // manual row (any scalar/UDT)\n"
    "  rt.tagList() / rt.tagList(table) / rt.tagTables() / rt.tagInfo(name)\n"
    "  Typed shell access (scalars live; UDT members via tags.put/get JSON):\n"
    "    TagTable@ tags = client.tags();\n"
    "    tags.start_button = true;  x = tags.line_speed + 1.0;\n"
    "  One shared backing: tags.get/put, tagGet/tagPut, the S7 server (%I/%Q/%M),\n"
    "  HTTP /tags/<name> (GET/POST/PUT), the OPC UA Tags folder (scalars native,\n"
    "  UDTs as structured member nodes) and gateway flat deltas see the same bytes.\n"
    "  Areas %I/%Q/%M auto-size on define (cap 64 KiB); T/C areas, string types\n"
    "  and tag arrays are not backed yet. Mirrored rows needed on sync peers.\n\n"

    "\033[1;36mS7PathBatch (fluent field access):\033[0m\n"
    "  S7PathBatch@ b = db.path(\"field.path\");   // also tags.path(name)\n"
    "  b.get()    // refresh from the PLC\n"
    "  b.read()   // current value \u2192 string\n"
    "  b.put()    // flush staged writes to the PLC\n"
    "  b.toJson()\n\n"

    "\033[1;36mS7Connection (low-level connection tuning):\033[0m\n"
    "  S7Connection@ conn = client.connection();\n"
    "  conn.connectWithTsap(ip, localTsap, remoteTsap) / conn.useTsap(local, remote) / conn.useRackSlot()\n"
    "  conn.usesTsap() / conn.localTsap() / conn.remoteTsap()\n"
    "  conn.getParamInt(id) / conn.setParamInt(id, val) / conn.getParamUInt16(id) / conn.setParamUInt16(id, val)\n"
    "  conn.paramSummary()\n"
    "  Param ids: Param_RemotePort, Param_PingTimeout, Param_SendTimeout, Param_RecvTimeout,\n"
    "             Param_WorkInterval, Param_SrcTSap, Param_PDURequest, Param_BSendTimeout, Param_BRecvTimeout\n"
    "  Connection types: ConnType_PG, ConnType_OP, ConnType_BASIC  (client.setConnectionType(...))\n\n"

    "\033[1;36mDiagnostics:\033[0m\n"
    "  S7Diagnostics@ d = client.diagnostics();\n"
    "  d.connectionInfo() / d.status() / d.info() / d.cpuInfo() / d.pduInfo()\n"
    "  d.isRunning() / d.orderCode() / d.cpInfo() / d.protection()\n"
    "  d.lastError() / d.lastErrorText()\n"
    "  d.diagnosticBuffer(count = 10) / d.szl(id, index) / d.szlList()\n"
    "  d.listBlocks() / d.listBlocksOfType(blockType) / d.blockInfo(blockType, blockNumber)\n\n"

    "\033[1;36mPLC Control:\033[0m\n"
    "  S7PlcControl@ c = client.control();\n"
    "  c.hotStart() / c.coldStart() / c.stop()\n"
    "  c.clock() / c.setClock(y,m,d,h,min,s) / c.syncClockToSystem()\n"
    "  c.setPassword(pw) / c.clearPassword()\n"
    "  c.copyRamToRom(timeoutMs) / c.compress(timeoutMs)\n\n"

    "\033[1;36mLow-level Memory & Fluent Area Views (S7Memory / S7Area):\033[0m\n"
    "  S7Area@ a = client.area(\"I\") / client.area(Area_PE[, db]) / client.address(\"IB0\", 12)\n"
    "  a.address(addr, size = 0).get().dump() / a.get(offset, size = 0).dump() / a.dump(offset, size = 0)\n"
    "  a.put(0xABC12) / a.put(offset, 0d19232) / a.put({0xAB, 0xCD}) / a.put(offset, {0xAB, 0xCD})\n"
    "  a.hex() / a.toString() / a.lastOpOk() / a.lastOpError()   // overflow-checked, works online & offline\n"
    "  S7Memory@ m = client.memory();\n"
    "  m.readArea(Area_DB,db,start,size,wordLen=WL_Byte) / m.writeArea(...,hex,wordLen=WL_Byte)\n"
    "  m.readAddress(address, size = 0) / m.writeAddress(address, hex)   // e.g. \"DB1.DBX0.0\"\n"
    "  m.readTag(name) / m.writeTag(name, hex) / m.tagInfo(name) / m.decodeTag(name, hex) / m.listTags()\n"
    "  m.readDB(db,start,size) / m.writeDB(db,start,hex)\n"
    "  m.readMB(start,size) / m.writeMB(start,hex)   // merkers\n"
    "  m.readEB(start,size) / m.writeEB(start,hex)   // inputs\n"
    "  m.readAB(start,size) / m.writeAB(start,hex)   // outputs\n"
    "  m.readTM(start,count) / m.writeTM(start,count,hex)   // timers\n"
    "  m.readCT(start,count) / m.writeCT(start,count,hex)   // counters\n"
    "  m.saveHexToFile(path, hex) / m.loadHexFromFile(path)\n"
    "  Areas: Area_DB, Area_MK (Area_M), Area_PE (Area_I), Area_PA (Area_Q), Area_TM, Area_CT\n"
    "  WordLen: WL_Bit, WL_Byte, WL_Word, WL_DWord\n\n"

    "\033[1;36mPG Block Transfer (S7Blocks):\033[0m\n"
    "  S7Blocks@ b = client.blocks();\n"
    "  b.upload(blockType, num, maxSize = 65536) / b.fullUpload(blockType, num, maxSize = 65536)\n"
    "  b.download(num, hex) / b.deleteBlock(blockType, num)\n"
    "  b.dbGet(db, maxSize = 65536) / b.dbFill(db, fillChar) / b.pgBlockInfo(hex)\n"
    "  b.uploadToFile(blockType, num, path, full = true) / b.downloadFromFile(num, path) / b.dbGetToFile(db, path)\n"
    "  Block types: Block_OB, Block_DB, Block_SDB, Block_FC, Block_SFC, Block_FB, Block_SFB\n\n"

    "\033[1;36mAsynchronous I/O (S7Async):\033[0m\n"
    "  S7Async@ a = client.asyncIo();\n"
    "  a.reset() / a.beginReadArea(area, db, start, size, wordLen = WL_Byte) / a.beginReadDB(db, start, size)\n"
    "  a.beginFullUpload(blockType, num, maxSize = 65536) / a.beginDownload(num, hex)\n"
    "  a.isDone() / a.wait(timeoutMs = 5000) / a.lastOpError() / a.resultHex()\n\n"

    "\033[1;36mPersistence, Simulation & Replay:\033[0m\n"
    "  Persistence@ pers = Persistence(rt[, outDir]);\n"
    "  pers.configure(outDir[, format, mode]) / pers.start() / pers.flush() / pers.stop()\n"
    "  pers.isActive() / pers.outDir()          // format: \"binary\"|\"jsonl\"; mode: "
    "\"changes_with_timestamp\"|\"full_tree\"|\"full_tree_with_anchor\"\n"
    "  SimParams@ p = SimParams();              // seed, timestep_ms, duration_s, noise_level, fault\n"
    "  SimEngine@ sim = SimEngine(rt, p);       // funcdef void SimTickFn(PlcRuntime@, double t_s, uint64 step)\n"
    "  sim.onTick(@tick) / sim.run() / sim.nextNormal()\n"
    "  WalReplayer@ rep = WalReplayer(archivePath[, rt]);\n"
    "  rep.speed(factor) / rep.speed() / rep.run()\n\n"

    "\033[1;36mTime, Math, Filesystem & Utility Globals:\033[0m\n"
    "  DTL@ ts = dtl() / dtl(\"YYYY-MM-DD HH:MM:SS.nnnnnnnnn\") / get_dtl_now() / ts.toString()\n"
    "  now_ms() / now_time() / now_tod() / formatTime(ms) / formatDate(days) / formatTOD(ms)\n"
    "  dtlToTimeMs(ts) / dtlToTodMs(ts) / setPlcTime(y,m,d,h,min,s) / advancePlcTime(ms) / resetPlcTime()\n"
    "  Math (float & double): sin, cos, tan, asin, acos, atan, atan2, sqrt, pow, exp, log, log10, floor, ceil, abs (+ int abs)\n"
    "  Utilities: print(...) / prettyJson(json) / getEnv(name) / rand() / sleep(ms) / clear() / timing(bool) / help()\n"
    "  Filesystem: writeFile / appendFile / readFile / readFileStr / exists / isfile / isdir / mkdir /\n"
    "              remove / remove_all / abs / absStr / pwd / pwdStr / cd / ls / lsStr\n\n"

    "\033[1;36mGateway Sync, Proxy & Servers:\033[0m\n"
    "  S7ProxySession@ p = S7ProxySession(srcClient, hubClient);\n"
    "  p.addMapping(srcDB, dstDB, interval_ms, size_bytes = 0) / p.start() / p.stop() / p.running()\n"
    "  GatewaySync@ s = GatewaySync(runtime);   // alias: GatewayClient\n"
    "  s.subscribeDb(db) / s.unsubscribeDb(db) / s.publishOnDirty(true) / s.useBinary(true)\n"
    "  s.connect(\"ws://...\") / s.sync() / s.disconnect() / s.connected() / s.lastError()\n"
    "  GatewayServer@ gs = GatewayServer(runtime); gs.start(port = 8000) / gs.stop() / gs.isRunning() / gs.broadcast() / gs.lastError()\n"
    "  HttpServer@ hs = HttpServer(runtime);       hs.setTls(cert, key) / hs.start(ip, port = 8080) / hs.stop() / hs.isRunning() / "
    "hs.loadPolicy(path)\n"
    "  WebSocketServer@ ws = WebSocketServer(runtime); ws.setTls(cert, key) / ws.start(ip, port = 9001) / ws.stop() / ws.isRunning() / "
    "ws.broadcast([json]) / ws.setAutoBroadcast(b) / ws.autoBroadcast() / ws.loadPolicy(path)\n\n"

    "\033[1;36mOutbound HTTP, Cloud Datastore & Async Timers:\033[0m\n"
    "  HttpClient@ http = HttpClient(\"https://...\");\n"
    "  http.setBearer(tok) / http.setHeader(k,v) / http.setTimeout(ms) / http.setVerifyTls(b) / http.setCaCert(path)\n"
    "  HttpResponse@ r = http.get(path) / http.post(path, body, type) / put / patch / del   // r.status(), r.ok(), r.body(), r.header(k), "
    "r.error()\n"
    "  DatastoreClient@ ds = DatastoreClient(url, pubTok, privTok);   // or (url, sessionTok) or ds.setUserAuth(email, pass)\n"
    "  ds.setVerifyTls(b) / ds.setCaCert(path) / ds.connect() / ds.upload(remote, local) / ds.uploadText(remote, str) / "
    "ds.download(remote, local)\n"
    "  ds.mkdir(remote) / ds.list(path) / ds.syncDir(localDir, remotePrefix = \"/telemetry\") / ds.disconnect() / ds.lastError()\n"
    "  Timer@ t = setInterval(cb, ms) / setTimeout(cb, ms) / Timer(cb, ms, repeat=true)\n"
    "  t.start() / t.stop() / t.isRunning() / t.count() / clearTimer(t) / stopAllTimers()   // funcdef void TimerCallback()\n\n"

    "\033[1;36mTest Harness & CLI Controls:\033[0m\n"
    "  assert(cond[, msg]) / assertTrue / assertFalse / assertEq / assertNear / fail(msg) / exit(code)\n"
    "  waitUntil(CondFn@, timeoutMs = 5000, pollMs = 20) / waitForShutdown() / runTest(name, TestFn@)\n"
    "  args() / argCount() / arg(idx)   // pass after `--`; run inline via `-e '<code>'` with real exit codes\n\n"

    "\033[1;36mUnified Runtime Gateway:\033[0m\n"
    "  Gateway@ g = Gateway(runtime); g.setTls(cert, key); g.start(\"0.0.0.0\", 8080)\n"
    "  HTTP REST and WebSocket (/ws) share one listener; g.stop() / g.isRunning() / g.clearTls() / g.isTlsEnabled() / g.loadPolicy(path)\n"
    "  Dual-mode updates: every markDirty auto-broadcasts a delta while running\n"
    "  (auto-broadcast on by default; g.setAutoBroadcast(false) to go manual).\n"
    "  Deltas are flat leaf-id frames like the full gateway ({\"0\": 100.0});\n"
    "  the {\"type\":\"dictionary\"} decode table is pushed at connect time.\n"
    "  Explicit push: g.broadcast()  // flat delta, else full twin\n"
    "  Out-of-band:   g.broadcast(\"{\\\"alert\\\":...}\")      // manual JSON to all WS clients\n"
    "  Inspect:       rt.dirtySnapshot() (nested) / g.autoBroadcast()\n\n"

    "\033[1;36mTyped Property Accessors:\033[0m\n"
    "  After loading a schema, DBs become properties on PlcRuntime / S7Client:\n"
    "    rt.PrimaryCoolant.get(\"temp_pv\") / client.PrimaryCoolant.put(\"on\", \"true\")\n"
    "  Properties return a DataBlock@ reference (or print directly in REPL).\n\n"

    "\033[1;36mREPL Features & Init Script (./angelscript.as):\033[0m\n"
    "  Auto-print: toJson() \u2192 DataBlock/TagTable/S7PathBatch; toString() \u2192 HexTable/DTL/FieldProxy;\n"
    "              info() \u2192 S7Diagnostics; print() \u2192 other objects; primitives print as-is.\n"
    "  Meta-commands: !cmd runs shell commands; bare `script.as` / `./path` executes a script.\n"
    "  Init script: ./angelscript.as is loaded at startup (shared globals and helper functions).\n\n"

    "\033[1;36mShell Variables:\033[0m\n"
    "  $NAME / ${NAME} in any REPL line expands a global of scalar type\n"
    "  (string, bool, int/uint widths, float, double), e.g.:\n"
    "    int retries = 3;  retryWrite(path, val, $retries);\n"
    "    string tag = \"DB1.val\";  db.get($tag);\n"
    "  $$ is a literal dollar; unknown names stay literal.\n\n";

void S7Shell::showHelp() const {
    AngelScriptEngine::showHelp();
    fmt::print("{}", kHelpText);
}

std::string embeddedDocsMarkdown() {
    const auto* asset = sgrn::s7shell::assets::doc::VFS.find("README.md");
    if (!asset)
        return {};
    auto res = sgrn::utils::compression::decompressStringZstd(asset->compressedView());
    if (res.hasError())
        return {};
    return res.value();
}
} // namespace sgrn::s7shell::shell
