#pragma once
// ============================================================================
// m6HandlingUnits.hpp - MOD-31: physical handling units with a cargo form (CARGO-01, CARGO-03).
//
// A source quantity becomes whole unit loads plus, for a remainder, one PARTIAL_UNIT_LOAD_ON_DECK
// unit: full footprint and height, its cases weighed by count, and the full tare of its physical
// deck (1 Dec review: 250 CS weighs 530 lb, not M5's proportional 525, in every M6 capacity check
// and handoff). A product with no
// supported form becomes one NEEDS_MAPPING unit that carries the quantity and no geometry. Every
// unit keeps its source row and native quantity, and the constituents sum to the source exactly.
// Divisibility never picks a deckless form, and a pallet code alone never proves a deck.
// ============================================================================

#include "m6Candidate.hpp"
#include "m6Diagnostics.hpp"
#include "m6Units.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct UnitLoadModel {
    bool formKnown = true;  // false: the physical form of this product is not mapped
    std::int64_t casesPerUnitLoad;
    Hundredths caseWeight;  // 0.01 lb per native unit
    std::optional<Hundredths> deckTare;  // set only from deck evidence; a pallet code is not evidence
    std::string palletCode;
    Hundredths footprintLength;
    Hundredths footprintWidth;
    Hundredths height;
    std::string requestedForm = "STANDARD";  // a configured form; HAND_STACKED and the like are refused
    int cri = 0;
    bool rotationAllowed = false;
    Hundredths ownWeightAbove{0};                // (layers - 1) x cases per layer x case weight, M2's rule
    std::optional<Hundredths> maxWeightAbove{};  // UL_Max_Weight_Above, when the master gives it
};

struct HandlingUnitSource {
    std::string sourceRowId;
    std::string nativeUom;
    ExactQty quantity;
    std::optional<CalendarDate> available;
    CalendarDate due;
    ServiceClass serviceClass;
    HoldReason reason;
    std::string unitIdScope = "";  // e.g. the lane-date, so units built for two departures get distinct IDs
};

struct HandlingUnitsResult {
    std::vector<HandlingUnitRecord> units;
    std::vector<Message> messages;  // E_CARGO_FORM_UNMAPPED for a NEEDS_MAPPING unit
};

// Refuses a quantity that is not positive, a unit-load size below one, a negative weight or tare,
// a dimension that is not positive, and an unsupported requested form, naming the field.
Parsed<HandlingUnitsResult> buildHandlingUnits(const HandlingUnitSource& source, const UnitLoadModel& model);

// Splitting a pallet, layer or case bundle has no supported rule or physical form.
MessageCode requestSplit(const HandlingUnitRecord& unit);

}  // namespace ob::m6
