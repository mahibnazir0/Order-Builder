#pragma once
// ============================================================================
// m6LaneDatePlanner.hpp - MOD-63: plan one lane-date into its fixed slots (ALLOC-02, 03, 05, 07, 08).
//
// Each slot is filled with the required units first, then eligible filler, in canonical order.
// A unit joins a truck only when payload, the unit-load cap, segregation and the floor check all
// pass; the floor must return Fits with a validated witness, so every truck holds only a checked
// set. Candidate plans are ranked by M5's comparator, unchanged (urgency classes, then fill on the
// binding measure, then canonical records). No truck is made beyond the slots.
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

// M5's allocation key for a plan: shipped thousandths of a unit load per class (required, then
// filler), loaded trucks, weight and cube, and the canonical records.
ob::m5::AllocationKey planKey(const LaneDateRequest& request, const LaneDatePlan& plan);

// True when M5's comparator ranks `left` strictly better than `right`.
bool betterPlan(const LaneDateRequest& request, const LaneDatePlan& left, const LaneDatePlan& right);

// The better of the plan with filler and the plan with required units only, by betterPlan.
LaneDatePlan chooseLaneDatePlan(const LaneDateRequest& request);

}  // namespace ob::m6
