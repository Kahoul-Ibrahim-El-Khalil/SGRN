// =============================================================================
// Harness.cpp — Test assertions, condition waiting, shutdown signals & CLI args
//
// Turns s7shell scripts into deterministic CI/HIL test harnesses with:
//   - Assertions: assert, assertTrue, assertFalse, assertEq, assertNear, fail
//   - Exit control: exit(code), harnessExitCode(engine)
//   - Test runner: runTest("name", TestFn@)
//   - Sync primitives: waitUntil(CondFn@, timeoutMs, pollMs), waitForShutdown()
//   - Script CLI arguments: args(), argCount(), arg(idx)
// =============================================================================

#include <sgrn/s7shell/bindings/registration.hpp>

#include <fmt/color.h>
#include <fmt/format.h>
#include <angelscript.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <scriptarray/scriptarray.h>
#include <string>
#include <thread>
#include <vector>

namespace sgrn::s7shell::bindings
{

namespace
{

constexpr asPWORD kHarnessUserDataId = 0x53474852; // "SGHR"

std::atomic<bool> g_shutdown_requested{false};
std::atomic<bool> g_signal_installed{false};

extern "C" void onShutdownSignal(int /*t_sig*/) {
    g_shutdown_requested.store(true, std::memory_order_release);
}

void installSignalHandlers() {
    bool expected = false;
    if (g_signal_installed.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        std::signal(SIGINT, onShutdownSignal);
        std::signal(SIGTERM, onShutdownSignal);
    }
}

struct HarnessState {
    int exit_code{0};
    bool has_failed{false};
    bool explicit_exit{false};
    int tests_passed{0};
    int tests_failed{0};
    std::vector<std::string> script_args;
};

HarnessState* getHarnessState(asIScriptEngine* tp_engine) {
    return tp_engine ? static_cast<HarnessState*>(tp_engine->GetUserData(kHarnessUserDataId)) : nullptr;
}

void cleanupHarnessState(asIScriptEngine* tp_engine) {
    if (auto* p_state = getHarnessState(tp_engine)) {
        delete p_state;
        tp_engine->SetUserData(nullptr, kHarnessUserDataId);
    }
}

void raiseFailure(const std::string& t_msg) {
    asIScriptContext* p_ctx = asGetActiveContext();
    if (p_ctx) {
        if (auto* p_state = getHarnessState(p_ctx->GetEngine())) {
            p_state->has_failed = true;
            if (p_state->exit_code == 0)
                p_state->exit_code = 1;
        }
        p_ctx->SetException(t_msg.c_str());
    }
}

void fn_fail(const std::string& t_msg) {
    raiseFailure(t_msg.empty() ? "Assertion failed" : t_msg);
}

void fn_assert(bool t_cond, const std::string& t_msg) {
    if (!t_cond)
        raiseFailure(t_msg.empty() ? "Assertion failed" : t_msg);
}

void fn_assertTrue(bool t_cond, const std::string& t_msg) {
    if (!t_cond)
        raiseFailure(t_msg.empty() ? "Expected true, got false" : t_msg);
}

void fn_assertFalse(bool t_cond, const std::string& t_msg) {
    if (t_cond)
        raiseFailure(t_msg.empty() ? "Expected false, got true" : t_msg);
}

void fn_assertEqInt(int64_t t_actual, int64_t t_expected, const std::string& t_msg) {
    if (t_actual != t_expected) {
        const std::string base = fmt::format("assertEq failed: expected {}, got {}", t_expected, t_actual);
        raiseFailure(t_msg.empty() ? base : fmt::format("{} ({})", base, t_msg));
    }
}

void fn_assertEqUInt(uint64_t t_actual, uint64_t t_expected, const std::string& t_msg) {
    if (t_actual != t_expected) {
        const std::string base = fmt::format("assertEq failed: expected {}, got {}", t_expected, t_actual);
        raiseFailure(t_msg.empty() ? base : fmt::format("{} ({})", base, t_msg));
    }
}

void fn_assertEqStr(const std::string& t_actual, const std::string& t_expected, const std::string& t_msg) {
    if (t_actual != t_expected) {
        const std::string base = fmt::format("assertEq failed: expected \"{}\", got \"{}\"", t_expected, t_actual);
        raiseFailure(t_msg.empty() ? base : fmt::format("{} ({})", base, t_msg));
    }
}

void fn_assertEqBool(bool t_actual, bool t_expected, const std::string& t_msg) {
    if (t_actual != t_expected) {
        const std::string base = fmt::format("assertEq failed: expected {}, got {}", t_expected, t_actual);
        raiseFailure(t_msg.empty() ? base : fmt::format("{} ({})", base, t_msg));
    }
}

void fn_assertNear(double t_actual, double t_expected, double t_eps, const std::string& t_msg) {
    const double diff = std::abs(t_actual - t_expected);
    if (std::isnan(diff) || diff > t_eps) {
        const std::string base = fmt::format("assertNear failed: expected {} +/- {}, got {}", t_expected, t_eps, t_actual);
        raiseFailure(t_msg.empty() ? base : fmt::format("{} ({})", base, t_msg));
    }
}

void fn_exit(int t_code) {
    asIScriptContext* p_ctx = asGetActiveContext();
    if (p_ctx) {
        if (auto* p_state = getHarnessState(p_ctx->GetEngine())) {
            p_state->explicit_exit = true;
            p_state->exit_code = t_code;
            if (t_code != 0)
                p_state->has_failed = true;
        }
        p_ctx->Abort();
    }
}

bool fn_waitUntil(asIScriptFunction* tp_cond, uint32_t t_timeout_ms, uint32_t t_poll_ms) {
    asIScriptContext* p_caller = asGetActiveContext();
    if (!tp_cond) {
        if (p_caller)
            p_caller->SetException("waitUntil: condition callback must not be null");
        return false;
    }

    asIScriptEngine* p_engine = p_caller ? p_caller->GetEngine() : nullptr;
    if (!p_engine) {
        tp_cond->Release();
        return false;
    }

    asIScriptContext* p_ctx = p_engine->CreateContext();
    const auto sleep_step = std::chrono::milliseconds(std::max<uint32_t>(1, t_poll_ms));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(t_timeout_ms);

    bool matched = false;
    while (!g_shutdown_requested.load(std::memory_order_acquire)) {
        if (p_ctx->Prepare(tp_cond) < 0)
            break;
        const int r = p_ctx->Execute();
        if (r == asEXECUTION_FINISHED) {
            if (p_ctx->GetReturnByte() != 0) {
                matched = true;
                break;
            }
        } else if (r == asEXECUTION_EXCEPTION) {
            int col = 0;
            const int line = p_ctx->GetExceptionLineNumber(&col);
            fmt::print(stderr, fg(fmt::color::red), "[waitUntil] Exception at {}:{} — {}\n", line, col, p_ctx->GetExceptionString());
            if (auto* p_state = getHarnessState(p_engine)) {
                p_state->has_failed = true;
                if (p_state->exit_code == 0)
                    p_state->exit_code = 1;
            }
            break;
        } else {
            break;
        }

        if (std::chrono::steady_clock::now() >= deadline)
            break;
        std::this_thread::sleep_for(sleep_step);
    }

    p_ctx->Release();
    tp_cond->Release();
    return matched;
}

void fn_waitForShutdown() {
    installSignalHandlers();
    while (!g_shutdown_requested.load(std::memory_order_acquire)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

bool fn_runTest(const std::string& t_name, asIScriptFunction* tp_fn) {
    asIScriptContext* p_caller = asGetActiveContext();
    if (!tp_fn) {
        if (p_caller)
            p_caller->SetException("runTest: test function handle must not be null");
        return false;
    }

    asIScriptEngine* p_engine = p_caller ? p_caller->GetEngine() : nullptr;
    HarnessState* p_state = getHarnessState(p_engine);
    if (!p_engine) {
        tp_fn->Release();
        return false;
    }

    bool passed = false;
    asIScriptContext* p_ctx = p_engine->CreateContext();
    if (p_ctx->Prepare(tp_fn) >= 0) {
        const int r = p_ctx->Execute();
        if (r == asEXECUTION_FINISHED) {
            passed = true;
        } else if (r == asEXECUTION_EXCEPTION) {
            int col = 0;
            const int line = p_ctx->GetExceptionLineNumber(&col);
            fmt::print(stderr, fg(fmt::color::red), "[FAIL] {} ({}:{}) — {}\n", t_name, line, col, p_ctx->GetExceptionString());
        } else {
            fmt::print(stderr, fg(fmt::color::red), "[FAIL] {} (execution aborted/state={})\n", t_name, r);
        }
    }
    p_ctx->Release();
    tp_fn->Release();

    if (passed) {
        fmt::print(fg(fmt::color::green), "[PASS] {}\n", t_name);
        if (p_state)
            ++p_state->tests_passed;
    } else if (p_state) {
        ++p_state->tests_failed;
        p_state->has_failed = true;
        if (p_state->exit_code == 0)
            p_state->exit_code = 1;
    }
    return passed;
}

CScriptArray* fn_args() {
    asIScriptContext* p_ctx = asGetActiveContext();
    asIScriptEngine* p_engine = p_ctx ? p_ctx->GetEngine() : nullptr;
    if (!p_engine)
        return nullptr;

    asITypeInfo* p_ti = p_engine->GetTypeInfoByDecl("array<string>");
    CScriptArray* p_arr = CScriptArray::Create(p_ti);
    if (auto* p_state = getHarnessState(p_engine)) {
        for (const auto& s : p_state->script_args) {
            std::string copy = s;
            p_arr->InsertLast(&copy);
        }
    }
    return p_arr;
}

uint32_t fn_argCount() {
    asIScriptContext* p_ctx = asGetActiveContext();
    auto* p_state = p_ctx ? getHarnessState(p_ctx->GetEngine()) : nullptr;
    return p_state ? static_cast<uint32_t>(p_state->script_args.size()) : 0u;
}

std::string fn_arg(uint32_t t_idx) {
    asIScriptContext* p_ctx = asGetActiveContext();
    auto* p_state = p_ctx ? getHarnessState(p_ctx->GetEngine()) : nullptr;
    if (!p_state || t_idx >= p_state->script_args.size())
        return {};
    return p_state->script_args[t_idx];
}

} // namespace

void setHarnessScriptArgs(asIScriptEngine* tp_engine, std::vector<std::string> t_args) {
    if (auto* p_state = getHarnessState(tp_engine))
        p_state->script_args = std::move(t_args);
}

void resetHarnessState(asIScriptEngine* tp_engine) {
    g_shutdown_requested.store(false, std::memory_order_release);
    if (auto* p_state = getHarnessState(tp_engine)) {
        p_state->exit_code = 0;
        p_state->has_failed = false;
        p_state->explicit_exit = false;
        p_state->tests_passed = 0;
        p_state->tests_failed = 0;
    }
}

void noteHarnessFailure(asIScriptEngine* tp_engine, int t_code) {
    if (auto* p_state = getHarnessState(tp_engine)) {
        p_state->has_failed = true;
        if (p_state->exit_code == 0)
            p_state->exit_code = t_code != 0 ? t_code : 1;
    }
}

bool harnessExplicitExit(asIScriptEngine* tp_engine) {
    auto* p_state = getHarnessState(tp_engine);
    return p_state && p_state->explicit_exit;
}

int harnessExitCode(asIScriptEngine* tp_engine) {
    auto* p_state = getHarnessState(tp_engine);
    if (!p_state)
        return 0;
    if (p_state->tests_passed + p_state->tests_failed > 0) {
        fmt::print(p_state->tests_failed == 0 ? fg(fmt::color::green) : fg(fmt::color::red), "[Harness] {} passed, {} failed\n",
            p_state->tests_passed, p_state->tests_failed);
    }
    return p_state->exit_code;
}

Result<void, std::string> registerHarnessTypes(asIScriptEngine* tp_engine) {
    int r = 0;

    if (!getHarnessState(tp_engine)) {
        tp_engine->SetUserData(new HarnessState(), kHarnessUserDataId);
        tp_engine->SetEngineUserDataCleanupCallback(cleanupHarnessState, kHarnessUserDataId);
    }

    SGRN_AS_REG(tp_engine->RegisterFuncdef("bool CondFn()"));
    SGRN_AS_REG(tp_engine->RegisterFuncdef("void TestFn()"));

    SGRN_AS_REG(
        tp_engine->RegisterGlobalFunction("void fail(const string &in msg = \"Assertion failed\")", asFUNCTION(fn_fail), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction(
        "void assert(bool cond, const string &in msg = \"Assertion failed\")", asFUNCTION(fn_assert), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction(
        "void assertTrue(bool cond, const string &in msg = \"Expected true\")", asFUNCTION(fn_assertTrue), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction(
        "void assertFalse(bool cond, const string &in msg = \"Expected false\")", asFUNCTION(fn_assertFalse), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction(
        "void assertEq(int64 actual, int64 expected, const string &in msg = \"\")", asFUNCTION(fn_assertEqInt), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction(
        "void assertEq(uint64 actual, uint64 expected, const string &in msg = \"\")", asFUNCTION(fn_assertEqUInt), asCALL_CDECL));
    SGRN_AS_REG(
        tp_engine->RegisterGlobalFunction("void assertEq(const string &in actual, const string &in expected, const string &in msg = \"\")",
            asFUNCTION(fn_assertEqStr), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction(
        "void assertEq(bool actual, bool expected, const string &in msg = \"\")", asFUNCTION(fn_assertEqBool), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction(
        "void assertNear(double actual, double expected, double eps = 0.0001, const string &in msg = \"\")", asFUNCTION(fn_assertNear),
        asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction("void exit(int code = 0)", asFUNCTION(fn_exit), asCALL_CDECL));

    SGRN_AS_REG(tp_engine->RegisterGlobalFunction(
        "bool waitUntil(CondFn@ cond, uint timeoutMs = 5000, uint pollMs = 20)", asFUNCTION(fn_waitUntil), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction("void waitForShutdown()", asFUNCTION(fn_waitForShutdown), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction("bool runTest(const string &in name, TestFn@ fn)", asFUNCTION(fn_runTest), asCALL_CDECL));

    SGRN_AS_REG(tp_engine->RegisterGlobalFunction("array<string>@ args()", asFUNCTION(fn_args), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction("uint argCount()", asFUNCTION(fn_argCount), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction("string arg(uint index)", asFUNCTION(fn_arg), asCALL_CDECL));

    return {};
}

} // namespace sgrn::s7shell::bindings
