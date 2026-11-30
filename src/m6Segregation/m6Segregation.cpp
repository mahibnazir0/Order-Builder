#include "m6Segregation.hpp"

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

map<ob::m5::GroupId, size_t> buildingSlotTargets(const vector<ob::m5::BuildingEstimate>& estimates, size_t reserved, double percent) {
    return ob::m5::buildingTruckTargets(estimates, reserved, percent);
}

}  // namespace ob::m6
