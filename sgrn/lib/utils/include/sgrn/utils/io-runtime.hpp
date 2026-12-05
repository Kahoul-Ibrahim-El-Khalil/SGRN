#pragma once

#include <asio.hpp>

#include <cstddef>
#include <memory>
#include <thread>
#include <vector>

namespace sgrn::utils
{

/**
 * @brief Owns an asio::io_context, a worker pool, and the threads driving it.
 *
 * Generic: no gateway/telemetry knowledge, so tests, CLI tools and other
 * daemons can reuse it instead of re-implementing the same start/stop dance
 * (and the work-guard/join ordering that is easy to get wrong).
 *
 * The gateway's process-wide singleton is just a thin handle onto one of
 * these — see sgrn/gateway/core/GlobalContext.hpp.
 */
class IoRuntime {
public:
    explicit IoRuntime(std::size_t t_worker_threads = 2)
        : worker_pool_(t_worker_threads) {
    }

    IoRuntime(const IoRuntime&) = delete;
    IoRuntime& operator=(const IoRuntime&) = delete;

    asio::io_context& ioContext() noexcept {
        return io_ctx_;
    }

    asio::thread_pool& workerPool() noexcept {
        return worker_pool_;
    }

    /// Start t_io_threads threads running io_context(). Intended for the one
    /// startup call daemons make; stop() must be called before destruction
    /// once run() has been invoked.
    void run(std::size_t t_io_threads = 2) {
        work_guard_ = std::make_unique<asio::executor_work_guard<asio::io_context::executor_type>>(asio::make_work_guard(io_ctx_));
        for (std::size_t i = 0; i < t_io_threads; ++i)
            io_threads_.emplace_back([this]() { io_ctx_.run(); });
    }

    void stop() {
        work_guard_.reset();
        io_ctx_.stop();
        for (auto& t_thread : io_threads_) {
            if (t_thread.joinable())
                t_thread.join();
        }
        io_threads_.clear();
        worker_pool_.stop();
        worker_pool_.join();
    }

private:
    asio::io_context io_ctx_;
    std::unique_ptr<asio::executor_work_guard<asio::io_context::executor_type>> work_guard_;
    std::vector<std::thread> io_threads_;
    asio::thread_pool worker_pool_;
};

} // namespace sgrn::utils
