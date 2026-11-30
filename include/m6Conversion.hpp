#pragma once
// ============================================================================
// m6Conversion.hpp - MOD-30: native quantity to unit loads, and the pallet variant (CARGO-02).
//
// The variant comes from M5's joiner unchanged: the one whose Cases_Unit_Load divides the quantity,
// the configured preference when several or none divide. The stored quantity stays the native one;
// unit loads are derived from it exactly and never stored in its place. Divisibility settles
// whole-unit-load arithmetic only, never a physical form.
// ============================================================================

#include "joiner.hpp"
#include "m6Snapshot.hpp"
#include "m6Units.hpp"

#include <cstddef>
#include <cstdint>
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
    ob::PalletTypeChoice choice;
    DerivedUnitLoads unitLoads;
};

// quantity / casesPerUnitLoad, exactly. Refuses a divisor below one and a quantity that is not
// positive, and a result outside int64.
Parsed<DerivedUnitLoads> deriveUnitLoads(const ExactQty& quantity, std::int64_t casesPerUnitLoad);

// Refuses an unsupported unit, a quantity that is missing, not exact or not positive, an empty
// variant list, and a chosen variant whose Cases_Unit_Load is not positive (M5 converts that to 0
// and flags it; M6 never divides by it).
Parsed<ConvertedLine> convertLine(const LegacySnapshot& snapshot, std::size_t lineIndex,
                                  const std::vector<ob::ProductRecord>& variants, const LegacyConfig& config);

}  // namespace ob::m6
