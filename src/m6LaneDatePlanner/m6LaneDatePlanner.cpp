#include "m6LaneDatePlanner.hpp"

#include "m6Boundary.hpp"

#include <algorithm>
#include <map>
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
        for (size_t index = 0; index < request_.units.size(); ++index) {
            if (!placed[index]) plan_.unplaced.push_back(index);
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
    set<string> ruleBlockedBuildings_;  // buildings kept apart on the current truck
    LaneDatePlan plan_;
};

}  // namespace

LaneDatePlan planLaneDate(const LaneDateRequest& request) { return Planner(request, true).run(); }

ob::m5::AllocationKey planKey(const LaneDateRequest& request, const LaneDatePlan& plan) {
    ob::m5::AllocationKey key;
    key.shippedByClass = {0, 0};
    key.loadedTrucks = static_cast<long long>(plan.trucks.size());
    for (const PlannedTruck& truck : plan.trucks) {
        vector<string> members;
        for (const size_t index : truck.unitIndices) {
            const PlanUnit& unit = request.units[index];
            key.shippedByClass[isRequired(unit) ? 0 : 1] += unit.unitLoadHundredths * 10;
            key.shippedWeightLb += static_cast<long double>(unit.unit.gross.count()) / 100.0L;
            key.shippedCubeCubicIn += static_cast<long double>(unit.unit.footprintLength.count()) * unit.unit.footprintWidth.count() *
                                      unit.unit.height.count() / 1000000.0L;
            for (const Constituent& part : unit.unit.constituents) key.records.emplace_back(part.sourceRowId, unit.unit.huId);
            members.push_back(unit.unit.huId);
        }
        sort(members.begin(), members.end());
        if (key.membership.empty()) key.membership.emplace_back();
        key.membership.front().push_back(std::move(members));
    }
    sort(key.records.begin(), key.records.end());
    if (!key.membership.empty()) sort(key.membership.front().begin(), key.membership.front().end());
    return key;
}

bool betterPlan(const LaneDateRequest& request, const LaneDatePlan& left, const LaneDatePlan& right) {
    ob::m5::TieOrder ties;
    ties.bindingLimit = request.binding == BindingMeasure::Weight ? ob::m5::TieOrder::BindingLimit::Weight
                                                                  : ob::m5::TieOrder::BindingLimit::Cube;
    const auto comparator = ob::m5::makeComparator(ob::m5::ComparatorKind::M4Urgency, ties);
    return comparator->better(planKey(request, left), planKey(request, right));
}

LaneDatePlan chooseLaneDatePlan(const LaneDateRequest& request) {
    LaneDatePlan withFiller = Planner(request, true).run();
    LaneDatePlan requiredOnly = Planner(request, false).run();
    return betterPlan(request, requiredOnly, withFiller) ? std::move(requiredOnly) : std::move(withFiller);
}

}  // namespace ob::m6
