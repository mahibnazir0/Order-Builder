#include "m6LayoutValidator.hpp"

#include "m6Boundary.hpp"

#include <algorithm>
#include <map>
#include <optional>

using namespace std;

namespace ob::m6 {

namespace {

WitnessVerdict rejected(WitnessFault fault, vector<string> unitIds, size_t pairChecks = 0) {
    return WitnessVerdict{false, fault, std::move(unitIds), pairChecks};
}

}  // namespace

WitnessVerdict validateWitness(const ValidatorRequest& request, const vector<Placement>& witness) {
    if (witness.size() != request.items.size()) return rejected(WitnessFault::CountMismatch, {});

    map<string, const ValidatorItem*> expected;
    for (const ValidatorItem& item : request.items) {
        if (!expected.emplace(item.unitId, &item).second) return rejected(WitnessFault::DuplicateUnit, {item.unitId});
    }
    map<string, size_t> placedCount;
    for (const Placement& placement : witness) {
        if (++placedCount[placement.unitId] > 1) return rejected(WitnessFault::DuplicateUnit, {placement.unitId});
        if (expected.count(placement.unitId) == 0) return rejected(WitnessFault::UnexpectedUnit, {placement.unitId});
    }
    for (const auto& [unitId, item] : expected) {
        if (placedCount.count(unitId) == 0) return rejected(WitnessFault::MissingUnit, {unitId});
    }

    vector<Hundredths> xEnd;
    vector<Hundredths> yEnd;
    xEnd.reserve(witness.size());
    yEnd.reserve(witness.size());
    for (const Placement& placement : witness) {
        const ValidatorItem& item = *expected.at(placement.unitId);
        if (placement.rotated && !item.rotationAllowed) return rejected(WitnessFault::RotationNotAllowed, {item.unitId});
        const Hundredths wantX = placement.rotated ? item.width : item.length;
        const Hundredths wantY = placement.rotated ? item.length : item.width;
        if (placement.xExtent != wantX || placement.yExtent != wantY || wantX.count() <= 0 || wantY.count() <= 0) {
            return rejected(WitnessFault::WrongRectangle, {item.unitId});
        }
        if (placement.x.count() < 0 || placement.y.count() < 0) {
            return rejected(WitnessFault::NegativeCoordinate, {item.unitId});
        }
        const optional<Hundredths> right = checkedSum(placement.x, placement.xExtent);
        const optional<Hundredths> top = checkedSum(placement.y, placement.yExtent);
        if (!right || !top) return rejected(WitnessFault::ExtentOverflow, {item.unitId});
        if (!fitsWithin(*right, request.floorLength) || !fitsWithin(*top, request.floorWidth)) {
            return rejected(WitnessFault::OutsideFloor, {item.unitId});
        }
        xEnd.push_back(*right);
        yEnd.push_back(*top);
    }

    size_t pairChecks = 0;
    for (size_t first = 0; first < witness.size(); ++first) {
        for (size_t second = first + 1; second < witness.size(); ++second) {
            ++pairChecks;
            const Placement& a = witness[first];
            const Placement& b = witness[second];
            const bool overlap = a.x < xEnd[second] && b.x < xEnd[first] && a.y < yEnd[second] && b.y < yEnd[first];
            if (overlap) return rejected(WitnessFault::Overlap, {a.unitId, b.unitId}, pairChecks);
        }
    }
    return WitnessVerdict{true, WitnessFault::None, {}, pairChecks};
}

}  // namespace ob::m6
