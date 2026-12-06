#pragma once
#include <fmt/color.h>
#include <fmt/format.h>
#include <sgrn/Result.hpp>
#include <sgrn/gateway/twin/PlcCommandProcessor.hpp>
#include <sgrn/plcsim/utils/PlcSimClock.hpp>
#include <sgrn/s7shell/connection/S7Connection.hpp>
#include <sgrn/s7shell/script/AngelScriptObject.hpp>
#include <sgrn/s7shell/script/ScriptDataBlock.hpp>
#include <sgrn/s7shell/script/ScriptS7Area.hpp>
#include <sgrn/scl/types.hpp>
#include <angelscript.h>
#include <chrono>
#include <ctime>
#include <s7codec/codec.hpp>
#include <snap7.h>
#include <stdexcept>
#include <string>
#include <string_view>

class asIScriptEngine;

namespace sgrn::s7shell::shell
{

::sgrn::Result<void, std::string> registerS7Shell(asIScriptEngine* tp_engine);
namespace scl = ::sgrn::scl;

namespace detail
{
// The value-returning checks themselves — renamed out of the way of the
// SGRN_CHECK_AS macro below. [[nodiscard]] is defense in depth: if anyone
// calls these directly instead of through the macro, the compiler flags it
// instead of silently swallowing a failed registration like before.
[[nodiscard]] inline ::sgrn::Result<void, std::string> checkAsResult(int t_r, std::string_view t_ctx) {
    if (t_r < 0) {
        fmt::print(stderr, fg(fmt::color::red), "AngelScript registration failed [{}]: code {}\n", t_ctx, t_r);
        return std::string(t_ctx);
    }
    return {};
}

[[nodiscard]] inline ::sgrn::Result<void, std::string> checkAsResult(
    int t_r, std::string_view t_ctx, int /*t_behavior*/, std::string_view t_decl) {
    if (t_r < 0) {
        fmt::print(stderr, fg(fmt::color::red), "AngelScript registration failed [{}]: code {}, decl{} \n", t_ctx, t_r, t_decl);
        return std::string(t_ctx);
    }
    return {};
}
} // namespace detail

// SGRN_CHECK_AS must be a macro, not a function: on failure it needs to
// `return` out of *whatever RegisterXXX() called it*, immediately, before
// registering anything else against a partially-broken AngelScript engine.
// A function can only report failure through its own return value — and
// every call site in this codebase discarded that value, so a failed
// engine->RegisterXXX(...) call was logged and then ignored, letting the
// enclosing RegisterXXX() report success regardless. Expanding to an early
// `return` here fixes every existing call site with no change to the call
// site itself.
//
// Requires: the enclosing function returns ::sgrn::Result<void, std::string>
// (true of every RegisterXXX() in src/bindings/*.cpp).
#define SGRN_CHECK_AS_RES(...)                                                                                                             \
    do {                                                                                                                                   \
        if (auto _sgrn_check_as_res = ::sgrn::s7shell::shell::detail::checkAsResult(__VA_ARGS__); _sgrn_check_as_res.hasError()) {         \
            return _sgrn_check_as_res;                                                                                                     \
        }                                                                                                                                  \
    } while (0)

#define SGRN_CHECK_AS_RESULT(r) SGRN_CHECK_AS_RES(r, "AngelScript")
#define SGRN_REGISTER_AS_BINDING(r, expr)                                                                                                  \
    do {                                                                                                                                   \
        r = expr;                                                                                                                          \
        SGRN_CHECK_AS_RESULT(r);                                                                                                           \
    } while (0)

// ─────────────────────────────────────────────────────────────────────────────
// Verbosity-reduction macros for src/bindings/*.cpp
//
// Every RegisterXXX() in that directory follows the same shape: an `int r`
// declared once at the top of the function, then a long run of
//   r = tp_engine->RegisterYYY(...);
//   SGRN_CHECK_AS_RESULT(r);
// pairs. SGRN_AS_REG collapses that pair to a single statement built on top
// of SGRN_REGISTER_AS_BINDING above. Two even more common shapes get their
// own macros on top of that:
//   - SGRN_AS_TYPE       registers a ref-counted AS object type.
//   - SGRN_AS_REFCOUNTED registers the addref/release behaviour pair every
//                        ref-counted AS type needs.
// All three still require the enclosing function to have a local `int r`
// and to return ::sgrn::Result<void, std::string>, exactly like
// SGRN_REGISTER_AS_BINDING itself.
// ─────────────────────────────────────────────────────────────────────────────
#define SGRN_AS_REG(expr) SGRN_REGISTER_AS_BINDING(r, (expr))

#define SGRN_AS_TYPE(engine, name) SGRN_AS_REG((engine)->RegisterObjectType(name, 0, asOBJ_REF))

#define SGRN_AS_REFCOUNTED(engine, name, cls)                                                                                              \
    do {                                                                                                                                   \
        SGRN_AS_REG((engine)->RegisterObjectBehaviour(name, asBEHAVE_ADDREF, "void f()", asMETHOD(cls, addRef), asCALL_THISCALL));         \
        SGRN_AS_REG((engine)->RegisterObjectBehaviour(name, asBEHAVE_RELEASE, "void f()", asMETHOD(cls, release), asCALL_THISCALL));       \
    } while (0)

// Collapses the `if (auto res = registerXXX(engine); res.hasError()) return
// res;` chain in registerS7Shell() (registration.cpp) to one line per module.
#define SGRN_REGISTER_MODULE(expr)                                                                                                         \
    do {                                                                                                                                   \
        if (auto _sgrn_mod_res = (expr); _sgrn_mod_res.hasError())                                                                         \
            return _sgrn_mod_res;                                                                                                          \
    } while (0)

inline std::string dtlToString(const s7codec::S7RawDTL& t_d) {
    char buf[40];
    // Format must match encodeScalar DTL sscanf: "YYYY-MM-DD HH:MM:SS.nnnnnnnnn"
    // (space separator, 9-digit nanoseconds)
    std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u:%02u.%09u", t_d.year, t_d.month, t_d.day, t_d.hour, t_d.minute, t_d.second,
        t_d.nanosecond);
    return buf;
}

inline s7codec::S7RawDTL dtlFromTm(const std::tm& t_ti) {
    s7codec::S7RawDTL t_d;
    t_d.year = static_cast<uint16_t>(t_ti.tm_year + 1900);
    t_d.month = static_cast<uint8_t>(t_ti.tm_mon + 1);
    t_d.day = static_cast<uint8_t>(t_ti.tm_mday);
    t_d.weekday = static_cast<uint8_t>(t_ti.tm_wday + 1);
    t_d.hour = static_cast<uint8_t>(t_ti.tm_hour);
    t_d.minute = static_cast<uint8_t>(t_ti.tm_min);
    t_d.second = static_cast<uint8_t>(t_ti.tm_sec);
    t_d.nanosecond = 0;
    return t_d;
}

inline ScriptDtl* makeScriptDtlFromClock() {
    s7codec::S7RawDTL t_d = dtlFromTm(::sgrn::plcsim::utils::g_plc_clock.nowLocalTm());
    t_d.nanosecond = static_cast<uint32_t>((::sgrn::plcsim::utils::g_plc_clock.nowMs() % 1000) * 1000000);
    auto* p_obj = new ScriptDtl();
    p_obj->timestamp_str_ = dtlToString(t_d); // raw string, no quotes
    return p_obj;
}

inline ScriptDtl* ScriptDtl_now() {
    return makeScriptDtlFromClock();
}

/// Wall-clock DTL string for request/response trip stamps ("YYYY-MM-DD
/// HH:MM:SS.nnnnnnnnn", raw like ScriptDtl::timestamp_str_). Deliberately NOT
/// the PLC sim clock (g_plc_clock can be frozen/advanced/reset) — trip timing
/// against real PLCs must use real time, comparable with gateway logs.
inline std::string wallClockDtlString() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const std::time_t tt = system_clock::to_time_t(now);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &tt);
#else
    localtime_r(&tt, &tm);
#endif
    s7codec::S7RawDTL d = dtlFromTm(tm);
    const int64_t ns_total = duration_cast<nanoseconds>(now.time_since_epoch()).count();
    int64_t ns = ns_total % 1000000000LL;
    if (ns < 0)
        ns = 0;
    d.nanosecond = static_cast<uint32_t>(ns);
    return dtlToString(d);
}

inline ScriptDtl* makeWallClockDtl(const std::string& t_raw) {
    auto* p_obj = new ScriptDtl();
    p_obj->timestamp_str_ = t_raw; // raw string, no quotes
    return p_obj;
}

inline ScriptDtl* ScriptDtl_fromString(const std::string& t_s) {
    auto* p_obj = new ScriptDtl();
    p_obj->timestamp_str_ = t_s; // store raw, toString() adds quotes
    return p_obj;
}

inline std::string get_dtl_now() {
    s7codec::S7RawDTL dtl = dtlFromTm(::sgrn::plcsim::utils::g_plc_clock.nowLocalTm());
    dtl.nanosecond = static_cast<uint32_t>((::sgrn::plcsim::utils::g_plc_clock.nowMs() % 1000) * 1000000);
    return "\"" + dtlToString(dtl) + "\"";
}

inline void Script_setPlcTime(int t_year, int t_month, int t_day, int t_hour, int t_minute, int t_second) {
    ::sgrn::plcsim::utils::g_plc_clock.setLocal(t_year, t_month, t_day, t_hour, t_minute, t_second);
}

inline void Script_advancePlcTime(int t_delta_ms) {
    ::sgrn::plcsim::utils::g_plc_clock.advanceMs(t_delta_ms);
}

inline void Script_resetPlcTime() {
    ::sgrn::plcsim::utils::g_plc_clock.useWallClock();
}

// ── DTL factory behaviour (called by asBEHAVE_FACTORY) ───────────────────────
// This allows `DTL myVar;` in scripts to initialize to the current clock time.
inline ScriptDtl* ScriptDtl_factory() {
    return makeScriptDtlFromClock();
}

// ── Time conversion helpers for AngelScript ──────────────────────────────────

/// Returns the current PLC clock value in milliseconds since the Unix epoch.
inline int64_t script_now_ms() {
    return static_cast<int64_t>(::sgrn::plcsim::utils::g_plc_clock.nowMs());
}

/// Returns the current TIME value (milliseconds since midnight) as an S7 int.
inline int32_t script_now_time() {
    std::tm t = ::sgrn::plcsim::utils::g_plc_clock.nowLocalTm();
    int64_t ms = (static_cast<int64_t>(t.tm_hour) * 3600 + static_cast<int64_t>(t.tm_min) * 60 + static_cast<int64_t>(t.tm_sec)) * 1000 +
                 static_cast<int64_t>(::sgrn::plcsim::utils::g_plc_clock.nowMs() % 1000);
    return static_cast<int32_t>(ms);
}

/// Returns the current TOD (Time-Of-Day) value in milliseconds since midnight.
inline uint32_t script_now_tod() {
    return static_cast<uint32_t>(script_now_time());
}

/// Formats an S7 TIME value (int, milliseconds) as "T#Xh_Xm_Xs_Xms".
inline std::string script_formatTime(int32_t t_ms) {
    bool neg = t_ms < 0;
    int64_t ms = neg ? -static_cast<int64_t>(t_ms) : static_cast<int64_t>(t_ms);
    int64_t h = ms / 3600000;
    ms %= 3600000;
    int64_t m = ms / 60000;
    ms %= 60000;
    int64_t s = ms / 1000;
    ms %= 1000;
    return fmt::format("{}T#{}h_{}m_{}s_{}ms", neg ? "-" : "", h, m, s, ms);
}

/// Formats an S7 DATE value (uint16, days since 1990-01-01) as "YYYY-MM-DD".
inline std::string script_formatDate(uint16_t t_days) {
    // S7 DATE epoch is 1990-01-01
    std::time_t epoch = 631152000; // 1990-01-01 00:00:00 UTC
    std::time_t ts = epoch + static_cast<std::time_t>(t_days) * 86400;
    std::tm* tm_val = std::gmtime(&ts);
    if (!tm_val)
        return "DATE#invalid";
    return fmt::format("DATE#{:04d}-{:02d}-{:02d}", tm_val->tm_year + 1900, tm_val->tm_mon + 1, tm_val->tm_mday);
}

/// Formats an S7 TOD value (uint, milliseconds since midnight) as "HH:MM:SS.mmm".
inline std::string script_formatTOD(uint32_t t_ms) {
    uint32_t h = t_ms / 3600000;
    t_ms %= 3600000;
    uint32_t m = t_ms / 60000;
    t_ms %= 60000;
    uint32_t s = t_ms / 1000;
    t_ms %= 1000;
    return fmt::format("TOD#{:02d}:{:02d}:{:02d}.{:03d}", h, m, s, t_ms);
}

/// Converts a DTL@ object to its TIME-of-day value in milliseconds since midnight.
inline int32_t script_dtlToTimeMs(ScriptDtl* tp_dtl) {
    if (!tp_dtl)
        return 0;
    const std::string& ts = tp_dtl->timestamp_str_;
    // DTL string format: "YYYY-MM-DD HH:MM:SS.nnnnnnnnn"
    if (ts.size() < 19)
        return 0;
    int h = 0, m = 0, s = 0;
    std::sscanf(ts.c_str() + 11, "%d:%d:%d", &h, &m, &s);
    return static_cast<int32_t>((h * 3600 + m * 60 + s) * 1000);
}

/// Converts a DTL@ object to its TOD value in milliseconds since midnight.
inline uint32_t script_dtlToTodMs(ScriptDtl* tp_dtl) {
    return static_cast<uint32_t>(script_dtlToTimeMs(tp_dtl));
}

inline void printFloat(float t_v) {
    fmt::print("{}\n", t_v);
}
inline void printDouble(double t_v) {
    fmt::print("{}\n", t_v);
}
inline void printInt(int t_v) {
    fmt::print("{}\n", t_v);
}
inline void printUInt(unsigned int t_v) {
    fmt::print("{}\n", t_v);
}
inline void printBool(bool t_v) {
    fmt::print("{}\n", t_v ? "true" : "false");
}
inline void printInt64(int64_t t_v) {
    fmt::print("{}\n", t_v);
}
inline void printUInt64(uint64_t t_v) {
    fmt::print("{}\n", t_v);
}

inline ScriptS7Client* S7Client_factory(const std::string& t_ip, int t_rack, int t_slot, uint16_t t_port) {
    return new ScriptS7Client(t_ip, t_rack, t_slot, t_port);
}

inline ScriptS7Client* S7Client_factoryWithSchema(
    const std::string& t_ip, int t_rack, int t_slot, uint16_t t_port, const std::string& t_schema_path) {
    auto* p_client = new ScriptS7Client(t_ip, t_rack, t_slot, t_port);
    p_client->loadSclSchema(t_schema_path);
    return p_client;
}

::sgrn::Result<void, std::string> registerS7Types(asIScriptEngine* tp_engine);
::sgrn::Result<void, std::string> registerS7Globals(asIScriptEngine* tp_engine);

class PlcRuntimeWrapper : public AngelScriptObject {
public:
    explicit PlcRuntimeWrapper(std::shared_ptr<::sgrn::plcsim::runtime::PlcRuntime> tsp_impl)
        : impl_(std::move(tsp_impl)) {
    }

    void loadSclSchema(const std::string& t_path) {
        impl_->loadSclSchema(t_path);
    }
    void loadJsonSchema(const std::string& t_path) {
        impl_->loadJsonSchema(t_path);
    }
    void registerDb(uint16_t t_num, uint32_t t_size, const std::string& t_name) {
        impl_->registerDb(t_num, t_size, t_name);
    }
    void registerUdt(const std::string& t_name, uint32_t t_size) {
        impl_->registerUdt(t_name, t_size);
    }
    void addUdtField(
        const std::string& t_udt_name, const std::string& t_name, const std::string& t_type_str, uint32_t t_offset, uint16_t t_count) {
        impl_->addUdtField(t_udt_name, t_name, t_type_str, t_offset, t_count);
    }
    void loadRegistry(const std::string& t_path) {
        impl_->loadRegistry(t_path);
    }
    bool hasDirty(uint16_t t_db_num) const {
        return impl_->hasDirty(t_db_num);
    }

    // ── Explicit sync (dual-mode update API) ──────────────────────────────
    // Auto mode: Gateway/GatewaySync dirty observers fire on every markDirty
    // (e.g. `runtime.inlet_separation.feed_pressure = 100;` marks dirty
    // through writeFieldToMemory, DataBlock::write() marks dirty through
    // markDirtyDiff). Explicit mode: call sync() after a batch of
    // writes or after DataBlock::put()/push() to re-fire observers for all
    // currently-dirty DBs so attached gateways broadcast on demand:
    //   runtime.inlet_separation.feed_pressure = 100;
    //   runtime.inlet_separation.put();
    //   runtime.sync();
    // This re-marks the full DB range (coalesced by markDirty) rather than
    // consuming the ledger, so GatewaySync retry state stays intact.
    void sync() {
        impl_->getMemory().processor()->processCommands();
        for (const auto& [db_num, db_schema] : impl_->getSchema().dbs()) {
            if (impl_->hasDirty(db_num)) {
                const auto size = static_cast<uint32_t>(db_schema.size_bytes);
                if (size > 0)
                    impl_->markDirty(db_num, 0, size);
            }
        }
        // Explicit tag sync: re-fire tag observers for dirty tags so
        // attached gateways broadcast them on demand (dual-mode parity).
        impl_->renotifyDirtyTags();
    }
    void syncDb(uint16_t t_db_num) {
        impl_->getMemory().processor()->processCommands();
        if (!impl_->hasDirty(t_db_num))
            return;
        if (auto db_res = impl_->getSchema().getDb(t_db_num); !db_res.hasError()) {
            const auto size = static_cast<uint32_t>(db_res.value()->size_bytes);
            if (size > 0)
                impl_->markDirty(t_db_num, 0, size);
        }
    }
    /// Delta JSON for all currently-dirty DBs (nested form:
    /// {"DbName": {"field": value}}). Returns "{}" when nothing is dirty.
    /// Does NOT consume the dirty ledger — safe to call before sync().
    /// Useful for manual pushes: `gt.broadcast(runtime.dirtySnapshot());`
    std::string dirtySnapshot() const {
        std::vector<uint16_t> dirty;
        for (const auto& [db_num, _] : impl_->getSchema().dbs()) {
            if (impl_->hasDirty(db_num))
                dirty.push_back(db_num);
        }
        if (dirty.empty())
            return "{}";
        std::string delta = impl_->getMemory().getDeltaSnapshot(dirty);
        if (!delta.empty() && delta != "{}")
            return delta;
        // Direct writeDbMemory() (typed property setters, DataBlock::write)
        // bypasses PlcMemory's internal dirty flags, so getDeltaSnapshot()
        // can come back empty while the PlcRuntime ledger is dirty. Fall
        // back to per-DB JSON so the snapshot still carries the dirty DBs.
        std::string out = "{";
        bool first = true;
        for (uint16_t db_num : dirty) {
            auto jr = impl_->getMemory().getDbJson(db_num);
            if (jr.hasError())
                continue;
            auto db_res = impl_->getSchema().getDb(db_num);
            if (db_res.hasError() || !db_res.value())
                continue;
            if (!first)
                out += ",";
            out += "\"" + db_res.value()->db_name + "\":" + jr.value();
            first = false;
        }
        out += "}";
        return first ? "{}" : out;
    }

    // ── Virtual PLC memory manipulation ────────────────────────────────────
    // Scripts can read/write the shared PlcMemory directly, making the
    // runtime behave as a virtual PLC. An S7Server attached to the same
    // runtime will serve these values to any connecting S7 client.

    /// Write a field by symbolic path. value_json must be a JSON scalar:
    ///   rt.set(1, "pump_1.running", "true")
    ///   rt.set(1, "setpoint",       "42.5")
    bool set(uint16_t t_db, const std::string& t_path, const std::string& t_value_json) {
        auto res = impl_->getMemory().updateField(t_db, t_path, t_value_json);
        if (res.hasError()) {
            fmt::print(stderr, fg(fmt::color::red), "[PlcRuntime] set(DB{}, \"{}\") failed: {}\n", t_db, t_path, res.error());
            return false;
        }
        // `updateField` only enqueues a PlcCommand::WriteField; without a
        // flush the value never reaches the in-memory arena, so getField() /
        // getJson() still return the old data while set() reports success.
        // The gateway's HTTP/OPC-UA handlers and ScriptDataBlock call
        // processCommands() explicitly — mirror that here so the virtual-PLC
        // write is applied synchronously (no background io_context in shell).
        // Flush BEFORE markDirty: dirty observers (gateway auto-broadcast)
        // fire synchronously inside markDirty and must snapshot the fresh
        // value, not the pre-flush state.
        impl_->getMemory().processor()->processCommands();
        if (auto db_res = impl_->getSchema().getDb(t_db); !db_res.hasError())
            impl_->markDirty(t_db, 0, static_cast<uint32_t>(db_res.value()->size_bytes));
        return true;
    }

    // ── Dotted-path convenience setters ─────────────────────────────────────
    // Accept "DbName.Field.SubField" — the DB name is resolved automatically
    // via PlcSchemaStore::parseFieldTarget(). These are the primary API for
    // simulation scripts which should not hard-code DB numbers.

    bool setReal(const std::string& t_dotted, double t_val) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%.6g", t_val);
        return setDotted(t_dotted, buf);
    }
    bool setBool(const std::string& t_dotted, bool t_val) {
        return setDotted(t_dotted, t_val ? "true" : "false");
    }
    bool setInt(const std::string& t_dotted, int64_t t_val) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%lld", (long long)t_val);
        return setDotted(t_dotted, buf);
    }
    std::string getReal(const std::string& t_dotted) const {
        return getDotted(t_dotted);
    }

    /// Read a field by symbolic path. Returns the JSON value as a string, or
    /// an empty string on error (with an error message printed to stderr).
    std::string get(uint16_t t_db, const std::string& t_path) const {
        auto res = impl_->getMemory().getFieldValue(t_db, t_path);
        if (res.hasError()) {
            fmt::print(stderr, fg(fmt::color::red), "[PlcRuntime] get(DB{}, \"{}\") failed: {}\n", t_db, t_path, res.error());
            return {};
        }
        return res.value();
    }

    /// Dump the entire DB as a JSON string.
    std::string getJson(uint16_t t_db) const {
        auto res = impl_->getMemory().getDbJson(t_db);
        if (res.hasError()) {
            fmt::print(stderr, fg(fmt::color::red), "[PlcRuntime] getJson(DB{}) failed: {}\n", t_db, res.error());
            return {};
        }
        return res.value();
    }

    // ── TIA-style tag table (discrete areas) ──────────────────────────────
    // One row per tag: name + type (any scalar or schema UDT) + address
    // (%I0.0, %Q0.0, IB3, %IW6, %MD8, …). DB areas stay DATA_BLOCK syntax;
    // the twin memory; %I/%Q/%M tags live in runtime-owned arenas served
    // to S7 clients, the gateway and tagGet/tagPut — one shared backing.

    /// Define one tag row. Prints the reason and returns false on failure
    /// (unknown type/address, duplicate name, range overflow, UDT missing).
    bool defineTag(const std::string& t_name, const std::string& t_type, const std::string& t_addr) {
        if (auto r = impl_->defineTag(t_name, t_type, t_addr); r.hasError()) {
            fmt::print(stderr, fg(fmt::color::red), "[PlcRuntime] {}\n", r.error());
            return false;
        }
        return true;
    }
    /// True when any discrete tag write is pending broadcast.
    bool hasDirtyTags() const {
        return impl_->hasDirtyTags();
    }
    /// All defined tag names, comma-separated (empty when none).
    std::string tagList() const {
        return joinNames(impl_->tagNames());
    }
    /// Tag names in one #TAG_TABLE table ("" lists manual defineTag rows).
    std::string tagList(const std::string& t_table) const {
        return joinNames(impl_->tagNamesInTable(t_table));
    }
    /// Distinct #TAG_TABLE table names present, comma-separated.
    std::string tagTables() const {
        return joinNames(impl_->tagTables());
    }
    /// One-line description: name, type, address label and span.
    /// Empty string (plus stderr note) when the tag does not exist.
    std::string tagInfo(const std::string& t_name) const {
        auto r = impl_->describeTag(t_name);
        if (r.hasError()) {
            fmt::print(stderr, fg(fmt::color::red), "[PlcRuntime] {}\n", r.error());
            return {};
        }
        const auto& tag = r.value();
        return fmt::format("{} : {} @ {} ({} bytes)", tag.name, tag.type_str, tag.addr.label, tag.span_bytes);
    }

    /// Write a single bit in a DB's raw memory (byte_offset, bit 0-7).
    bool setBit(uint16_t t_db, uint32_t t_byte_offset, int t_bit_index, bool t_value) {
        auto res = impl_->getMemory().writeBit(t_db, t_byte_offset, t_bit_index, t_value);
        if (res.hasError()) {
            fmt::print(stderr, fg(fmt::color::red), "[PlcRuntime] setBit(DB{}.{}.{}) failed: {}\n", t_db, t_byte_offset, t_bit_index,
                toString(res.error()));
            return false;
        }
        impl_->markDirty(t_db, t_byte_offset, 1);
        return true;
    }

    const ::sgrn::plcsim::runtime::PlcRuntimeSPtr& getImpl() const {
        return impl_;
    }

    static std::string joinNames(const std::vector<std::string>& t_names) {
        std::string out;
        for (size_t i = 0; i < t_names.size(); ++i) {
            if (i)
                out += ", ";
            out += t_names[i];
        }
        return out;
    }

    ScriptS7Connection* ensureLoopback() {
        if (!loopback_conn_) {
            // Create a loopback connection that shares this runtime.
            // 127.0.0.1 is a dummy IP since we don't actually connect to a real PLC,
            // we just use the local in-memory representation.
            loopback_conn_ = std::make_unique<ScriptS7Connection>("127.0.0.1", 0, 0, 102, impl_);
        }
        return loopback_conn_.get();
    }

    ScriptDataBlock* db(uint16_t t_db_num) {
        return new ScriptDataBlock(ensureLoopback(), t_db_num);
    }

    ScriptS7Area* area(int t_area, uint16_t t_db = 0) {
        return new ScriptS7Area(ensureLoopback(), t_area, t_db);
    }

    ScriptS7Area* areaByName(const std::string& t_spec) {
        return new ScriptS7Area(ensureLoopback(), t_spec);
    }

    ScriptS7Area* address(const std::string& t_addr, int t_size = 0) {
        auto* p_area = new ScriptS7Area(ensureLoopback(), S7AreaPE, 0);
        p_area->address(t_addr, t_size);
        p_area->release();
        return p_area;
    }

    // ── Schema introspection — tabular layout views ─────────────────────────

    /// Returns a compact S7 type label (mirrors s7TypeToAS but human-readable).
    static const char* s7TypeLabel(scl::DataType t_type) {
        using T = scl::DataType;
        switch (t_type) {
            case T::Bool:
                return "BOOL";
            case T::Byte:
                return "BYTE";
            case T::Word:
                return "WORD";
            case T::DWord:
                return "DWORD";
            case T::LWord:
                return "LWORD";
            case T::SInt:
                return "SINT";
            case T::USInt:
                return "USINT";
            case T::Int:
                return "INT";
            case T::UInt:
                return "UINT";
            case T::DInt:
                return "DINT";
            case T::UDInt:
                return "UDINT";
            case T::LInt:
                return "LINT";
            case T::ULInt:
                return "ULINT";
            case T::Real:
                return "REAL";
            case T::LReal:
                return "LREAL";
            case T::Time:
                return "TIME";
            case T::LTime:
                return "LTIME";
            case T::Date:
                return "DATE";
            case T::TimeOfDay:
                return "TOD";
            case T::LTimeOfDay:
                return "LTOD";
            case T::DTL:
            case T::DateTime:
                return "DTL";
            case T::String:
                return "STRING";
            case T::WString:
                return "WSTRING";
            case T::Char:
                return "CHAR";
            case T::WChar:
                return "WCHAR";
            case T::Struct:
                return "STRUCT";
            case T::Counter:
                return "COUNTER";
            case T::Timer:
                return "TIMER";
            default:
                return "?";
        }
    }

    /// Recursively print fields into a table buffer.
    static void printFields(const std::vector<scl::DbField>& t_fields, int t_depth,
        std::vector<std::tuple<std::string, std::string, int, std::string>>& t_rows) {
        const std::string indent(static_cast<size_t>(t_depth) * 2, ' ');
        for (const auto& f : t_fields) {
            std::string type_col;
            if (!f.udt_name.empty()) {
                type_col = f.udt_name;
            } else {
                type_col = s7TypeLabel(f.type);
                if (f.count > 1)
                    type_col += fmt::format("[{}]", f.count);
            }
            int span = [&]() -> int {
                auto opt = s7codec::typeSpanBytes(f.type, f.count > 0 ? f.count : 1);
                return opt ? static_cast<int>(*opt) : 0;
            }();
            if (f.struct_size > 0)
                span = f.struct_size;
            t_rows.emplace_back(indent + f.name, type_col, f.offset, fmt::format("{} B", span));
            // Recurse into children
            if (!f.children.empty())
                printFields(f.children, t_depth + 1, t_rows);
        }
    }

    static void printFieldTable(const std::string& t_header, const std::vector<scl::DbField>& t_fields, int t_total_bytes) {

        // Build rows: {name, type, offset, size}
        std::vector<std::tuple<std::string, std::string, int, std::string>> t_rows;
        printFields(t_fields, 0, t_rows);

        // Compute column widths
        size_t w_name = 20, w_type = 10, w_off = 6, w_size = 8;
        for (auto& [n, t_t, o, t_s] : t_rows) {
            w_name = std::max(w_name, n.size() + 2);
            w_type = std::max(w_type, t_t.size() + 2);
            w_size = std::max(w_size, t_s.size() + 2);
        }
        const size_t total_w = w_name + w_type + w_off + w_size + 5;
        const std::string hline(total_w, '-');

        // Header
        fmt::print("\n");
        fmt::print(fg(fmt::color::steel_blue) | fmt::emphasis::bold, "  {}", t_header);
        fmt::print(" ({} bytes)\n", t_total_bytes);
        fmt::print(fg(fmt::color::dim_gray), "  {}\n", hline);
        fmt::print(fg(fmt::color::dark_gray) | fmt::emphasis::bold, "  {:<{}} {:<{}} {:>{}} {:<{}}\n", "Field", w_name, "Type", w_type,
            "Off", w_off, "Size", w_size);
        fmt::print(fg(fmt::color::dim_gray), "  {}\n", hline);

        // Rows — print color and padding separately so ANSI codes don't skew widths
        for (auto& [n, t_t, o, t_s] : t_rows) {
            bool is_nested = n.starts_with("  ");
            // Name column
            if (is_nested)
                fmt::print(fg(fmt::color::light_gray), "  {}", n);
            else
                fmt::print(fg(fmt::color::white) | fmt::emphasis::bold, "  {}", n);
            // Pad to w_name
            if (n.size() + 2 < w_name)
                fmt::print("{}", std::string(w_name - n.size() - 2, ' '));
            fmt::print(" ");
            // Type column
            fmt::print(fg(fmt::color::medium_aquamarine), "{}", t_t);
            if (t_t.size() < w_type)
                fmt::print("{}", std::string(w_type - t_t.size(), ' '));
            fmt::print(" ");
            // Offset column (right-aligned)
            auto off_str = fmt::format("{}", o);
            if (off_str.size() < w_off)
                fmt::print("{}", std::string(w_off - off_str.size(), ' '));
            fmt::print(fg(fmt::color::gold), "{}", off_str);
            fmt::print(" ");
            // Size column
            fmt::print(fg(fmt::color::light_sea_green), "{}\n", t_s);
        }
        fmt::print(fg(fmt::color::dim_gray), "  {}\n", hline);
    }

    void DBS() {
        const auto& schema = impl_->getSchema();
        const auto& dbs = schema.dbs();
        if (dbs.empty()) {
            fmt::print(fg(fmt::color::yellow), "  [PlcRuntime] No Data Blocks registered.\n");
            return;
        }
        fmt::print(fg(fmt::color::steel_blue) | fmt::emphasis::bold, "\n  ╔══ Data Blocks ({} registered) ══╗\n\n", dbs.size());
        for (const auto& [t_num, t_db] : dbs) {
            const std::string title =
                t_db.db_name.empty() ? fmt::format("DB{}  (unnamed)", t_num) : fmt::format("DB{}  {}", t_num, t_db.db_name);
            printFieldTable(title, t_db.fields, t_db.size_bytes);
        }
        fmt::print("\n");
    }

    void UDTS() {
        const auto& schema = impl_->getSchema();
        const auto& udts = schema.udts();
        if (udts.empty()) {
            fmt::print(fg(fmt::color::yellow), "  [PlcRuntime] No UDT definitions registered.\n");
            return;
        }
        fmt::print(fg(fmt::color::steel_blue) | fmt::emphasis::bold, "\n  ╔══ UDT Definitions ({} registered) ══╗\n\n", udts.size());
        for (const auto& udt : udts) {
            const std::string title = fmt::format("UDT{}  {}  ", udt.udt_number, udt.name);
            printFieldTable(title, udt.fields, udt.size_bytes);
        }
        fmt::print("\n");
    }

private:
    /// Resolve "DbName.Field.Sub" → (db_num, field_path) and call set().
    bool setDotted(const std::string& t_dotted, const std::string& t_json_val) {
        auto target = impl_->getSchema().parseFieldTarget(t_dotted);
        if (!target) {
            fmt::print(stderr, fg(fmt::color::red),
                "[PlcRuntime] setReal/setBool/setInt: cannot resolve '{}' — check DB name and field path\n", t_dotted);
            return false;
        }
        return set(target->db_number, target->field_path, t_json_val);
    }
    std::string getDotted(const std::string& t_dotted) const {
        auto target = impl_->getSchema().parseFieldTarget(t_dotted);
        if (!target) {
            fmt::print(stderr, fg(fmt::color::red), "[PlcRuntime] getReal: cannot resolve '{}'\n", t_dotted);
            return {};
        }
        return get(target->db_number, target->field_path);
    }

    ::sgrn::plcsim::runtime::PlcRuntimeSPtr impl_;
    std::unique_ptr<ScriptS7Connection> loopback_conn_;
};

} // namespace sgrn::s7shell::shell

namespace sgrn::s7shell::bindings
{
void stopTimersForEngine(asIScriptEngine* tp_engine);
void setHarnessScriptArgs(asIScriptEngine* tp_engine, std::vector<std::string> t_args);
void resetHarnessState(asIScriptEngine* tp_engine);
void noteHarnessFailure(asIScriptEngine* tp_engine, int t_code = 1);
bool harnessExplicitExit(asIScriptEngine* tp_engine);
int harnessExitCode(asIScriptEngine* tp_engine);
} // namespace sgrn::s7shell::bindings
