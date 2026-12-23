// =============================================================================
// Timers.cpp — Async Timer, setInterval, and setTimeout bindings for s7shell
//
// Lets scripts schedule periodic or one-shot AngelScript callbacks without
// polling loops:
//
//   void poll() { rt.sync(); ds.syncDir("./wal", "/plant/wal"); }
//   Timer@ t = setInterval(poll, 1000);
//   setTimeout(stopAllTimers, 10000);
//   sleep(10500);
//
// All callbacks on the same engine are serialized under a per-engine execution
// mutex so shared script globals do not race across timer threads. Active
// timers are cleanly stopped before DiscardModule("main") or engine shutdown.
// =============================================================================

#include <sgrn/s7shell/bindings/registration.hpp>

#include <fmt/color.h>
#include <fmt/format.h>
#include <algorithm>
#include <angelscript.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace sgrn::s7shell::bindings
{

using sgrn::s7shell::AngelScriptObject;

namespace
{

constexpr asPWORD kTimerRegistryUserDataId = 0x5347544D; // "SGTM"

struct TimerControl;

struct TimerRegistry {
    std::mutex exec_mu;
    std::mutex list_mu;
    std::vector<std::shared_ptr<TimerControl>> timers;
    std::atomic<size_t> active_workers{0};
    std::mutex workers_mu;
    std::condition_variable workers_cv;

    void track(const std::shared_ptr<TimerControl>& t_ctrl);
    void untrack(const TimerControl* tp_ctrl);
    void stopAll();
};

struct TimerControl : public std::enable_shared_from_this<TimerControl> {
    asIScriptEngine* engine{nullptr};
    TimerRegistry* registry{nullptr};
    asIScriptFunction* fn{nullptr};
    uint32_t interval_ms{0};
    bool repeat{true};

    std::atomic<bool> stop_requested{false};
    std::atomic<bool> running{false};
    std::atomic<uint64_t> count{0};

    std::mutex state_mu;
    std::condition_variable cv;
    std::thread worker;

    ~TimerControl() {
        releaseFn();
    }

    void releaseFn() {
        if (fn) {
            fn->Release();
            fn = nullptr;
        }
    }

    void start() {
        std::lock_guard<std::mutex> lock(state_mu);
        if (running.load(std::memory_order_acquire) || !fn || !engine || !registry)
            return;

        if (worker.joinable()) {
            if (worker.get_id() == std::this_thread::get_id())
                worker.detach();
            else
                worker.join();
        }

        stop_requested.store(false, std::memory_order_release);
        running.store(true, std::memory_order_release);
        registry->track(shared_from_this());

        auto self = shared_from_this();
        worker = std::thread([self]() { self->runLoop(); });
    }

    void stop(bool t_release_fn = false) {
        std::thread to_join;
        {
            std::lock_guard<std::mutex> lock(state_mu);
            stop_requested.store(true, std::memory_order_release);
            cv.notify_all();
            if (worker.joinable()) {
                if (worker.get_id() == std::this_thread::get_id()) {
                    worker.detach();
                } else {
                    to_join = std::move(worker);
                }
            }
        }

        if (to_join.joinable())
            to_join.join();

        if (registry)
            registry->untrack(this);

        if (t_release_fn) {
            std::lock_guard<std::mutex> exec_lock(registry ? registry->exec_mu : dummy_mu_);
            std::lock_guard<std::mutex> state_lock(state_mu);
            releaseFn();
        }
    }

private:
    void runLoop() {
        struct WorkerGuard {
            TimerRegistry* reg;
            asIScriptContext* ctx{nullptr};
            ~WorkerGuard() {
                if (ctx)
                    ctx->Release();
                // Release AngelScript's per-thread TLS state on this worker
                // thread before it exits (the TLS key has no destructor).
                asThreadCleanup();
                if (reg) {
                    reg->active_workers.fetch_sub(1, std::memory_order_acq_rel);
                    reg->workers_cv.notify_all();
                }
            }
        };

        registry->active_workers.fetch_add(1, std::memory_order_acq_rel);
        WorkerGuard guard{registry, engine->CreateContext()};

        const auto period = std::chrono::milliseconds(std::max<uint32_t>(1, interval_ms));
        auto next_fire = std::chrono::steady_clock::now() + period;

        while (!stop_requested.load(std::memory_order_acquire)) {
            {
                std::unique_lock<std::mutex> lock(state_mu);
                cv.wait_until(lock, next_fire, [this]() { return stop_requested.load(std::memory_order_acquire); });
            }
            if (stop_requested.load(std::memory_order_acquire))
                break;

            {
                std::lock_guard<std::mutex> exec_lock(registry->exec_mu);
                if (stop_requested.load(std::memory_order_acquire) || !fn || !guard.ctx)
                    break;
                if (guard.ctx->Prepare(fn) >= 0) {
                    const int r = guard.ctx->Execute();
                    if (r == asEXECUTION_EXCEPTION) {
                        int col = 0;
                        const int line = guard.ctx->GetExceptionLineNumber(&col);
                        const char* name = "?";
                        if (auto* ef = guard.ctx->GetExceptionFunction())
                            name = ef->GetName();
                        fmt::print(stderr, fg(fmt::color::red), "[Timer] Exception in {}() at {}:{} — {}\n", name, line, col,
                            guard.ctx->GetExceptionString());
                        noteHarnessFailure(engine, 1);
                    }
                    count.fetch_add(1, std::memory_order_relaxed);
                }
                guard.ctx->Unprepare();
            }

            if (!repeat)
                break;

            next_fire += period;
            const auto now = std::chrono::steady_clock::now();
            if (next_fire < now)
                next_fire = now + period;
        }

        running.store(false, std::memory_order_release);
        registry->untrack(this);
    }

    inline static std::mutex dummy_mu_;
};

void TimerRegistry::track(const std::shared_ptr<TimerControl>& t_ctrl) {
    std::lock_guard<std::mutex> lock(list_mu);
    for (const auto& existing : timers) {
        if (existing.get() == t_ctrl.get())
            return;
    }
    timers.push_back(t_ctrl);
}

void TimerRegistry::untrack(const TimerControl* tp_ctrl) {
    std::lock_guard<std::mutex> lock(list_mu);
    timers.erase(
        std::remove_if(timers.begin(), timers.end(), [tp_ctrl](const auto& item) { return !item || item.get() == tp_ctrl; }), timers.end());
}

void TimerRegistry::stopAll() {
    std::vector<std::shared_ptr<TimerControl>> snapshot;
    {
        std::lock_guard<std::mutex> lock(list_mu);
        snapshot.swap(timers);
    }
    for (const auto& ctrl : snapshot) {
        if (ctrl)
            ctrl->stop(false);
    }
    // Wait until any self-detached workers have exited AS execution cleanly.
    std::unique_lock<std::mutex> wlock(workers_mu);
    workers_cv.wait(wlock, [this]() { return active_workers.load(std::memory_order_acquire) == 0; });
    for (const auto& ctrl : snapshot) {
        if (ctrl)
            ctrl->releaseFn();
    }
}

TimerRegistry* getRegistry(asIScriptEngine* tp_engine) {
    return tp_engine ? static_cast<TimerRegistry*>(tp_engine->GetUserData(kTimerRegistryUserDataId)) : nullptr;
}

void cleanupTimerRegistry(asIScriptEngine* tp_engine) {
    auto* p_reg = getRegistry(tp_engine);
    if (!p_reg)
        return;
    p_reg->stopAll();
    delete p_reg;
    tp_engine->SetUserData(nullptr, kTimerRegistryUserDataId);
}

} // namespace

class TimerWrapper : public AngelScriptObject {
public:
    TimerWrapper(asIScriptEngine* tp_engine, TimerRegistry* tp_registry, asIScriptFunction* tp_fn, uint32_t t_interval_ms, bool t_repeat)
        : ctrl_(std::make_shared<TimerControl>()) {
        ctrl_->engine = tp_engine;
        ctrl_->registry = tp_registry;
        ctrl_->fn = tp_fn; // ownership transferred from AS funcdef@ parameter
        ctrl_->interval_ms = t_interval_ms;
        ctrl_->repeat = t_repeat;
    }

    void start() {
        ctrl_->start();
    }

    void stop() {
        ctrl_->stop(false);
    }

    bool isRunning() const {
        return ctrl_->running.load(std::memory_order_acquire);
    }

    bool isRepeating() const {
        return ctrl_->repeat;
    }

    uint32_t intervalMs() const {
        return ctrl_->interval_ms;
    }

    uint64_t count() const {
        return ctrl_->count.load(std::memory_order_relaxed);
    }

private:
    std::shared_ptr<TimerControl> ctrl_;
};

static TimerWrapper* makeTimer(asIScriptFunction* tp_fn, uint32_t t_interval_ms, bool t_repeat, bool t_autostart) {
    asIScriptContext* p_ctx = asGetActiveContext();
    asIScriptEngine* p_engine = p_ctx ? p_ctx->GetEngine() : nullptr;
    TimerRegistry* p_reg = getRegistry(p_engine);

    if (!tp_fn) {
        if (p_ctx)
            p_ctx->SetException("Timer: callback handle must not be null");
        return nullptr;
    }
    if (!p_engine || !p_reg) {
        tp_fn->Release();
        if (p_ctx)
            p_ctx->SetException("Timer: script engine registry unavailable");
        return nullptr;
    }
    if (t_interval_ms == 0) {
        t_interval_ms = 1;
    }

    auto* p_timer = new TimerWrapper(p_engine, p_reg, tp_fn, t_interval_ms, t_repeat);
    if (t_autostart)
        p_timer->start();
    return p_timer;
}

static TimerWrapper* Timer_Factory(asIScriptFunction* tp_fn, uint32_t t_interval_ms, bool t_repeat) {
    return makeTimer(tp_fn, t_interval_ms, t_repeat, false);
}

static TimerWrapper* fn_setInterval(asIScriptFunction* tp_fn, uint32_t t_interval_ms) {
    return makeTimer(tp_fn, t_interval_ms, true, true);
}

static TimerWrapper* fn_setTimeout(asIScriptFunction* tp_fn, uint32_t t_delay_ms) {
    return makeTimer(tp_fn, t_delay_ms, false, true);
}

static void fn_clearTimer(TimerWrapper* tp_timer) {
    if (tp_timer) {
        tp_timer->stop();
        tp_timer->release();
    }
}

static void fn_stopAllTimers() {
    if (auto* p_ctx = asGetActiveContext()) {
        stopTimersForEngine(p_ctx->GetEngine());
    }
}

void stopTimersForEngine(asIScriptEngine* tp_engine) {
    if (auto* p_reg = getRegistry(tp_engine))
        p_reg->stopAll();
}

Result<void, std::string> registerTimerTypes(asIScriptEngine* tp_engine) {
    int r = 0;

    if (!getRegistry(tp_engine)) {
        tp_engine->SetUserData(new TimerRegistry(), kTimerRegistryUserDataId);
        tp_engine->SetEngineUserDataCleanupCallback(cleanupTimerRegistry, kTimerRegistryUserDataId);
    }

    SGRN_AS_REG(tp_engine->RegisterFuncdef("void TimerCallback()"));

    SGRN_AS_TYPE(tp_engine, "Timer");
    SGRN_AS_REFCOUNTED(tp_engine, "Timer", TimerWrapper);

    SGRN_AS_REG(tp_engine->RegisterObjectBehaviour(
        "Timer", asBEHAVE_FACTORY, "Timer@ f(TimerCallback@, uint, bool repeat = true)", asFUNCTION(Timer_Factory), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("Timer", "void start()", asMETHOD(TimerWrapper, start), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("Timer", "void stop()", asMETHOD(TimerWrapper, stop), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("Timer", "bool isRunning() const", asMETHOD(TimerWrapper, isRunning), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("Timer", "bool isRepeating() const", asMETHOD(TimerWrapper, isRepeating), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("Timer", "uint intervalMs() const", asMETHOD(TimerWrapper, intervalMs), asCALL_THISCALL));
    SGRN_AS_REG(tp_engine->RegisterObjectMethod("Timer", "uint64 count() const", asMETHOD(TimerWrapper, count), asCALL_THISCALL));

    SGRN_AS_REG(tp_engine->RegisterGlobalFunction("Timer@ setInterval(TimerCallback@, uint)", asFUNCTION(fn_setInterval), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction("Timer@ setTimeout(TimerCallback@, uint)", asFUNCTION(fn_setTimeout), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction("void clearTimer(Timer@)", asFUNCTION(fn_clearTimer), asCALL_CDECL));
    SGRN_AS_REG(tp_engine->RegisterGlobalFunction("void stopAllTimers()", asFUNCTION(fn_stopAllTimers), asCALL_CDECL));

    return {};
}

} // namespace sgrn::s7shell::bindings
