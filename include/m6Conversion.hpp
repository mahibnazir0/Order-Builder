#pragma once
// ============================================================================
// m6Conversion.hpp - MOD-30: native quantity to unit loads, and the pallet variant (CARGO-02).
//
// An explicit order-item PalletID is used and kept (1 Dec review); it is never replaced by
// divisibility or preference, and a PalletID the product does not list refuses the line. Only
// the STR feed, which has no per-line pallet, falls back to M5's joiner unchanged: the variant
// whose Cases_Unit_Load divides the quantity, the configured preference when several or none do. The stored quantity stays the native one;
// unit loads are derived from it exactly and never stored in its place. Divisibility settles
// whole-unit-load arithmetic only, never a physical form.
// ============================================================================

#include "joiner.hpp"
#include "m6Snapshot.hpp"
#include "m6Units.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct DerivedUnitLoads {
    std::int64_t casesPerUnitLoad;
    std::int64_t wholeUnitLoads;
    ExactQty remainder;               // native units beyond the whole unit loads
    std::int64_t unitLoadHundredths;  // quantity / casesPerUnitLoad in 0.01 UL, rounded up
};

struct ConvertedLine {
    std::size_t lineIndex;
    std::string sourceRowId;
    std::string nativeUom;
    ExactQty nativeQuantity;
    ob::ProductRecord product;  // the chosen variant
    ob::PalletTypeChoice choice;  // meaningful only without an explicit assignment
    bool explicitAssignment;
    DerivedUnitLoads unitLoads;
};

// quantity / casesPerUnitLoad, exactly. Refuses a divisor below one and a quantity that is not
// positive, and a result outside int64.
Parsed<DerivedUnitLoads> deriveUnitLoads(const ExactQty& quantity, std::int64_t casesPerUnitLoad);

// Refuses an unsupported unit, a quantity that is missing, not exact or not positive, an empty
// variant list, an assigned PalletID the product does not list (X_PALLET_ASSIGNMENT_UNKNOWN), and
// a chosen variant whose Cases_Unit_Load is not positive (M5 converts that to 0 and flags it; M6
// never divides by it).
Parsed<ConvertedLine> convertLine(const LegacySnapshot& snapshot, std::size_t lineIndex,
                                  const std::vector<ob::ProductRecord>& variants, const LegacyConfig& config,
                                  const std::optional<std::string>& assignedPalletId = std::nullopt);

}  // namespace ob::m6
