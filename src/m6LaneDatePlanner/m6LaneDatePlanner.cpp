#include "m6LaneDatePlanner.hpp"

#include "m6Boundary.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <utility>

using namespace std;

namespace ob::m6 {

namespace {

enum class Refusal { None, ProvenNoFit, Rule, Undecided };

bool isRequired(const PlanUnit& unit) {
    return !unit.unit.constituents.empty() && unit.unit.constituents.front().serviceClass == ServiceClass::MustGo;
}

vector<FloorItem> floorItemsOf(const LaneDateRequest& request, const vector<size_t>& indices) {
    vector<FloorItem> items;
    for (const size_t index : indices) {
        const PlanUnit& unit = request.units[index];
        items.push_back({unit.unit.huId, unit.unit.footprintLength, unit.unit.footprintWidth, unit.rotationAllowed,
                         unit.unit.cargoForm != CargoForm::NeedsMapping});
    }
    return items;
}

struct TruckState {
    vector<size_t> units;
    vector<SegregationGroup> groups;
    int64_t gross = 0;
    int64_t unitLoads = 0;
    bool mixed = false;
    FloorResult floor;
};

class Planner {
public:
    Planner(const LaneDateRequest& request, bool withFiller) : request_(request), withFiller_(withFiller) {}

    LaneDatePlan run() {
        vector<bool> placed(request_.units.size(), false);
        for (const PlannedSlot& slot : request_.slots) {
            TruckState truck;
            vector<Refusal> lastRefusal(request_.units.size(), Refusal::None);
            for (const bool requiredPass : {true, false}) {
                if (!requiredPass && !withFiller_) break;
                for (size_t index = 0; index < request_.units.size(); ++index) {
                    if (placed[index] || isRequired(request_.units[index]) != requiredPass) continue;
                    lastRefusal[index] = tryAdd(slot, truck, index);
                    if (lastRefusal[index] == Refusal::None) placed[index] = true;
                }
            }
            if (truck.units.empty()) {
                ruleBlockedBuildings_.clear();
                continue;
            }
            if (truck.mixed) ++mixedTrucks_;
            plan_.trucks.push_back(PlannedTruck{slot, truck.units, Hundredths(truck.gross), truck.unitLoads, truck.floor,
                                                fullnessOf(placed, lastRefusal)});
            raiseFullnessMessage(plan_.trucks.back());
            ruleBlockedBuildings_.clear();
        }
        set<string> atLimitSources;
        for (size_t index = 0; index < request_.units.size(); ++index) {
            if (placed[index]) continue;
            plan_.unplaced.push_back(index);
            if (heightAtLimit_.count(index) > 0) {
                for (const Constituent& part : request_.units[index].unit.constituents) atLimitSources.insert(part.sourceRowId);
            }
        }
        if (!atLimitSources.empty()) {
            plan_.messages.push_back(Message{MessageCode::E_HEIGHT_AT_LIMIT_UNRESOLVED, request_.laneId, request_.departure,
                                             {atLimitSources.begin(), atLimitSources.end()}, {}});
        }
        if (timeLimitHit_) plan_.messages.push_back(Message{MessageCode::W_TIME_LIMIT_HIT, request_.laneId, request_.departure, {}, {}});
        return std::move(plan_);
    }

private:
    Refusal tryAdd(const PlannedSlot& slot, TruckState& truck, size_t index) {
        const PlanUnit& unit = request_.units[index];
        const optional<int64_t> gross = checkedAdd(truck.gross, unit.unit.gross.count());
        if (!gross || !fitsWithin(Hundredths(*gross), slot.profile.payload)) return Refusal::ProvenNoFit;
        const optional<int64_t> unitLoads = checkedAdd(truck.unitLoads, unit.unitLoadHundredths);
        if (!unitLoads || (slot.profile.unitLoadCapHundredths && !fitsWithin(Hundredths(*unitLoads), Hundredths(*slot.profile.unitLoadCapHundredths)))) {
            return Refusal::ProvenNoFit;
        }
        const MixVerdict mix = canShareTruck(unit.group, truck.groups, request_.segregation, mixedTrucks_, truck.mixed);
        if (mix != MixVerdict::Allowed) {
            ruleBlockedBuildings_.insert(unit.group.building);
            for (const SegregationGroup& group : truck.groups) ruleBlockedBuildings_.insert(group.building);
            return Refusal::Rule;
        }
        if (unit.unit.cargoForm == CargoForm::NeedsMapping) return Refusal::Undecided;
        if (!strictlyBelow(unit.unit.height, slot.profile.insideHeight)) {
            if (unit.unit.height == slot.profile.insideHeight) heightAtLimit_.insert(index);
            return Refusal::ProvenNoFit;
        }

        vector<size_t> trial = truck.units;
        trial.push_back(index);
        const Parsed<FloorResult> floor =
            checkFloor(floorItemsOf(request_, trial), slot.profile.usableLength, slot.profile.usableWidth, request_.floor);
        if (!floor.ok()) return Refusal::Undecided;
        timeLimitHit_ = timeLimitHit_ || !floor.value->replayComparable;
        if (floor.value->verdict == FloorVerdict::DoesNotFit) return Refusal::ProvenNoFit;
        if (floor.value->verdict != FloorVerdict::Fits) return Refusal::Undecided;

        bool newGroup = true;
        for (const SegregationGroup& group : truck.groups) newGroup = newGroup && group.groupId != unit.group.groupId;
        if (newGroup) {
            for (const SegregationGroup& group : truck.groups) truck.mixed = truck.mixed || group.building != unit.group.building;
            truck.groups.push_back(unit.group);
        }
        truck.units = std::move(trial);
        truck.gross = *gross;
        truck.unitLoads = *unitLoads;
        truck.floor = *floor.value;
        return Refusal::None;
    }

    // Judged over the units this truck's slot could have taken (filler only when filler is planned).
    FullnessLabel fullnessOf(const vector<bool>& placed, const vector<Refusal>& lastRefusal) const {
        bool anyEligibleLeft = false;
        bool anyRuleLimited = false;
        bool anyUndecided = false;
        for (size_t index = 0; index < request_.units.size(); ++index) {
            if (placed[index] || (!withFiller_ && !isRequired(request_.units[index]))) continue;
            switch (lastRefusal[index]) {
                case Refusal::Rule: anyRuleLimited = true; break;
                case Refusal::Undecided: anyEligibleLeft = anyUndecided = true; break;
                case Refusal::ProvenNoFit: anyEligibleLeft = true; break;
                case Refusal::None: break;
            }
        }
        if (anyUndecided) return FullnessLabel::FitCheckIncomplete;
        if (anyEligibleLeft) return FullnessLabel::Full;
        return anyRuleLimited ? FullnessLabel::RuleLimited : FullnessLabel::NotFullNoGoodsLeft;
    }

    void raiseFullnessMessage(const PlannedTruck& truck) {
        const auto raise = [&](MessageCode code) {
            map<string, string> evidence{{"slot_id", truck.slot.slot.slotId}};
            if (code == MessageCode::W_SEGREGATION) {
                string buildings;
                for (const string& building : ruleBlockedBuildings_) buildings += (buildings.empty() ? "" : ",") + building;
                evidence["buildings"] = buildings;
            }
            plan_.messages.push_back(Message{code, request_.laneId, request_.departure, {}, std::move(evidence)});
        };
        switch (truck.fullness) {
            case FullnessLabel::NotFullNoGoodsLeft: raise(MessageCode::W_NOT_FULL_NO_GOODS_LEFT); break;
            case FullnessLabel::RuleLimited: raise(MessageCode::W_SEGREGATION); break;
            case FullnessLabel::FitCheckIncomplete: raise(MessageCode::W_GEOMETRY_UNDECIDED); break;
            case FullnessLabel::Full: break;
        }
    }

    const LaneDateRequest& request_;
    bool withFiller_;
    size_t mixedTrucks_ = 0;
    bool timeLimitHit_ = false;
    set<size_t> heightAtLimit_;
    set<string> ruleBlockedBuildings_;  // buildings kept apart on the current truck
    LaneDatePlan plan_;
};

}  // namespace

LaneDatePlan planLaneDate(const LaneDateRequest& request) { return Planner(request, true).run(); }

PlanChoiceKey planKey(const LaneDateRequest& request, const LaneDatePlan& plan) {
    PlanChoiceKey key;
    key.shippedByClass = {0, 0};
    key.loadedTrucks = static_cast<int64_t>(plan.trucks.size());
    const auto addTo = [](int64_t& total, bool& inRange, optional<int64_t> amount) {
        const optional<int64_t> sum = amount ? checkedAdd(total, *amount) : nullopt;
        if (sum) total = *sum;
        inRange = inRange && sum.has_value();
    };
    for (const PlannedTruck& truck : plan.trucks) {
        vector<string> members;
        for (const size_t index : truck.unitIndices) {
            const PlanUnit& unit = request.units[index];
            key.shippedByClass[isRequired(unit) ? 0 : 1] += unit.unitLoadHundredths * 10;
            addTo(key.shippedWeightHundredths, key.weightInRange, unit.unit.gross.count());
            const optional<int64_t> area = checkedMultiply(unit.unit.footprintLength.count(), unit.unit.footprintWidth.count());
            addTo(key.shippedCube, key.cubeInRange, area ? checkedMultiply(*area, unit.unit.height.count()) : nullopt);
            for (const Constituent& part : unit.unit.constituents) key.records.emplace_back(part.sourceRowId, unit.unit.huId);
            members.push_back(unit.unit.huId);
        }
        sort(members.begin(), members.end());
        key.membership.push_back(std::move(members));
    }
    sort(key.records.begin(), key.records.end());
    sort(key.membership.begin(), key.membership.end());
    return key;
}

namespace {

// a x b for non-negative a and b, exactly, as (high, low) 64-bit halves.
pair<uint64_t, uint64_t> wideProduct(int64_t left, int64_t right) {
    const uint64_t a = static_cast<uint64_t>(left), b = static_cast<uint64_t>(right);
    const uint64_t lowMask = 0xFFFFFFFFu;
    const uint64_t lowLow = (a & lowMask) * (b & lowMask);
    const uint64_t lowHigh = (a & lowMask) * (b >> 32);
    const uint64_t highLow = (a >> 32) * (b & lowMask);
    const uint64_t highHigh = (a >> 32) * (b >> 32);
    const uint64_t middle = (lowLow >> 32) + (lowHigh & lowMask) + (highLow & lowMask);
    return {highHigh + (lowHigh >> 32) + (highLow >> 32) + (middle >> 32), (middle << 32) | (lowLow & lowMask)};
}

}  // namespace

bool betterPlan(const LaneDateRequest& request, const LaneDatePlan& left, const LaneDatePlan& right) {
    const PlanChoiceKey a = planKey(request, left);
    const PlanChoiceKey b = planKey(request, right);
    if (a.shippedByClass != b.shippedByClass) return a.shippedByClass > b.shippedByClass;
    const bool byWeight = request.binding == BindingMeasure::Weight;
    const bool inRange = byWeight ? a.weightInRange && b.weightInRange : a.cubeInRange && b.cubeInRange;
    if (inRange) {
        const int64_t amountA = a.loadedTrucks == 0 ? 0 : (byWeight ? a.shippedWeightHundredths : a.shippedCube);
        const int64_t amountB = b.loadedTrucks == 0 ? 0 : (byWeight ? b.shippedWeightHundredths : b.shippedCube);
        // fill A > fill B  <=>  amountA x trucksB > amountB x trucksA; a plan with no truck has fill 0.
        const pair<uint64_t, uint64_t> fillA = wideProduct(amountA, b.loadedTrucks == 0 ? 1 : b.loadedTrucks);
        const pair<uint64_t, uint64_t> fillB = wideProduct(amountB, a.loadedTrucks == 0 ? 1 : a.loadedTrucks);
        if (fillA != fillB) return fillA > fillB;
    }
    if (a.records != b.records) return a.records < b.records;
    return a.membership < b.membership;
}

LaneDatePlan chooseLaneDatePlan(const LaneDateRequest& request) {
    LaneDatePlan withFiller = Planner(request, true).run();
    LaneDatePlan requiredOnly = Planner(request, false).run();
    return betterPlan(request, requiredOnly, withFiller) ? std::move(requiredOnly) : std::move(withFiller);
}

}  // namespace ob::m6
