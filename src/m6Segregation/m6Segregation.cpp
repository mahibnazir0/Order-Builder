#include "m6Segregation.hpp"

#include <algorithm>
#include <cstdint>
#include <tuple>

using namespace std;

namespace ob::m6 {

MixVerdict canShareTruck(const SegregationGroup& added, const vector<SegregationGroup>& onTruck, const SegregationRules& rules,
                         size_t mixedTrucksSoFar, bool truckAlreadyMixed) {
    bool needsSameSiteMix = false;
    for (const SegregationGroup& other : onTruck) {
        if (other.groupId == added.groupId) continue;
        if (rules.doNotMix.count({added.groupId, other.groupId}) > 0 || rules.doNotMix.count({other.groupId, added.groupId}) > 0) {
            return MixVerdict::DoNotMix;
        }
        if (other.building == added.building) continue;
        if (other.site != added.site || other.site.empty()) return MixVerdict::SeparateBuildings;
        needsSameSiteMix = true;
    }
    if (!needsSameSiteMix) return MixVerdict::Allowed;
    if (!rules.sameSiteMappingSupported) return MixVerdict::SameSiteNeedsMapping;
    if (!truckAlreadyMixed && mixedTrucksSoFar >= 1) return MixVerdict::SameSiteMixedTruckUsed;
    return MixVerdict::Allowed;
}

map<ob::m5::GroupId, size_t> buildingSlotTargets(const vector<BuildingEstimateHundredths>& estimates, size_t reserved, int percent) {
    struct Rounded {
        const BuildingEstimateHundredths* estimate;
        size_t target;
        int64_t fraction;  // hundredths past the whole truck
    };
    const int64_t reservedHundredths = static_cast<int64_t>(min<size_t>(reserved, static_cast<size_t>(INT64_MAX / 100))) * 100;
    vector<Rounded> rounded;
    rounded.reserve(estimates.size());
    size_t total = 0;
    for (const BuildingEstimateHundredths& estimate : estimates) {
        const int64_t bounded = max<int64_t>(0, min(estimate.truckHundredths, reservedHundredths));
        const int64_t fraction = bounded % 100;
        const size_t target = static_cast<size_t>(bounded / 100) + (fraction > 0 && fraction >= percent ? 1u : 0u);
        rounded.push_back({&estimate, target, fraction});
        total += target;
    }
    vector<size_t> order(rounded.size());
    for (size_t index = 0; index < order.size(); ++index) order[index] = index;
    sort(order.begin(), order.end(), [&](size_t left, size_t right) {
        const Rounded& a = rounded[left];
        const Rounded& b = rounded[right];
        return tie(a.estimate->urgencyRank, a.fraction, a.estimate->group) < tie(b.estimate->urgencyRank, b.fraction, b.estimate->group);
    });
    while (total > reserved) {
        const auto yielding = find_if(order.rbegin(), order.rend(), [&](size_t index) { return rounded[index].target > 0; });
        if (yielding == order.rend()) break;
        --rounded[*yielding].target;
        --total;
    }
    while (total < reserved) {
        const auto gaining = find_if(order.begin(), order.end(), [&](size_t index) {
            return rounded[index].target > 0 && rounded[index].estimate->truckHundredths > 0;
        });
        if (gaining == order.end()) break;
        ++rounded[*gaining].target;
        ++total;
    }
    map<ob::m5::GroupId, size_t> targets;
    for (const Rounded& entry : rounded) targets[entry.estimate->group] = entry.target;
    return targets;
}

}  // namespace ob::m6
