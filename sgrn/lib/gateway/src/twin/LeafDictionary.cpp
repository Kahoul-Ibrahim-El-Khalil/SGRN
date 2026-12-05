#include <sgrn/gateway/twin/FieldTraversal.hpp>
#include <sgrn/gateway/twin/LeafDictionary.hpp>
#include <sgrn/scl/schema/PlcSchemaStore.hpp>

#include <fmt/core.h>
#include <string>

namespace sgrn::gateway::twin
{

LeafDictionary LeafDictionary::buildFrom(const scl::PlcSchemaStore& t_store) {
    LeafDictionary dict;
    LeafId next_id = 0;

    for (const auto& [db_num, schema] : t_store.dbs()) {
        // Match the naming convention PlcState::registerSegment() already uses
        // (see PlcState.cpp:27118) — dictionary paths must agree with the actual
        // top-level segment/JSON key names, or every lookup silently misses.
        const std::string db_prefix = schema.db_name.empty() ? fmt::format("DB{}", db_num) : schema.db_name;

        visitDbFields(schema.fields, [&](const DbFieldVisitInfo& t_info) {
            if (t_info.is_leaf) {
                const std::string full_path = db_prefix + "." + t_info.path;
                dict.path_by_id.push_back(full_path);
                dict.path_to_id[full_path] = next_id;
                ++next_id;
            }
        });
    }

    return dict;
}

} // namespace sgrn::gateway::twin
