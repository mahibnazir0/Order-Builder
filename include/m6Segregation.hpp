#pragma once
// ============================================================================
// m6Segregation.hpp - MOD-62: which goods may share a truck (ALLOC-06).
//
// Separate buildings never mix. A do-not-mix pair never mixes, in either order. Two groups on the
// same site in different buildings may share one truck per lane-date only with a supported
// site/building mapping; without it they do not mix (W_SAME_SITE_MAPPING_ABSENT). M5's 50%
// building rounding for slot targets is kept through its own function.
// ============================================================================

#include "m5Allocation.hpp"

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ob::m6 {

struct SegregationGroup {
    std::string groupId;   // planner and origin, as M5 forms groups
    std::string building;  // trusted building ID
    std::string site;
};

struct SegregationRules {
    std::set<std::pair<std::string, std::string>> doNotMix;  // group pairs, either order
    bool sameSiteMappingSupported = false;
};

enum class MixVerdict { Allowed, SeparateBuildings, DoNotMix, SameSiteNeedsMapping, SameSiteMixedTruckUsed };

// Whether `added` may join a truck already carrying `onTruck`. `mixedTrucksSoFar` counts the
// lane-date's trucks already mixing same-site buildings.
MixVerdict canShareTruck(const SegregationGroup& added, const std::vector<SegregationGroup>& onTruck, const SegregationRules& rules,
                         std::size_t mixedTrucksSoFar, bool truckAlreadyMixed);

// M5's building rounding, unchanged (the accepted rule rounds at 50). `percent` is a whole
// percentage, so no floating-point value is passed in from M6.
std::map<ob::m5::GroupId, std::size_t> buildingSlotTargets(const std::vector<ob::m5::BuildingEstimate>& estimates, std::size_t reserved,
                                                           int percent);

}  // namespace ob::m6
