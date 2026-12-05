#pragma once

#include <asio.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <shared_mutex>
#include <utility>
#include <vector>

namespace sgrn::utils
{

/**
 * @brief Ordered, copy-on-write publish/subscribe bus.
 *
 * Delivery is posted to a dedicated strand, so callbacks for every event run
 * sequentially in publish order even when the io_context is driven by many
 * threads. The subscriber list is immutable and shared: publish() takes one
 * shared_ptr snapshot (a refcount bump) instead of copying every callback,
 * while subscribe()/unsubscribe() rebuild the list — subscriptions are rare,
 * events are not.
 *
 * Generic over the event type; no JSON/twin/protocol knowledge, so it can be
 * reused by other daemons, CLI tools and tests.
 */
template <typename T>
class EventBus {
public:
    using SubscriberId = uint32_t;
    using Callback = std::function<void(const T&)>;

    explicit EventBus(asio::io_context& t_io)
        : strand_(asio::make_strand(t_io)) {
    }

    SubscriberId subscribe(Callback t_cb) {
        std::unique_lock lock(mutex_);
        const SubscriberId t_id = ++next_id_;
        auto next = std::make_shared<SubscriberList>(*subs_);
        next->emplace_back(t_id, std::move(t_cb));
        subs_ = std::move(next);
        return t_id;
    }

    void unsubscribe(SubscriberId t_id) {
        std::unique_lock lock(mutex_);
        auto next = std::make_shared<SubscriberList>(*subs_);
        next->erase(std::remove_if(next->begin(), next->end(), [t_id](const auto& t_entry) { return t_entry.first == t_id; }), next->end());
        subs_ = std::move(next);
    }

    /// Queue t_event for ordered delivery on the bus strand.
    void publish(T t_event) {
        auto shared_event = std::make_shared<T>(std::move(t_event));
        std::shared_ptr<const SubscriberList> snapshot;
        {
            std::shared_lock lock(mutex_);
            snapshot = subs_;
        }
        asio::post(strand_, [snapshot = std::move(snapshot), shared_event]() {
            for (const auto& [t_id, t_cb] : *snapshot)
                t_cb(*shared_event);
        });
    }

    /// Deliver synchronously on the calling thread (tests and teardown paths
    /// that cannot wait for the io_context). Ordering across concurrent
    /// callers is the caller's responsibility.
    void publishNow(const T& t_event) const {
        std::shared_ptr<const SubscriberList> snapshot;
        {
            std::shared_lock lock(mutex_);
            snapshot = subs_;
        }
        for (const auto& [t_id, t_cb] : *snapshot)
            t_cb(t_event);
    }

    std::size_t subscriberCount() const {
        std::shared_lock lock(mutex_);
        return subs_->size();
    }

private:
    using SubscriberList = std::vector<std::pair<SubscriberId, Callback>>;

    // Copy-on-write: publish() only copies the shared_ptr; subscribe() and
    // unsubscribe() build a fresh list.
    std::shared_ptr<const SubscriberList> subs_{std::make_shared<const SubscriberList>()};
    mutable std::shared_mutex mutex_;
    std::atomic<SubscriberId> next_id_{0};
    asio::strand<asio::io_context::executor_type> strand_;
};

} // namespace sgrn::utils
