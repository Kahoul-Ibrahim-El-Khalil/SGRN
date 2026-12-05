#pragma once

#include <sgrn/utils/io-runtime.hpp>

#include <asio.hpp>
#include <cstddef>

namespace sgrn::gateway::core
{

/**
 * @brief Process-wide IO runtime for the gateway daemon.
 *
 * The reusable lifecycle lives in sgrn::utils::IoRuntime; this is only the
 * gateway's singleton handle onto it. Non-daemon contexts (tests, CLI tools)
 * should own an IoRuntime directly instead of reaching for this singleton.
 */
class GlobalContext {
public:
    static GlobalContext& instance() {
        static GlobalContext inst;
        return inst;
    }

    asio::io_context& io_context() {
        return runtime_.ioContext();
    }
    asio::thread_pool& worker_pool() {
        return runtime_.workerPool();
    }

    void run(size_t t_io_threads = 2, size_t /*t_worker_threads*/ = 2) {
        runtime_.run(t_io_threads);
    }

    void stop() {
        runtime_.stop();
    }

private:
    GlobalContext() = default;
    sgrn::utils::IoRuntime runtime_;
};

} // namespace sgrn::gateway::core
