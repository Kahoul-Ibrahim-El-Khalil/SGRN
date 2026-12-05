#pragma once

#include <sgrn/common/leaf-dictionary.hpp>

namespace sgrn::scl
{
class PlcSchemaStore;
}

namespace sgrn::gateway::twin
{

using LeafId = ::sgrn::common::LeafId;

using ::sgrn::common::expandRecordKeys;
using ::sgrn::common::flattenNestedTree;
using ::sgrn::common::flattenNestedTreeFiltered;

/**
 * @brief Gateway/twin binding of the generic leaf dictionary.
 *
 * Adds buildFrom(PlcSchemaStore) — the single source of truth for ID
 * assignment — on top of the reusable path<->id interning and JSON
 * flatten/expand helpers in sgrn/common/leaf-dictionary.hpp.
 */
struct LeafDictionary : ::sgrn::common::LeafDictionary {
    /// Builds the dictionary in a fixed order: DBs ascending by db_number,
    /// fields within a DB in visitDbFields()'s declaration order. This
    /// function is the single source of truth for ID assignment — both
    /// PersistenceService (write) and the offline dump tool (read, as a
    /// fallback cross-check only) must call this, never hand-roll their
    /// own traversal.
    ///
    /// The dictionary line written into an archive is the *only*
    /// authoritative source for that archive's ID mapping. RecoveryEngine and
    /// the export tool must read it from the file, never recompute it from the live schema and
    /// assume it matches — a schema edit that reorders DbField::children would
    /// silently reassign every ID for every archive written before that edit.
    static LeafDictionary buildFrom(const scl::PlcSchemaStore& t_store);
};

} // namespace sgrn::gateway::twin
