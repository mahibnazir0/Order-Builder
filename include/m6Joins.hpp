#pragma once
// ============================================================================
// m6Joins.hpp - MOD-12 (legacy part): demand joined to the product master (IN-07).
//
// Joins on MATNR -> product ID. A product listed on several pallet types is not ambiguous: every
// variant is kept for the conversion to choose (MOD-30). Two rows with the same product AND the
// same pallet type are. Every row kept out carries a typed message; none is dropped silently.
// ============================================================================

#include "m6Diagnostics.hpp"
#include "m6Snapshot.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace ob::m6 {

struct JoinedRow {
    std::size_t lineIndex;
    std::string sourceRowId;
    std::string laneId;
    std::vector<ob::ProductRecord> variants;  // every pallet type the master lists
};

struct LegacyJoin {
    std::vector<JoinedRow> rows;            // in demand order
    std::vector<std::size_t> quarantined;   // line indices, sorted
    std::vector<Message> exceptions;
};

// Quarantines, each with its message: an unknown product (E_JOIN_MISSING), two master rows with
// the same product and pallet type (E_JOIN_AMBIGUOUS), a blank or unsupported unit
// (E_UOM_UNSUPPORTED), a source row ID used twice (E_INPUT_DUPLICATE_ROW, both rows) and any row
// M5's validator excludes (X_LEGACY_ROW_EXCLUDED, naming its rule).
LegacyJoin joinLegacy(const LegacySnapshot& snapshot, const LegacyConfig& config);

}  // namespace ob::m6
