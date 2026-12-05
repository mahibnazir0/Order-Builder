// MOD-31 m6HandlingUnits and MOD-32 m6Stacks.
#include "doctest.h"
#include "m6Candidate.hpp"
#include "m6FloorChecker.hpp"
#include "m6Fixtures.hpp"
#include "m6HandlingUnits.hpp"
#include "m6Stacks.hpp"
#include "converter.hpp"
#include "m6LaneDatePlanner.hpp"
#include "m6RunOrchestrator.hpp"
#include "m6T3Projection.hpp"
#include "stackRules.hpp"

#include <algorithm>
#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;
using m6Fixtures::cases;

namespace {

const CalendarDate friday = m6Fixtures::day7D;

// UFX-PROD (synthetic): 100 CS per unit load, 2 lb per case, 10 lb deck, one pallet variant.
UnitLoadModel ufxProd() {
    return UnitLoadModel{true, 100, Hundredths(200), Hundredths(1000), "TLD", Hundredths(4800), Hundredths(4000), Hundredths(5000)};
}

HandlingUnitSource source(const char* quantity) {
    return HandlingUnitSource{"P-001", "CS", cases(quantity), friday, friday, ServiceClass::MustGo, HoldReason::Due};
}

HandlingUnitsResult build(const char* quantity, const UnitLoadModel& model = ufxProd()) {
    const Parsed<HandlingUnitsResult> result = buildHandlingUnits(source(quantity), model);
    REQUIRE_MESSAGE(result.ok(), (result.error ? result.error->reason : ""));
    return *result.value;
}

ExactQty totalOf(const vector<HandlingUnitRecord>& units) {
    ExactQty total = cases("0");
    for (const HandlingUnitRecord& unit : units) {
        for (const Constituent& part : unit.constituents) total = *total.plus(part.quantity);
    }
    return total;
}

// UFX-STACK (synthetic): high-cube inside height H = 110.00 in; pairs at H - 0.01, H and H + 0.01.
const Hundredths insideHeight(11000);

StackUnit stackUnit(const string& id, int64_t height, int64_t gross = 50000, int cri = 5, const string& segregation = "S1") {
    HandlingUnitRecord unit{id, CargoForm::WholeUnitLoad, {{id + "-src", "CS", cases("10"), friday, friday, ServiceClass::MustGo, HoldReason::Due}},
                            Hundredths(4800), Hundredths(4000), Hundredths(height), Hundredths(gross), Hundredths(1000), 1};
    return StackUnit{unit, cri, Hundredths(0), true, false, segregation};
}

StackRules ufxStackRules() {
    StackRules rules{insideHeight, vector<Hundredths>(11, Hundredths(150000)), false, {}, false};
    rules.criSafeLimit[2] = Hundredths(40000);
    return rules;
}

ob::UnitLoad m2Load(const StackUnit& unit) {
    ob::UnitLoad load;
    load.id = unit.unit.huId;
    load.footprintLengthIn = 48.0;
    load.footprintWidthIn = 40.0;
    load.heightIn = static_cast<double>(unit.unit.height.count()) / 100.0;
    load.weightLb = static_cast<double>(unit.unit.gross.count()) / 100.0;
    load.ownWeightAboveLb = 0.0;
    load.cri = unit.cri;
    return load;
}

ob::M2Params m2Params() {
    ob::M2Params params;
    params.cri.safeLimitLb.fill(1500.0);
    params.cri.safeLimitLb[2] = 400.0;
    return params;
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-31-01: 200 CS make two whole unit loads") {
    const HandlingUnitsResult result = build("200");
    REQUIRE(result.units.size() == 2);
    for (const HandlingUnitRecord& unit : result.units) {
        CHECK(unit.cargoForm == CargoForm::WholeUnitLoad);
        CHECK(unit.constituents.front().quantity == cases("100"));
    }
}

TEST_CASE("UT-31-02: 250 CS make two whole units and a half unit load on a deck, full footprint and height") {
    const HandlingUnitsResult result = build("250");
    REQUIRE(result.units.size() == 3);
    const HandlingUnitRecord& partial = result.units.back();
    CHECK(partial.cargoForm == CargoForm::PartialUnitLoadOnDeck);
    CHECK(partial.constituents.front().quantity == cases("50"));
    CHECK(partial.footprintLength == Hundredths(4800));
    CHECK(partial.footprintWidth == Hundredths(4000));
    CHECK(partial.height == Hundredths(5000));
}

TEST_CASE("UT-31-03: M5's proportional weight gives 525 lb for 250 CS (M5 pin only, not used by M6)") {
    ob::ProductRecord product;
    product.id = "UFX-PROD";
    product.weight_lb = 2.0;
    product.cases_unit_load = 100;
    product.pallet_id = "TLD";
    product.palletWeightLb = 10.0;
    // Exact, no tolerance: every value here is a whole or half pound, exact in binary floating point.
    // Per unit: 210 + 210 + 105.
    CHECK(ob::Converter::to_weight_lb(1.0, product, {}) == 210.0);
    CHECK(ob::Converter::to_weight_lb(0.5, product, {}) == 105.0);
    const double m5Gross = ob::Converter::to_weight_lb(2.5, product, {});
    CHECK(m5Gross == 525.0);
    CHECK(static_cast<int64_t>(m5Gross * 100) == 52500);
    int64_t m6Total = 0;
    for (const HandlingUnitRecord& unit : build("250").units) m6Total += unit.gross.count();
    CHECK(m6Total == 53000);
}

TEST_CASE("UT-31-13: a partial unit load carries a whole deck: 250 CS weigh 530 lb, and a 527 lb slot refuses them") {
    const HandlingUnitsResult result = build("250");
    REQUIRE(result.units.size() == 3);
    CHECK(result.units[0].gross == Hundredths(21000));
    CHECK(result.units[1].gross == Hundredths(21000));
    CHECK(result.units[2].gross == Hundredths(11000));
    CHECK(result.units[2].tare == Hundredths(1000));
    CHECK(result.units[2].deckCount == 1);
    TrailerProfile light{"P527", Hundredths(100000), Hundredths(10000), Hundredths(11000), Hundredths(52700), nullopt, {}};
    LaneDateRequest request{"L1", friday, {}, BindingMeasure::Weight, {}, {}, {}};
    request.slots.push_back(PlannedSlot{Slot{"S", "L1", friday, 0, "53F", false, 0}, light, capabilityFingerprint(light)});
    for (const HandlingUnitRecord& unit : result.units) request.units.push_back(PlanUnit{unit, {"G", "B", "S"}, false, 100});
    const LaneDatePlan plan = planLaneDate(request);
    REQUIRE(plan.trucks.size() == 1);
    CHECK(plan.trucks[0].unitIndices == vector<size_t>{0, 1});
    CHECK(plan.trucks[0].gross == Hundredths(42000));

    // Through the run: the refused full load leaves no hold and nothing to send; only the two whole
    // units are held, and the half unit on its deck stays unheld.
    RunInputs inputs{{PlanSource{"P-001", "L1", "CS", cases("250"), friday, friday, ufxProd(), {"G", "B", "S"}, false, {}}},
                     {request.slots.front()},
                     "synthetic"};
    RunConfig config;
    config.runId = "run-1";
    config.snapshotFingerprint = "fp";
    const RunResult run = std::move(*runPlan(inputs, config).value);
    const LedgerEntry& entry = *run.ledger.entry({"P-001", "CS"});
    CHECK(entry.heldTotal == cases("200"));
    CHECK(entry.unheld == cases("50"));
    REQUIRE(run.laneDates.size() == 1);
    REQUIRE(run.laneDates[0].candidates.size() == 1);
    const CandidateKey key = run.laneDates[0].candidates[0];
    const vector<HandlingUnitRecord>& held = run.store.find(key)->content().handlingUnits;
    REQUIRE(held.size() == 2);
    int64_t gross = 0;
    for (const HandlingUnitRecord& unit : held) {
        CHECK(unit.cargoForm == CargoForm::WholeUnitLoad);
        CHECK(unit.constituents.front().quantity == cases("100"));
        CHECK(run.ledger.isUnitHeld(unit.huId));
        gross += unit.gross.count();
    }
    CHECK(held[0].huId != held[1].huId);
    CHECK(gross == 42000);
    const T3Projection projection = projectForT3(run.store, key);
    REQUIRE(projection.json);
    CHECK(projection.json->find("PARTIAL_UNIT_LOAD_ON_DECK") == string::npos);
    for (const HandlingUnitRecord& unit : held) CHECK(projection.json->find(unit.huId) != string::npos);
    for (const HandlingUnitRecord& unit : result.units) {
        if (unit.cargoForm == CargoForm::PartialUnitLoadOnDeck) {
            CHECK_FALSE(run.ledger.isUnitHeld(unit.huId));
            CHECK(projection.json->find(unit.huId) == string::npos);
        }
    }
}

TEST_CASE("UT-31-14: the full deck tare decides the best required load at 419.99, 529.99 and 530.00 lb") {
    struct Expected {
        int64_t payload;
        const char* held;
        int64_t gross;
    };
    for (const Expected& expected : {Expected{41999, "150", 32000}, Expected{52999, "200", 42000}, Expected{53000, "250", 53000}}) {
        TrailerProfile profile{"P", Hundredths(100000), Hundredths(10000), Hundredths(11000), Hundredths(expected.payload), nullopt, {}};
        RunInputs inputs{{}, {}, "synthetic"};
        PlanSource source{"P-001", "L1", "CS", cases("250"), friday, friday, ufxProd(), {"G", "B", "S"}, false, {}};
        inputs.sources = {source};
        inputs.slots = {PlannedSlot{Slot{"S", "L1", friday, 0, "53F", false, 0}, profile, capabilityFingerprint(profile)}};
        RunConfig config;
        config.runId = "run-1";
        config.snapshotFingerprint = "fp";
        const RunResult run = std::move(*runPlan(inputs, config).value);
        CAPTURE(expected.payload);
        CHECK(run.ledger.entry({"P-001", "CS"})->heldTotal == cases(expected.held));
        CHECK(*run.ledger.entry({"P-001", "CS"})->heldTotal.plus(run.ledger.entry({"P-001", "CS"})->unheld) == cases("250"));
        REQUIRE(run.laneDates.size() == 1);
        REQUIRE(run.laneDates[0].candidates.size() == 1);
        int64_t gross = 0;
        for (const HandlingUnitRecord& unit : run.store.find(run.laneDates[0].candidates[0])->content().handlingUnits) gross += unit.gross.count();
        CHECK(gross == expected.gross);
    }
}

TEST_CASE("UT-31-12: two sources with identical 50 CS remainders keep two partial unit loads; none is combined") {
    TrailerProfile roomy{"P", Hundredths(100000), Hundredths(10000), Hundredths(11000), Hundredths(4500000), nullopt, {}};
    RunInputs inputs{{}, {}, "synthetic"};
    for (const char* id : {"P-001", "P-002"}) inputs.sources.push_back(PlanSource{id, "L1", "CS", cases("250"), friday, friday, ufxProd(), {"G", "B", "S"}, false, {}});
    inputs.slots = {PlannedSlot{Slot{"S", "L1", friday, 0, "53F", false, 0}, roomy, capabilityFingerprint(roomy)}};
    RunConfig config;
    config.runId = "run-1";
    config.snapshotFingerprint = "fp";
    const RunResult run = std::move(*runPlan(inputs, config).value);
    REQUIRE(run.laneDates.size() == 1);
    REQUIRE(run.laneDates[0].candidates.size() == 1);
    const vector<HandlingUnitRecord>& units = run.store.find(run.laneDates[0].candidates[0])->content().handlingUnits;
    CHECK(units.size() == 6);
    vector<string> partialSources;
    for (const HandlingUnitRecord& unit : units) {
        REQUIRE(unit.constituents.size() == 1);
        if (unit.cargoForm != CargoForm::PartialUnitLoadOnDeck) continue;
        partialSources.push_back(unit.constituents.front().sourceRowId);
        CHECK(unit.constituents.front().quantity == cases("50"));
        CHECK(unit.deckCount == 1);
    }
    sort(partialSources.begin(), partialSources.end());
    CHECK(partialSources == vector<string>{"P-001", "P-002"});
    for (const char* id : {"P-001", "P-002"}) CHECK(run.ledger.entry({id, "CS"})->heldTotal == cases("250"));
}

TEST_CASE("UT-31-04: the constituents sum to the source quantity exactly") {
    for (const char* quantity : {"200", "250", "50", "0.5", "123.45", "1000.01"}) {
        CAPTURE(quantity);
        const HandlingUnitsResult result = build(quantity);
        CHECK(totalOf(result.units) == cases(quantity));
        for (const HandlingUnitRecord& unit : result.units) CHECK(unit.constituents.front().sourceRowId == "P-001");
    }
}

TEST_CASE("UT-31-05: an unmapped form gives one NEEDS_MAPPING unit carrying the quantity and no geometry") {
    UnitLoadModel model = ufxProd();
    model.formKnown = false;
    const HandlingUnitsResult result = build("250", model);
    REQUIRE(result.units.size() == 1);
    CHECK(result.units[0].cargoForm == CargoForm::NeedsMapping);
    CHECK(result.units[0].constituents.front().quantity == cases("250"));
    CHECK(result.units[0].footprintLength.count() == 0);
    REQUIRE(result.messages.size() == 1);
    CHECK(result.messages[0].code == MessageCode::E_CARGO_FORM_UNMAPPED);
    CHECK(result.messages[0].sourceRows == vector<string>{"P-001"});
}

TEST_CASE("UT-31-06: a candidate holding a NEEDS_MAPPING unit is never Fits") {
    UnitLoadModel model = ufxProd();
    model.formKnown = false;
    vector<FloorItem> items;
    for (const HandlingUnitRecord& unit : build("250").units) items.push_back({unit.huId, unit.footprintLength, unit.footprintWidth, true, true});
    HandlingUnitSource unmapped = source("10");
    unmapped.sourceRowId = "P-002";
    const HandlingUnitsResult unmappedUnits = *buildHandlingUnits(unmapped, model).value;
    REQUIRE(unmappedUnits.units.size() == 1);
    for (const HandlingUnitRecord& unit : unmappedUnits.units) {
        items.push_back({unit.huId, unit.footprintLength, unit.footprintWidth, true, unit.cargoForm != CargoForm::NeedsMapping});
    }
    const Parsed<FloorResult> checked = checkFloor(items, Hundredths(63600), Hundredths(10000));
    REQUIRE(checked.ok());
    const FloorResult result = *checked.value;
    CHECK(result.verdict != FloorVerdict::Fits);
}

TEST_CASE("UT-31-07: a remainder never becomes a deckless form") {
    const HandlingUnitsResult result = build("250");
    for (const HandlingUnitRecord& unit : result.units) {
        CHECK((unit.cargoForm == CargoForm::WholeUnitLoad || unit.cargoForm == CargoForm::PartialUnitLoadOnDeck));
    }
}

TEST_CASE("UT-31-08: a pallet code alone does not put a deck under the unit") {
    UnitLoadModel model = ufxProd();
    model.deckTare.reset();
    const HandlingUnitsResult result = build("250", model);
    for (const HandlingUnitRecord& unit : result.units) {
        CHECK(unit.deckCount == 0);
        CHECK(unit.tare.count() == 0);
    }
    CHECK(result.units[0].gross == Hundredths(20000));
    CHECK(result.units[2].gross == Hundredths(10000));
}

TEST_CASE("UT-31-09: a requested HAND_STACKED form is refused") {
    UnitLoadModel model = ufxProd();
    model.requestedForm = "HAND_STACKED";
    const Parsed<HandlingUnitsResult> result = buildHandlingUnits(source("250"), model);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error->field == "requestedForm");
}

TEST_CASE("UT-31-10: splitting a unit is E_SPLIT_NOT_SUPPORTED") {
    CHECK(requestSplit(build("200").units.front()) == MessageCode::E_SPLIT_NOT_SUPPORTED);
}

TEST_CASE("UT-31-11: a remainder is its own partial pallet: one deck, the full tare and the full footprint") {
    // 250 CS at 100 per unit load: two whole unit loads and 50 CS on a deck of its own.
    const HandlingUnitsResult result = build("250");
    REQUIRE(result.units.size() == 3);
    const HandlingUnitRecord& partial = result.units[2];
    CHECK(partial.cargoForm == CargoForm::PartialUnitLoadOnDeck);
    REQUIRE(partial.constituents.size() == 1);
    CHECK(partial.constituents.front().quantity == cases("50"));
    CHECK(partial.deckCount == 1);
    CHECK(partial.tare == Hundredths(1000));
    CHECK(partial.gross == Hundredths(50 * 200 + 1000));
    CHECK(partial.footprintLength == result.units[0].footprintLength);
    CHECK(partial.footprintWidth == result.units[0].footprintWidth);
    CHECK(partial.height == result.units[0].height);
}

TEST_CASE("m6HandlingUnits: negative, zero and out-of-range inputs are refused") {
    CHECK_FALSE(buildHandlingUnits(source("-1"), ufxProd()).ok());
    CHECK_FALSE(buildHandlingUnits(source("0"), ufxProd()).ok());
    for (const int64_t perUnit : {0, -100}) {
        UnitLoadModel model = ufxProd();
        model.casesPerUnitLoad = perUnit;
        CHECK_FALSE(buildHandlingUnits(source("250"), model).ok());
    }
    UnitLoadModel negativeWeight = ufxProd();
    negativeWeight.caseWeight = Hundredths(-1);
    CHECK_FALSE(buildHandlingUnits(source("250"), negativeWeight).ok());
    UnitLoadModel negativeTare = ufxProd();
    negativeTare.deckTare = Hundredths(-1);
    CHECK_FALSE(buildHandlingUnits(source("250"), negativeTare).ok());
    UnitLoadModel flat = ufxProd();
    flat.height = Hundredths(0);
    CHECK_FALSE(buildHandlingUnits(source("250"), flat).ok());
    UnitLoadModel heavy = ufxProd();
    heavy.caseWeight = Hundredths(numeric_limits<int64_t>::max() / 10);
    CHECK_FALSE(buildHandlingUnits(source("250"), heavy).ok());
}

TEST_CASE("UT-32-01: regrouping keeps the constituent multiset exactly") {
    const vector<vector<StackUnit>> proposed = {{stackUnit("A", 5500), stackUnit("B", 5500)}, {stackUnit("C", 4000), stackUnit("D", 4000)}};
    const RebuildResult result = rebuildStacks(proposed, ufxStackRules(), 2, "L1", friday);
    vector<string> before;
    vector<string> after;
    for (const auto& stack : proposed) for (const StackUnit& unit : stack) before.push_back(unit.unit.constituents.front().sourceRowId);
    for (const auto& stack : result.positions) for (const StackUnit& unit : stack) after.push_back(unit.unit.constituents.front().sourceRowId);
    sort(before.begin(), before.end());
    sort(after.begin(), after.end());
    CHECK(before == after);
    CHECK(result.notHeld.empty());
}

TEST_CASE("UT-32-02: a stack's height, weight and tare are recomputed from its units") {
    const StackCheck check = checkStack({stackUnit("A", 4000, 30000), stackUnit("B", 4500, 20000)}, ufxStackRules());
    CHECK(check.admissible);
    CHECK(check.height == Hundredths(8500));
    CHECK(check.gross == Hundredths(50000));
    CHECK(check.tare == Hundredths(2000));
}

TEST_CASE("UT-32-03: a regrouped load is a new revision and the old one goes stale") {
    CandidateStore store("run-1", "snapshot-F");
    CandidateContent content{"L1", friday, {"UNMAPPED", "AUTHORIZED", DateStatus::Authorized}, {"S1", 0, "53F", nullopt, "fp"},
                             BindingMeasure::Cube, {stackUnit("A", 5500).unit, stackUnit("B", 5500).unit}, {true, FloorVerdict::Fits, true, true},
                             "proof-1", {}};
    const CandidateKey first = *store.create(content).value;
    content.geometryProofId = "proof-2";
    const CandidateKey second = *store.revise(first, content).value;
    CHECK(second.revision == 2);
    CHECK(store.find(first)->statuses().stale);
    CHECK(store.find(second)->content().geometryProofId == "proof-2");
}

TEST_CASE("UT-32-04: a pair 0.01 in below the inside height is admissible") {
    CHECK(checkStack({stackUnit("A", 5500), stackUnit("B", 5499)}, ufxStackRules()).admissible);
}

TEST_CASE("UT-32-05: a pair exactly at the inside height is E_HEIGHT_AT_LIMIT_UNRESOLVED and not admissible") {
    const StackCheck check = checkStack({stackUnit("A", 5500), stackUnit("B", 5500)}, ufxStackRules());
    CHECK_FALSE(check.admissible);
    CHECK(check.refusal == StackRefusal::HeightAtLimit);
    const RebuildResult rebuilt = rebuildStacks({{stackUnit("A", 5500), stackUnit("B", 5500)}}, ufxStackRules(), 0, "L1", friday);
    REQUIRE(rebuilt.messages.size() == 1);
    CHECK(rebuilt.messages[0].code == MessageCode::E_HEIGHT_AT_LIMIT_UNRESOLVED);
}

TEST_CASE("UT-32-05: m6.stacking.allowExactInsideHeight true admits a pair exactly at the inside height, never above it") {
    CHECK_FALSE(ufxStackRules().allowExactInsideHeight);
    StackRules allowed = ufxStackRules();
    allowed.allowExactInsideHeight = true;
    const StackCheck exact = checkStack({stackUnit("A", 5500), stackUnit("B", 5500)}, allowed);
    CHECK(exact.admissible);
    CHECK(exact.height == insideHeight);
    CHECK(checkStack({stackUnit("A", 5500), stackUnit("B", 5499)}, allowed).admissible);
    const StackCheck above = checkStack({stackUnit("A", 5500), stackUnit("B", 5501)}, allowed);
    CHECK_FALSE(above.admissible);
    CHECK(above.refusal == StackRefusal::AboveHeight);
    const RebuildResult rebuilt = rebuildStacks({{stackUnit("A", 5500), stackUnit("B", 5500)}}, allowed, 0, "L1", friday);
    REQUIRE(rebuilt.positions.size() == 1);
    CHECK(rebuilt.positions[0].size() == 2);
    CHECK(rebuilt.messages.empty());
}

TEST_CASE("UT-32-06: an at-limit pair with a free floor position becomes two single positions") {
    const RebuildResult result = rebuildStacks({{stackUnit("A", 5500), stackUnit("B", 5500)}}, ufxStackRules(), 1, "L1", friday);
    REQUIRE(result.positions.size() == 2);
    CHECK(result.positions[0].size() == 1);
    CHECK(result.positions[1].size() == 1);
    CHECK(result.notHeld.empty());
}

TEST_CASE("UT-32-07: an at-limit pair with no free position is not held, never counted legal") {
    const RebuildResult result = rebuildStacks({{stackUnit("A", 5500), stackUnit("B", 5500)}}, ufxStackRules(), 0, "L1", friday);
    CHECK(result.positions.empty());
    CHECK(result.notHeld == vector<string>{"A", "B"});
    CHECK(result.messages[0].lane == "L1");
    CHECK(result.messages[0].date == friday);
}

TEST_CASE("UT-32-08: the at-limit pair never survives as one stack into a load") {
    for (const size_t free : {0, 1, 5}) {
        const RebuildResult result = rebuildStacks({{stackUnit("A", 5500), stackUnit("B", 5500)}}, ufxStackRules(), free, "L1", friday);
        for (const auto& position : result.positions) CHECK(position.size() == 1);
    }
}

TEST_CASE("UT-32-09: a pair 0.01 in above the inside height is refused") {
    const StackCheck check = checkStack({stackUnit("A", 5500), stackUnit("B", 5501)}, ufxStackRules());
    CHECK(check.refusal == StackRefusal::AboveHeight);
    CHECK_FALSE(check.m2WouldAccept);
}

TEST_CASE("UT-32-10: the report names where M2 would have accepted the at-limit pair") {
    const vector<StackUnit> pair = {stackUnit("A", 5500), stackUnit("B", 5500)};
    CHECK(checkStack(pair, ufxStackRules()).m2WouldAccept);
    CHECK(ob::canStack(m2Load(pair[0]), m2Load(pair[1]), m2Params(), 110.0).isFeasible);
    const RebuildResult result = rebuildStacks({pair}, ufxStackRules(), 0, "L1", friday);
    REQUIRE(result.m2Differences.size() == 1);
    CHECK(result.m2Differences[0].find("M2 accepts equality") != string::npos);
}

TEST_CASE("UT-32-11: a load above the bottom unit's CRI limit is refused, as M2's rule does") {
    const vector<StackUnit> heavy = {stackUnit("A", 4000, 50000, 2), stackUnit("B", 4000, 40001)};
    const vector<StackUnit> light = {stackUnit("A", 4000, 50000, 2), stackUnit("B", 4000, 40000)};
    CHECK(checkStack(heavy, ufxStackRules()).refusal == StackRefusal::CriExceeded);
    CHECK(checkStack(light, ufxStackRules()).admissible);
    CHECK(ob::canStack(m2Load(heavy[0]), m2Load(heavy[1]), m2Params(), 110.0).reason == ob::StackFeasibility::Reason::CriExceeded);
    CHECK(ob::canStack(m2Load(light[0]), m2Load(light[1]), m2Params(), 110.0).isFeasible);
    const vector<StackUnit> blank = {stackUnit("A", 4000, 50000, 0), stackUnit("B", 4000)};
    CHECK(checkStack(blank, ufxStackRules()).refusal == StackRefusal::BlankCri);
}

TEST_CASE("UT-32-12: two units of a do-not-mix pair are never one stack") {
    StackRules rules = ufxStackRules();
    rules.doNotMix.insert({"S20|2027", "S21|2027"});
    CHECK(checkStack({stackUnit("A", 4000, 30000, 5, "S21|2027"), stackUnit("B", 4000, 30000, 5, "S20|2027")}, rules).refusal ==
          StackRefusal::DoNotMix);
}

TEST_CASE("UT-32-13: a stack needing an orientation the product forbids is refused") {
    StackUnit turned = stackUnit("B", 4000);
    turned.rotationAllowed = false;
    turned.needsRotationInStack = true;
    CHECK(checkStack({stackUnit("A", 4000), turned}, ufxStackRules()).refusal == StackRefusal::OrientationNotAllowed);
}

TEST_CASE("UT-32-14: different footprints in one stack are not refused: FootprintMismatch stays reserved") {
    StackUnit smaller = stackUnit("B", 4000);
    smaller.unit.footprintLength = Hundredths(4000);
    CHECK(checkStack({stackUnit("A", 4000), smaller}, ufxStackRules()).admissible);
}

}  // TEST_SUITE
