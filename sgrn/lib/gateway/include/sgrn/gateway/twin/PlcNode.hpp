#pragma once

#include <sgrn/structures/ArenaTree.hpp>
#include <sgrn/types/UniversalType.hpp>
#include <s7codec/types.hpp>

#include <atomic>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace sgrn::gateway::twin
{

using DbEntry = ::sgrn::ArenaTree::Segment;

// ---------------------------------------------------------------------------
// PlcNodeState — lock-free per-leaf state (split from descriptor)
// ---------------------------------------------------------------------------
struct PlcNodeState {
    std::atomic<uint64_t> version_{0};
    mutable std::atomic<bool> field_dirty_{false};

    PlcNodeState() = default;
    PlcNodeState(const PlcNodeState& o)
        : version_(o.version_.load(std::memory_order_relaxed))
        , field_dirty_(o.field_dirty_.load(std::memory_order_relaxed)) {
    }
    PlcNodeState& operator=(const PlcNodeState& o) {
        version_.store(o.version_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        field_dirty_.store(o.field_dirty_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        return *this;
    }
};

// ---------------------------------------------------------------------------
// PlcNode — replaces sgrn::Symbol
// ---------------------------------------------------------------------------

/**
 * @brief Represents a symbolic PLC variable in the digital twin state.
 *
 * Replaces sgrn::Symbol. Nodes live in PlcState::nodes_ and refer to
 * their physical memory via cached_slot (a pointer into PlcArena::DbEntry).
 * Descriptor fields are copyable; state (version/dirty) lives in PlcNodeState
 * owned by PlcState and pointed to via state_ for lock-free O(depth) bumps.
 */
struct PlcNode {
    std::string name_;
    sgrn::UniversalType universal_type_{sgrn::UniversalType::Unknown};
    size_t size_{0};
    uint16_t id_{0};
    // Optimized Context (replaces Json::Value)
    uint32_t offset_{0};
    uint32_t count_{1};
    uint32_t string_capacity_{0};
    std::optional<double> min_val_{std::nullopt};
    std::optional<double> max_val_{std::nullopt};

    uint16_t db_number_{0};
    uint8_t bit_index_{0};
    s7codec::Type type_{s7codec::Type::Byte};
    s7codec::Endian endian_{s7codec::Endian::Little};
    bool is_dynamic_{false};
    /// Numeric→symbolic mapping for enum-typed fields (from scl::DbField::enum_map).
    /// Used by the JSON read paths so enums round-trip as symbolic strings.
    std::map<int, std::string> enum_map_;
    std::vector<PlcNode> children_;
    std::string full_path_; // Store for collision verification in find()
    // PlcNode struct — add after string_capacity_
    // Cache — points into PlcArena (stable for arena lifetime)
    mutable const DbEntry* cached_slot_{nullptr}; // REVAMP-3: DbEntry* replaces LeafDescriptor*

    PlcNode* parent_{nullptr};

    // Split state: owned by PlcState::state_storage_, pointed to here for
    // O(depth) bumpVersionChain without hash lookup. Children in the
    // descriptor tree (children_) do not have state_ (only flat nodes_ do).
    PlcNodeState* state_{nullptr};

    PlcNode() = default;

    PlcNode(const PlcNode& t_other)
        : name_(t_other.name_)
        , universal_type_(t_other.universal_type_)
        , size_(t_other.size_)
        , id_(t_other.id_)
        , offset_(t_other.offset_)
        , count_(t_other.count_)
        , string_capacity_(t_other.string_capacity_)
        , db_number_(t_other.db_number_)
        , bit_index_(t_other.bit_index_)
        , type_(t_other.type_)
        , endian_(t_other.endian_)
        , is_dynamic_(t_other.is_dynamic_)
        , enum_map_(t_other.enum_map_)
        , children_(t_other.children_)
        , full_path_(t_other.full_path_)
        , cached_slot_(t_other.cached_slot_)
        , parent_(t_other.parent_)
        , state_(t_other.state_) {
    }

    PlcNode(PlcNode&& t_other) noexcept
        : name_(std::move(t_other.name_))
        , universal_type_(t_other.universal_type_)
        , size_(t_other.size_)
        , id_(t_other.id_)
        , offset_(t_other.offset_)
        , count_(t_other.count_)
        , string_capacity_(t_other.string_capacity_)
        , db_number_(t_other.db_number_)
        , bit_index_(t_other.bit_index_)
        , type_(t_other.type_)
        , endian_(t_other.endian_)
        , is_dynamic_(t_other.is_dynamic_)
        , enum_map_(t_other.enum_map_)
        , children_(std::move(t_other.children_))
        , full_path_(std::move(t_other.full_path_))
        , cached_slot_(t_other.cached_slot_)
        , parent_(t_other.parent_)
        , state_(t_other.state_) {
    }

    PlcNode& operator=(PlcNode&& t_other) noexcept {
        if (this != &t_other) {
            name_ = std::move(t_other.name_);
            universal_type_ = t_other.universal_type_;
            size_ = t_other.size_;
            id_ = t_other.id_;
            offset_ = t_other.offset_;
            count_ = t_other.count_;
            string_capacity_ = t_other.string_capacity_;
            db_number_ = t_other.db_number_;
            bit_index_ = t_other.bit_index_;
            type_ = t_other.type_;
            endian_ = t_other.endian_;
            is_dynamic_ = t_other.is_dynamic_;
            enum_map_ = t_other.enum_map_;
            children_ = std::move(t_other.children_);
            full_path_ = std::move(t_other.full_path_);
            cached_slot_ = t_other.cached_slot_;
            parent_ = t_other.parent_;
            state_ = t_other.state_;
        }
        return *this;
    }

    PlcNode& operator=(const PlcNode& t_other) {
        if (this != &t_other) {
            name_ = t_other.name_;
            universal_type_ = t_other.universal_type_;
            size_ = t_other.size_;
            id_ = t_other.id_;
            offset_ = t_other.offset_;
            count_ = t_other.count_;
            string_capacity_ = t_other.string_capacity_;
            db_number_ = t_other.db_number_;
            bit_index_ = t_other.bit_index_;
            type_ = t_other.type_;
            endian_ = t_other.endian_;
            is_dynamic_ = t_other.is_dynamic_;
            enum_map_ = t_other.enum_map_;
            children_ = t_other.children_;
            full_path_ = t_other.full_path_;
            cached_slot_ = t_other.cached_slot_;
            parent_ = t_other.parent_;
            state_ = t_other.state_;
        }
        return *this;
    }
    bool is_dirty() const { // REVAMP-4: Derived from parent DB
        return cached_slot_ && cached_slot_->is_dirty_.load(std::memory_order_acquire);
    }
    void bumpVersionChain() {
        for (PlcNode* p = this; p; p = p->parent_) {
            if (p->state_)
                p->state_->version_.fetch_add(1, std::memory_order_release);
        }
    }
    /**
     * @brief Recursive serialization using Glaze JSON DOM Writer.
     *
     * SEMANTIC NESTING & SUBTREE EXTRACTION
     * This method provides "First-Class Nesting" by recursively projecting
     * flat arena bytes into a structured JSON tree.
     *   - Depth over Breadth: Handles deeply nested UDTs/Structs natively.
     *   - Granular Access: Allows extracting any sub-path (e.g. Mixer.Pump.Motor)
     *     without serializing the entire memory block.
     */
    template <typename Writer>
    void serialize(Writer& t_writer, const ::sgrn::ArenaTree& t_arena, int t_depth = 0,
        size_t t_extra_offset = 0) const; // REVAMP-5
};

} // namespace sgrn::gateway::twin
