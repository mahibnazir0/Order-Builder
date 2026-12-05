// MOD-60 to MOD-64 and MOD-71: service class, filler, segregation, the lane-date planner, the run
// orchestrator and invalidation, on UFX-7D and small synthetic lane-dates.
#include "doctest.h"
#include <random>
#include <limits>
#include "m6Filler.hpp"
#include "m6Fixtures.hpp"
#include "m6GoldenReference.hpp"
#include "m6Invalidation.hpp"
#include "m6LaneDatePlanner.hpp"
#include "m6RunOrchestrator.hpp"
#include "m6Segregation.hpp"
#include "m6ServiceClass.hpp"
#include "m6Stacks.hpp"
#include "m6T3Projection.hpp"
#include "json.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

using namespace std;
using namespace ob::m6;
using m6Fixtures::cases;

namespace {

const CalendarDate friday = m6Fixtures::day7D;
CalendarDate plusDays(int days) { return addDays(friday, days); }

RunResult runOf(const RunInputs& inputs, const RunConfig& config = m6Fixtures::config7D()) {
    Parsed<RunResult> result = runPlan(inputs, config);
    REQUIRE_MESSAGE(result.ok(), (result.error ? result.error->reason : ""));
    return std::move(*result.value);
}

const LaneDateOutcome* outcomeOf(const RunResult& result, const string& lane, int dayOffset) {
    for (const LaneDateOutcome& outcome : result.laneDates) {
        if (outcome.laneDate.first == lane && outcome.laneDate.second == plusDays(dayOffset)) return &outcome;
    }
    return nullptr;
}

// Unit loads per source on one candidate, at 10 CS each.
map<string, long long> unitLoadsBySource(const RunResult& result, const CandidateKey& key) {
    map<string, long long> loads;
    for (const HandlingUnitRecord& unit : result.store.find(key)->content().handlingUnits) {
        for (const Constituent& part : unit.constituents) loads[part.sourceRowId] += part.quantity.digits() / 10;
    }
    return loads;
}

map<string, long long> loadsOn(const RunResult& result, const string& lane, int dayOffset) {
    const LaneDateOutcome* outcome = outcomeOf(result, lane, dayOffset);
    REQUIRE(outcome != nullptr);
    REQUIRE(outcome->candidates.size() == 1);
    return unitLoadsBySource(result, outcome->candidates.front());
}

const NotHeld* notHeldOf(const RunResult& result, const string& sourceRowId) {
    for (const NotHeld& entry : result.notHeld) {
        if (entry.sourceRowId == sourceRowId) return &entry;
    }
    return nullptr;
}

size_t countOf(const vector<Message>& messages, MessageCode code) {
    return static_cast<size_t>(count_if(messages.begin(), messages.end(), [&](const Message& message) { return message.code == code; }));
}

// Everything a run decided, as text, for comparing runs.
string summaryOf(const RunResult& result) {
    ostringstream text;
    for (const LaneDateOutcome& outcome : result.laneDates) {
        text << outcome.laneDate.first << ' ' << isoText(outcome.laneDate.second) << ':';
        for (const CandidateKey& key : outcome.candidates) {
            text << ' ' << key.candidateId << '/' << key.revision;
            for (const HandlingUnitRecord& unit : result.store.find(key)->content().handlingUnits) text << ' ' << unit.huId;
        }
        text << '\n';
    }
    for (const auto& [key, entry] : result.ledger.entries()) text << key.sourceRowId << ' ' << entry.unheld.canonicalText() << '\n';
    for (const Message& message : result.messages) text << codeSpec(message.code).name << ' ' << message.lane << '\n';
    return text.str();
}

// One lane-date with identical 48 x 40 units, on the UFX-7D truck unless a profile is given.
PlanUnit unitOf(const string& id, ServiceClass serviceClass, int64_t gross = 21000, const string& group = "G1",
                const string& building = "B1", int64_t length = 4800, int64_t width = 4000) {
    HandlingUnitRecord unit{id, CargoForm::WholeUnitLoad,
                            {{id + "-src", "CS", cases("10"), friday, serviceClass == ServiceClass::MustGo ? friday : plusDays(3), serviceClass,
                              serviceClass == ServiceClass::MustGo ? HoldReason::Due : HoldReason::EarlyFiller}},
                            Hundredths(length), Hundredths(width), Hundredths(5000), Hundredths(gross), Hundredths(1000), 1};
    return PlanUnit{unit, {group, building, "SITE-1"}, false, 100};
}

LaneDateRequest requestOf(vector<PlanUnit> units, size_t slots = 1, const TrailerProfile& profile = m6Fixtures::profile7D()) {
    LaneDateRequest request{"L1", friday, {}, BindingMeasure::Cube, std::move(units), {}, {}};
    for (size_t index = 0; index < slots; ++index) {
        PlannedSlot slot = m6Fixtures::slot7D("L1", 0);
        slot.slot.position = static_cast<int64_t>(index);
        slot.slot.slotId += "-" + to_string(index);
        slot.profile = profile;
        request.slots.push_back(slot);
    }
    return request;
}

vector<PlanUnit> unitsOf(const string& prefix, size_t count, ServiceClass serviceClass, int64_t gross = 21000, const string& group = "G1",
                         const string& building = "B1") {
    vector<PlanUnit> units;
    for (size_t index = 0; index < count; ++index) {
        units.push_back(unitOf(prefix + (index < 10 ? "0" : "") + to_string(index), serviceClass, gross, group, building));
    }
    return units;
}

// One slot of `capUnitLoads` unit loads on the UFX-7D truck, on `lane` at D + `dayOffset`.
PlannedSlot cappedSlot(const string& lane, int dayOffset, int64_t capUnitLoads, int64_t position = 0) {
    PlannedSlot slot = m6Fixtures::slot7D(lane, dayOffset);
    slot.slot.position = position;
    slot.slot.slotId += "-" + to_string(position);
    slot.profile.unitLoadCapHundredths = capUnitLoads * 100;
    slot.capabilityFingerprint = capabilityFingerprint(slot.profile);
    return slot;
}

PlanSource sourceOf(const string& id, const string& lane, const char* casesText, int availableOffset, int dueOffset,
                    const string& building = "B1") {
    return PlanSource{id, lane, "CS", cases(casesText), plusDays(availableOffset), plusDays(dueOffset), m6Fixtures::model7D(),
                      {"G-" + building, building, "SITE-" + building}, false, {}};
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-60-01: A-001 due Friday is required for Friday") { CHECK(serviceClassFor(friday, friday) == ServiceClass::MustGo); }

TEST_CASE("UT-60-02: F-002 due Monday can only be filler on Friday") { CHECK(serviceClassFor(plusDays(3), friday) == ServiceClass::CanGo); }

TEST_CASE("UT-60-03: F-002 is required on its own due Monday") { CHECK(serviceClassFor(plusDays(3), plusDays(3)) == ServiceClass::MustGo); }

TEST_CASE("UT-60-04: filler removed from Friday goes back to the ledger and is required on Monday") {
    RunResult result = runOf(m6Fixtures::ordinary7D());
    const CandidateKey fridayL1 = outcomeOf(result, "L1", 0)->candidates.front();
    REQUIRE(result.ledger.entry({"F-002", "CS"})->unheld == cases("40"));
    invalidate(result.store, result.ledger, fridayL1, "repair");
    CHECK(result.ledger.entry({"F-002", "CS"})->unheld == cases("60"));
    CHECK(serviceClassFor(plusDays(3), plusDays(3)) == ServiceClass::MustGo);

    // Replan Monday from the ledger after the release: F-002's unheld quantity, on the UFX-7D Monday
    // L1 slot. Every F-002 unit is now MUST_GO for its own due date and all 60 CS are held.
    RunInputs monday = m6Fixtures::ordinary7D();
    monday.sources.erase(remove_if(monday.sources.begin(), monday.sources.end(), [](const PlanSource& source) { return source.sourceRowId != "F-002"; }),
                         monday.sources.end());
    REQUIRE(monday.sources.size() == 1);
    monday.sources[0].opening = result.ledger.entry({"F-002", "CS"})->unheld;
    monday.slots = {m6Fixtures::slot7D("L1", 3)};
    const RunResult replanned = runOf(monday);
    const LaneDateOutcome* mondayL1 = outcomeOf(replanned, "L1", 3);
    REQUIRE(mondayL1 != nullptr);
    REQUIRE(mondayL1->candidates.size() == 1);
    const vector<HandlingUnitRecord>& units = replanned.store.find(mondayL1->candidates.front())->content().handlingUnits;
    CHECK(units.size() == 6);
    for (const HandlingUnitRecord& unit : units) {
        CHECK(unit.constituents.front().sourceRowId == "F-002");
        CHECK(unit.constituents.front().serviceClass == ServiceClass::MustGo);
        CHECK(unit.constituents.front().reason == HoldReason::Due);
    }
    CHECK(replanned.ledger.entry({"F-002", "CS"})->heldTotal == cases("60"));
    CHECK(replanned.ledger.entry({"F-002", "CS"})->unheld.isZero());
}

TEST_CASE("UT-60-05: a row overdue at the first departure is required on it") {
    CHECK(serviceClassFor(plusDays(-2), friday) == ServiceClass::MustGo);
}

TEST_CASE("UT-60-06: service class from the new feed" * doctest::skip() * doctest::description("SKIP: real feed - Importance to service class mapping needs the real file (A1); Status decided in UT-11-13")) {
    FAIL("blocked by A1 - Importance/Status mapping not approved");
}

TEST_CASE("UT-61-01: F-002 is eligible filler on Friday, recorded with its Monday due date and EARLY_FILLER") {
    CHECK(fillerVerdict({"L1", friday, plusDays(3), true, true}, "L1", friday, 10) == FillerVerdict::Eligible);
    const RunResult result = runOf(m6Fixtures::holiday7D());
    const CandidateKey key = outcomeOf(result, "L1", 0)->candidates.front();
    size_t filler = 0;
    for (const HandlingUnitRecord& unit : result.store.find(key)->content().handlingUnits) {
        const Constituent& part = unit.constituents.front();
        if (part.sourceRowId != "F-002") continue;
        ++filler;
        CHECK(part.originalDue == plusDays(3));
        CHECK(part.reason == HoldReason::EarlyFiller);
        CHECK(part.serviceClass == ServiceClass::CanGo);
        CHECK(unit.cargoForm == CargoForm::WholeUnitLoad);
    }
    CHECK(filler == 2);
    CHECK(result.store.find(key)->content().departureDate == friday);
}

TEST_CASE("UT-61-02: filler from another lane is not eligible") {
    CHECK(fillerVerdict({"L1", friday, plusDays(3), true, true}, "L2", plusDays(1), 10) == FillerVerdict::WrongLane);
}

TEST_CASE("UT-61-03: G-004, available Tuesday, is not filler on Monday and raises W_FUTURE_UNAVAILABLE") {
    CHECK(fillerVerdict({"L1", plusDays(4), plusDays(5), true, true}, "L1", plusDays(3), 10) == FillerVerdict::NotYetAvailable);
    const RunResult result = runOf(m6Fixtures::holiday7D());
    bool raisedForG = false;
    for (const Message& message : result.messages) {
        raisedForG = raisedForG || (message.code == MessageCode::W_FUTURE_UNAVAILABLE && message.sourceRows == vector<string>{"G-004"});
    }
    CHECK(raisedForG);
}

TEST_CASE("UT-61-04: H-005 is not held, reason not yet available") {
    const RunResult result = runOf(m6Fixtures::holiday7D());
    REQUIRE(notHeldOf(result, "H-005") != nullptr);
    CHECK(notHeldOf(result, "H-005")->reason == "NOT_YET_AVAILABLE");
    CHECK(notHeldOf(result, "H-005")->quantity == cases("30"));
}

TEST_CASE("UT-61-05: due exactly 10 days after the departure is inside a 10-day limit") {
    CHECK(fillerVerdict({"L1", friday, plusDays(10), true, true}, "L1", friday, 10) == FillerVerdict::Eligible);
}

TEST_CASE("UT-61-06: due 11 days after the departure is outside a 10-day limit") {
    CHECK(fillerVerdict({"L1", friday, plusDays(11), true, true}, "L1", friday, 10) == FillerVerdict::OutsidePullForward);
}

TEST_CASE("UT-61-07: filler segregation forbids is not eligible, and the planner raises W_SEGREGATION") {
    CHECK(fillerVerdict({"L1", friday, plusDays(3), false, true}, "L1", friday, 10) == FillerVerdict::Segregation);
    vector<PlanUnit> units = unitsOf("A", 2, ServiceClass::MustGo);
    units.push_back(unitOf("X", ServiceClass::CanGo, 21000, "G2", "B2"));
    const LaneDatePlan plan = planLaneDate(requestOf(units));
    REQUIRE(plan.trucks.size() == 1);
    CHECK(plan.trucks[0].unitIndices.size() == 2);
    CHECK(plan.trucks[0].fullness == FullnessLabel::RuleLimited);
    CHECK(countOf(plan.messages, MessageCode::W_SEGREGATION) == 1);
}

TEST_CASE("UT-61-08: filler with nothing unheld is not eligible") {
    CHECK(fillerVerdict({"L1", friday, plusDays(3), true, false}, "L1", friday, 10) == FillerVerdict::NothingUnheld);
}

TEST_CASE("UT-61-09: required units go first: 8 A, then 2 F, never F before A") {
    const RunResult result = runOf(m6Fixtures::holiday7D());
    const vector<HandlingUnitRecord>& units = result.store.find(outcomeOf(result, "L1", 0)->candidates.front())->content().handlingUnits;
    REQUIRE(units.size() == 10);
    for (size_t index = 0; index < units.size(); ++index) {
        CHECK(units[index].constituents.front().sourceRowId == (index < 8 ? "A-001" : "F-002"));
    }
}

TEST_CASE("UT-61-10: the pull-forward window, not the seven displayed dates, decides filler") {
    CHECK(fillerVerdict({"L1", friday, plusDays(5), true, true}, "L1", friday, 3) == FillerVerdict::OutsidePullForward);
}

TEST_CASE("UT-61-11: in legacy mode availability on the departure date counts, as in M5") {
    CHECK(fillerVerdict({"L1", plusDays(1), plusDays(3), true, true}, "L1", plusDays(1), 10) == FillerVerdict::Eligible);
    CHECK(fillerVerdict({"L1", plusDays(2), plusDays(3), true, true}, "L1", plusDays(1), 10) == FillerVerdict::NotYetAvailable);
}

TEST_CASE("UT-61-11 (feed): available exactly at the cut-off in feed mode" * doctest::skip() *
          doctest::description("SKIP: real feed - AvailableBy time zone and cut-off need the real file (A1); legacy pinned in UT-11-11")) {
    FAIL("real feed - AvailableBy time zone and cut-off need the real file");
}

TEST_CASE("UT-61-12: one run-wide pull-forward window of 10 days applies to every lane") {
    CHECK(RunConfig{}.pullForwardDays == 10);
    RunInputs inputs{{}, {m6Fixtures::slot7D("L1", 0), m6Fixtures::slot7D("L2", 0)}, "synthetic"};
    for (const string lane : {"L1", "L2"}) {
        inputs.sources.push_back(sourceOf(lane + "-A", lane, "80", 0, 0));
        inputs.sources.push_back(sourceOf(lane + "-D10", lane, "10", 0, 10));
        inputs.sources.push_back(sourceOf(lane + "-D11", lane, "10", 0, 11));
    }
    const RunResult result = runOf(inputs);
    for (const string lane : {"L1", "L2"}) {
        const map<string, long long> loads = loadsOn(result, lane, 0);
        CHECK(loads.count(lane + "-D10") == 1);
        CHECK(loads.count(lane + "-D11") == 0);
    }
}

TEST_CASE("UT-62-01: separate buildings never share a truck") {
    CHECK(canShareTruck({"G2", "B2", "SITE-2"}, {{"G1", "B1", "SITE-1"}}, {}, 0, false) == MixVerdict::SeparateBuildings);
    vector<PlanUnit> units = unitsOf("A", 2, ServiceClass::MustGo);
    units.push_back(unitOf("Z", ServiceClass::MustGo, 21000, "G2", "B2"));
    units.back().group.site = "SITE-2";
    const LaneDatePlan plan = planLaneDate(requestOf(units, 2));
    REQUIRE(plan.trucks.size() == 2);
    CHECK(plan.trucks[0].unitIndices.size() == 2);
    CHECK(plan.trucks[1].unitIndices == vector<size_t>{2});
    bool named = false;
    for (const Message& message : plan.messages) {
        if (message.code == MessageCode::W_SEGREGATION) named = named || message.evidence.at("buildings") == "B1,B2";
    }
    CHECK(named);
}

TEST_CASE("UT-62-02: a do-not-mix pair never shares a truck") {
    SegregationRules rules;
    rules.doNotMix.insert({"S20|2027", "S21|2027"});
    CHECK(canShareTruck({"S21|2027", "B1", "SITE-1"}, {{"S20|2027", "B1", "SITE-1"}}, rules, 0, false) == MixVerdict::DoNotMix);
}

TEST_CASE("UT-62-07: proposed cargo-pair do-not-mix symmetry" * doctest::skip() *
          doctest::description("SKIP: blocked by A1 - no cargo-pair input or contract established")) {
    FAIL("blocked by A1 - no cargo-pair input or contract established");
}

TEST_CASE("UT-62-03: same-site buildings with no mapping are not mixed") {
    CHECK(canShareTruck({"G2", "B2", "SITE-1"}, {{"G1", "B1", "SITE-1"}}, {}, 0, false) == MixVerdict::SameSiteNeedsMapping);
}

TEST_CASE("UT-62-04 UT-62-05: with a mapping, one mixed same-site truck per lane-date and no second") {
    SegregationRules mapped;
    mapped.sameSiteMappingSupported = true;
    CHECK(canShareTruck({"G2", "B2", "SITE-1"}, {{"G1", "B1", "SITE-1"}}, mapped, 0, false) == MixVerdict::Allowed);
    CHECK(canShareTruck({"G2", "B2", "SITE-1"}, {{"G1", "B1", "SITE-1"}}, mapped, 1, false) == MixVerdict::SameSiteMixedTruckUsed);
    CHECK(canShareTruck({"G2", "B2", "SITE-1"}, {{"G1", "B1", "SITE-1"}, {"G2", "B2", "SITE-1"}}, mapped, 1, true) == MixVerdict::Allowed);
}

TEST_CASE("UT-62-06: the 50% building rounding is M5's, with literal targets") {
    // Worked by hand from M5's rule: a building rounds up when its fraction is at least the
    // percentage; over the reservation the least urgent yields, under it the most urgent gains.
    const vector<BuildingEstimateHundredths> estimates = {{"B1", 150, 0}, {"B2", 140, 1}};
    using Targets = map<ob::m5::GroupId, size_t>;
    CHECK(buildingSlotTargets(estimates, 3, 50) == Targets{{"B1", 2}, {"B2", 1}});
    CHECK(buildingSlotTargets(estimates, 2, 50) == Targets{{"B1", 2}, {"B2", 0}});
    CHECK(buildingSlotTargets(estimates, 4, 50) == Targets{{"B1", 3}, {"B2", 1}});
    // M5's own case at 75 (testM5TieRule "Tom item 5"): 17.7 -> 17 and 3.3 -> 3, then the spare
    // reservation goes to the more urgent second building.
    CHECK(buildingSlotTargets({{"first", 1770, 1}, {"second", 330, 0}}, 21, 75) == Targets{{"first", 17}, {"second", 4}});
    static_assert(is_same<decltype(&buildingSlotTargets),
                               Targets (*)(const vector<BuildingEstimateHundredths>&, size_t, int)>::value,
                  "the estimate is integer hundredths of a truck and the percentage a whole number");
}

TEST_CASE("UT-63-01: the comparator ranks every pair of 160 keys as M5's M4-urgency comparator at 29dce40") {
    // comparator.txt holds M5's better() bits for the same keys, whole pounds and cubic inches,
    // which M6 reads as 0.01 lb and (0.01 in)^3; no building groups, as M6 calls it.
    const vector<m6Golden::ComparatorCase> cases = m6Golden::comparatorCases();
    const auto keyOf = [](const m6Golden::ComparatorCase& side) {
        PlanChoiceKey key;
        key.shippedByClass.assign(side.shippedByClass.begin(), side.shippedByClass.end());
        key.loadedTrucks = side.loadedTrucks;
        key.shippedWeightHundredths = side.weightLb * 100;
        key.shippedCube = side.cubeCubicIn * 1000000;
        key.records = side.records;
        key.membership = side.membership;
        return key;
    };
    istringstream golden(m6Golden::fileText("comparator.txt"));
    size_t compared = 0;
    for (string name, bits; golden >> name >> bits; ++compared) {
        CAPTURE(name);
        REQUIRE((name == "cube" || name == "weight"));
        const BindingMeasure binding = name == "weight" ? BindingMeasure::Weight : BindingMeasure::Cube;
        REQUIRE(bits.size() == cases.size() * cases.size() / 4);
        CHECK(m6Golden::comparisonBits(cases, [&](const m6Golden::ComparatorCase& left, const m6Golden::ComparatorCase& right) {
                  return betterKey(binding, keyOf(left), keyOf(right));
              }) == bits);
    }
    CHECK(compared == 2);
}

TEST_CASE("UT-63-02: a plan serving every required unit beats one that adds filler but drops a required unit") {
    vector<PlanUnit> units = unitsOf("A", 3, ServiceClass::MustGo);
    for (PlanUnit& unit : unitsOf("F", 5, ServiceClass::CanGo)) units.push_back(unit);
    const LaneDateRequest request = requestOf(units);
    LaneDatePlan allRequired;
    allRequired.trucks.push_back(PlannedTruck{request.slots[0], {0, 1, 2}, Hundredths(63000), 300, {}, FullnessLabel::Full});
    LaneDatePlan moreFill;
    moreFill.trucks.push_back(PlannedTruck{request.slots[0], {0, 1, 3, 4, 5, 6, 7}, Hundredths(147000), 700, {}, FullnessLabel::Full});
    CHECK(betterPlan(request, allRequired, moreFill));
    CHECK_FALSE(betterPlan(request, moreFill, allRequired));
}

TEST_CASE("UT-63-02: at the planner seam the required-only plan wins when filler would take the mixed truck a required unit needs") {
    // Synthetic lane-date: two 1,000 lb slots, one mixed same-site truck allowed. With filler, F1
    // (building BB) rides the first truck and uses the mixed truck, so required R4 (BA) cannot join
    // R3 (BB) on the second. Without filler, R3 and R4 share the second truck.
    TrailerProfile thousandPounds = m6Fixtures::profile7D();
    thousandPounds.payload = Hundredths(100000);
    const vector<PlanUnit> units = {unitOf("R1", ServiceClass::MustGo, 10000, "GA", "BA"), unitOf("R2", ServiceClass::MustGo, 80000, "GA", "BA"),
                                    unitOf("R3", ServiceClass::MustGo, 50000, "GB", "BB"), unitOf("R4", ServiceClass::MustGo, 50000, "GA", "BA"),
                                    unitOf("F1", ServiceClass::CanGo, 10000, "GB", "BB")};
    LaneDateRequest request = requestOf(units, 2, thousandPounds);
    request.segregation.sameSiteMappingSupported = true;
    const auto idsOf = [&](const PlannedTruck& truck) {
        vector<string> ids;
        for (const size_t index : truck.unitIndices) ids.push_back(units[index].unit.huId);
        return ids;
    };

    const LaneDatePlan withFiller = planLaneDate(request);
    REQUIRE(withFiller.trucks.size() == 2);
    CHECK(idsOf(withFiller.trucks[0]) == vector<string>{"R1", "R2", "F1"});
    CHECK(idsOf(withFiller.trucks[1]) == vector<string>{"R3"});
    CHECK(withFiller.unplaced == vector<size_t>{3});

    const LaneDatePlan chosen = chooseLaneDatePlan(request);
    REQUIRE(chosen.trucks.size() == 2);
    CHECK(idsOf(chosen.trucks[0]) == vector<string>{"R1", "R2"});
    CHECK(idsOf(chosen.trucks[1]) == vector<string>{"R3", "R4"});
    CHECK(chosen.unplaced == vector<size_t>{4});
}

TEST_CASE("UT-63-20 PROPOSED: an exact tie in fill is decided by the canonical records, never by floating-point rounding") {
    // Weight-bound. Plan A: one truck, unit A of 0.03 lb. Plan B: three trucks, units B0, B1, B2 of
    // 0.01, 0.01 and 0.07 lb. Both ship 3 required unit loads and fill exactly 3 hundredths per
    // truck (3 / 1 = 9 / 3), so the records decide and A-src < B0-src. M5's long double fill makes
    // B's 0.09 / 3 the larger on MSVC and on GCC.
    vector<PlanUnit> units = {unitOf("A", ServiceClass::MustGo, 3), unitOf("B0", ServiceClass::MustGo, 1),
                              unitOf("B1", ServiceClass::MustGo, 1), unitOf("B2", ServiceClass::MustGo, 7)};
    units[0].unitLoadHundredths = 300;
    LaneDateRequest request = requestOf(units, 3);
    request.binding = BindingMeasure::Weight;
    LaneDatePlan planA;
    planA.trucks.push_back(PlannedTruck{request.slots[0], {0}, Hundredths(3), 300, {}, FullnessLabel::NotFullNoGoodsLeft});
    LaneDatePlan planB;
    for (size_t index = 1; index <= 3; ++index) {
        planB.trucks.push_back(PlannedTruck{request.slots[index - 1], {index}, units[index].unit.gross, 100, {}, FullnessLabel::NotFullNoGoodsLeft});
    }
    CHECK(betterPlan(request, planA, planB));
    CHECK_FALSE(betterPlan(request, planB, planA));
    CHECK_FALSE(betterPlan(request, planA, planA));
}

TEST_CASE("UT-63-03: on a cube-bound lane a unit over the payload is still refused") {
    vector<PlanUnit> units = unitsOf("A", 2, ServiceClass::MustGo);
    units.push_back(unitOf("HEAVY", ServiceClass::MustGo, 200000));
    const LaneDatePlan plan = planLaneDate(requestOf(units));
    REQUIRE(plan.trucks.size() == 1);
    CHECK(plan.trucks[0].gross <= m6Fixtures::profile7D().payload);
    CHECK(plan.unplaced == vector<size_t>{2});
}

TEST_CASE("UT-63-04: on a weight-bound lane a unit that fails the floor is still refused") {
    vector<PlanUnit> units = unitsOf("A", 2, ServiceClass::MustGo, 1000);
    units.push_back(unitOf("BULKY", ServiceClass::MustGo, 1000, "G1", "B1", 4800, 10100));
    LaneDateRequest request = requestOf(units);
    request.binding = BindingMeasure::Weight;
    const LaneDatePlan plan = planLaneDate(request);
    REQUIRE(plan.trucks.size() == 1);
    CHECK(plan.trucks[0].floor.verdict == FloorVerdict::Fits);
    CHECK(plan.unplaced == vector<size_t>{2});
}

TEST_CASE("UT-63-05: a unit that would take the truck one unit load over the cap is refused") {
    TrailerProfile capped = m6Fixtures::profile7D();
    capped.payload = Hundredths(10000000);
    const LaneDatePlan plan = planLaneDate(requestOf(unitsOf("A", 11, ServiceClass::MustGo), 1, capped));
    REQUIRE(plan.trucks.size() == 1);
    CHECK(plan.trucks[0].unitLoadHundredths == 1000);
    CHECK(plan.unplaced.size() == 1);
}

TEST_CASE("UT-63-06 UT-63-07: UFX-45 serves 450 A and 25 B in five slots, with at most one mixed truck") {
    // UFX-45 (synthetic): five equal slots of 100 unit loads; small square units on a large floor.
    TrailerProfile fortyFive{"UFX-45", Hundredths(100000), Hundredths(10000), Hundredths(11000), Hundredths(100000000), int64_t{10000}, {}};
    vector<PlanUnit> units;
    for (size_t index = 0; index < 475; ++index) {
        PlanUnit unit = unitOf((index < 450 ? "A" : "B") + to_string(1000 + index), ServiceClass::MustGo, 100, index < 450 ? "GA" : "GB",
                               index < 450 ? "BA" : "BB", 1000, 1000);
        units.push_back(unit);
    }
    LaneDateRequest request = requestOf(units, 5, fortyFive);
    request.segregation.sameSiteMappingSupported = true;
    const LaneDatePlan plan = planLaneDate(request);
    REQUIRE(plan.trucks.size() == 5);
    CHECK(plan.unplaced.empty());
    size_t mixed = 0;
    for (const PlannedTruck& truck : plan.trucks) {
        bool hasA = false;
        bool hasB = false;
        for (const size_t index : truck.unitIndices) (units[index].group.groupId == "GA" ? hasA : hasB) = true;
        mixed += hasA && hasB ? 1 : 0;
    }
    CHECK(mixed <= 1);
}

TEST_CASE("UT-63-08: a truck where no further eligible unit fits is FULL") {
    const LaneDatePlan plan = planLaneDate(requestOf(unitsOf("A", 12, ServiceClass::MustGo)));
    REQUIRE(plan.trucks.size() == 1);
    CHECK(plan.trucks[0].unitIndices.size() == 10);
    CHECK(plan.trucks[0].fullness == FullnessLabel::Full);
}

TEST_CASE("UT-63-09: room left with nothing left is not full - no goods left, never FULL") {
    const LaneDatePlan plan = planLaneDate(requestOf(unitsOf("A", 3, ServiceClass::MustGo)));
    REQUIRE(plan.trucks.size() == 1);
    CHECK(plan.trucks[0].fullness == FullnessLabel::NotFullNoGoodsLeft);
    CHECK(countOf(plan.messages, MessageCode::W_NOT_FULL_NO_GOODS_LEFT) == 1);
}

TEST_CASE("UT-63-10: weight at 99.5% with every unit placed is not FULL") {
    TrailerProfile light = m6Fixtures::profile7D();
    light.payload = Hundredths(100000);
    vector<PlanUnit> units = {unitOf("HEAVY", ServiceClass::MustGo, 99000), unitOf("LIGHT", ServiceClass::MustGo, 500)};
    const LaneDatePlan plan = planLaneDate(requestOf(units, 1, light));
    REQUIRE(plan.trucks.size() == 1);
    CHECK(plan.trucks[0].unitIndices.size() == 2);
    CHECK(plan.trucks[0].fullness != FullnessLabel::Full);
}

TEST_CASE("UT-63-11: rule-limited, proven no-fit and incomplete fit check are three different labels") {
    vector<PlanUnit> ruleLimited = unitsOf("A", 2, ServiceClass::MustGo);
    ruleLimited.push_back(unitOf("OTHER", ServiceClass::MustGo, 21000, "G2", "B2"));
    ruleLimited.back().group.site = "SITE-2";
    const FullnessLabel rule = planLaneDate(requestOf(ruleLimited)).trucks[0].fullness;
    const FullnessLabel proven = planLaneDate(requestOf(unitsOf("A", 11, ServiceClass::MustGo))).trucks[0].fullness;
    vector<PlanUnit> unmapped = unitsOf("A", 2, ServiceClass::MustGo);
    unmapped.push_back(unitOf("MAP", ServiceClass::MustGo));
    unmapped.back().unit.cargoForm = CargoForm::NeedsMapping;
    const FullnessLabel incomplete = planLaneDate(requestOf(unmapped)).trucks[0].fullness;
    CHECK(rule == FullnessLabel::RuleLimited);
    CHECK(proven == FullnessLabel::Full);
    CHECK(incomplete == FullnessLabel::FitCheckIncomplete);
}

TEST_CASE("UT-63-12: when the full set stays Undecided the truck holds only its checked subset (proposal, needs agreement)") {
    // UFX-PIN: three units fit as rows; the fourth needs the pinwheel, which is switched off here.
    TrailerProfile pin{"UFX-PIN", m6Fixtures::pinSide, m6Fixtures::pinSide, Hundredths(11000), Hundredths(10000000), nullopt, {}};
    vector<PlanUnit> units;
    for (int index = 0; index < 4; ++index) {
        PlanUnit unit = unitOf("P" + to_string(index), ServiceClass::MustGo, 21000, "G1", "B1", 4800, 4000);
        unit.rotationAllowed = true;
        units.push_back(unit);
    }
    LaneDateRequest request = requestOf(units, 1, pin);
    request.floor.stagesEnabled = {true, true, false, true};
    request.floor.budget.searchNodes = 10;
    const LaneDatePlan plan = planLaneDate(request);
    REQUIRE(plan.trucks.size() == 1);
    CHECK(plan.trucks[0].unitIndices.size() == 3);
    CHECK(plan.trucks[0].floor.verdict == FloorVerdict::Fits);
    CHECK(plan.trucks[0].fullness == FullnessLabel::FitCheckIncomplete);
    CHECK(countOf(plan.messages, MessageCode::W_GEOMETRY_UNDECIDED) == 1);
}

TEST_CASE("UT-63-13: one slot with demand for three trucks gives one candidate; the rest is not held") {
    RunInputs inputs = m6Fixtures::ordinary7D();
    inputs.sources = {inputs.sources.front()};
    inputs.sources[0].opening = cases("300");
    const RunResult result = runOf(inputs);
    REQUIRE(result.laneDates.size() == 1);
    CHECK(result.laneDates[0].candidates.size() == 1);
    REQUIRE(notHeldOf(result, "A-001") != nullptr);
    CHECK(notHeldOf(result, "A-001")->quantity == cases("200"));
    CHECK(notHeldOf(result, "A-001")->reason == "NO_ROOM_IN_SLOTS");
}

TEST_CASE("UT-63-14: a budget exhausted before any checked placement holds nothing (proposal, needs agreement)") {
    LaneDateRequest request = requestOf(unitsOf("A", 3, ServiceClass::MustGo));
    request.floor.budget = FloorBudget{0, 0, 0};
    request.floor.stagesEnabled = {true, true, false, true};
    const LaneDatePlan plan = planLaneDate(request);
    CHECK(plan.trucks.empty());
    CHECK(plan.unplaced.size() == 3);
}

TEST_CASE("UT-63-15: an incumbent from another revision or profile" * doctest::skip() *
          doctest::description("SKIP: not applicable - the planner never takes an external incumbent; every hold rests on a fresh check")) {
    FAIL("not applicable");
}

TEST_CASE("UT-63-16: filler never displaces required cargo from a slot (proposal, needs agreement)") {
    TrailerProfile oneUnit = m6Fixtures::profile7D();
    oneUnit.unitLoadCapHundredths = 100;
    const vector<PlanUnit> units = {unitOf("FILL", ServiceClass::CanGo), unitOf("REQ", ServiceClass::MustGo)};
    const LaneDateRequest request = requestOf(units, 1, oneUnit);
    const LaneDatePlan plan = chooseLaneDatePlan(request);
    REQUIRE(plan.trucks.size() == 1);
    CHECK(request.units[plan.trucks[0].unitIndices.front()].unit.huId == "REQ");
}

TEST_CASE("UT-10-05 UT-92-03: changing any one RunInputs, PlanSource or Slot field changes the run-input fingerprint") {
    using Change = function<void(RunInputs&)>;
    const auto source = [](function<void(PlanSource&)> change) { return Change([change](RunInputs& inputs) { change(inputs.sources[0]); }); };
    const auto model = [](function<void(UnitLoadModel&)> change) { return Change([change](RunInputs& inputs) { change(inputs.sources[0].model); }); };
    const auto slot = [](function<void(PlannedSlot&)> change) { return Change([change](RunInputs& inputs) { change(inputs.slots[0]); }); };
    // The capability string is left stale on purpose: the fingerprint must follow the profile.
    const auto profile = [](function<void(TrailerProfile&)> change) { return Change([change](RunInputs& inputs) { change(inputs.slots[0].profile); }); };
    const vector<pair<string, Change>> changes = {
        {"source.sourceRowId", source([](PlanSource& s) { s.sourceRowId = "A-001x"; })},
        {"source.laneId", source([](PlanSource& s) { s.laneId = "L9"; })},
        {"source.nativeUom", source([](PlanSource& s) { s.nativeUom = "DIS"; })},
        {"source.opening", source([](PlanSource& s) { s.opening = cases("81"); })},
        {"source.available date", source([](PlanSource& s) { s.available = plusDays(-1); })},
        {"source.available empty", source([](PlanSource& s) { s.available = nullopt; })},
        {"source.due", source([](PlanSource& s) { s.due = plusDays(1); })},
        {"source.model.formKnown", model([](UnitLoadModel& m) { m.formKnown = false; })},
        {"source.model.casesPerUnitLoad", model([](UnitLoadModel& m) { m.casesPerUnitLoad = 11; })},
        {"source.model.caseWeight", model([](UnitLoadModel& m) { m.caseWeight = Hundredths(2001); })},
        {"source.model.deckTare value", model([](UnitLoadModel& m) { m.deckTare = Hundredths(1001); })},
        {"source.model.deckTare empty", model([](UnitLoadModel& m) { m.deckTare = nullopt; })},
        {"source.model.palletCode", model([](UnitLoadModel& m) { m.palletCode = "P84"; })},
        {"source.model.footprintLength", model([](UnitLoadModel& m) { m.footprintLength = Hundredths(4801); })},
        {"source.model.footprintWidth", model([](UnitLoadModel& m) { m.footprintWidth = Hundredths(4001); })},
        {"source.model.height", model([](UnitLoadModel& m) { m.height = Hundredths(5001); })},
        {"source.model.requestedForm", model([](UnitLoadModel& m) { m.requestedForm = "HAND_STACKED"; })},
        {"source.model.cri", model([](UnitLoadModel& m) { m.cri = 1; })},
        {"source.group.groupId", source([](PlanSource& s) { s.group.groupId = "G-other"; })},
        {"source.group.building", source([](PlanSource& s) { s.group.building = "B2"; })},
        {"source.group.site", source([](PlanSource& s) { s.group.site = "SITE-2"; })},
        {"source.rotationAllowed", source([](PlanSource& s) { s.rotationAllowed = true; })},
        {"source.otherEligibleLanes", source([](PlanSource& s) { s.otherEligibleLanes = {"L2"}; })},
        {"slot.slotId", slot([](PlannedSlot& s) { s.slot.slotId += "x"; })},
        {"slot.laneId", slot([](PlannedSlot& s) { s.slot.laneId = "L9"; })},
        {"slot.date", slot([](PlannedSlot& s) { s.slot.date = plusDays(1); })},
        {"slot.position", slot([](PlannedSlot& s) { s.slot.position = 1; })},
        {"slot.equipment", slot([](PlannedSlot& s) { s.slot.equipment = "48F"; })},
        {"slot.equipmentDefaulted", slot([](PlannedSlot& s) { s.slot.equipmentDefaulted = true; })},
        {"slot.profile.name", profile([](TrailerProfile& p) { p.name = "UFX-7E"; })},
        {"slot.profile.usableLength", profile([](TrailerProfile& p) { p.usableLength = Hundredths(24001); })},
        {"slot.profile.usableWidth", profile([](TrailerProfile& p) { p.usableWidth = Hundredths(10001); })},
        {"slot.profile.insideHeight", profile([](TrailerProfile& p) { p.insideHeight = Hundredths(11001); })},
        {"slot.profile.payload", profile([](TrailerProfile& p) { p.payload = Hundredths(210001); })},
        {"slot.profile.unitLoadCap value", profile([](TrailerProfile& p) { p.unitLoadCapHundredths = 1001; })},
        {"slot.profile.unitLoadCap empty", profile([](TrailerProfile& p) { p.unitLoadCapHundredths = nullopt; })},
        {"slot.profile.conversions", profile([](TrailerProfile& p) { p.conversions.push_back({"usable_length", {6096, RoundingRule::Nearest, Hundredths(24000)}}); })},
        {"inputs.requestedSource", [](RunInputs& inputs) { inputs.requestedSource = "CTL"; }},
        {"inputs.sources one more", [](RunInputs& inputs) { inputs.sources.push_back(inputs.sources[0]); inputs.sources.back().sourceRowId = "Z-999"; }},
        {"inputs.slots one fewer", [](RunInputs& inputs) { inputs.slots.pop_back(); }},
    };
    const RunInputs base = m6Fixtures::holiday7D();
    const string baseFingerprint = runInputsFingerprint(base);
    for (const auto& [field, change] : changes) {
        // A structured binding cannot be captured by doctest's lambda in C++17 (Clang -Wc++20-extensions).
        const string& fieldName = field;
        CAPTURE(fieldName);
        RunInputs changed = base;
        change(changed);
        CHECK(runInputsFingerprint(changed) != baseFingerprint);
    }

    // Read by nothing in the run, so they leave it unchanged: the caller's capability string (the
    // profile decides), the slot's placeholder index (provenance) and the model's rotation flag
    // (the source's rotationAllowed is the one the run uses).
    RunInputs staleString = base;
    staleString.slots[0].capabilityFingerprint = "stale";
    CHECK(runInputsFingerprint(staleString) == baseFingerprint);
    RunInputs placeholder = base;
    placeholder.slots[0].slot.placeholderIndex += 1;
    CHECK(runInputsFingerprint(placeholder) == baseFingerprint);
    RunInputs modelRotation = base;
    modelRotation.sources[0].model.rotationAllowed = !modelRotation.sources[0].model.rotationAllowed;
    CHECK(runInputsFingerprint(modelRotation) == baseFingerprint);
}

TEST_CASE("UT-64-01 UT-64-02: every commit of a date comes before any lane-date of a later date plans") {
    const RunResult result = runOf(m6Fixtures::holiday7D());
    const auto position = [&](const string& event) {
        return find(result.events.begin(), result.events.end(), event) - result.events.begin();
    };
    for (int day = 0; day < 3; ++day) {
        for (const string& event : result.events) {
            if (event.rfind("commit ", 0) != 0 || event.find(isoText(plusDays(day))) == string::npos) continue;
            for (const string& later : result.events) {
                if (later.rfind("plan ", 0) == 0 && later.find(isoText(plusDays(day + 1))) != string::npos) {
                    CHECK(position(event) < position(later));
                }
            }
        }
    }
    CHECK(position("commit L1 " + isoText(friday)) < position("commit L1 " + isoText(plusDays(3))));
}

TEST_CASE("UT-64-03: 1, 2, 4 and 8 workers give the same run") {
    RunInputs inputs = m6Fixtures::holiday7D();
    inputs.slots.push_back(m6Fixtures::slot7D("L2", 0));
    inputs.slots.push_back(m6Fixtures::slot7D("L3", 0));
    const string reference = summaryOf(runOf(inputs, m6Fixtures::config7D(1)));
    for (const size_t workers : {2, 4, 8}) {
        CAPTURE(workers);
        CHECK(summaryOf(runOf(inputs, m6Fixtures::config7D(workers))) == reference);
    }
}

TEST_CASE("UT-64-04 UT-64-05: an injected competing hold is caught, replanned in place, the same with 1 and 8 workers") {
    const auto injected = [](size_t workers) {
        RunConfig config = m6Fixtures::config7D(workers);
        bool fired = false;
        config.beforeCommitForTest = [fired](const LaneDate& laneDate, RunLedger& ledger) mutable {
            if (fired || laneDate.first != "L1") return;
            fired = true;
            REQUIRE(ledger.hold({"competitor", 1}, laneDate.second, {{{"F-002", "CS"}, cases("10")}}, ledger.version()).committed);
        };
        return runOf(m6Fixtures::holiday7D(), config);
    };
    const RunResult one = injected(1);
    CHECK(countOf(one.messages, MessageCode::W_CLAIM_CONFLICT_REPLANNED) == 1);
    CHECK(outcomeOf(one, "L1", 0)->replans == 1);
    CHECK(loadsOn(one, "L1", 0) == map<string, long long>{{"A-001", 8}, {"F-002", 2}});
    CHECK(one.ledger.checkInvariant().holds);
    CHECK(summaryOf(injected(8)) == summaryOf(one));
}

TEST_CASE("UT-64-06: legacy sources belong to one lane, so no cross-lane conflict is raised") {
    CHECK(countOf(runOf(m6Fixtures::holiday7D()).messages, MessageCode::E_CROSS_LANE_SOURCE_UNAPPROVED) == 0);
}

TEST_CASE("UT-64-07: a feed source eligible on two lanes is reported and offered only to its own lane") {
    RunInputs inputs = m6Fixtures::holiday7D();
    inputs.sources[4].otherEligibleLanes = {"L1"};  // B-001, own lane L2
    PlanSource noLane = inputs.sources[5];
    noLane.sourceRowId = "N-009";
    noLane.laneId = "";
    noLane.otherEligibleLanes = {"L3", "L2"};
    inputs.sources.push_back(noLane);
    const RunResult result = runOf(inputs);
    CHECK(countOf(result.messages, MessageCode::E_CROSS_LANE_SOURCE_UNAPPROVED) == 2);
    CHECK(loadsOn(result, "L2", 1) == map<string, long long>{{"B-001", 2}});
    CHECK(loadsOn(result, "L1", 0).count("B-001") == 0);
    REQUIRE(notHeldOf(result, "N-009") != nullptr);
    CHECK(notHeldOf(result, "N-009")->reason == "QUARANTINED");
}

TEST_CASE("UT-64-08: a conflict on every commit stops after the bounded replans with a typed error (proposal, needs agreement)") {
    RunConfig config = m6Fixtures::config7D();
    int injections = 0;
    config.beforeCommitForTest = [&injections](const LaneDate& laneDate, RunLedger& ledger) {
        if (laneDate.first != "L1" || laneDate.second != m6Fixtures::day7D) return;
        ledger.hold({"competitor-" + to_string(injections++), 1}, laneDate.second, {{{"A-001", "CS"}, cases("1")}}, ledger.version());
    };
    const RunResult result = runOf(m6Fixtures::holiday7D(), config);
    CHECK(countOf(result.messages, MessageCode::X_REPLAN_LIMIT_REACHED) == 1);
    CHECK(outcomeOf(result, "L1", 0)->candidates.empty());
    CHECK(outcomeOf(result, "L1", 0)->replans == config.maxReplans);
    CHECK(result.ledger.checkInvariant().holds);
}

TEST_CASE("UT-64-09: UFX-7D holiday: Fri 8 A + 2 F, Sat 2 B, Sun 3 C, Mon 4 F; 19 held and 8 not") {
    const RunResult result = runOf(m6Fixtures::holiday7D());
    CHECK(loadsOn(result, "L1", 0) == map<string, long long>{{"A-001", 8}, {"F-002", 2}});
    CHECK(loadsOn(result, "L2", 1) == map<string, long long>{{"B-001", 2}});
    CHECK(loadsOn(result, "L3", 2) == map<string, long long>{{"C-003", 3}});
    CHECK(loadsOn(result, "L1", 3) == map<string, long long>{{"F-002", 4}});
    long long held = 0;
    long long notHeld = 0;
    for (const auto& [key, entry] : result.ledger.entries()) {
        held += entry.heldTotal.digits() / 10;
        notHeld += entry.unheld.digits() / 10;
    }
    CHECK(held == 19);
    CHECK(notHeld == 8);
    CHECK(notHeldOf(result, "G-004")->reason == "NOT_YET_AVAILABLE");
    CHECK(outcomeOf(result, "L1", 0)->fullness.front() == FullnessLabel::Full);
    CHECK(outcomeOf(result, "L2", 1)->fullness.front() == FullnessLabel::NotFullNoGoodsLeft);
}

TEST_CASE("UT-64-10: the ordinary variant puts a truck on L1 Friday only, every other source not held with its reason") {
    const RunResult result = runOf(m6Fixtures::ordinary7D());
    REQUIRE(result.laneDates.size() == 1);
    CHECK(loadsOn(result, "L1", 0) == map<string, long long>{{"A-001", 8}, {"F-002", 2}});
    CHECK(notHeldOf(result, "B-001")->reason == "NO_AUTHORIZED_SLOT");
    CHECK(notHeldOf(result, "C-003")->reason == "NO_AUTHORIZED_SLOT");
    CHECK(notHeldOf(result, "F-002")->reason == "NO_ROOM_IN_SLOTS");
    CHECK(notHeldOf(result, "F-002")->quantity == cases("40"));
    CHECK(notHeldOf(result, "G-004")->reason == "NOT_YET_AVAILABLE");
    CHECK(notHeldOf(result, "H-005")->reason == "NOT_YET_AVAILABLE");
}

TEST_CASE("UT-61-13: a source due D+8 fills Friday under a 10-day lookahead, and no D+8 slot appears") {
    RunInputs inputs{{sourceOf("A-001", "L1", "80", 0, 0), sourceOf("X-008", "L1", "10", 0, 8)}, {m6Fixtures::slot7D("L1", 0)}, "synthetic"};
    const RunResult result = runOf(inputs);
    REQUIRE(result.laneDates.size() == 1);
    const map<string, long long> loads = loadsOn(result, "L1", 0);
    CHECK(loads.at("X-008") == 1);
    for (const HandlingUnitRecord& unit : result.store.find(result.laneDates[0].candidates[0])->content().handlingUnits) {
        if (unit.constituents.front().sourceRowId != "X-008") continue;
        CHECK(unit.constituents.front().originalDue == plusDays(8));
        CHECK(unit.constituents.front().reason == HoldReason::EarlyFiller);
    }
    CHECK(inputs.slots.size() == 1);
}

TEST_CASE("UT-63-02 R06: the planner serves both required units on one slot and leaves the filler unheld") {
    // One Friday slot: floor 100 along x 50 across, payload 100 lb, 2 UL cap; 50 x 50 in units of 10 CS.
    TrailerProfile small{"R06", Hundredths(10000), Hundredths(5000), Hundredths(11000), Hundredths(10000), int64_t{200}, {}};
    const auto source = [&](const string& id, int dueOffset, int64_t caseWeight) {
        UnitLoadModel model{true, 10, Hundredths(caseWeight), nullopt, "TLD", Hundredths(5000), Hundredths(5000), Hundredths(5000)};
        return PlanSource{id, "L1", "CS", cases("10"), friday, plusDays(dueOffset), model, {"G", "B1", "S"}, false, {}};
    };
    for (const int pullForward : {10, 0}) {
        RunInputs inputs{{source("F", 3, 500), source("A", 0, 500), source("B", 0, 400)},
                         {PlannedSlot{Slot{"S", "L1", friday, 0, "53F", false, 0}, small, capabilityFingerprint(small)}}, "synthetic"};
        RunConfig config = m6Fixtures::config7D();
        config.pullForwardDays = pullForward;
        config.binding = BindingMeasure::Weight;
        const RunResult result = runOf(inputs, config);
        CAPTURE(pullForward);
        CHECK(loadsOn(result, "L1", 0) == map<string, long long>{{"A", 1}, {"B", 1}});
        CHECK(result.ledger.entry({"F", "CS"})->unheld == cases("10"));
    }
}

TEST_CASE("UT-63-17: a small separate building keeps its required units against early filler (proposal, needs agreement)") {
    RunInputs inputs{{sourceOf("X-REQ", "L1", "80", 0, 0, "BX"), sourceOf("X-FILL", "L1", "120", 0, 3, "BX"), sourceOf("Y-REQ", "L1", "40", 0, 0, "BY")},
                     {cappedSlot("L1", 0, 10, 0), cappedSlot("L1", 0, 10, 1)},
                     "synthetic"};
    const RunResult result = runOf(inputs);
    REQUIRE(result.laneDates.size() == 1);
    REQUIRE(result.laneDates[0].candidates.size() == 2);
    CHECK(unitLoadsBySource(result, result.laneDates[0].candidates[0]) == map<string, long long>{{"X-FILL", 2}, {"X-REQ", 8}});
    CHECK(unitLoadsBySource(result, result.laneDates[0].candidates[1]) == map<string, long long>{{"Y-REQ", 4}});
    CHECK(result.ledger.entry({"X-REQ", "CS"})->unheld.isZero());
    CHECK(result.ledger.entry({"Y-REQ", "CS"})->unheld.isZero());
}

TEST_CASE("UT-63-18: a 25 CS source split 10 Friday and 15 Monday keeps distinct physical units") {
    RunInputs inputs{{sourceOf("S", "L1", "25", 0, 3)}, {cappedSlot("L1", 0, 1), cappedSlot("L1", 3, 10)}, "synthetic"};
    RunResult result = runOf(inputs);
    const LedgerEntry& entry = *result.ledger.entry({"S", "CS"});
    REQUIRE(entry.holds.size() == 2);
    CHECK(entry.holds[0].quantity == cases("10"));
    CHECK(entry.holds[0].unitIds.size() == 1);
    CHECK(entry.holds[1].quantity == cases("15"));
    CHECK(entry.holds[1].unitIds.size() == 2);
    set<string> ids(entry.holds[0].unitIds.begin(), entry.holds[0].unitIds.end());
    ids.insert(entry.holds[1].unitIds.begin(), entry.holds[1].unitIds.end());
    CHECK(ids.size() == 3);
    CHECK(entry.unheld.isZero());
    // R07: a balanced claim that names Friday's unit again is refused.
    CHECK(result.ledger.hold({"late", 1}, plusDays(3), {{{"S", "CS"}, cases("1"), {entry.holds[0].unitIds.front()}}}, result.ledger.version()).refusal ==
          LedgerRefusal::UnitAlreadyHeld);
}

TEST_CASE("UT-63-19: a load exactly at payload, cap and floor length is legal, and an exact-height stack is still refused") {
    const RunResult result = runOf(m6Fixtures::holiday7D());
    const CandidateKey fridayL1 = outcomeOf(result, "L1", 0)->candidates.front();
    int64_t gross = 0;
    for (const HandlingUnitRecord& unit : result.store.find(fridayL1)->content().handlingUnits) gross += unit.gross.count();
    CHECK(gross == m6Fixtures::profile7D().payload.count());
    CHECK(result.store.find(fridayL1)->content().handlingUnits.size() == 10);
    int64_t reach = 0;
    for (const Placement& placement : result.store.find(fridayL1)->content().witness) reach = max(reach, placement.x.count() + placement.xExtent.count());
    CHECK(reach == m6Fixtures::profile7D().usableLength.count());
    HandlingUnitRecord unit = result.store.find(fridayL1)->content().handlingUnits.front();
    unit.height = Hundredths(5500);
    const StackRules rules{Hundredths(11000), vector<Hundredths>(11, Hundredths(1000000)), true, {}, false};
    CHECK(checkStack({{unit, 5, Hundredths(0), false, false, "S"}, {unit, 5, Hundredths(0), false, false, "S"}}, rules).refusal ==
          StackRefusal::HeightAtLimit);
}

TEST_CASE("UT-32-15 PROPOSED: candidate planning leaves cargo at or above inside height unheld") {
    const PlannedSlot slot = cappedSlot("L1", 0, 3);
    const auto limit = slot.profile.insideHeight.count();
    RunInputs inputs{{sourceOf("BELOW", "L1", "10", 0, 0), sourceOf("AT", "L1", "10", 0, 0),
                      sourceOf("ABOVE", "L1", "10", 0, 0)}, {slot}, "synthetic"};
    inputs.sources[0].model.height = Hundredths(limit - 1);
    inputs.sources[1].model.height = Hundredths(limit);
    inputs.sources[2].model.height = Hundredths(limit + 1);

    const RunResult result = runOf(inputs);
    CHECK(result.ledger.entry({"BELOW", "CS"})->heldTotal == cases("10"));
    CHECK(result.ledger.entry({"AT", "CS"})->unheld == cases("10"));
    CHECK(result.ledger.entry({"ABOVE", "CS"})->unheld == cases("10"));
    CHECK(countOf(result.messages, MessageCode::E_HEIGHT_AT_LIMIT_UNRESOLVED) == 1);
    const auto placed = loadsOn(result, "L1", 0);
    CHECK(placed.size() == 1);
    CHECK(placed.count("BELOW") == 1);
    CHECK(result.ledger.checkInvariant().holds);
}

TEST_CASE("UT-64-02 UT-70-14 R08: a failed first commit leaves nothing visible; Friday commits in lane order before Saturday plans") {
    const auto runWith = [](size_t workers) {
        RunInputs inputs{{sourceOf("L1-A", "L1", "10", 0, 0), sourceOf("L1-B", "L1", "10", 0, 0), sourceOf("L2-A", "L2", "10", 0, 0),
                          sourceOf("L1-SAT", "L1", "10", 1, 1)},
                         {cappedSlot("L1", 0, 1, 0), cappedSlot("L1", 0, 1, 1), cappedSlot("L2", 0, 1), cappedSlot("L1", 1, 1)},
                         "synthetic"};
        RunConfig config = m6Fixtures::config7D(workers);
        config.failCommitForTest = [](const LaneDate& laneDate, size_t attempt) {
            return laneDate.first == "L1" && laneDate.second == m6Fixtures::day7D && attempt == 0;
        };
        return runOf(inputs, config);
    };
    const RunResult result = runWith(1);
    CHECK(countOf(result.messages, MessageCode::W_CLAIM_CONFLICT_REPLANNED) == 1);
    CHECK(outcomeOf(result, "L1", 0)->replans == 1);
    CHECK(result.ledger.version() == 3);
    size_t candidates = 0;
    for (const LaneDateOutcome& outcome : result.laneDates) candidates += outcome.candidates.size();
    CHECK(candidates == 4);
    for (const auto& [key, entry] : result.ledger.entries()) {
        CHECK(entry.heldTotal == cases("10"));
        CHECK(entry.unheld.isZero());
    }
    const auto position = [&](const string& event) { return find(result.events.begin(), result.events.end(), event) - result.events.begin(); };
    CHECK(position("commit L1 " + isoText(friday)) < position("commit L2 " + isoText(friday)));
    CHECK(position("commit L2 " + isoText(friday)) < position("plan L1 " + isoText(plusDays(1))));
    for (const size_t workers : {2, 4, 8}) {
        CAPTURE(workers);
        CHECK(summaryOf(runWith(workers)) == summaryOf(result));
    }
}

TEST_CASE("UT-71-10: rejecting Friday L1 affects Monday L1 although it held none of the freed sources, and leaves L2") {
    RunInputs inputs{{sourceOf("A", "L1", "10", 0, 0), sourceOf("F", "L1", "10", 0, 3), sourceOf("G", "L1", "10", 3, 3),
                      sourceOf("B", "L2", "10", 0, 0)},
                     {cappedSlot("L1", 0, 2), cappedSlot("L1", 3, 2), cappedSlot("L2", 0, 1)},
                     "synthetic"};
    RunResult result = runOf(inputs);
    REQUIRE(loadsOn(result, "L1", 0) == map<string, long long>{{"A", 1}, {"F", 1}});
    REQUIRE(loadsOn(result, "L1", 3) == map<string, long long>{{"G", 1}});
    const CandidateKey friday1 = outcomeOf(result, "L1", 0)->candidates.front();
    const CandidateKey monday1 = outcomeOf(result, "L1", 3)->candidates.front();
    const CandidateKey l2 = outcomeOf(result, "L2", 0)->candidates.front();
    const InvalidationResult invalidated = invalidate(result.store, result.ledger, friday1, "rejected");
    CHECK(invalidated.released == vector<SourceKey>{{"A", "CS"}, {"F", "CS"}});
    CHECK(invalidated.affected == vector<CandidateKey>{monday1});
    CHECK(result.ledger.entry({"A", "CS"})->unheld == cases("10"));
    CHECK(result.ledger.entry({"F", "CS"})->unheld == cases("10"));
    CHECK(result.store.isLive(l2));
    CHECK(result.ledger.entry({"B", "CS"})->heldTotal == cases("10"));
    CHECK(invalidate(result.store, result.ledger, friday1, "again").released.empty());
    CHECK(result.ledger.entry({"A", "CS"})->unheld == cases("10"));
    CHECK(result.ledger.checkInvariant().holds);
}

TEST_CASE("m6RunOrchestrator: candidates never exceed slots, and no candidate lands on an unslotted lane-date") {
    for (const RunInputs& inputs : {m6Fixtures::holiday7D(), m6Fixtures::ordinary7D()}) {
        const RunResult result = runOf(inputs);
        for (const LaneDateOutcome& outcome : result.laneDates) {
            size_t slots = 0;
            for (const PlannedSlot& slot : inputs.slots) slots += slot.slot.laneId == outcome.laneDate.first && slot.slot.date == outcome.laneDate.second;
            CHECK(outcome.candidates.size() <= slots);
            CHECK(slots > 0);
        }
    }
}

TEST_CASE("m6RunOrchestrator: allowing filler leaves no source with more unheld than without it") {
    const auto unheldBySource = [](int pullForwardDays) {
        RunConfig config = m6Fixtures::config7D();
        config.pullForwardDays = pullForwardDays;
        const RunResult result = runOf(m6Fixtures::holiday7D(), config);
        map<string, ExactQty> unheld;
        for (const auto& [key, entry] : result.ledger.entries()) unheld.emplace(key.sourceRowId, entry.unheld);
        return unheld;
    };
    const map<string, ExactQty> withFiller = unheldBySource(10);
    const map<string, ExactQty> withoutFiller = unheldBySource(0);
    for (const auto& entry : withFiller) {
        CAPTURE(entry.first);
        CHECK_FALSE(withoutFiller.at(entry.first) < entry.second);
    }
}

TEST_CASE("UT-71-01 UT-71-02 UT-71-03: invalidating Friday L1 frees A and F, affects Monday L1, and leaves L2 and L3 alone") {
    RunResult result = runOf(m6Fixtures::holiday7D());
    const CandidateKey fridayL1 = outcomeOf(result, "L1", 0)->candidates.front();
    const CandidateKey mondayL1 = outcomeOf(result, "L1", 3)->candidates.front();
    const InvalidationResult invalidated = invalidate(result.store, result.ledger, fridayL1, "T3 rejection");
    CHECK_FALSE(invalidated.notice);
    CHECK(invalidated.released == vector<SourceKey>{{"A-001", "CS"}, {"F-002", "CS"}});
    CHECK(result.ledger.entry({"A-001", "CS"})->unheld == cases("80"));
    CHECK(result.ledger.entry({"F-002", "CS"})->unheld == cases("20"));
    CHECK(invalidated.affected == vector<CandidateKey>{mondayL1});
    CHECK(result.store.find(fridayL1)->statuses().stale);
    CHECK(result.ledger.checkInvariant().holds);
}

TEST_CASE("UT-71-02: a candidate on another lane that holds a share of a released source is in the affected set") {
    CandidateStore store("run-1", "snapshot-F");
    RunLedger ledger("run-1", "snapshot-F");
    REQUIRE_FALSE(ledger.open({"S", "CS"}, cases("20")));
    const auto contentOn = [](const string& lane) {
        return CandidateContent{lane, friday, {"UNMAPPED", "AUTHORIZED", DateStatus::Authorized}, {"SLOT-" + lane, 0, "53F", nullopt, "fp"},
                                BindingMeasure::Cube, {}, {true, FloorVerdict::Fits, true, true}, "", {}};
    };
    const CandidateKey first = *store.create(contentOn("L1")).value;
    const CandidateKey other = *store.create(contentOn("L2")).value;
    REQUIRE(ledger.hold({first.candidateId, 1}, friday, {{{"S", "CS"}, cases("10")}}, ledger.version()).committed);
    REQUIRE(ledger.hold({other.candidateId, 1}, friday, {{{"S", "CS"}, cases("10")}}, ledger.version()).committed);
    const InvalidationResult result = invalidate(store, ledger, first, "rejected");
    CHECK(result.affected == vector<CandidateKey>{other});
}

TEST_CASE("UT-71-04: F-002 changed inside the run makes Friday and Monday stale with E_STALE_REVISION") {
    RunResult result = runOf(m6Fixtures::holiday7D());
    const vector<Message> messages = invalidateForChangedSources(result.store, result.ledger, {{"F-002", "CS"}});
    CHECK(messages.size() == 2);
    for (const Message& message : messages) CHECK(message.code == MessageCode::E_STALE_REVISION);
    CHECK(result.store.find(outcomeOf(result, "L1", 0)->candidates.front())->statuses().stale);
    CHECK(result.store.find(outcomeOf(result, "L1", 3)->candidates.front())->statuses().stale);
    CHECK_FALSE(result.store.find(outcomeOf(result, "L2", 1)->candidates.front())->statuses().stale);
}

TEST_CASE("UT-71-05: a changed slot or profile makes its candidates stale, and their verdicts unusable") {
    RunResult result = runOf(m6Fixtures::holiday7D());
    const CandidateKey saturday = outcomeOf(result, "L2", 1)->candidates.front();
    CHECK(invalidateForChangedSlots(result.store, result.ledger, {result.store.find(saturday)->content().slot.slotId}, {}).size() == 1);
    CHECK(T3VerdictIntake::apply(result.store, saturday, T3Verdict::Accepted) == MessageCode::E_VERDICT_KEY_MISMATCH);
    const vector<Message> profile = invalidateForChangedSlots(result.store, result.ledger, {}, {capabilityFingerprint(m6Fixtures::profile7D())});
    CHECK(profile.size() == 3);
}

TEST_CASE("UT-71-06: invalidating twice releases nothing twice and gives a typed notice") {
    RunResult result = runOf(m6Fixtures::holiday7D());
    const CandidateKey fridayL1 = outcomeOf(result, "L1", 0)->candidates.front();
    invalidate(result.store, result.ledger, fridayL1, "first");
    const InvalidationResult second = invalidate(result.store, result.ledger, fridayL1, "second");
    CHECK(second.notice == MessageCode::X_INVALIDATION_REPEATED);
    CHECK(second.released.empty());
    CHECK(result.ledger.entry({"A-001", "CS"})->unheld == cases("80"));
}

TEST_CASE("UT-71-07: an unknown key is E_VERDICT_KEY_MISMATCH and releases nothing") {
    RunResult result = runOf(m6Fixtures::holiday7D());
    CandidateKey foreign = outcomeOf(result, "L1", 0)->candidates.front();
    foreign.runId = "run-2";
    const uint64_t version = result.ledger.version();
    CHECK(invalidate(result.store, result.ledger, foreign, "stale").notice == MessageCode::E_VERDICT_KEY_MISMATCH);
    CHECK(result.ledger.version() == version);
}

TEST_CASE("UT-71-08: a replan with no rebuild scope is refused") {
    const Parsed<vector<LaneDate>> scope = replanScope(nullopt, {"L1", friday}, {{"L1", friday}});
    REQUIRE_FALSE(scope.ok());
    CHECK(scope.error->field == "rebuild_scope");
}

TEST_CASE("UT-71-09: each rebuild scope gives its own deterministic affected set") {
    const vector<LaneDate> laneDates = {{"L2", friday}, {"L1", friday}, {"L1", plusDays(3)}, {"L3", friday}};
    CHECK(*replanScope(RebuildScope::LaneDate, {"L1", friday}, laneDates).value == vector<LaneDate>{{"L1", friday}});
    CHECK(*replanScope(RebuildScope::AllLanesOnDate, {"L1", friday}, laneDates).value ==
          vector<LaneDate>{{"L1", friday}, {"L2", friday}, {"L3", friday}});
}

TEST_CASE("UT-64-11 PROPOSED: separator-bearing source keys keep their own cargo") {
    const RunInputs input{
        {{"a|b", "L1", "c", cases("10"), friday, friday, m6Fixtures::model7D(), {"G1", "B1", ""}, false, {}},
         {"a", "L2", "b|c", cases("10"), friday, friday, m6Fixtures::model7D(), {"G2", "B2", ""}, false, {}}},
        {m6Fixtures::slot7D("L1", 0), m6Fixtures::slot7D("L2", 0)}, "synthetic"};
    const RunResult run = runOf(input);
    CHECK(loadsOn(run, "L1", 0) == map<string, long long>{{"a|b", 1}});
    CHECK(loadsOn(run, "L2", 0) == map<string, long long>{{"a", 1}});
    for (const auto& source : input.sources) {
        const LedgerEntry* entry = run.ledger.entry({source.sourceRowId, source.nativeUom});
        REQUIRE(entry);
        CHECK(entry->heldTotal == source.opening);
        CHECK(entry->unheld.isZero());
    }
    RunInputs reversed = input;
    reverse(reversed.sources.begin(), reversed.sources.end());
    CHECK(runInputsFingerprint(reversed) == runInputsFingerprint(input));
    CHECK(summaryOf(runOf(reversed)) == summaryOf(run));
}

TEST_CASE("UT-92-03: candidate evidence uses the same effective capability as its run fingerprint") {
    RunInputs input = m6Fixtures::ordinary7D();
    const string snapshot = runInputsFingerprint(input);
    const string expected = capabilityFingerprint(input.slots.front().profile);
    input.slots.front().capabilityFingerprint = "stale-caller-value";
    REQUIRE(runInputsFingerprint(input) == snapshot);
    RunConfig config = m6Fixtures::config7D();
    config.snapshotFingerprint = snapshot;
    const RunResult run = runOf(input, config);
    const vector<CandidateKey> keys = run.store.liveKeys();
    REQUIRE(keys.size() == 1);
    CHECK(run.store.find(keys.front())->content().slot.capabilityFingerprint == expected);
}

TEST_CASE("UT-63-22 PROPOSED: an unused overflowing cube cannot override a weight-bound comparison") {
    auto lighter = unitOf("A", ServiceClass::MustGo, 10, "G", "B", 100000000, 100000000);
    auto heavier = unitOf("Z", ServiceClass::MustGo, 20, "G", "B", 100000000, 100000000);
    LaneDateRequest request = requestOf({lighter, heavier});
    request.binding = BindingMeasure::Weight;
    LaneDatePlan a;
    LaneDatePlan z;
    a.trucks.push_back(PlannedTruck{request.slots[0], {0}, lighter.unit.gross, 100, {}, FullnessLabel::Full});
    z.trucks.push_back(PlannedTruck{request.slots[0], {1}, heavier.unit.gross, 100, {}, FullnessLabel::Full});
    CHECK(betterPlan(request, z, a));
    CHECK_FALSE(betterPlan(request, a, z));
}

TEST_CASE("UT-63-21 PROPOSED: multiplying weight by the competing truck count cannot wrap") {
    const int64_t maximum = numeric_limits<int64_t>::max();
    LaneDateRequest request = requestOf({unitOf("Z1", ServiceClass::MustGo, maximum / 2),
                                         unitOf("Z2", ServiceClass::MustGo, maximum / 2 + 1),
                                         unitOf("A1", ServiceClass::MustGo, maximum / 2),
                                         unitOf("A2", ServiceClass::MustGo, 0),
                                         unitOf("A3", ServiceClass::MustGo, 0)}, 3);
    request.binding = BindingMeasure::Weight;
    request.units[0].unitLoadHundredths = 300;
    request.units[1].unitLoadHundredths = 300;
    for (size_t index = 2; index < request.units.size(); ++index) request.units[index].unitLoadHundredths = 200;
    const auto truckWith = [&](size_t slot, size_t unit) {
        const PlanUnit& cargo = request.units[unit];
        return PlannedTruck{request.slots[slot], {unit}, cargo.unit.gross, cargo.unitLoadHundredths, {}, FullnessLabel::Full};
    };
    LaneDatePlan heavier;
    heavier.trucks = {truckWith(0, 0), truckWith(1, 1)};
    LaneDatePlan lighter;
    lighter.trucks = {truckWith(0, 2), truckWith(1, 3), truckWith(2, 4)};
    // The heavier plan is above MAX/3 per truck; the lighter is below MAX/3.
    CHECK(betterPlan(request, heavier, lighter));
    CHECK_FALSE(betterPlan(request, lighter, heavier));
}

TEST_CASE_TEMPLATE("UT-64-12 PROPOSED: seeded waves conserve every source and produce the same legal layout after shuffling", Seed,
                   integral_constant<unsigned, 47u>, integral_constant<unsigned, 144u>, integral_constant<unsigned, 913u>) {
    const unsigned seed = Seed::value;
    mt19937 random(seed);
    for (int sample = 0; sample < 12; ++sample) {
        CAPTURE(seed);
        CAPTURE(sample);
        RunInputs inputs;
        for (int laneNumber = 0; laneNumber < 8; ++laneNumber) {
            const string lane = "P-" + to_string(laneNumber);
            for (int day = 0; day < 3; ++day) {
                if (random() % 4u != 0u) {
                    auto slot = m6Fixtures::slot7D(lane, day);
                    slot.profile.payload = Hundredths(21000 + 7000 * (random() % 9u));
                    slot.profile.unitLoadCapHundredths = 400;
                    slot.profile.usableLength = Hundredths(10000);
                    slot.profile.usableWidth = Hundredths(8000);
                    slot.capabilityFingerprint = capabilityFingerprint(slot.profile);
                    inputs.slots.push_back(slot);
                }
                if (random() % 5u != 0u) {
                    auto model = m6Fixtures::model7D();
                    model.footprintLength = Hundredths(3000 + 500 * (random() % 5u));
                    model.footprintWidth = Hundredths(3000 + 500 * (random() % 5u));
                    const string amount = to_string(1 + random() % 25u);
                    inputs.sources.push_back({lane + "-" + to_string(day), lane, "CS", cases(amount.c_str()),
                                              plusDays(day), plusDays(day + static_cast<int>(random() % 2u)),
                                              model, {lane, lane, ""}, random() % 2u == 0u, {}});
                }
            }
        }
        RunConfig config = m6Fixtures::config7D();
        config.snapshotFingerprint = runInputsFingerprint(inputs);
        const RunResult first = runOf(inputs, config);
        CHECK(summaryOf(runOf(inputs, config)) == summaryOf(first));
        auto shuffled = inputs;
        mt19937 permutation(seed + static_cast<unsigned>(sample));
        shuffle(shuffled.sources.begin(), shuffled.sources.end(), permutation);
        shuffle(shuffled.slots.begin(), shuffled.slots.end(), permutation);
        CHECK(runInputsFingerprint(shuffled) == config.snapshotFingerprint);
        for (const size_t workers : {1, 2, 4, 8}) {
            config.workers = workers;
            const RunResult replay = runOf(shuffled, config);
            CHECK(summaryOf(replay) == summaryOf(first));
            for (const CandidateKey& key : first.store.liveKeys()) {
                const CandidateRecord* candidate = replay.store.find(key);
                REQUIRE(candidate);
                const auto& a = candidate->content().witness;
                const auto& b = first.store.find(key)->content().witness;
                REQUIRE(a.size() == b.size());
                for (size_t index = 0; index < a.size(); ++index) {
                    CHECK(a[index].unitId == b[index].unitId);
                    CHECK(a[index].x == b[index].x);
                    CHECK(a[index].y == b[index].y);
                    CHECK(a[index].rotated == b[index].rotated);
                }
            }
        }
        set<string> physical;
        set<string> held;
        for (const CandidateKey& key : first.store.liveKeys()) {
            const CandidateContent& cargo = first.store.find(key)->content();
            const auto slot = find_if(inputs.slots.begin(), inputs.slots.end(), [&](const PlannedSlot& entry) {
                return entry.slot.slotId == cargo.slot.slotId;
            });
            REQUIRE(slot != inputs.slots.end());
            const auto& profile = slot->profile;
            ValidatorRequest bounds{{}, profile.usableLength, profile.usableWidth};
            int64_t weight = 0;
            int64_t occupied = 0;
            for (const HandlingUnitRecord& unit : cargo.handlingUnits) {
                CHECK(physical.insert(unit.huId).second);
                CHECK(unit.height < profile.insideHeight);
                bounds.items.push_back({unit.huId, unit.footprintLength, unit.footprintWidth, unit.rotationAllowed});
                weight += unit.gross.count();
                const auto& line = unit.constituents.front();
                occupied += 10 * line.quantity.digits();
                REQUIRE(line.available);
                CHECK_FALSE(cargo.departureDate < *line.available);
                CHECK(line.sourceRowId.compare(0, cargo.laneId.size(), cargo.laneId) == 0);
            }
            CHECK(weight <= profile.payload.count());
            CHECK(occupied <= *profile.unitLoadCapHundredths);
            CHECK(validateWitness(bounds, cargo.witness).accepted);
            for (size_t i = 0; i < cargo.witness.size(); ++i) {
                const Placement& a = cargo.witness[i];
                for (size_t j = i + 1; j < cargo.witness.size(); ++j) {
                    const Placement& b = cargo.witness[j];
                    CHECK((a.x.count() + a.xExtent.count() <= b.x.count() || b.x.count() + b.xExtent.count() <= a.x.count() ||
                           a.y.count() + a.yExtent.count() <= b.y.count() || b.y.count() + b.yExtent.count() <= a.y.count()));
                }
            }
        }
        for (const PlanSource& source : inputs.sources) {
            const LedgerEntry* entry = first.ledger.entry({source.sourceRowId, source.nativeUom});
            REQUIRE(entry);
            CHECK(entry->heldTotal.plus(entry->unheld) == source.opening);
            CHECK_FALSE(entry->heldTotal.isNegative());
            CHECK_FALSE(entry->unheld.isNegative());
            for (const Hold& hold : entry->holds) {
                for (const string& id : hold.unitIds) CHECK(held.insert(id).second);
            }
        }
        CHECK(held == physical);
    }
}

TEST_CASE("UT-64-13 PROPOSED: long Unicode source identities and field separators stay distinct in run hashes") {
    RunInputs left = m6Fixtures::ordinary7D();
    left.sources.front().sourceRowId = string(8192, 'x') + "\xE6\x9D\xB1" + "|a|b";
    left.sources.front().nativeUom = "c";
    auto right = left;
    right.sources.front().sourceRowId = string(8192, 'x') + "\xE6\x9D\xB1" + "|a";
    right.sources.front().nativeUom = "b|c";
    CHECK(runInputsFingerprint(left) != runInputsFingerprint(right));
    right = left;
    right.sources.front().model.deckTare.reset();
    left.sources.front().model.deckTare = Hundredths(0);
    CHECK(runInputsFingerprint(left) != runInputsFingerprint(right));
    right = left;
    right.sources.front().model.palletCode.clear();
    CHECK(runInputsFingerprint(left) != runInputsFingerprint(right));
}

TEST_CASE("UT-62-08: building estimates are integer hundredths of a truck against a whole percent") {
    // 17.70 trucks is exactly at 70% and rounds up; one hundredth less does not.
    const auto atThreshold = buildingSlotTargets({{"A", 1770, 0}, {"B", 175, 1}}, 19, 70);
    REQUIRE(atThreshold.count("A") == 1);
    CHECK(atThreshold.at("A") == 18);
    CHECK(atThreshold.at("B") == 1);
    const auto belowThreshold = buildingSlotTargets({{"A", 1769, 0}, {"B", 175, 1}}, 19, 70);
    CHECK(belowThreshold.at("A") == 17);
    CHECK(belowThreshold.at("B") == 2);
    CHECK(buildingSlotTargets({{"A", 1769, 0}, {"B", 100, 1}}, 18, 70) == map<ob::m5::GroupId, size_t>{{"A", 17}, {"B", 1}});
    CHECK(buildingSlotTargets({{"A", 1770, 0}, {"B", 100, 1}}, 19, 70) == map<ob::m5::GroupId, size_t>{{"A", 18}, {"B", 1}});
    CHECK(buildingSlotTargets({{"A", -250, 0}, {"B", 100, 1}}, 1, 70) == map<ob::m5::GroupId, size_t>{{"A", 0}, {"B", 1}});
}

TEST_CASE("UT-63-23 PROPOSED: positive sub-hundredth unit-load demand still consumes the cap") {
    RunInputs inputs = m6Fixtures::ordinary7D();
    inputs.sources.erase(inputs.sources.begin() + 2, inputs.sources.end());
    auto& a = inputs.sources[0];
    auto& b = inputs.sources[1];
    a.opening = b.opening = cases("0.000000000000000001");
    a.model.casesPerUnitLoad = b.model.casesPerUnitLoad = 100;
    a.available = b.available = friday;
    a.due = b.due = friday;
    inputs.slots.front().profile.unitLoadCapHundredths = 1;
    const RunResult run = runOf(inputs);
    REQUIRE(run.store.liveKeys().size() == 1);
    const auto& record = run.store.find(run.store.liveKeys().front())->content();
    REQUIRE(record.handlingUnits.size() == 1);
    CHECK(run.ledger.entry({a.sourceRowId, a.nativeUom})->heldTotal == a.opening);
    CHECK(run.ledger.entry({b.sourceRowId, b.nativeUom})->unheld == b.opening);
    CHECK(run.ledger.checkInvariant().holds);
}

TEST_CASE("UT-64-14 PROPOSED: reversing unapproved eligible lanes preserves the quarantine diagnostic") {
    RunInputs input = m6Fixtures::ordinary7D();
    input.sources.erase(input.sources.begin() + 1, input.sources.end());
    input.slots.clear();
    auto& source = input.sources.front();
    source.laneId.clear();
    source.otherEligibleLanes = {"L2", "L1"};
    const RunResult first = runOf(input);
    REQUIRE(first.messages.size() == 1);
    REQUIRE(first.messages.front().code == MessageCode::E_CROSS_LANE_SOURCE_UNAPPROVED);
    const string fingerprint = runInputsFingerprint(input);
    reverse(source.otherEligibleLanes.begin(), source.otherEligibleLanes.end());
    const RunResult replay = runOf(input);
    REQUIRE(replay.messages.size() == 1);
    CHECK(runInputsFingerprint(input) == fingerprint);
    CHECK_FALSE(messageLess(first.messages.front(), replay.messages.front()));
    CHECK_FALSE(messageLess(replay.messages.front(), first.messages.front()));
    CHECK(first.ledger.entry({source.sourceRowId, source.nativeUom})->unheld == source.opening);
    CHECK(replay.ledger.entry({source.sourceRowId, source.nativeUom})->unheld == source.opening);
}

// ---- Stacking in the planner (MOD-32 rules wired into MOD-63), PROPOSED ----
namespace {

// UFX-7D's floor holds ten 48 x 40 positions; this profile lifts the payload and the cap so only
// the floor and the stack rules limit the truck.
TrailerProfile roomyProfile() {
    TrailerProfile profile = m6Fixtures::profile7D();
    profile.payload = Hundredths(10000000);
    profile.unitLoadCapHundredths = 10000;
    return profile;
}

StackingConfig stackingOn() {
    StackingConfig stacking;
    stacking.enabled = true;
    for (const int limit : {5, 299, 549, 799, 1149, 1499, 1849, 2199, 3099, 3599}) stacking.criSafeLimit.push_back(Hundredths(limit * 100));
    return stacking;
}

// Ready-to-stack units: CRI 9 (3,599 lb), 50 in tall, 210 lb, 48 x 40.
vector<PlanUnit> stackableUnits(const string& prefix, size_t count) {
    vector<PlanUnit> units = unitsOf(prefix, count, ServiceClass::MustGo);
    for (PlanUnit& unit : units) unit.unit.cri = 9;
    return units;
}

LaneDateRequest stackRequest(vector<PlanUnit> units) {
    LaneDateRequest request = requestOf(std::move(units), 1, roomyProfile());
    request.stacking = stackingOn();
    return request;
}

}  // namespace

TEST_CASE("UT-63-30 PROPOSED: with stacking off the planner never stacks") {
    const LaneDatePlan plan = planLaneDate(requestOf(stackableUnits("A", 12), 1, roomyProfile()));
    REQUIRE(plan.trucks.size() == 1);
    CHECK(plan.trucks[0].unitIndices.size() == 10);
    CHECK(plan.trucks[0].stacked.empty());
    CHECK(plan.unplaced.size() == 2);
}

TEST_CASE("UT-63-31 PROPOSED: units the floor cannot take stand on floor units, and only then") {
    const LaneDateRequest request = stackRequest(stackableUnits("A", 12));
    const LaneDatePlan plan = planLaneDate(request);
    REQUIRE(plan.trucks.size() == 1);
    const PlannedTruck& truck = plan.trucks[0];
    CHECK(plan.unplaced.empty());
    CHECK(truck.unitIndices.size() == 12);
    CHECK(truck.floor.witness.size() == 10);
    REQUIRE(truck.stacked.size() == 2);
    // The floor fills first; the two left over go on the earliest positions, one each (a third
    // unit would reach 150 in).
    CHECK(truck.stacked[0].unitId == "A10");
    CHECK(truck.stacked[0].baseUnitId == "A00");
    CHECK(truck.stacked[0].level == 2);
    CHECK(truck.stacked[1].unitId == "A11");
    CHECK(truck.stacked[1].baseUnitId == "A01");
    const vector<FloorItem> items = floorItemsOfTruck(request, truck);
    CHECK(items.size() == 10);
    ValidatorRequest check{{}, request.slots[0].profile.usableLength, request.slots[0].profile.usableWidth};
    for (const FloorItem& item : items) check.items.push_back({item.unitId, item.length, item.width, item.rotationAllowed});
    CHECK(validateWitness(check, truck.floor.witness).accepted);
}

TEST_CASE("UT-63-32 PROPOSED: a stack exactly at the inside height is refused, one below it is taken") {
    vector<PlanUnit> atLimit = stackableUnits("A", 11);
    for (PlanUnit& unit : atLimit) unit.unit.height = Hundredths(5500);  // two make 110 in, the inside height
    const LaneDatePlan refused = planLaneDate(stackRequest(atLimit));
    CHECK(refused.trucks[0].stacked.empty());
    CHECK(refused.unplaced.size() == 1);

    vector<PlanUnit> below = stackableUnits("A", 11);
    for (PlanUnit& unit : below) unit.unit.height = Hundredths(5499);
    const LaneDatePlan taken = planLaneDate(stackRequest(below));
    CHECK(taken.trucks[0].stacked.size() == 1);
    CHECK(taken.unplaced.empty());
}

TEST_CASE("UT-63-32: m6.stacking.allowExactInsideHeight true takes a stack exactly at the inside height") {
    vector<PlanUnit> atLimit = stackableUnits("A", 11);
    for (PlanUnit& unit : atLimit) unit.unit.height = Hundredths(5500);
    LaneDateRequest request = stackRequest(atLimit);
    CHECK_FALSE(request.stacking.allowExactInsideHeight);
    request.stacking.allowExactInsideHeight = true;
    const LaneDatePlan taken = planLaneDate(request);
    REQUIRE(taken.trucks.size() == 1);
    CHECK(taken.trucks[0].stacked.size() == 1);
    CHECK(taken.unplaced.empty());

    vector<PlanUnit> over = stackableUnits("A", 11);
    for (PlanUnit& unit : over) unit.unit.height = Hundredths(5501);
    LaneDateRequest overRequest = stackRequest(over);
    overRequest.stacking.allowExactInsideHeight = true;
    const LaneDatePlan refused = planLaneDate(overRequest);
    CHECK(refused.trucks[0].stacked.empty());
    CHECK(refused.unplaced.size() == 1);
}

TEST_CASE("UT-63-33 PROPOSED: the CRI safe limit counts the base's own upper layers and everything above") {
    vector<PlanUnit> units = stackableUnits("A", 11);
    for (PlanUnit& unit : units) unit.unit.cri = 1;  // criSafeLimitLb[1]: 299 lb
    for (PlanUnit& unit : units) unit.ownWeightAbove = Hundredths(8900);  // 89 + 210 = 299: at the limit
    CHECK(planLaneDate(stackRequest(units)).trucks[0].stacked.size() == 1);
    for (PlanUnit& unit : units) unit.ownWeightAbove = Hundredths(8901);
    const LaneDatePlan over = planLaneDate(stackRequest(units));
    CHECK(over.trucks[0].stacked.empty());
    CHECK(over.unplaced.size() == 1);
    for (PlanUnit& unit : units) unit.unit.cri = 0;  // blank CRI never carries unless the params allow it
    for (PlanUnit& unit : units) unit.ownWeightAbove = Hundredths(0);
    CHECK(planLaneDate(stackRequest(units)).trucks[0].stacked.empty());
    LaneDateRequest blankAllowed = stackRequest(units);
    blankAllowed.stacking.blankCriIsStackable = true;
    CHECK(planLaneDate(blankAllowed).trucks[0].stacked.size() == 1);
}

TEST_CASE("UT-63-34 PROPOSED: the unit load's own weight-above limit binds when the master gives one") {
    vector<PlanUnit> units = stackableUnits("A", 11);
    for (PlanUnit& unit : units) unit.maxWeightAbove = Hundredths(20999);  // the top weighs 210 lb
    CHECK(planLaneDate(stackRequest(units)).trucks[0].stacked.empty());
    for (PlanUnit& unit : units) unit.maxWeightAbove = Hundredths(21000);
    CHECK(planLaneDate(stackRequest(units)).trucks[0].stacked.size() == 1);
    StackUnit base{units[0].unit, 9, Hundredths(0), false, false, "", Hundredths(41999)};
    StackUnit top{units[1].unit, 9, Hundredths(0), false, false, ""};
    CHECK(checkStack({base, top, top}, {Hundredths(20000), stackingOn().criSafeLimit, false, {}}).refusal == StackRefusal::UnitLimitExceeded);
}

TEST_CASE("UT-63-35 PROPOSED: a partial unit load rides on top but never carries") {
    vector<PlanUnit> partialBases = stackableUnits("A", 11);
    for (size_t index = 0; index < 10; ++index) partialBases[index].unit.cargoForm = CargoForm::PartialUnitLoadOnDeck;
    const LaneDatePlan refused = planLaneDate(stackRequest(partialBases));
    CHECK(refused.trucks[0].stacked.empty());

    vector<PlanUnit> partialTop = stackableUnits("A", 11);
    partialTop[10].unit.cargoForm = CargoForm::PartialUnitLoadOnDeck;
    const LaneDatePlan taken = planLaneDate(stackRequest(partialTop));
    REQUIRE(taken.trucks[0].stacked.size() == 1);
    CHECK(taken.trucks[0].stacked[0].unitId == "A10");
}

TEST_CASE("UT-63-36 PROPOSED: a unit wider or longer than the unit below it is not stacked on it") {
    vector<PlanUnit> units = stackableUnits("A", 10);
    units.push_back(unitOf("WIDE", ServiceClass::MustGo, 21000, "G1", "B1", 4800, 4100));
    units.back().unit.cri = 9;
    const LaneDatePlan plan = planLaneDate(stackRequest(units));
    CHECK(plan.trucks[0].stacked.empty());
    CHECK(plan.unplaced == vector<size_t>{10});
}

TEST_CASE("UT-63-37 PROPOSED: a unit that may not turn never stands on a turned unit, and its position may not turn") {
    // Twelve turning units fill UFX-7D's floor only all turned (two rows of six); a thirteenth that
    // may turn stands on one of them, one that may not finds no position.
    vector<PlanUnit> units = stackableUnits("A", 13);
    for (PlanUnit& unit : units) unit.rotationAllowed = true;
    const LaneDatePlan turning = planLaneDate(stackRequest(units));
    CHECK(turning.trucks[0].floor.witness.size() == 12);
    CHECK(turning.trucks[0].stacked.size() == 1);
    units[12].rotationAllowed = false;
    const LaneDatePlan fixed = planLaneDate(stackRequest(units));
    CHECK(fixed.trucks[0].stacked.empty());
    CHECK(fixed.unplaced == vector<size_t>{12});

    // A position whose top may not turn is offered to the floor as one that may not turn.
    const LaneDateRequest request = stackRequest(units);
    PlannedTruck truck{request.slots[0], {0, 12}, Hundredths(42000), 200, {}, FullnessLabel::NotFullNoGoodsLeft, {{"A12", "A00", 2}}};
    const vector<FloorItem> items = floorItemsOfTruck(request, truck);
    REQUIRE(items.size() == 1);
    CHECK(items[0].unitId == "A00");
    CHECK_FALSE(items[0].rotationAllowed);
}

TEST_CASE("UT-63-38 PROPOSED: a maximum stack depth caps units per position") {
    vector<PlanUnit> units = stackableUnits("A", 21);
    for (PlanUnit& unit : units) unit.unit.height = Hundredths(3000);  // three make 90 in
    LaneDateRequest request = stackRequest(units);
    CHECK(planLaneDate(request).trucks[0].stacked.size() == 11);
    request.stacking.maxDepth = 2;
    const LaneDatePlan capped = planLaneDate(request);
    CHECK(capped.trucks[0].stacked.size() == 10);
    for (const StackedUnit& unit : capped.trucks[0].stacked) CHECK(unit.level == 2);
}

TEST_CASE("UT-63-39 PROPOSED: a committed candidate carries its stacks, and T3 gets each unit's level and position") {
    PlannedSlot slot = cappedSlot("L1", 0, 100);
    slot.profile.payload = Hundredths(10000000);
    slot.capabilityFingerprint = capabilityFingerprint(slot.profile);
    RunInputs inputs{{}, {slot}, "synthetic"};
    for (int index = 0; index < 12; ++index) {
        inputs.sources.push_back(sourceOf("S" + to_string(10 + index), "L1", "10", 0, 0));
        inputs.sources.back().model.cri = 9;
    }
    RunConfig config = m6Fixtures::config7D();
    config.stacking = stackingOn();
    const RunResult result = runOf(inputs, config);
    const LaneDateOutcome* outcome = outcomeOf(result, "L1", 0);
    REQUIRE(outcome != nullptr);
    REQUIRE(outcome->candidates.size() == 1);
    const CandidateContent& content = result.store.find(outcome->candidates[0])->content();
    CHECK(content.handlingUnits.size() == 12);
    CHECK(content.witness.size() == 10);
    REQUIRE(content.stacked.size() == 2);
    const auto projected = projectForT3(result.store, outcome->candidates[0]);
    REQUIRE(projected.json);
    CHECK_FALSE(validateT3Projection(*projected.json));
    const nlohmann::json root = nlohmann::json::parse(*projected.json);
    map<string, nlohmann::json> byId;
    for (const auto& unit : root.at("handling_units")) byId[unit.at("hu_id").get<string>()] = unit;
    for (const StackedUnit& stacked : content.stacked) {
        const auto& top = byId.at(stacked.unitId);
        const auto& base = byId.at(stacked.baseUnitId);
        CHECK(top.at("stack_level") == 2);
        CHECK(top.at("stacked_on") == stacked.baseUnitId);
        CHECK(base.at("stack_level") == 1);
        CHECK(base.at("stacked_on").is_null());
        CHECK(top.at("advisory_position").at("x_hundredths_in") == base.at("advisory_position").at("x_hundredths_in"));
        CHECK(top.at("advisory_position").at("y_hundredths_in") == base.at("advisory_position").at("y_hundredths_in"));
    }
}

}  // TEST_SUITE
