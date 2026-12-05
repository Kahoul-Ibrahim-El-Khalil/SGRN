#pragma once

#include <sgrn/utils/json-dom.hpp>

#include <sgrn/common/TreePath.hpp>
#include <sgrn/gateway/core/GlobalContext.hpp>
#include <sgrn/gateway/core/LeafFieldMeta.hpp>
#include <sgrn/utils/event-bus.hpp>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace sgrn::gateway::core
{

enum class EventType {
    LeafUpdate,    // Single tag update (for UI/REST)
    DeltaSnapshot, // Partial tree (for Cloud deltas)
    FullSnapshot   // Full plant image (for Cloud anchors)
};

/**
 * @brief Represents a single telemetry update event.
 */
struct TelemetryEvent {
    EventType type = EventType::LeafUpdate;
    uint16_t db = 0;
    std::string path;
    std::shared_ptr<std::string> json_value;
    TypedLeafPayload typed_leaf;
    uint64_t timestamp = 0;

    // Tier 1: Include specific dirty paths
    std::vector<sgrn::common::TreePath> dirty_paths;

    // DB numbers covered by a multi-DB DeltaSnapshot. Single-DB events
    // (LeafUpdate, per-DB snapshots) use `db` above; a coalesced
    // DeltaSnapshot leaves `db` at 0 and lists every dirty DB here so
    // per-DB consumers (binary WAL writer) can snapshot each image.
    // Empty for single-DB events.
    std::vector<uint16_t> dirty_dbs;

    // When true, json_value is already a flat numeric-keyed JSON object
    // {"<leaf_id>": value, ...} — WebSocket adapter must skip flattenNestedTree.
    bool is_flat = false;

    bool is_valid() const {
        return json_value != nullptr || (typed_leaf.bytes && typed_leaf.meta.valid);
    }

    /**
     * @brief Lazily-parsed shared DOM of json_value.
     *
     * Parsed at most once per event, on first use, and shared by every
     * subscriber that inspects the payload (WebSocket filtering,
     * persistence, ...). Paths that never inspect the DOM — e.g. the
     * WebSocket firehose, which forwards the string untouched — pay nothing.
     * All broker callbacks for one event run sequentially on the broker
     * strand, so no locking is needed around the mutable cache.
     *
     * @return Pointer to the parsed object DOM, or nullptr when the event
     * carries no usable JSON object. Callers fall back to their unfiltered
     * behavior on null, exactly as on a local parse failure.
     */
    const sgrn::json::dom::Document* parsedJson() const {
        if (!parsed_attempted_) {
            parsed_attempted_ = true;
            if (json_value && !json_value->empty()) {
                auto doc = std::make_shared<sgrn::json::dom::Document>();
                doc->parse(json_value->c_str());
                if (!doc->hasParseError() && doc->is_object())
                    parsed_cache_ = std::move(doc);
            }
        }
        return parsed_cache_.get();
    }

    // Implementation detail for parsedJson() — do not touch directly.
    // (Kept public: TelemetryEvent is constructed with designated
    // initializers at publish sites, which requires an aggregate.)
    mutable bool parsed_attempted_ = false;
    mutable std::shared_ptr<sgrn::json::dom::Document> parsed_cache_;
};

/**
 * @brief High-Performance Telemetry Broker for Gateway.
 *
 * ARCHITECTURAL NOTE: Shared Event Model
 * ──────────────────────────────────────
 * All northbound adapters (WebSocket, Persistence, DatastoreBridge, OPC-UA)
 * subscribe to the SAME TelemetryEvent stream. When a dirty path changes:
 *
 *   1. PlcState::getDeltaSnapshot() serializes the delta ONCE to JSON
 *   2. TelemetryBroker::publish() broadcasts a shared_ptr<string> to all subscribers
 *   3. Each subscriber processes the JSON independently:
 *      - WebSocketAdapter: sends directly (zero-copy) or filters fields (shared DOM + re-serialize)
 *      - PersistenceService: shared DOM, applies namespace filter, re-serializes fields, compresses
 *      - DatastoreBridge: consumes WAL files, not telemetry (unaffected)
 *      - OPC-UA adapter: typed_leaf payloads, not JSON (unaffected)
 *
 * The parsed DOM is built LAZILY and at most once per event
 * (TelemetryEvent::parsedJson(), shared by all subscribers). Paths that
 * never inspect the payload — e.g. the WebSocket firehose — pay nothing.
 *
 * This keeps the loose-coupling PRO (subscribers stay independent) while
 * removing the old CON (one full JSON parse per inspecting subscriber).
 *
 * PERFORMANCE IMPLICATIONS:
 *   - WebSocket firehose: ~0μs overhead (optimal)
 *   - WebSocket field-filtered: one shared parse + filter + re-serialize
 *   - Persistence: shared parse + filter + re-serialize + compress
 *   - The compression step dominates; parsing overhead is ~25-30% of total cost.
 *
 * If you need to optimize, consider:
 *   - Increasing atomic_window_ms to reduce parse/compress frequency
 *   - Using namespaces filter aggressively to reduce persistence work
 */
class TelemetryBroker {
public:
    using Bus = sgrn::utils::EventBus<TelemetryEvent>;
    using SubscriberId = Bus::SubscriberId;
    using Callback = Bus::Callback;

    static TelemetryBroker& instance() {
        static TelemetryBroker inst;
        return inst;
    }

    SubscriberId subscribe(Callback t_cb) {
        return bus_.subscribe(std::move(t_cb));
    }

    void unsubscribe(SubscriberId t_id) {
        bus_.unsubscribe(t_id);
    }

    /// Ordered delivery on a single strand: all events are dequeued in the
    /// exact order they were published, so subscribers need no mutex and the
    /// S7 polling thread is never blocked by a slow subscriber.
    void publish(TelemetryEvent t_event) {
        bus_.publish(std::move(t_event));
    }

    /// Thread-local Glaze JSON DOM buffer stream to eliminate malloc/free churn on telemetry ticks
    static sgrn::json::dom::StringBuffer& threadLocalStringBuffer() {
        thread_local sgrn::json::dom::StringBuffer sb;
        sb.clear();
        return sb;
    }

private:
    TelemetryBroker()
        : bus_(sgrn::gateway::core::GlobalContext::instance().io_context()) {
    }

    Bus bus_;
};

} // namespace sgrn::gateway::core
