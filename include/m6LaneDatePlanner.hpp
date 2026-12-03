#pragma once
// ============================================================================
// m6LaneDatePlanner.hpp - MOD-63: plan one lane-date into its fixed slots (ALLOC-02, 03, 05, 07, 08).
//
// Each slot is filled with the required units first, then eligible filler, in canonical order.
// A unit joins a truck only when payload, the unit-load cap, segregation and the floor check all
// pass; the floor must return Fits with a validated witness, so every truck holds only a checked
// set. Candidate plans are ranked in the order of M5's urgency comparator (urgency classes, then
// fill on the binding measure, then canonical records), on integers only. No truck is made beyond
// the slots.
//
// Fullness follows the preview (H1): FULL only when every remaining eligible unit is proven not to
// fit (payload or cap exceeded, or floor DoesNotFit). With nothing eligible left the truck is
// "not full - no goods left"; units kept off only by rules make it rule-limited; any Undecided
// floor check makes the fit check incomplete.
// ============================================================================

#include "m5Allocation.hpp"
#include "m6Candidate.hpp"
#include "m6Diagnostics.hpp"
#include "m6FloorChecker.hpp"
#include "m6Footprint.hpp"
#include "m6Segregation.hpp"
#include "m6Slots.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ob::m6 {

struct PlanUnit {
    HandlingUnitRecord unit;
    SegregationGroup group;
    bool rotationAllowed;
    std::int64_t unitLoadHundredths;
};

struct PlannedSlot {
    Slot slot;
    TrailerProfile profile;
    std::string capabilityFingerprint;
};

struct LaneDateRequest {
    std::string laneId;
    CalendarDate departure;
    std::vector<PlannedSlot> slots;
    BindingMeasure binding = BindingMeasure::Cube;
    std::vector<PlanUnit> units;  // required first, then filler, each in canonical order
    SegregationRules segregation;
    FloorConfig floor;
};

enum class FullnessLabel { Full, NotFullNoGoodsLeft, RuleLimited, FitCheckIncomplete };

struct PlannedTruck {
    PlannedSlot slot;
    std::vector<std::size_t> unitIndices;  // into the request's units
    Hundredths gross;
    std::int64_t unitLoadHundredths;
    FloorResult floor;
    FullnessLabel fullness;
};

struct LaneDatePlan {
    std::vector<PlannedTruck> trucks;     // no empty truck
    std::vector<std::size_t> unplaced;    // unit indices left over
    std::vector<Message> messages;
};

LaneDatePlan planLaneDate(const LaneDateRequest& request);

// The key a plan is ranked by, in integers only (no floating point in an M6 decision).
struct PlanChoiceKey {
    std::vector<std::int64_t> shippedByClass;  // thousandths of a unit load: required, then filler
    std::int64_t loadedTrucks = 0;
    std::int64_t shippedWeightHundredths = 0;  // 0.01 lb
    std::int64_t shippedCube = 0;              // sum of length x width x height, each in 0.01 in
    bool amountsInRange = true;                // false when a weight or cube sum would overflow int64
    std::vector<std::pair<std::string, std::string>> records;  // (source row, unit ID), sorted
    std::vector<std::vector<std::string>> membership;          // each truck's sorted unit IDs, sorted
};

PlanChoiceKey planKey(const LaneDateRequest& request, const LaneDatePlan& plan);

// True when `left` ranks strictly better than `right`. The order is M5's M4-urgency comparator as
// M6 calls it (no building groups), with the fill compared exactly:
//  1. shippedByClass, required then filler: lexicographically more wins.
//  2. fill on the binding measure (weight or cube amount per loaded truck): higher wins, compared
//     as leftAmount x rightTrucks against rightAmount x leftTrucks with exact 128-bit products, no
//     division. A plan with no truck has fill 0. When either amount is out of range this step is
//     a tie.
//  3. records: lexicographically smaller wins.
//  4. membership: lexicographically smaller wins.
// An exact tie in step 2 falls through to step 3, where M5's long double fill could break it
// differently per compiler.
bool betterPlan(const LaneDateRequest& request, const LaneDatePlan& left, const LaneDatePlan& right);

// The better of the plan with filler and the plan with required units only, by betterPlan.
LaneDatePlan chooseLaneDatePlan(const LaneDateRequest& request);

}  // namespace ob::m6
