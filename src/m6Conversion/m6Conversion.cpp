#include "m6Conversion.hpp"

#include <algorithm>
#include <array>

using namespace std;

namespace ob::m6 {

namespace {

optional<int64_t> powerOfTen(int exponent) {
    int64_t value = 1;
    for (int step = 0; step < exponent; ++step) {
        const optional<int64_t> next = checkedMultiply(value, 10);
        if (!next) return nullopt;
        value = *next;
    }
    return value;
}

}  // namespace

Parsed<DerivedUnitLoads> deriveUnitLoads(const ExactQty& quantity, int64_t casesPerUnitLoad) {
    const auto refuse = [&](const char* reason) {
        return Parsed<DerivedUnitLoads>::failure("quantity", quantity.canonicalText(), reason);
    };
    if (casesPerUnitLoad < 1) return Parsed<DerivedUnitLoads>::failure("Cases_Unit_Load", to_string(casesPerUnitLoad), "below one");
    if (quantity.isNegative() || quantity.isZero()) return refuse("not positive");
    // quantity = digits / 10^scale, so quantity / c = digits / (c * 10^scale).
    const optional<int64_t> scale = powerOfTen(quantity.scale());
    const optional<int64_t> denominator = scale ? checkedMultiply(casesPerUnitLoad, *scale) : nullopt;
    const optional<int64_t> hundredthsNumerator = checkedMultiply(quantity.digits(), 100);
    if (!denominator || !hundredthsNumerator) return refuse("out of range");
    const int64_t whole = quantity.digits() / *denominator;
    const optional<int64_t> wholeCases = checkedMultiply(whole, casesPerUnitLoad);
    const Parsed<ExactQty> wholeQuantity = wholeCases ? ExactQty::parse(to_string(*wholeCases)) : Parsed<ExactQty>{};
    const optional<ExactQty> remainder = wholeQuantity.ok() ? quantity.minus(*wholeQuantity.value) : nullopt;
    if (!remainder) return refuse("out of range");
    const int64_t hundredths = *hundredthsNumerator / *denominator + (*hundredthsNumerator % *denominator != 0 ? 1 : 0);
    return Parsed<DerivedUnitLoads>::success(DerivedUnitLoads{casesPerUnitLoad, whole, *remainder, hundredths});
}

Parsed<ConvertedLine> convertLine(const LegacySnapshot& snapshot, size_t lineIndex, const vector<ob::ProductRecord>& variants,
                                  const LegacyConfig& config, const optional<string>& assignedPalletId) {
    if (lineIndex >= snapshot.demand.str.size()) return Parsed<ConvertedLine>::failure("line", to_string(lineIndex), "no such line");
    const ob::STRRecord& row = snapshot.demand.str[lineIndex];
    const string sourceRowId = sourceRowIdOf(row, lineIndex);
    const auto& allowed = config.validation.allowed_uom;
    if (find(allowed.begin(), allowed.end(), row.unitofmeas) == allowed.end()) {
        return Parsed<ConvertedLine>::failure("UNITOFMEAS", sourceRowId, "unit '" + row.unitofmeas + "' not supported");
    }
    const optional<ExactQty>& quantity = snapshot.nativeQuantities[lineIndex];
    if (!quantity) return Parsed<ConvertedLine>::failure("TRANS", sourceRowId, "quantity missing or not a plain decimal");
    if (variants.empty()) return Parsed<ConvertedLine>::failure("MATNR", sourceRowId, "no product variant");

    ob::Joiner::PalletTypePick pick;
    if (assignedPalletId) {
        const auto assigned = find_if(variants.begin(), variants.end(),
                                      [&](const ob::ProductRecord& variant) { return variant.pallet_id == *assignedPalletId; });
        if (assigned == variants.end()) {
            return Parsed<ConvertedLine>::failure("PalletID", sourceRowId,
                                                  "X_PALLET_ASSIGNMENT_UNKNOWN: product " + row.matnr + " has no pallet " + *assignedPalletId);
        }
        pick = ob::Joiner::PalletTypePick{&*assigned, ob::PalletTypeChoice::OnlyType};
    } else {
        pick = ob::Joiner::choosePalletType(variants, row.trans, config.palletPreference);
    }
    const Parsed<DerivedUnitLoads> unitLoads = deriveUnitLoads(*quantity, pick.product->cases_unit_load);
    if (!unitLoads.ok()) return Parsed<ConvertedLine>::failure(unitLoads.error->field, sourceRowId, unitLoads.error->reason);
    return Parsed<ConvertedLine>::success(ConvertedLine{lineIndex, sourceRowId, row.unitofmeas, *quantity, *pick.product, pick.choice,
                                                        assignedPalletId.has_value(), *unitLoads.value});
}

}  // namespace ob::m6
