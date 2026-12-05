#include <sgrn/gateway/twin/PlcState.hpp>
#include <sgrn/gateway/twin/field-update.hpp>
#include <sgrn/utils/time.hpp>

#include <array>
#include <cstring>
#include <open62541/types_generated.h>
#include <s7codec/codec.hpp>

namespace sgrn::gateway::twin
{

namespace
{

std::string relativePathFromStatePath(const std::string& t_state_path, const DbEntry& p_entry) {
    if (p_entry.name.empty())
        return t_state_path;
    const std::string prefix = p_entry.name + ".";
    if (t_state_path.size() > prefix.size() && t_state_path.compare(0, prefix.size(), prefix) == 0)
        return t_state_path.substr(prefix.size());
    return t_state_path;
}

size_t nodeByteSpan(const PlcNode& t_node) {
    if (t_node.children_.empty()) {
        if (t_node.type_ == s7codec::Type::String || t_node.type_ == s7codec::Type::WString || t_node.type_ == s7codec::Type::XString ||
            t_node.type_ == s7codec::Type::XWString) {
            return static_cast<size_t>(t_node.size_);
        }
        if (t_node.count_ > 1)
            return static_cast<size_t>(s7codec::typeSpanBytes(t_node.type_, static_cast<int>(t_node.count_)).value_or(0));
        return static_cast<size_t>(s7codec::primitiveSize(t_node.type_).value_or(0));
    }
    return static_cast<size_t>(t_node.size_);
}

core::LeafFieldMeta makeLeafMeta(const PlcNode& t_node, int t_elem_ua_type_index) {
    core::LeafFieldMeta meta;
    if (!t_node.children_.empty())
        return meta;

    meta.type = t_node.type_;
    meta.field_size = static_cast<uint32_t>(nodeByteSpan(t_node));
    meta.array_length = t_node.count_ > 1 ? t_node.count_ : 0;
    meta.elem_ua_type_index = t_elem_ua_type_index;
    meta.valid = meta.field_size > 0;
    return meta;
}

std::shared_ptr<std::vector<uint8_t>> snapshotNodeBytes(const PlcNode& t_node, const DbEntry& p_entry, PlcState& t_state) {
    const size_t span = nodeByteSpan(t_node);
    if (span == 0 || t_node.offset_ + span > p_entry.size)
        return nullptr;

    auto bytes = std::make_shared<std::vector<uint8_t>>(span);
    const uint8_t* p_src = t_state.arenaData() + p_entry.offset + t_node.offset_;
    std::memcpy(bytes->data(), p_src, span);
    return bytes;
}

// Indexed by s7codec::Type — keep in the enum's declaration order
// (s7codec/types.hpp). Types without an explicit mapping fall back to
// UA_TYPES_INT32, matching the previous switch's default branch.
constexpr size_t kS7TypeCount = static_cast<size_t>(s7codec::Type::Struct) + 1;
constexpr std::array<int, kS7TypeCount> kUaTypeByS7Type = {
    UA_TYPES_BOOLEAN, // Bool
    UA_TYPES_BYTE,    // Byte
    UA_TYPES_UINT16,  // Word
    UA_TYPES_UINT32,  // DWord
    UA_TYPES_SBYTE,   // SInt
    UA_TYPES_INT32,   // USInt  (unmapped -> default)
    UA_TYPES_INT16,   // Int
    UA_TYPES_UINT16,  // UInt
    UA_TYPES_INT32,   // DInt
    UA_TYPES_UINT32,  // UDInt
    UA_TYPES_INT64,   // LInt
    UA_TYPES_UINT64,  // ULInt
    UA_TYPES_UINT64,  // LWord
    UA_TYPES_FLOAT,   // Real
    UA_TYPES_DOUBLE,  // LReal
    UA_TYPES_DOUBLE,  // Time
    UA_TYPES_INT32,   // LTime      (unmapped -> default)
    UA_TYPES_INT32,   // Date       (unmapped -> default)
    UA_TYPES_STRING,  // TimeOfDay
    UA_TYPES_INT32,   // LTimeOfDay (unmapped -> default)
    UA_TYPES_INT32,   // DateTime   (unmapped -> default)
    UA_TYPES_INT32,   // LDT        (unmapped -> default)
    UA_TYPES_INT32,   // LDTL       (unmapped -> default)
    UA_TYPES_INT32,   // DTL        (unmapped -> default)
    UA_TYPES_SBYTE,   // Char
    UA_TYPES_INT32,   // WChar      (unmapped -> default)
    UA_TYPES_STRING,  // String
    UA_TYPES_STRING,  // WString
    UA_TYPES_STRING,  // XString
    UA_TYPES_STRING,  // XWString
    UA_TYPES_INT32,   // Counter    (unmapped -> default)
    UA_TYPES_INT32,   // Timer      (unmapped -> default)
    UA_TYPES_INT32,   // Struct     (unmapped -> default)
};

int inferUaTypeIndex(const PlcNode& t_node) {
    const size_t index = static_cast<size_t>(t_node.type_);
    return index < kUaTypeByS7Type.size() ? kUaTypeByS7Type[index] : UA_TYPES_INT32;
}

} // namespace

FieldUpdateNotification makeFieldUpdateNotification(PlcState& t_state, const PlcNode& t_node, const DbEntry& p_entry,
    const std::string& t_state_path, uint64_t t_timestamp, bool t_include_json) {
    FieldUpdateNotification note;
    note.db = t_node.db_number_;
    note.state_path = t_state_path;
    note.path = relativePathFromStatePath(t_state_path, p_entry);
    note.timestamp = t_timestamp;

    const int ua_idx = inferUaTypeIndex(t_node);
    note.typed_leaf.meta = makeLeafMeta(t_node, ua_idx);
    if (note.typed_leaf.meta.valid)
        note.typed_leaf.bytes = snapshotNodeBytes(t_node, p_entry, t_state);

    if (t_include_json) {
        if (t_node.children_.empty())
            note.json_value = t_state.getScalarString(t_state_path);
        else
            note.json_value = t_state.getJsonString(t_state_path);
    }

    return note;
}

std::vector<FieldUpdateNotification> gatherTypedDirtyLeavesByDb(PlcState& t_state, uint16_t t_db_number, bool t_include_json) {
    std::vector<FieldUpdateNotification> out;

    auto* p_entry = t_state.findSegmentById(t_db_number);
    if (!p_entry)
        return out;

    if (!p_entry->is_dirty_.load(std::memory_order_acquire))
        return out;

    const uint64_t t_timestamp = sgrn::utils::time::nowMilliseconds();

    t_state.forEachLeaf(t_db_number, [&](PlcNode& node) {
        if (!node.state_ || !node.state_->field_dirty_.exchange(false, std::memory_order_acq_rel))
            return;
        // full_path_ is recorded once, at registration (PlcState::add()).
        out.push_back(makeFieldUpdateNotification(t_state, node, *p_entry, node.full_path_, t_timestamp, t_include_json));
    });
    return out;
}

} // namespace sgrn::gateway::twin
