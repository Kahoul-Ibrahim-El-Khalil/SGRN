#include <fmt/core.h>
#include <sgrn/utils/json-dom.hpp>

#include <sgrn/gateway/adapters/http.hpp>
#include <sgrn/gateway/adapters/http/errors.hpp>
#include <sgrn/gateway/adapters/http/path.hpp>
#include <sgrn/gateway/common/ErrorClass.hpp>
#include <sgrn/gateway/common/JsonLeafVisitor.hpp>
#include <sgrn/gateway/twin/PlcCommandProcessor.hpp>
#include <sgrn/gateway/twin/PlcMemory.hpp>
#include <sgrn/scl/schema/PlcSchemaStore.hpp>
#include <sgrn/utils/time.hpp>

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sgrn::gateway::adapters
{

using sgrn::utils::time::nowMilliseconds;

namespace
{

// -----------------------------------------------------------------------------
// Path utilities
// -----------------------------------------------------------------------------

// Split a slash-separated path without allocating each individual segment.
//
// Example:
//   "towers/1/moisture_loading"
//      -> {"towers", "1", "moisture_loading"}
//
// The returned string_views refer to the original string, so the caller must
// keep it alive for as long as the returned vector is used.
std::vector<std::string_view> splitSlashes(std::string_view path) {
    std::vector<std::string_view> segments;

    if (path.empty()) {
        segments.emplace_back();
        return segments;
    }

    size_t begin = 0;

    while (begin <= path.size()) {
        const size_t end = path.find('/', begin);

        if (end == std::string_view::npos) {
            segments.emplace_back(path.substr(begin));
            break;
        }

        segments.emplace_back(path.substr(begin, end - begin));
        begin = end + 1;

        // Preserve a trailing empty segment, matching the old implementation.
        if (begin == path.size()) {
            segments.emplace_back();
            break;
        }
    }

    return segments;
}

std::string joinSlashes(std::span<const std::string_view> segments, size_t begin, size_t end) {
    end = std::min(end, segments.size());

    if (begin >= end)
        return {};

    size_t size = 0;

    for (size_t i = begin; i < end; ++i) {
        size += segments[i].size();

        if (i + 1 < end)
            ++size;
    }

    std::string result;
    result.reserve(size);

    for (size_t i = begin; i < end; ++i) {
        if (i != begin)
            result.push_back('/');

        result.append(segments[i]);
    }

    return result;
}

// Parse a path segment as an array index.
//
// Using from_chars avoids exceptions and does not require constructing a
// temporary std::string.
std::optional<size_t> parseIndex(std::string_view segment) {
    if (segment.empty())
        return std::nullopt;

    size_t value = 0;

    const auto [ptr, ec] = std::from_chars(segment.data(), segment.data() + segment.size(), value);

    if (ec != std::errc{} || ptr != segment.data() + segment.size())
        return std::nullopt;

    return value;
}

// -----------------------------------------------------------------------------
// Array element paths
// -----------------------------------------------------------------------------

// Split
//
//     towers/1/moisture_loading
//
// into
//
//     array_path = "towers"
//     index      = 1
//     rest       = "moisture_loading"
//
// Returns false when there is no numeric segment addressing an array element.
//
// Deeper nesting such as:
//
//     matrix/1/2/value
//
// is resolved one level at a time.
struct ArrayElementRef {
    std::string array_path;
    size_t index = 0;
    std::string rest;
};

bool splitArrayElement(std::string_view leaf_path, ArrayElementRef& result) {
    const auto segments = splitSlashes(leaf_path);

    for (size_t i = 1; i < segments.size(); ++i) {
        const auto index = parseIndex(segments[i]);

        if (!index)
            continue;

        const std::string rest = joinSlashes(segments, i + 1, segments.size());

        // A numeric segment without anything following it is not considered
        // a nested leaf path here.
        if (rest.empty())
            return false;

        result.array_path = joinSlashes(segments, 0, i);

        result.index = *index;
        result.rest = rest;

        return true;
    }

    return false;
}

// -----------------------------------------------------------------------------
// Glaze JSON DOM helpers
// -----------------------------------------------------------------------------

std::string serializeJson(const sgrn::json::dom::Value& value) {
    sgrn::json::dom::StringBuffer buffer;
    sgrn::json::dom::Writer<sgrn::json::dom::StringBuffer> writer(buffer);

    value.accept(writer);

    return buffer.getString();
}

// Navigate `root` (which must be an array) to `index`, then descend `rest`.
//
// Numeric path segments address array elements.
// Non-numeric path segments address object members.
//
// Every segment must already exist.
bool setNestedLeaf(sgrn::json::dom::Value& root, size_t index, std::string_view rest, const sgrn::json::dom::Value& value,
    sgrn::json::dom::Document::AllocatorType& allocator, std::string& error) {
    if (!root.is_array()) {
        error = "target is not a JSON array";
        return false;
    }

    if (index >= root.size()) {
        error = "array index out of range";
        return false;
    }

    sgrn::json::dom::Value current_value = sgrn::json::dom::Value::view(root.rawValue().get_array().at(index));
    sgrn::json::dom::Value* current = &current_value;
    sgrn::json::dom::Value current_storage;

    const auto segments = splitSlashes(rest);

    for (size_t i = 0; i < segments.size(); ++i) {
        const bool last = i + 1 == segments.size();
        const std::string_view segment = segments[i];

        if (const auto nested_index = parseIndex(segment)) {
            if (!current->is_array()) {
                error = "segment '" + std::string(segment) + "' addresses a non-array";

                return false;
            }

            if (*nested_index >= current->size()) {
                error = "nested array index out of range";
                return false;
            }

            auto child = (*current)[static_cast<sgrn::json::dom::SizeType>(*nested_index)];

            if (last) {
                child.copyFrom(value, allocator);
                return true;
            }

            current_storage.rebindTo(child);
            current = &current_storage;
            continue;
        }

        const std::string key(segment);

        if (!current->is_object() || !current->hasMember(key.c_str())) {
            error = "unknown field '" + std::string(segment) + "'";

            return false;
        }

        auto child = (*current)[key.c_str()];

        if (last) {
            child.copyFrom(value, allocator);
            return true;
        }

        current_storage.rebindTo(child);
        current = &current_storage;
    }

    error = "empty sub-path";
    return false;
}

// -----------------------------------------------------------------------------
// Leaf writing
// -----------------------------------------------------------------------------

struct LeafWriteOutcome {
    int written = 0;

    std::string element_readback;
    bool has_element_readback = false;
};

struct ArrayWriteGroup {
    struct Operation {
        size_t index;
        std::string rest;
        std::string value;
    };

    std::vector<Operation> operations;
};

struct DirectLeaf {
    std::string path;
    std::string value;
};

// Write a batch of (leaf_path, json_value) leaves.
//
// Directly addressable fields are written individually.
//
// Struct-array elements such as:
//
//     towers/1/moisture_loading
//
// are grouped by array and applied using one read-modify-write operation per
// array.
LeafWriteOutcome applyLeafWrites(
    twin::PlcMemory& memory, uint16_t db, const std::vector<std::pair<std::string, std::string>>& leaves, uint64_t timestamp) {
    LeafWriteOutcome outcome;

    std::map<std::string, ArrayWriteGroup> array_groups;
    std::vector<DirectLeaf> direct_leaves;

    // -------------------------------------------------------------------------
    // Classify writes
    // -------------------------------------------------------------------------

    for (const auto& [leaf_path, leaf_value] : leaves) {
        // Fast path: directly addressable node.
        const twin::PlcNode* node = memory.findSymbol(db, leaf_path);
        if (node != nullptr) {
            direct_leaves.push_back({leaf_path, leaf_value});

            continue;
        }

        ArrayElementRef ref;

        if (!splitArrayElement(leaf_path, ref)) {
            // Unknown path.
            continue;
        }

        // Validate the array against the live node tree.
        const twin::PlcNode* array_node = memory.findSymbol(db, ref.array_path);

        if (array_node == nullptr || array_node->count_ <= 1 || ref.index >= static_cast<size_t>(array_node->count_)) {
            continue;
        }

        array_groups[ref.array_path].operations.push_back({ref.index, std::move(ref.rest), leaf_value});
    }

    // -------------------------------------------------------------------------
    // Direct writes
    // -------------------------------------------------------------------------

    for (const auto& leaf : direct_leaves) {
        auto result = memory.updateFieldWithTimestamp(db, leaf.path, leaf.value, timestamp);

        if (!result.hasError())
            ++outcome.written;
    }

    // -------------------------------------------------------------------------
    // Struct-array writes
    // -------------------------------------------------------------------------

    for (auto& [array_path, group] : array_groups) {
        auto array_result = memory.getFieldValue(db, array_path);

        if (array_result.hasError())
            continue;

        sgrn::json::dom::Document array_document;

        if (array_document.parse(array_result.value().c_str()).hasParseError() || !array_document.is_array()) {
            continue;
        }

        int group_applied = 0;

        for (const auto& operation : group.operations) {
            if (operation.index >= array_document.size()) {
                // The live array may have been resized since validation.
                continue;
            }

            sgrn::json::dom::Document value_document;

            if (value_document.parse(operation.value.c_str()).hasParseError())
                continue;

            std::string error;

            if (!setNestedLeaf(array_document, operation.index, operation.rest, value_document, array_document.allocator(), error)) {
                continue;
            }

            ++outcome.written;
            ++group_applied;
        }

        if (group_applied == 0)
            continue;

        const std::string new_array_json = serializeJson(array_document);

        auto write_result = memory.updateFieldWithTimestamp(db, array_path, new_array_json, timestamp);

        if (write_result.hasError()) {
            // The whole-array write failed to queue.
            outcome.written -= group_applied;
            outcome.written = std::max(outcome.written, 0);

            continue;
        }

        // Read back the last touched element.
        const auto& last = group.operations.back();

        if (last.index < array_document.size()) {
            outcome.element_readback = serializeJson(array_document[static_cast<sgrn::json::dom::SizeType>(last.index)]);

            outcome.has_element_readback = true;
        }
    }

    return outcome;
}

// -----------------------------------------------------------------------------
// Indexed array read-modify-write
// -----------------------------------------------------------------------------

struct ArrayUpdateResult {
    std::string serialized_array;
    std::string serialized_element;
};

std::optional<ArrayUpdateResult> replaceArrayElement(std::string_view array_json, size_t index, const sgrn::json::dom::Value& replacement) {
    sgrn::json::dom::Document array_document;

    if (array_document.parse(array_json.data(), array_json.size()).hasParseError() || !array_document.is_array() ||
        index >= array_document.size()) {
        return std::nullopt;
    }

    auto element = array_document[static_cast<sgrn::json::dom::SizeType>(index)];

    element.copyFrom(replacement, array_document.allocator());

    return ArrayUpdateResult{.serialized_array = serializeJson(array_document), .serialized_element = serializeJson(element)};
}

} // namespace

void HttpAdapter::handlePost(const http::HttpRequest& request, http::HttpResponse& response) {
    std::string url_path = request.path;

    if (!url_path.empty() && url_path.back() == '/')
        url_path.pop_back();

    // -------------------------------------------------------------------------
    // 1. Resolve URL path -> DB schema + relative field path
    //
    // POST /data/ has no remaining path segment: dispatch to the multi-DB
    // mode, whose body is a JSON object keyed by DB name (handlePostMultiDb).
    // -------------------------------------------------------------------------

    if (url_path.empty())
        return handlePostMultiDb(request, response);

    const PlcSchemaStore& registry = *refs_.registry;

    auto [schema, field_path, array_rest_path, array_index] = resolveSemanticPath(sgrn::utils::strings::tokenize(url_path, '/'), registry);

    if (!schema) {
        response.status = 404;

        response.set_content(fmt::format(R"({{"error":"Path '{}' does not resolve to a known DB"}})", url_path), "application/json");

        return;
    }

    const uint16_t db_num = schema->db_number;

    // -------------------------------------------------------------------------
    // 2. Parse JSON body
    // -------------------------------------------------------------------------

    sgrn::json::dom::Document document;
    document.parse(request.body.c_str());

    if (document.hasParseError()) {
        response.status = 400;

        response.set_content(R"({"error":"Body is not valid JSON"})", "application/json");

        return;
    }

    // -------------------------------------------------------------------------
    // 3. Indexed array element write
    //
    // POST /data/<DB>/<field>/<N>
    //
    // Scalar body:
    //     replace element N   (handlePostScalarArrayElement)
    //
    // Object body:
    //     replace an element of an array-of-struct
    //         (handlePostStructArrayElement)
    // -------------------------------------------------------------------------

    if (array_index.has_value()) {
        if (document.is_object())
            return handlePostStructArrayElement(request, response, db_num, field_path, array_rest_path, *array_index, url_path, document);

        return handlePostScalarArrayElement(request, response, db_num, field_path, *array_index, url_path, document);
    }

    // -------------------------------------------------------------------------
    // 4-7. Leaf collection, authorization, atomic batch write and readback
    // -------------------------------------------------------------------------

    return handlePostLeafField(request, response, db_num, field_path, url_path, document);
}

// -----------------------------------------------------------------------------
// Multi-DB POST
//
// The body must be a JSON object where keys are DB names.
// -----------------------------------------------------------------------------

void HttpAdapter::handlePostMultiDb(const http::HttpRequest& request, http::HttpResponse& response) {
    const PlcSchemaStore& registry = *refs_.registry;

    PlcMemory& memory = *refs_.memory;

    // The body must be a JSON object where keys are DB names.
    sgrn::json::dom::Document document;
    document.parse(request.body.c_str());

    if (document.hasParseError() || !document.is_object()) {
        response.status = 400;
        response.set_content(R"({"error":"POST /data/ requires a JSON object with DB names as keys"})", "application/json");

        return;
    }

    struct PendingLeaf {
        uint16_t db;
        std::string path;
        std::string value;
    };

    std::vector<PendingLeaf> all_leaves;

    const std::string& client_ip = request.remote_ip;

    for (auto it = document.memberBegin(); it != document.memberEnd(); ++it) {
        const std::string db_name = it->name.getString();

        auto result = registry.getDbByName(db_name);

        if (result.hasError() || !result.value()) {
            response.status = 404;

            response.set_content(fmt::format(R"({{"error":"Unknown DB '{}'"}})", db_name), "application/json");

            return;
        }

        const uint16_t db_num = result.value()->db_number;

        bool authorized = true;
        std::string path;
        common::visitJsonLeaves(it->value, path, '/', common::JsonArrayPolicy::TreatAsLeaf,
            [&](const std::string& leaf_path, const sgrn::json::dom::Value& leaf_value) {
                if (!authorized)
                    return;

                if (!isAuthorizedField(request, db_num, leaf_path, true)) {
                    response.status = authFailureStatus(request);
                    response.set_content(fmt::format(R"({{"error":"Forbidden: IP {} is not authorised to write path '{}' in DB{}"}})",
                                             client_ip, leaf_path, db_num),
                        "application/json");
                    authorized = false;
                    return;
                }

                all_leaves.push_back({db_num, leaf_path, serializeJson(leaf_value)});
            });

        if (!authorized)
            return;
    }

    if (all_leaves.empty()) {
        response.status = 400;

        response.set_content(R"({"error":"JSON body produced no writable leaves"})", "application/json");

        return;
    }

    const uint64_t timestamp = static_cast<uint64_t>(nowMilliseconds());

    // Group leaves by DB.
    std::map<uint16_t, std::vector<std::pair<std::string, std::string>>> leaves_by_db;

    for (const auto& leaf : all_leaves) {
        leaves_by_db[leaf.db].push_back({leaf.path, leaf.value});
    }

    int written = 0;

    for (auto& [db_num, db_leaves] : leaves_by_db) {
        written += applyLeafWrites(memory, db_num, db_leaves, timestamp).written;
    }

    if (written == 0) {
        response.status = 422;

        response.set_content(R"({"error":"No fields were written — verify the paths and value types"})", "application/json");

        return;
    }

    memory.processor()->processCommands();

    logWriteIdentity(request, fmt::format("/data/multi_db({} fields)", written));

    response.status = 200;

    response.set_content(fmt::format(R"({{"fields_written":{}}})", written), "application/json");

    return;
}

// -----------------------------------------------------------------------------
// Indexed array-of-struct element replacement
//
// POST /data/<DB>/<array>/<N>[/<rest>] with a JSON object body replaces
// element N of the struct array (or the nested leaf under /<rest> within it).
// -----------------------------------------------------------------------------

void HttpAdapter::handlePostStructArrayElement(const http::HttpRequest& request, http::HttpResponse& response, uint16_t db_num,
    const std::string& field_path, const std::string& array_rest_path, size_t index, const std::string& url_path,
    sgrn::json::dom::Document& document) {
    PlcMemory& memory = *refs_.memory;

    // -------------------------------------------------------------
    // Array-of-struct element replacement
    // -------------------------------------------------------------

    const twin::PlcNode* array_node = memory.findSymbol(db_num, field_path);

    const bool struct_array = array_node != nullptr && array_node->count_ > 1 && !array_node->children_.empty();

    if (!struct_array) {
        response.status = 400;

        response.set_content(
            R"({"error":"Indexed array write expects a scalar or non-object value, not a JSON object"})", "application/json");

        return;
    }

    if (index >= static_cast<size_t>(array_node->count_)) {
        response.status = 416;

        response.set_content(
            fmt::format(R"X({{"error":"Array index {} out of range (size={})"}})X", index, array_node->count_), "application/json");

        return;
    }

    std::string auth_path = field_path;
    if (!array_rest_path.empty()) {
        if (!auth_path.empty())
            auth_path += "/";
        auth_path += array_rest_path;
    }
    if (!isAuthorizedField(request, db_num, auth_path, true)) {
        response.status = authFailureStatus(request);

        response.set_content(fmt::format(R"({{"error":"Forbidden: Not authorised to write path '{}'"}})", auth_path), "application/json");

        return;
    }
    if (array_rest_path.empty() && document.is_object()) {
        std::vector<std::pair<std::string, std::string>> element_leaves;
        collectLeaves(document, std::string{}, element_leaves);
        for (const auto& [leaf_path, leaf_value] : element_leaves) {
            (void)leaf_value;
            std::string full_path = field_path;
            if (!leaf_path.empty()) {
                if (!full_path.empty())
                    full_path += "/";
                full_path += leaf_path;
            }
            if (!isAuthorizedField(request, db_num, full_path, true)) {
                response.status = authFailureStatus(request);
                response.set_content(
                    fmt::format(R"({{"error":"Forbidden: Not authorised to write path '{}'"}})", full_path), "application/json");
                return;
            }
        }
    }

    auto array_result = memory.getFieldValue(db_num, field_path);

    if (array_result.hasError()) {
        response.status = http::toHttpStatus(sgrn::gateway::common::classify(array_result.error()));

        response.set_content(fmt::format(R"({{"error":"Array field '{}' not found"}})", field_path), "application/json");

        return;
    }

    sgrn::json::dom::Document array_doc;
    if (array_doc.parse(array_result.value().c_str()).hasParseError() || !array_doc.is_array()) {
        response.status = 422;
        response.set_content(fmt::format(R"({{"error":"Array field '{}' is not a JSON array"}})", field_path), "application/json");
        return;
    }

    if (index >= array_doc.size()) {
        response.status = 416;
        response.set_content(
            fmt::format(R"X({{"error":"Array index {} out of range (size={})"}})X", index, array_doc.size()), "application/json");
        return;
    }

    // If there's a rest path, update the nested field within the array element
    if (!array_rest_path.empty()) {
        sgrn::json::dom::Value element = sgrn::json::dom::Value::view(array_doc.rawValue().get_array().at(index));
        const auto segments = sgrn::gateway::adapters::splitSlashes(array_rest_path);
        sgrn::json::dom::Value* current = &element;
        sgrn::json::dom::Value found_value;
        for (size_t i = 0; i < segments.size(); ++i) {
            if (!current->is_object()) {
                response.status = 422;
                response.set_content(
                    fmt::format(R"X({{"error":"Field '{}' not found in array element (not an object)"}})X", array_rest_path),
                    "application/json");
                return;
            }
            // Case-insensitive field lookup. Keep a stable view wrapper so
            // descending through multiple segments continues to mutate/read
            // the original parsed tree rather than a detached copy.
            bool found = false;
            for (auto it = current->memberBegin(); it != current->memberEnd(); ++it) {
                if (strcasecmp(it->name.getString(), segments[i].data()) == 0) {
                    found_value.rebindTo(it->value);
                    found = true;
                    break;
                }
            }
            if (!found) {
                response.status = 422;
                response.set_content(
                    fmt::format(R"X({{"error":"Field '{}' not found in array element"}})X", segments[i].data()), "application/json");
                return;
            }
            if (i == segments.size() - 1) {
                found_value.removeMember(segments[i].data());
                sgrn::json::dom::Value key(segments[i].data(), array_doc.allocator());
                found_value.addMember(key, document, array_doc.allocator());
            } else {
                current = &found_value;
            }
        }
    } else {
        // Full element replacement
        array_doc[static_cast<sgrn::json::dom::SizeType>(index)].copyFrom(document, array_doc.allocator());
    }

    const std::string new_array_json = sgrn::gateway::adapters::serializeJson(array_doc);

    const uint64_t timestamp = static_cast<uint64_t>(nowMilliseconds());

    auto write_result = memory.updateFieldWithTimestamp(db_num, field_path, new_array_json, timestamp);

    if (write_result.hasError()) {
        response.status = http::toHttpStatus(sgrn::gateway::common::classify(write_result.error()));

        response.set_content(
            fmt::format(R"({{"error":"Failed to write array field '{}': {}"}})", field_path, toString(write_result.error())),
            "application/json");

        return;
    }

    memory.processor()->processCommands();

    logWriteIdentity(request, fmt::format("/data/{}", url_path));

    // Read back the element for response
    sgrn::json::dom::Document updated_array_doc;
    updated_array_doc.parse(new_array_json.c_str());
    sgrn::json::dom::StringBuffer sb;
    sgrn::json::dom::Writer<sgrn::json::dom::StringBuffer> w(sb);
    sgrn::json::dom::Value element = updated_array_doc[static_cast<sgrn::json::dom::SizeType>(index)];
    element.accept(w);

    response.status = 200;

    const std::string filtered_element = filterGatewayReadableJson(request, dbNameForNumber(db_num), field_path, sb.getString());
    response.set_content(
        fmt::format(R"({{"db":{},"path":"{}","index":{},"value":{}}})", db_num, url_path, index, filtered_element), "application/json");

    return;
}

// -----------------------------------------------------------------------------
// Scalar / primitive array element replacement
//
// POST /data/<DB>/<field>/<N> with a scalar (or array) body replaces
// element N of the JSON array stored at <field>.
// -----------------------------------------------------------------------------

void HttpAdapter::handlePostScalarArrayElement(const http::HttpRequest& request, http::HttpResponse& response, uint16_t db_num,
    const std::string& field_path, size_t index, const std::string& url_path, const sgrn::json::dom::Document& document) {
    PlcMemory& memory = *refs_.memory;

    // ---------------------------------------------------------------------
    // Scalar / primitive array element replacement
    // ---------------------------------------------------------------------

    if (field_path.empty()) {
        response.status = 400;

        response.set_content(R"({"error":"Indexed array write requires a non-empty field path"})", "application/json");

        return;
    }

    if (!isAuthorizedField(request, db_num, field_path, true)) {
        response.status = authFailureStatus(request);

        response.set_content(fmt::format(R"({{"error":"Forbidden: Not authorised to write path '{}'"}})", field_path), "application/json");

        return;
    }

    auto array_result = memory.getFieldValue(db_num, field_path);

    if (array_result.hasError()) {
        response.status = http::toHttpStatus(sgrn::gateway::common::classify(array_result.error()));

        response.set_content(fmt::format(R"({{"error":"Array field '{}' not found"}})", field_path), "application/json");

        return;
    }

    const auto update = replaceArrayElement(array_result.value(), index, document);

    if (!update) {
        // Preserve the original distinction between an invalid array and
        // an out-of-range index where possible.
        sgrn::json::dom::Document array_document;

        if (array_document.parse(array_result.value().c_str()).hasParseError() || !array_document.is_array()) {
            response.status = 422;

            response.set_content(fmt::format(R"({{"error":"Field '{}' is not a JSON array"}})", field_path), "application/json");

            return;
        }

        response.status = 416;

        response.set_content(
            fmt::format(R"X({{"error":"Array index {} out of range (size={})"}})X", index, array_document.size()), "application/json");

        return;
    }

    const uint64_t timestamp = static_cast<uint64_t>(nowMilliseconds());

    auto write_result = memory.updateFieldWithTimestamp(db_num, field_path, update->serialized_array, timestamp);

    if (write_result.hasError()) {
        response.status = http::toHttpStatus(sgrn::gateway::common::classify(write_result.error()));

        response.set_content(
            fmt::format(R"({{"error":"Failed to write array field '{}': {}"}})", field_path, toString(write_result.error())),
            "application/json");

        return;
    }

    memory.processor()->processCommands();

    logWriteIdentity(request, fmt::format("/data/{}", url_path));

    response.status = 200;

    response.set_content(
        fmt::format(R"({{"db":{},"path":"{}","index":{},"value":{}}})", db_num, url_path, index, update->serialized_element),
        "application/json");

    return;
}

// -----------------------------------------------------------------------------
// Leaf writes: collect leaves, authorize them, apply them as one coherent
// timestamped batch, then read back the written value.
//
// Struct-array elements such as:
//
//     towers/1/moisture_loading
//
// are applied using one read-modify-write per array.
// -----------------------------------------------------------------------------

void HttpAdapter::handlePostLeafField(const http::HttpRequest& request, http::HttpResponse& response, uint16_t db_num,
    const std::string& field_path, const std::string& url_path, const sgrn::json::dom::Document& document) {
    PlcMemory& memory = *refs_.memory;

    // -------------------------------------------------------------------------
    // 4. Collect leaf writes
    // -------------------------------------------------------------------------

    std::vector<std::pair<std::string, std::string>> leaves;

    if (!document.is_object()) {
        // Scalar or array body -> write directly to the resolved field path.

        if (field_path.empty()) {
            response.status = 400;

            response.set_content(R"({"error":"Scalar body requires a path pointing to a leaf field"})", "application/json");

            return;
        }

        leaves.emplace_back(field_path, serializeJson(document));
    } else {
        // Object body -> walk the tree.
        collectLeaves(document, field_path, leaves);
    }

    if (leaves.empty()) {
        response.status = 400;

        response.set_content(R"({"error":"JSON body produced no writable leaves"})", "application/json");

        return;
    }

    // -------------------------------------------------------------------------
    // 5. Authorization
    // -------------------------------------------------------------------------

    for (const auto& [path, value] : leaves) {
        if (!isAuthorizedField(request, db_num, path, true)) {
            response.status = authFailureStatus(request);

            response.set_content(fmt::format(R"({{"error":"Forbidden: Not authorised to write path '{}'"}})", path), "application/json");

            return;
        }
    }

    // -------------------------------------------------------------------------
    // 6. Atomic batch write
    //
    // All leaves share the same timestamp so processDirty() handles them as
    // one coherent batch.
    //
    // Struct-array elements such as:
    //
    //     towers/1/moisture_loading
    //
    // are applied using one read-modify-write per array.
    // -------------------------------------------------------------------------

    const uint64_t timestamp = static_cast<uint64_t>(nowMilliseconds());

    const LeafWriteOutcome outcome = applyLeafWrites(memory, db_num, leaves, timestamp);

    const int written = outcome.written;

    if (written == 0) {
        response.status = 422;

        response.set_content(R"({"error":"No fields were written — verify the paths and value types"})", "application/json");

        return;
    }

    // -------------------------------------------------------------------------
    // 7. Read back the written value
    // -------------------------------------------------------------------------

    memory.processor()->processCommands();

    logWriteIdentity(request, fmt::format("/data/{}", url_path.empty() ? std::to_string(db_num) : url_path));

    std::string current_value;

    if (outcome.has_element_readback) {
        current_value = outcome.element_readback;
    } else if (field_path.empty()) {
        current_value = memory.getDbJsonString(db_num);
    } else {
        auto result = memory.getFieldValue(db_num, field_path);

        current_value = result.hasError() ? "null" : result.value();
    }

    // The value is already serialized JSON, so insert it directly rather than
    // JSON-encoding it as a string.
    current_value = filterGatewayReadableJson(request, dbNameForNumber(db_num), field_path, current_value);
    response.status = 200;

    response.set_content(fmt::format(R"({{"db":{},"path":"{}","fields_written":{},"value":{}}})", db_num, url_path, written, current_value),
        "application/json");
}

} // namespace sgrn::gateway::adapters
