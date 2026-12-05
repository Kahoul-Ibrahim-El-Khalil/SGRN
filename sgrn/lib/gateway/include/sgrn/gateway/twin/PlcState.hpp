#pragma once

#include <sgrn/utils/json-dom.hpp>
// REVAMP-1: New file — PlcState.hpp replaces sgrn/core Registry.hpp for s7 use.
// Lives in sgrn::gateway::twin namespace. sgrn::Registry kept for sgrn/opc consumers.

#include <sgrn/common/TreePath.hpp>
#include <sgrn/gateway/twin/PlcCommand.hpp>
#include <sgrn/gateway/twin/PlcNode.hpp>
#include <sgrn/structures/ArenaTree.hpp>
#include <sgrn/structures/Registry.hpp>
#include <sgrn/types/UniversalType.hpp>
#include <sgrn/utils/endianess.hpp>
#include <sgrn/utils/time.hpp>
#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <map>
#include <memory>
#include <optional>
#include <s7codec/codec.hpp>
#include <s7codec/types.hpp>
#include <shared_mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>
namespace sgrn::gateway::twin
{
class PlcState;

using TreePath = ::sgrn::common::TreePath;
using TreePathHash = ::sgrn::common::TreePathHash;
using TreePathEqual = ::sgrn::common::TreePathEqual;

using DbEntry = ::sgrn::ArenaTree::Segment;
using LockMode = ::sgrn::ArenaTree::LockMode;
using ScopedLock = ::sgrn::ArenaTree::SegmentLock;

/**
 * @brief Unified Digital Twin state for the S7 gateway.
 *
 * Replaces sgrn::Registry. Owns a PlcArena (flat byte buffer) and a map
 * of PlcNode trees that describe the semantic layout of each DB.
 */
/**
 * @brief Core Semantic Data Model mapping symbolic paths to raw memory.
 *
 * Architectural Relationship:
 * ───────────────────────────
 * PlcState holds the semantic tree of the entire PLC configuration
 * (e.g., ReactorCore/speed). It maintains `PlcNode` objects which
 * map string paths to byte offsets in the `PlcArena`.
 *
 * - PlcArena (Base class Registry): Provides the raw sequential byte buffer.
 * - PlcMemory: The OT bridge. Updates the bytes in PlcArena, and uses
 *   PlcState to know where those bytes map semantically.
 * - TreeCacheEngine: Uses PlcState to lookup nodes by path to generate JSON.
 * - TelemetryBroker: PlcState generates `DeltaSnapshot` JSON for the broker.
 */
class PlcState {
public:
    PlcState();

    // ── Arena (has-a, was base Registry) ─────────────────────────────────────
    ::sgrn::ArenaTree& tree() {
        return arena_;
    }
    const ::sgrn::ArenaTree& tree() const {
        return arena_;
    }

    // ── DB Registration ───────────────────────────────────────────────────────

    /**
     * @brief Add a PlcNode (DB or field) to the state store.
     */
    void add(PlcNode t_node, const std::string& t_parent_path = "", std::optional<size_t> t_fixed_offset = std::nullopt);

    // ── Accessors ─────────────────────────────────────────────────────────────

    void registerSegment(const std::string& t_name, uint16_t t_id, size_t t_size_bytes) {
        tree().registerSegment(t_name, t_id, t_size_bytes);
        if (DbEntry* p_entry = findSegmentById(t_id))
            insertArenaRange(p_entry);
    }
    DbEntry* findSegmentById(uint16_t t_id) {
        auto it = tree().segments_by_id().find(t_id);
        return it != tree().segments_by_id().end() ? it->second : nullptr;
    }
    DbEntry* findSegmentByName(const std::string& t_name) {
        auto it = tree().segments().find(t_name);
        return it != tree().segments().end() ? it->second.get() : nullptr;
    }
    const std::map<std::string, std::unique_ptr<DbEntry>>& segments() const {
        return tree().segments();
    }
    auto lockSegments(const std::vector<uint32_t>& t_ids, LockMode t_mode) {
        return tree().lockSegments(t_ids, t_mode);
    }
    uint8_t* arenaData() {
        return tree().data();
    }
    const uint8_t* arenaData() const {
        return tree().data();
    }
    size_t arenaSize() const {
        return tree().size();
    }
    ::sgrn::ArenaTree& getArenaTree() {
        return tree();
    }
    const ::sgrn::ArenaTree& getArenaTree() const {
        return tree();
    }

    static inline constexpr std::array<uint8_t, 256> k_uppercase_table = []() {
        std::array<uint8_t, 256> table{};
        for (size_t i = 0; i < 256; ++i) {
            table[i] = (i >= 'a' && i <= 'z') ? static_cast<uint8_t>(i - 'a' + 'A') : static_cast<uint8_t>(i);
        }
        return table;
    }();

    struct CaseInsensitiveHash {
        size_t operator()(const std::string& t_s) const noexcept {
            size_t h = 14695981039346656037ULL;
            for (char c : t_s) {
                const uint8_t uc = k_uppercase_table[static_cast<uint8_t>(c)];
                h = (h ^ uc) * 1099511628211ULL;
            }
            return h;
        }
    };
    struct CaseInsensitiveEqual {
        bool operator()(const std::string& t_a, const std::string& t_b) const noexcept {
            if (t_a.size() != t_b.size())
                return false;
            for (size_t i = 0; i < t_a.size(); ++i) {
                if (k_uppercase_table[static_cast<uint8_t>(t_a[i])] != k_uppercase_table[static_cast<uint8_t>(t_b[i])])
                    return false;
            }
            return true;
        }
    };

    const PlcNode* find(const std::string& t_path) const; // REVAMP-10: O(1) hashed lookup

    using NodeMap = ankerl::unordered_dense::map<std::string, std::unique_ptr<PlcNode>, CaseInsensitiveHash, CaseInsensitiveEqual>;
    const NodeMap& nodes() const {
        return nodes_;
    }

    // ── REVAMP-PERF: precomputed indexes (schema-registration time) ────────────
    //
    // Both indexes below are rebuilt from scratch by rebuildFieldIndex(),
    // which must be called once after a registration pass finishes adding
    // nodes (PlcMemory::loadRegistry()/registerDb() do this for you — see
    // their end). They are NOT maintained incrementally, because nodes_ is
    // an ankerl::unordered_dense::map: it invalidates PlcNode* on rehash,
    // so any pointer cached mid-registration could dangle by the time the
    // next node is inserted. Rebuilding once at the end of each
    // registration call sidesteps that: every pointer is re-derived from
    // nodes_ as it stands at that moment, and nothing mutates nodes_ again
    // until the next registration call triggers another full rebuild.

    struct FieldRange {
        uint32_t start; // inclusive, DB-relative byte offset
        uint32_t end;   // exclusive
        PlcNode* p_node;
    };
    struct DbFieldIndex {
        std::vector<FieldRange> ranges; // sorted by start
        uint32_t max_leaf_span{0};      // longest single leaf's byte span in this DB
    };

    /// Rebuild the per-DB leaf-range index and every leaf's parent_ pointer
    /// from the current nodes_ contents. O(N log N) once per registration
    /// call — never on the read/write hot path.
    void rebuildFieldIndex();

    /// Call t_fn(PlcNode&) for every leaf of t_db_number whose byte range
    /// intersects [t_offset, t_offset + t_size). O(log L + k + w): L =
    /// leaves in that DB, k = leaves actually touched, w = a bounded
    /// backward-scan window (see rebuildFieldIndex.cpp comment) needed to
    /// correctly find overlapping ranges from aliased fields. Allocation-free.
    template <typename Fn>
    void forEachIntersectingLeaf(uint16_t t_db_number, size_t t_offset, size_t t_size, Fn&& t_fn) const {
        // Hold the index lock for the whole walk rather than copying the
        // shared_ptr (two atomic refcount ops on every write). t_fn must not
        // call back into the field index; none of the in-tree callbacks do.
        std::shared_lock<std::shared_mutex> lk(field_index_mutex_);
        auto idx_it = field_index_by_db_.find(t_db_number);
        if (idx_it == field_index_by_db_.end() || !idx_it->second)
            return;
        const DbFieldIndex& idx = *idx_it->second;
        if (idx.ranges.empty())
            return;

        const auto& ranges = idx.ranges;
        const size_t write_end = t_offset + t_size;

        // First entry with start >= write_end; everything before it has start < write_end.
        auto hi_it =
            std::upper_bound(ranges.begin(), ranges.end(), write_end, [](size_t t_v, const FieldRange& t_r) { return t_v <= t_r.start; });

        for (auto it = hi_it; it != ranges.begin();) {
            --it;
            if (it->end <= t_offset) {
                // This range ends before our window starts. Ranges are sorted
                // by start, not end, so an earlier-starting range COULD still
                // reach into the window (an alias spanning several fields) --
                // we only stop once it's provably impossible: no leaf in this
                // DB is longer than max_leaf_span, so once even the longest
                // possible leaf starting at/before `it->start` couldn't reach
                // t_offset, nothing earlier can either.
                if (static_cast<size_t>(it->start) + idx.max_leaf_span <= t_offset)
                    break;
                continue;
            }
            t_fn(*it->p_node);
        }
    }

    /// Call t_fn(PlcNode&) for every leaf of t_db_number, offset order.
    /// O(L). Replaces a global nodes_ scan filtered by string prefix.
    template <typename Fn>
    void forEachLeaf(uint16_t t_db_number, Fn&& t_fn) const {
        // Same trade-off as forEachIntersectingLeaf(): hold the index lock
        // instead of paying a shared_ptr refcount pair per call. t_fn must
        // not call back into the field index.
        std::shared_lock<std::shared_mutex> lk(field_index_mutex_);
        auto idx_it = field_index_by_db_.find(t_db_number);
        if (idx_it == field_index_by_db_.end() || !idx_it->second)
            return;
        for (auto& r : idx_it->second->ranges)
            t_fn(*r.p_node);
    }

    /// O(log D) lookup of the DB segment containing [t_abs_offset, t_abs_offset+t_size),
    /// D = number of registered DBs. Replaces a linear scan over segments().
    struct ArenaLookupResult {
        DbEntry* p_entry{nullptr};
        bool fits{false}; // false + non-null p_entry means t_size runs past the segment end
    };
    ArenaLookupResult findSegmentByAbsOffset(size_t t_abs_offset, size_t t_size) const;

    // ── Versioning (Tier 1) ───────────────────────────────────────────────────

    /// Bump the named node and every ancestor (path-based cache invalidation).
    void incrementNodeVersion(const TreePath& t_path);
    /// Bump a single node by exact name. Used for DB roots, which have no
    /// parent chain: one hash lookup and no TreePath allocation.
    void incrementNodeVersion(const std::string& t_name);
    std::vector<TreePath> dirtyPathsSince(const TreePath& t_scope, uint64_t t_last_seen_version) const;

    std::string getJsonString(const std::string& t_path) const;

    /**
     * @brief Fast scalar value retrieval — avoids full Glaze JSON DOM writer pipeline.
     * Falls back to getJsonString() for non-scalar nodes.
     */
    std::string getScalarString(const std::string& t_path) const;

    /// Scalar JSON for an already-resolved node. Skips the path parse and the
    /// second nodes_ lookup that getScalarString(path) performs; t_array_index
    /// < 0 means the whole node.
    std::string getScalarString(const PlcNode& t_node, int t_array_index = -1) const;

    // ── Command Queue (MPSC) ──────────────────────────────────────────────────

    void pushCommand(PlcCommand t_cmd);      // REVAMP-11
    std::vector<PlcCommand> drainCommands(); // REVAMP-12
    bool hasPendingCommands() const;

    // ── Top-level names (for Northbound iteration) ────────────────────────────

    std::vector<uint16_t> topLevelNumbers() const;

    std::vector<std::string> names() const;

    // ── Serialization ─────────────────────────────────────────────────────────

    std::string toJson() const;
    void loadFromJson(const std::string& t_json_payload);

    /**
     * @brief Full snapshot — serializes all top-level DBs, locks shared.
     */
    std::string getFullSnapshot() const;

    /**
     * @brief Flat, leaf-id-keyed snapshot (dictionary mode)
     */
    std::string getFullSnapshotFlat(
        const std::unordered_map<std::string, uint32_t>& t_path_to_id, std::span<const uint8_t> t_allowed_by_id = {}) const;

    /**
     * @brief Delta snapshot — serializes only dirty DB ranges, clears dirty marks.
     * Produces a nested JSON: {"ReactorCore": {"field": value, ...}}
     */
    std::string getDeltaSnapshot(const std::vector<uint16_t>& t_filter = {}) const;

    /**
     * @brief Flat numeric-keyed delta snapshot (dictionary / Phase-4 mode).
     *
     * Like getDeltaSnapshot() but uses @p t_path_to_id to emit leaf IDs as
     * keys instead of nested DB-object names. Produces {"<id>": value, ...}.
     * Only leaves whose path exists in t_path_to_id are emitted; leaves not
     * present in the dictionary (e.g. STRUCT nodes) are skipped silently.
     * Dirty flags are cleared identically to getDeltaSnapshot().
     */
    std::string getDeltaSnapshotFlat(
        const ankerl::unordered_dense::map<std::string, uint32_t>& t_path_to_id, const std::vector<uint16_t>& t_filter = {}) const;

    // ── Cache control ─────────────────────────────────────────────────────────
    void setCacheEnabled(bool t_enabled) {
        cache_enabled_ = t_enabled;
    }
    bool isCacheEnabled() const {
        return cache_enabled_;
    }

    const std::vector<std::string>& getTopLevelNames() const {
        return top_level_names_;
    }

    // ── Lifecycle ─────────────────────────────────────────────────────────────

    void clear();

private:
    ::sgrn::ArenaTree arena_;
    std::vector<std::string> top_level_names_;
    bool cache_enabled_{true};
    ankerl::unordered_dense::map<std::string, std::unique_ptr<PlcNode>, CaseInsensitiveHash, CaseInsensitiveEqual> nodes_;
    // Split state storage: descriptor (PlcNode) is trivially copyable, state
    // (version/dirty) is heap-allocated and pointed to via PlcNode::state_.
    // Stable across map rehash (unique_ptr nodes) and across descriptor copies.
    std::vector<std::unique_ptr<PlcNodeState>> state_storage_;

    // MPSC Queue using mutex for now (low contention, fast)
    mutable std::mutex command_mutex_;
    std::vector<PlcCommand> commands_;

    // REVAMP-PERF: arena-range index for findSegmentByAbsOffset(). DbEntry*
    // is unique_ptr-owned inside ArenaTree::segments_ (see ArenaTree.hpp) and
    // is never moved/reallocated once created, so caching raw pointers here
    // is safe even while more DBs are still being registered elsewhere.
    // NOTE (inherited assumption, not new): like the scan it replaces, this
    // relies on schema registration completing before read/write traffic
    // starts — registerSegment() isn't synchronized against concurrent
    // findSegmentByAbsOffset() callers. If DBs can be registered at runtime
    // while traffic is already flowing, this needs its own mutex.
    struct ArenaRangeEntry {
        size_t start;
        size_t end; // exclusive
        DbEntry* p_entry;
    };
    std::vector<ArenaRangeEntry> db_arena_ranges_; // kept sorted by start
    void insertArenaRange(DbEntry* p_entry);

    // REVAMP-PERF: string pool for symbol deduplication
    std::shared_ptr<const std::string> internString(const std::string& t_str) {
        auto it = string_pool_.find(t_str);
        if (it != string_pool_.end()) {
            return it->second;
        }
        auto sp = std::make_shared<const std::string>(t_str);
        string_pool_[t_str] = sp;
        return sp;
    }

    mutable std::shared_mutex field_index_mutex_;
    ankerl::unordered_dense::map<uint16_t, std::shared_ptr<const DbFieldIndex>> field_index_by_db_;
    ankerl::unordered_dense::map<std::string, std::shared_ptr<const std::string>> string_pool_;
};

} // namespace sgrn::gateway::twin
