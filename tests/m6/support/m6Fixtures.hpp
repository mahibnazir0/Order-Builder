#pragma once
// M6 unit-test fixtures. Every fixture here is SYNTHETIC: built by hand for the tests, never taken
// from customer data.

#include "m6FloorChecker.hpp"
#include "m6Footprint.hpp"
#include "m6LayoutValidator.hpp"
#include "m6RunOrchestrator.hpp"
#include "m6Units.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace m6Fixtures {

// UFX-PAPER (synthetic): a 48 x 39 in and a 53 x 38 in pallet, both turnable, on a 100.00 in floor.
inline const ob::m6::Hundredths paperUsableWidth{10000};

inline ob::m6::EffectiveFootprint paperFootprint(const std::string& itemId, std::int64_t lengthHundredths,
                                                 std::int64_t widthHundredths) {
    return ob::m6::EffectiveFootprint{
        itemId, {ob::m6::Hundredths(lengthHundredths), ob::m6::Hundredths(widthHundredths)}, true};
}

inline std::vector<ob::m6::OrientedItem> paperItems() {
    std::vector<ob::m6::OrientedItem> items;
    for (const auto& footprint : {paperFootprint("P48x39", 4800, 3900), paperFootprint("P53x38", 5300, 3800)}) {
        for (const ob::m6::OrientedItem& item : ob::m6::orientedItems(footprint)) items.push_back(item);
    }
    return items;
}

inline ob::m6::Hundredths inchesHundredths(std::int64_t wholeInches) { return ob::m6::Hundredths(wholeInches * 100); }

// Identical units named <prefix>01, <prefix>02, ... of length x width hundredths.
inline std::vector<ob::m6::FloorItem> identicalUnits(const std::string& prefix, std::size_t count, std::int64_t length,
                                                     std::int64_t width, bool rotationAllowed = true) {
    std::vector<ob::m6::FloorItem> units;
    for (std::size_t index = 1; index <= count; ++index) {
        units.push_back({prefix + (index < 10 ? "0" : "") + std::to_string(index), ob::m6::Hundredths(length),
                         ob::m6::Hundredths(width), rotationAllowed, true});
    }
    return units;
}

// UFX-CON21 (synthetic, CONSTRUCTED): 21 rotatable 40 x 48 in units (40 along x unturned) on the
// declared 473.70 x 92.52 in floor, with the preview 8 witness (7 + 4 + 6 + 1 + 3).
inline const ob::m6::Hundredths con21Length{47370};
inline const ob::m6::Hundredths con21Width{9252};

inline std::vector<ob::m6::FloorItem> con21Units() { return identicalUnits("C", 21, 4000, 4800); }

inline std::vector<ob::m6::Placement> con21Witness() {
    struct Band {
        std::int64_t y;
        std::vector<std::int64_t> xs;
        bool turned;  // 48 along x, 40 across
    };
    const std::vector<Band> bands = {{0, {0, 40, 80, 120, 160, 200, 240}, false},
                                     {0, {280, 328, 376, 424}, true},
                                     {52, {0, 48, 96, 144, 192, 240}, true},
                                     {44, {288}, false},
                                     {52, {328, 376, 424}, true}};
    const std::vector<ob::m6::FloorItem> units = con21Units();
    std::vector<ob::m6::Placement> witness;
    std::size_t next = 0;
    for (const Band& band : bands) {
        for (const std::int64_t x : band.xs) {
            const ob::m6::FloorItem& unit = units[next++];
            witness.push_back({unit.unitId, inchesHundredths(x), inchesHundredths(band.y),
                               band.turned ? unit.width : unit.length, band.turned ? unit.length : unit.width, band.turned});
        }
    }
    return witness;
}

inline ob::m6::ValidatorRequest con21Request() {
    ob::m6::ValidatorRequest request{{}, con21Length, con21Width};
    for (const ob::m6::FloorItem& unit : con21Units()) request.items.push_back({unit.unitId, unit.length, unit.width, true});
    return request;
}

// UFX-PIN (synthetic): four 40 x 48 in units on an 88.01 x 88.01 in floor.
inline const ob::m6::Hundredths pinSide{8801};
inline std::vector<ob::m6::FloorItem> pinUnits() { return identicalUnits("P", 4, 4800, 4000); }

inline std::vector<ob::m6::Placement> pinWitness() {
    const std::vector<ob::m6::FloorItem> units = pinUnits();
    // (x, y, x extent, y extent) in inches; a unit is turned when its x extent is 40.
    const std::int64_t layout[4][4] = {{0, 0, 48, 40}, {48, 0, 40, 48}, {40, 48, 48, 40}, {0, 40, 40, 48}};
    std::vector<ob::m6::Placement> witness;
    for (std::size_t index = 0; index < 4; ++index) {
        witness.push_back({units[index].unitId, inchesHundredths(layout[index][0]), inchesHundredths(layout[index][1]),
                           inchesHundredths(layout[index][2]), inchesHundredths(layout[index][3]), layout[index][2] == 40});
    }
    return witness;
}

// UFX-PIN5 (synthetic): four rotatable 60 x 40 in units round a 20 x 20 in unit on a 100 x 100 in floor.
inline std::vector<ob::m6::FloorItem> pin5Units() {
    std::vector<ob::m6::FloorItem> units = identicalUnits("Q", 4, 6000, 4000);
    units.push_back({"Q05", ob::m6::Hundredths(2000), ob::m6::Hundredths(2000), true, true});
    return units;
}

inline std::vector<ob::m6::Placement> pin5Witness() {
    const std::vector<ob::m6::FloorItem> units = pin5Units();
    const std::int64_t layout[5][4] = {{0, 0, 60, 40}, {60, 0, 40, 60}, {40, 60, 60, 40}, {0, 40, 40, 60}, {40, 40, 20, 20}};
    std::vector<ob::m6::Placement> witness;
    for (std::size_t index = 0; index < 5; ++index) {
        witness.push_back({units[index].unitId, inchesHundredths(layout[index][0]), inchesHundredths(layout[index][1]),
                           inchesHundredths(layout[index][2]), inchesHundredths(layout[index][3]),
                           index < 4 && layout[index][2] == 40});
    }
    return witness;
}

// UFX-TWO60 (synthetic): two 60 x 60 in units on a 100 x 100 in floor; area passes, no layout exists.
inline std::vector<ob::m6::FloorItem> two60Units() { return identicalUnits("T", 2, 6000, 6000); }

// UFX-BIG (synthetic): one 101 x 101 in unit on a 100 x 100 in floor.
inline std::vector<ob::m6::FloorItem> bigUnits() { return identicalUnits("B", 1, 10100, 10100); }

// UFX-7D (synthetic, FX-SYN-7D): run date Wednesday W = 2026-11-25, D = Friday 2026-11-27.
// Native unit CS, 10 CS per unit load, pull-forward limit 10 days.
inline const ob::m6::CalendarDate runDate7D{2026, 11, 25};
inline const ob::m6::CalendarDate day7D{2026, 11, 27};

struct Source7D {
    std::string sourceRowId;
    std::string laneId;
    int availableOffset;  // days after D
    int dueOffset;
    const char* casesText;
};

inline const std::vector<Source7D>& sources7D() {
    static const std::vector<Source7D> sources = {
        {"A-001", "L1", 0, 0, "80"}, {"F-002", "L1", 0, 3, "60"}, {"G-004", "L1", 4, 5, "50"},
        {"H-005", "L1", 7, 7, "30"}, {"B-001", "L2", 1, 1, "20"}, {"C-003", "L3", 2, 2, "30"},
    };
    return sources;
}

inline ob::m6::ExactQty cases(const char* text) { return *ob::m6::ExactQty::parse(text).value; }

// Every UFX-7D truck holds exactly 10 unit loads, by payload (10 x 210 lb) and by the cap; the
// 240 x 100 in floor takes them as five rows of two.
inline ob::m6::TrailerProfile profile7D() {
    return ob::m6::TrailerProfile{"UFX-7D", ob::m6::Hundredths(24000), ob::m6::Hundredths(10000), ob::m6::Hundredths(11000),
                                  ob::m6::Hundredths(210000), std::int64_t{1000}, {}};
}

inline ob::m6::UnitLoadModel model7D() {
    return ob::m6::UnitLoadModel{true, 10, ob::m6::Hundredths(2000), ob::m6::Hundredths(1000), "TLD",
                                 ob::m6::Hundredths(4800), ob::m6::Hundredths(4000), ob::m6::Hundredths(5000)};
}

inline ob::m6::PlannedSlot slot7D(const std::string& laneId, int dayOffset) {
    const ob::m6::CalendarDate date = ob::m6::addDays(day7D, dayOffset);
    const ob::m6::Slot slot{ob::m6::contentId({"slot", laneId, ob::m6::isoText(date), "0"}), laneId, date, 0, "53F", false, 0};
    return ob::m6::PlannedSlot{slot, profile7D(), ob::m6::capabilityFingerprint(profile7D())};
}

inline std::vector<ob::m6::PlanSource> planSources7D() {
    std::vector<ob::m6::PlanSource> sources;
    for (const Source7D& source : sources7D()) {
        sources.push_back(ob::m6::PlanSource{source.sourceRowId, source.laneId, "CS", cases(source.casesText),
                                             ob::m6::addDays(day7D, source.availableOffset), ob::m6::addDays(day7D, source.dueOffset),
                                             model7D(), {"G-" + source.laneId, "B1", "SITE-1"}, false, {}});
    }
    return sources;
}

// Holiday variant: one slot each on L1 D, L2 D+1, L3 D+2 and L1 D+3.
inline ob::m6::RunInputs holiday7D() {
    return ob::m6::RunInputs{planSources7D(), {slot7D("L1", 0), slot7D("L2", 1), slot7D("L3", 2), slot7D("L1", 3)}, "UNMAPPED"};
}

// Ordinary variant: one slot on L1 D.
inline ob::m6::RunInputs ordinary7D() { return ob::m6::RunInputs{planSources7D(), {slot7D("L1", 0)}, "UNMAPPED"}; }

inline ob::m6::RunConfig config7D(std::size_t workers = 1) {
    ob::m6::RunConfig config;
    config.runId = "run-1";
    config.snapshotFingerprint = "snapshot-7D";
    config.workers = workers;
    return config;
}

}  // namespace m6Fixtures
