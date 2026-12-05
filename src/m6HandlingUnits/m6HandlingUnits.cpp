#include "m6HandlingUnits.hpp"

#include "m6Canonical.hpp"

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

// ceil(quantity * perUnit), in hundredths, for an exact quantity.
optional<int64_t> scaledUp(const ExactQty& quantity, int64_t perUnit, int64_t divisor) {
    const optional<int64_t> scale = powerOfTen(quantity.scale());
    const optional<int64_t> numerator = checkedMultiply(quantity.digits(), perUnit);
    const optional<int64_t> denominator = scale ? checkedMultiply(*scale, divisor) : nullopt;
    if (!numerator || !denominator) return nullopt;
    return *numerator / *denominator + (*numerator % *denominator != 0 ? 1 : 0);
}

}  // namespace

Parsed<HandlingUnitsResult> buildHandlingUnits(const HandlingUnitSource& source, const UnitLoadModel& model) {
    const auto refuse = [&](const char* field, const char* reason) {
        return Parsed<HandlingUnitsResult>::failure(field, source.sourceRowId, reason);
    };
    if (model.requestedForm != "STANDARD") return refuse("requestedForm", "cargo form not supported until mapping evidence arrives");
    if (source.quantity.isNegative() || source.quantity.isZero()) return refuse("quantity", "not positive");

    const auto constituent = [&](const ExactQty& quantity) {
        return Constituent{source.sourceRowId, source.nativeUom, quantity, source.available, source.due, source.serviceClass, source.reason};
    };
    const auto unitId = [&](size_t index) {
        return contentId({"hu", source.sourceRowId, source.nativeUom, to_string(index), source.unitIdScope});
    };

    HandlingUnitsResult result;
    if (!model.formKnown) {
        result.units.push_back(HandlingUnitRecord{unitId(0), CargoForm::NeedsMapping, {constituent(source.quantity)}, Hundredths(0),
                                                  Hundredths(0), Hundredths(0), Hundredths(0), Hundredths(0), 0});
        result.messages.push_back(Message{MessageCode::E_CARGO_FORM_UNMAPPED, "", nullopt, {source.sourceRowId},
                                          {{"pallet_code", model.palletCode}}});
        return Parsed<HandlingUnitsResult>::success(std::move(result));
    }
    if (model.casesPerUnitLoad < 1) return refuse("casesPerUnitLoad", "below one");
    if (model.caseWeight.count() < 0 || (model.deckTare && model.deckTare->count() < 0)) return refuse("weight", "negative");
    if (model.footprintLength.count() <= 0 || model.footprintWidth.count() <= 0 || model.height.count() <= 0) {
        return refuse("dimensions", "not positive");
    }

    const int64_t tare = model.deckTare ? model.deckTare->count() : 0;
    const optional<int64_t> casesWeight = checkedMultiply(model.caseWeight.count(), model.casesPerUnitLoad);
    const optional<int64_t> unitGross = casesWeight ? checkedAdd(*casesWeight, tare) : nullopt;
    if (!unitGross) return refuse("weight", "out of range");

    const Parsed<ExactQty> perUnit = ExactQty::parse(to_string(model.casesPerUnitLoad));
    ExactQty remaining = source.quantity;
    size_t index = 0;
    const int64_t deckCount = model.deckTare ? 1 : 0;
    while (!(remaining < *perUnit.value)) {
        result.units.push_back(HandlingUnitRecord{unitId(index++), CargoForm::WholeUnitLoad, {constituent(*perUnit.value)},
                                                  model.footprintLength, model.footprintWidth, model.height, Hundredths(*unitGross),
                                                  Hundredths(tare), deckCount, model.cri, model.rotationAllowed, model.palletCode});
        remaining = *remaining.minus(*perUnit.value);
    }
    if (!remaining.isZero()) {
        // A whole pallet position at full height: the cases weighed by count, plus a whole deck.
        const optional<int64_t> casesGross = scaledUp(remaining, model.caseWeight.count(), 1);
        const optional<int64_t> gross = casesGross ? checkedAdd(*casesGross, tare) : nullopt;
        if (!gross) return refuse("weight", "out of range");
        result.units.push_back(HandlingUnitRecord{unitId(index), CargoForm::PartialUnitLoadOnDeck, {constituent(remaining)},
                                                  model.footprintLength, model.footprintWidth, model.height, Hundredths(*gross),
                                                  Hundredths(tare), deckCount, model.cri, model.rotationAllowed, model.palletCode});
    }
    return Parsed<HandlingUnitsResult>::success(std::move(result));
}

MessageCode requestSplit(const HandlingUnitRecord&) { return MessageCode::E_SPLIT_NOT_SUPPORTED; }

}  // namespace ob::m6
