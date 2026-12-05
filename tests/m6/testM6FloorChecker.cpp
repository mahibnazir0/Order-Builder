// MOD-43 m6FloorChecker: the four stages, honest verdicts and budgets.
#include "doctest.h"
#include <limits>
#include "m6FloorChecker.hpp"
#include "m6Fixtures.hpp"
#include "m6Oracles.hpp"

#include <algorithm>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

const Hundredths hundredInches(10000);
const Hundredths paperLength(63600);

FloorResult check(const vector<FloorItem>& items, Hundredths length, Hundredths width, const FloorConfig& config = {}) {
    const Parsed<FloorResult> result = checkFloor(items, length, width, config);
    REQUIRE_MESSAGE(result.ok(), (result.error ? result.error->reason : ""));
    return *result.value;
}

FloorConfig onlyStages(bool necessary, bool rows, bool templates, bool search) {
    FloorConfig config;
    config.stagesEnabled = {necessary, rows, templates, search};
    return config;
}

const StageRecord& stageOf(const FloorResult& result, FloorStage stage) { return result.stages[static_cast<size_t>(stage)]; }

bool raised(const FloorResult& result, MessageCode code) {
    return find(result.raised.begin(), result.raised.end(), code) != result.raised.end();
}

bool witnessAccepted(const FloorResult& result, const vector<FloorItem>& items, Hundredths length, Hundredths width) {
    ValidatorRequest request{{}, length, width};
    for (const FloorItem& item : items) request.items.push_back({item.unitId, item.length, item.width, item.rotationAllowed});
    return validateWitness(request, result.witness).accepted;
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-43-01: a unit that fits in no orientation does not fit, proven at stage 0") {
    const FloorResult result = check(m6Fixtures::bigUnits(), hundredInches, hundredInches);
    CHECK(result.verdict == FloorVerdict::DoesNotFit);
    CHECK(result.decidedAt == FloorStage::NecessaryConditions);
    CHECK(result.proof == "fits in no allowed orientation: B01");
    CHECK(result.complete);
}

TEST_CASE("UT-43-02: units whose area exceeds the floor do not fit, proven at stage 0") {
    const FloorResult result = check(m6Fixtures::identicalUnits("A", 3, 6000, 6000), hundredInches, hundredInches);
    CHECK(result.verdict == FloorVerdict::DoesNotFit);
    CHECK(result.decidedAt == FloorStage::NecessaryConditions);
    CHECK(result.proof == "area 108000000 > 100000000");
}

TEST_CASE("UT-43-03: four 48 x 39 units fit by the row model in two rows 78 in deep") {
    const vector<FloorItem> units = m6Fixtures::identicalUnits("U", 4, 4800, 3900);
    const FloorResult result = check(units, paperLength, hundredInches);
    CHECK(result.verdict == FloorVerdict::Fits);
    CHECK(result.decidedAt == FloorStage::RowModel);
    CHECK(result.proof == "row model: total depth 7800");
    CHECK(witnessAccepted(result, units, paperLength, hundredInches));
}

TEST_CASE("UT-43-04: the pinwheel fits where the row model cannot") {
    const FloorResult result = check(m6Fixtures::pinUnits(), m6Fixtures::pinSide, m6Fixtures::pinSide);
    CHECK(result.rowModelNoFit);
    CHECK(stageOf(result, FloorStage::RowModel).outcome == StageOutcome::RowModelNoFit);
    CHECK(result.verdict == FloorVerdict::Fits);
    CHECK(result.decidedAt == FloorStage::BlockTemplates);
    CHECK(result.proof == "block template: pinwheel");
    CHECK(witnessAccepted(result, m6Fixtures::pinUnits(), m6Fixtures::pinSide, m6Fixtures::pinSide));
}

TEST_CASE("UT-43-05: a row-model failure alone is Undecided, never DoesNotFit") {
    const FloorResult result =
        check(m6Fixtures::pinUnits(), m6Fixtures::pinSide, m6Fixtures::pinSide, onlyStages(true, true, false, false));
    CHECK(result.verdict == FloorVerdict::Undecided);
    CHECK(result.rowModelNoFit);
    CHECK_FALSE(result.complete);
    CHECK(result.stopReason.find("row model only") == 0);
    CHECK(raised(result, MessageCode::W_GEOMETRY_UNDECIDED));
}

TEST_CASE("UT-43-06: two 60 x 60 units on 100 x 100 do not fit, proven only by the exhausted search") {
    const FloorResult result = check(m6Fixtures::two60Units(), hundredInches, hundredInches);
    CHECK(stageOf(result, FloorStage::NecessaryConditions).outcome == StageOutcome::NoResult);
    CHECK(stageOf(result, FloorStage::RowModel).outcome == StageOutcome::RowModelNoFit);
    CHECK(result.verdict == FloorVerdict::DoesNotFit);
    CHECK(result.decidedAt == FloorStage::GeneralSearch);
    CHECK(result.complete);
}

TEST_CASE("UT-43-06: with the general search off, two 60 x 60 units stay Undecided") {
    const FloorResult result = check(m6Fixtures::two60Units(), hundredInches, hundredInches, onlyStages(true, true, true, false));
    CHECK(result.verdict == FloorVerdict::Undecided);
}

TEST_CASE("UT-43-07: an exhausted budget leaves CON21 Undecided and keeps the checked 19-unit incumbent") {
    vector<FloorItem> nineteen = m6Fixtures::con21Units();
    nineteen.erase(nineteen.begin() + 19, nineteen.end());
    const FloorResult partial = check(nineteen, m6Fixtures::con21Length, m6Fixtures::con21Width);
    REQUIRE(partial.verdict == FloorVerdict::Fits);
    CHECK(partial.decidedAt == FloorStage::RowModel);

    FloorConfig config = onlyStages(true, true, false, true);
    config.budget.searchNodes = 1000;
    Incumbent incumbent{{}, partial.witness};
    for (const FloorItem& unit : nineteen) incumbent.unitIds.push_back(unit.unitId);
    config.incumbent = incumbent;
    const FloorResult result = check(m6Fixtures::con21Units(), m6Fixtures::con21Length, m6Fixtures::con21Width, config);
    CHECK(result.verdict == FloorVerdict::Undecided);
    CHECK(result.rowModelNoFit);
    CHECK(stageOf(result, FloorStage::GeneralSearch).outcome == StageOutcome::BudgetStop);
    CHECK(result.stopReason == "work budget exhausted");
    CHECK(raised(result, MessageCode::W_GEOMETRY_UNDECIDED));
    REQUIRE(result.incumbent);
    CHECK(result.incumbent->unitIds.size() == 19);
    CHECK(result.incumbent->witness.size() == 19);
}

TEST_CASE("UT-43-07: an incumbent the validator rejects is refused") {
    FloorConfig config;
    config.incumbent = Incumbent{{"C01", "C02"}, {m6Fixtures::con21Witness()[0], m6Fixtures::con21Witness()[0]}};
    CHECK_FALSE(checkFloor(m6Fixtures::con21Units(), m6Fixtures::con21Length, m6Fixtures::con21Width, config).ok());
}

TEST_CASE("UT-43-08: all 21 constructed positions fit by the two-lane interlock template") {
    const FloorResult result = check(m6Fixtures::con21Units(), m6Fixtures::con21Length, m6Fixtures::con21Width);
    CHECK(result.verdict == FloorVerdict::Fits);
    CHECK(result.decidedAt == FloorStage::BlockTemplates);
    CHECK(result.witness.size() == 21);
    CHECK(witnessAccepted(result, m6Fixtures::con21Units(), m6Fixtures::con21Length, m6Fixtures::con21Width));
}

TEST_CASE("UT-43-09: the wall-clock safety stop gives Undecided and W_TIME_LIMIT_HIT, not replay-comparable") {
    FloorConfig config = onlyStages(true, true, false, true);
    config.safetyStop = [] { return true; };
    const FloorResult result = check(m6Fixtures::con21Units(), m6Fixtures::con21Length, m6Fixtures::con21Width, config);
    CHECK(result.verdict == FloorVerdict::Undecided);
    CHECK(raised(result, MessageCode::W_TIME_LIMIT_HIT));
    CHECK_FALSE(result.replayComparable);
    CHECK(stageOf(result, FloorStage::RowModel).outcome == StageOutcome::SafetyStop);
    CHECK_FALSE(stageOf(result, FloorStage::GeneralSearch).ran);
}

TEST_CASE("UT-43-10: 1, 2, 4 and 8 concurrent runs give the identical result and witness") {
    const FloorResult reference = check(m6Fixtures::con21Units(), m6Fixtures::con21Length, m6Fixtures::con21Width);
    for (const size_t workers : {1, 2, 4, 8}) {
        vector<FloorResult> results(workers);
        vector<thread> threads;
        for (size_t worker = 0; worker < workers; ++worker) {
            threads.emplace_back([&, worker] {
                results[worker] = *checkFloor(m6Fixtures::con21Units(), m6Fixtures::con21Length, m6Fixtures::con21Width).value;
            });
        }
        for (thread& each : threads) each.join();
        for (const FloorResult& result : results) {
            REQUIRE(result.witness.size() == reference.witness.size());
            for (size_t index = 0; index < result.witness.size(); ++index) {
                CHECK(result.witness[index].unitId == reference.witness[index].unitId);
                CHECK(result.witness[index].x == reference.witness[index].x);
                CHECK(result.witness[index].y == reference.witness[index].y);
            }
        }
    }
}

TEST_CASE("UT-43-11: budgets count work, so a slower machine gives the same result") {
    FloorConfig config = onlyStages(true, true, false, true);
    config.budget.searchNodes = 5000;
    const FloorResult fast = check(m6Fixtures::con21Units(), m6Fixtures::con21Length, m6Fixtures::con21Width, config);
    config.safetyStop = [] {
        this_thread::sleep_for(chrono::microseconds(200));
        return false;
    };
    const FloorResult slow = check(m6Fixtures::con21Units(), m6Fixtures::con21Length, m6Fixtures::con21Width, config);
    CHECK(slow.verdict == fast.verdict);
    CHECK(stageOf(slow, FloorStage::GeneralSearch).workCount == stageOf(fast, FloorStage::GeneralSearch).workCount);
}

TEST_CASE("UT-43-12: each stage records whether it ran, completed, and its work count") {
    const FloorResult result = check(m6Fixtures::pinUnits(), m6Fixtures::pinSide, m6Fixtures::pinSide);
    CHECK(stageOf(result, FloorStage::NecessaryConditions).ran);
    CHECK(stageOf(result, FloorStage::NecessaryConditions).completed);
    CHECK(stageOf(result, FloorStage::NecessaryConditions).workCount == 4);
    CHECK(stageOf(result, FloorStage::RowModel).completed);
    CHECK(stageOf(result, FloorStage::RowModel).workCount > 0);
    CHECK(stageOf(result, FloorStage::BlockTemplates).outcome == StageOutcome::FitsFound);
    CHECK_FALSE(stageOf(result, FloorStage::GeneralSearch).ran);
    const FloorResult skipped =
        check(m6Fixtures::pinUnits(), m6Fixtures::pinSide, m6Fixtures::pinSide, onlyStages(true, false, true, true));
    CHECK(stageOf(skipped, FloorStage::RowModel).outcome == StageOutcome::Skipped);
}

TEST_CASE("UT-43-13: a witness the validator rejects is an internal error, never Fits") {
    FloorConfig config;
    config.corruptWitnessForTest = [](vector<Placement>& witness) { witness[1].x = witness[0].x; witness[1].y = witness[0].y; };
    const FloorResult result = check(m6Fixtures::pinUnits(), m6Fixtures::pinSide, m6Fixtures::pinSide, config);
    CHECK(result.internalError);
    CHECK(result.verdict != FloorVerdict::Fits);
    CHECK(result.witness.empty());
}

TEST_CASE("UT-43-14: stage 1 given an optimized catalogue is refused") {
    FloorConfig config;
    config.stage1Catalogue = CatalogueKind::Optimized;
    CHECK_FALSE(checkFloor(m6Fixtures::pinUnits(), m6Fixtures::pinSide, m6Fixtures::pinSide, config).ok());
}

TEST_CASE("UT-43-15: an empty unit set is refused, so no candidate is checked (proposal, needs agreement)") {
    CHECK_FALSE(checkFloor({}, hundredInches, hundredInches).ok());
}

TEST_CASE("UT-43-16: a set holding a unit without geometry is never Fits") {
    vector<FloorItem> units = m6Fixtures::identicalUnits("U", 2, 4800, 3900);
    units.push_back({"MAP", Hundredths(0), Hundredths(0), false, false});
    const FloorResult result = check(units, paperLength, hundredInches);
    CHECK(result.verdict == FloorVerdict::Undecided);
    CHECK(result.stopReason == "unit without geometry: MAP");
}

TEST_CASE("UT-43-17: the constructed 21-position case (UFX-CON21, CONSTRUCTED) fits, checked by an independent oracle") {
    // Stands in for the historical fat-thin case, which was never recovered.
    const auto plainOf = [](const vector<Placement>& witness) {
        vector<m6Oracles::PlacedRectangle> placed;
        for (const Placement& placement : witness) {
            placed.push_back({placement.unitId, placement.x.count(), placement.y.count(), placement.xExtent.count(), placement.yExtent.count()});
        }
        return placed;
    };
    const auto everyUnitOnceAsFortyByFortyEight = [](const vector<m6Oracles::PlacedRectangle>& placed) {
        set<string> ids;
        for (const m6Oracles::PlacedRectangle& rectangle : placed) {
            if (!ids.insert(rectangle.id).second) return false;
            if (min(rectangle.xExtent, rectangle.yExtent) != 4000 || max(rectangle.xExtent, rectangle.yExtent) != 4800) return false;
        }
        return ids.size() == 21;
    };
    const long long length = m6Fixtures::con21Length.count();
    const long long width = m6Fixtures::con21Width.count();
    const vector<m6Oracles::PlacedRectangle> fixture = plainOf(m6Fixtures::con21Witness());
    CHECK(everyUnitOnceAsFortyByFortyEight(fixture));
    CHECK(m6Oracles::insideAndDisjoint(fixture, length, width));

    const FloorResult result = check(m6Fixtures::con21Units(), m6Fixtures::con21Length, m6Fixtures::con21Width);
    REQUIRE(result.verdict == FloorVerdict::Fits);
    const vector<m6Oracles::PlacedRectangle> found = plainOf(result.witness);
    CHECK(everyUnitOnceAsFortyByFortyEight(found));
    CHECK(m6Oracles::insideAndDisjoint(found, length, width));

    // The oracle can refuse: one unit moved 0.01 in onto its neighbour, or a floor 0.01 in too narrow
    // for the 92.00 in the bands reach.
    vector<m6Oracles::PlacedRectangle> overlapping = fixture;
    overlapping[1].x -= 1;
    CHECK_FALSE(m6Oracles::insideAndDisjoint(overlapping, length, width));
    CHECK(m6Oracles::insideAndDisjoint(fixture, length, 9200));
    CHECK_FALSE(m6Oracles::insideAndDisjoint(fixture, length, 9199));
}

TEST_CASE("UT-43-18: a row catalogue cut short by its budget, with no other stage, is Undecided") {
    FloorConfig config = onlyStages(true, true, false, false);
    config.budget.rowSequences = 1;
    const FloorResult result = check(m6Fixtures::pinUnits(), m6Fixtures::pinSide, m6Fixtures::pinSide, config);
    CHECK(result.verdict == FloorVerdict::Undecided);
    CHECK_FALSE(result.rowModelNoFit);
    CHECK(stageOf(result, FloorStage::RowModel).outcome == StageOutcome::BudgetStop);
}

TEST_CASE("UT-43-19: 30 rotatable 48 x 40 units fit in 600 in of a 630 in floor; 31 never reads Fits") {
    FloorConfig config;
    config.budget.searchNodes = 20000;
    const FloorResult thirty = check(m6Fixtures::identicalUnits("U", 30, 4800, 4000), Hundredths(63000), hundredInches, config);
    CHECK(thirty.verdict == FloorVerdict::Fits);
    CHECK(witnessAccepted(thirty, m6Fixtures::identicalUnits("U", 30, 4800, 4000), Hundredths(63000), hundredInches));
    for (const size_t workers : {1, 8}) {
        vector<FloorResult> results(workers);
        vector<thread> threads;
        for (size_t worker = 0; worker < workers; ++worker) {
            threads.emplace_back([&, worker] {
                results[worker] = *checkFloor(m6Fixtures::identicalUnits("U", 31, 4800, 4000), Hundredths(63000), hundredInches, config).value;
            });
        }
        for (thread& each : threads) each.join();
        for (const FloorResult& result : results) {
            CAPTURE(workers);
            CHECK(result.verdict != FloorVerdict::Fits);
            if (result.verdict == FloorVerdict::Undecided) CHECK_FALSE(result.complete);
            CHECK(result.verdict == results.front().verdict);
        }
    }
}

TEST_CASE("UT-43-20: PIN5 fits by its witness, stays Undecided on rows alone, and is DoesNotFit on 99.99 in by area") {
    ValidatorRequest request{{}, hundredInches, hundredInches};
    for (const FloorItem& unit : m6Fixtures::pin5Units()) request.items.push_back({unit.unitId, unit.length, unit.width, true});
    const WitnessVerdict witness = validateWitness(request, m6Fixtures::pin5Witness());
    CHECK(witness.accepted);
    CHECK(witness.pairChecks == 10);

    const FloorResult rowsOnly = check(m6Fixtures::pin5Units(), hundredInches, hundredInches, onlyStages(true, true, false, false));
    CHECK(rowsOnly.verdict == FloorVerdict::Undecided);
    CHECK(rowsOnly.rowModelNoFit);

    const FloorResult narrower = check(m6Fixtures::pin5Units(), Hundredths(9999), hundredInches);
    CHECK(narrower.verdict == FloorVerdict::DoesNotFit);
    CHECK(narrower.decidedAt == FloorStage::NecessaryConditions);
}

TEST_CASE("UT-43-20 R03: the general search finds a PIN5 layout itself, and a stop before it is Undecided") {
    const FloorResult found = check(m6Fixtures::pin5Units(), hundredInches, hundredInches, onlyStages(true, true, false, true));
    CHECK(stageOf(found, FloorStage::RowModel).outcome == StageOutcome::RowModelNoFit);
    REQUIRE(found.verdict == FloorVerdict::Fits);
    CHECK(found.decidedAt == FloorStage::GeneralSearch);
    CHECK(witnessAccepted(found, m6Fixtures::pin5Units(), hundredInches, hundredInches));
    FloorConfig stopped = onlyStages(true, true, false, true);
    stopped.budget.searchNodes = 3;
    const FloorResult early = check(m6Fixtures::pin5Units(), hundredInches, hundredInches, stopped);
    CHECK(early.verdict == FloorVerdict::Undecided);
    CHECK(stageOf(early, FloorStage::GeneralSearch).outcome == StageOutcome::BudgetStop);
}

TEST_CASE("UT-43-21: equal footprints with different rotation rights fit only when the rotatable one turns") {
    // 100 in across (y) by 60 in along (x); each unit 60 across by 40 along unturned.
    const FloorItem fixedA{"A", Hundredths(4000), Hundredths(6000), false, true};
    const FloorItem turnableB{"B", Hundredths(4000), Hundredths(6000), true, true};
    for (const bool reversed : {false, true}) {
        const vector<FloorItem> mixed = reversed ? vector<FloorItem>{turnableB, fixedA} : vector<FloorItem>{fixedA, turnableB};
        const FloorResult result = check(mixed, Hundredths(6000), hundredInches);
        CAPTURE(reversed);
        REQUIRE(result.verdict == FloorVerdict::Fits);
        CHECK(witnessAccepted(result, mixed, Hundredths(6000), hundredInches));
        for (const Placement& placement : result.witness) CHECK(placement.rotated == (placement.unitId == "B"));
    }
    ValidatorRequest oracle{{{"A", Hundredths(4000), Hundredths(6000), false}, {"B", Hundredths(4000), Hundredths(6000), true}},
                            Hundredths(6000), hundredInches};
    CHECK(validateWitness(oracle, {{"A", Hundredths(0), Hundredths(0), Hundredths(4000), Hundredths(6000), false},
                                   {"B", Hundredths(0), Hundredths(6000), Hundredths(6000), Hundredths(4000), true}})
              .accepted);
    const FloorItem fixedB{"B", Hundredths(4000), Hundredths(6000), false, true};
    const FloorResult bothFixed = check({fixedA, fixedB}, Hundredths(6000), hundredInches);
    CHECK(bothFixed.verdict == FloorVerdict::DoesNotFit);
}

TEST_CASE("UT-01-06: a layout exactly at the floor fits, one hundredth shorter does not") {
    const vector<FloorItem> units = m6Fixtures::identicalUnits("E", 2, 5000, 4000, false);
    const FloorResult exact = check(units, hundredInches, Hundredths(4000));
    CHECK(exact.verdict == FloorVerdict::Fits);
    CHECK(witnessAccepted(exact, units, hundredInches, Hundredths(4000)));
    CHECK(check(units, Hundredths(9999), Hundredths(4000)).verdict == FloorVerdict::DoesNotFit);
}

TEST_CASE("m6FloorChecker: every budget starved to 1 leaves a real case unproven, naming the limit") {
    for (size_t starved = 0; starved < 3; ++starved) {
        FloorConfig config;
        config.budget = FloorBudget{1, 1, 1};
        config.stagesEnabled = {true, starved == 0, starved == 1, starved == 2};
        const FloorResult result = check(m6Fixtures::two60Units(), hundredInches, hundredInches, config);
        CAPTURE(starved);
        CHECK(result.verdict == FloorVerdict::Undecided);
        CHECK_FALSE(result.complete);
    }
    FloorConfig config;
    config.budget.searchNodes = 1;
    const FloorResult result = check(m6Fixtures::two60Units(), hundredInches, hundredInches, config);
    CHECK(result.verdict == FloorVerdict::Undecided);
    CHECK(result.stopReason == "work budget exhausted");
}

TEST_CASE("m6FloorChecker: tiny random cases agree with an exhaustive grid search") {
    mt19937 random(20261130);
    int fits = 0;
    int noFits = 0;
    for (int trial = 0; trial < 400; ++trial) {
        const long long floorLength = 3 + static_cast<long long>(random() % 4);
        const long long floorWidth = 3 + static_cast<long long>(random() % 4);
        vector<FloorItem> units;
        vector<m6Oracles::PlainRectangle> plain;
        const int count = 2 + static_cast<int>(random() % 3);
        for (int index = 0; index < count; ++index) {
            const long long length = 1 + static_cast<long long>(random() % 4);
            const long long width = 1 + static_cast<long long>(random() % 4);
            const bool turnable = random() % 2 == 0;
            units.push_back({"R" + to_string(index), Hundredths(length), Hundredths(width), turnable, true});
            plain.push_back({length, width, turnable});
        }
        const FloorResult result = check(units, Hundredths(floorLength), Hundredths(floorWidth));
        const bool packs = m6Oracles::gridPacks(plain, floorLength, floorWidth);
        CAPTURE(trial);
        REQUIRE(result.complete);
        CHECK((result.verdict == FloorVerdict::Fits) == packs);
        (packs ? fits : noFits)++;
    }
    CHECK(fits > 50);
    CHECK(noFits > 50);
}

TEST_CASE("m6FloorChecker: the general search alone agrees with an exhaustive grid search") {
    mt19937 random(20261201);
    for (int trial = 0; trial < 300; ++trial) {
        const long long floorLength = 3 + static_cast<long long>(random() % 4);
        const long long floorWidth = 3 + static_cast<long long>(random() % 4);
        vector<FloorItem> units;
        vector<m6Oracles::PlainRectangle> plain;
        const int count = 2 + static_cast<int>(random() % 3);
        for (int index = 0; index < count; ++index) {
            const long long length = 1 + static_cast<long long>(random() % 4);
            const long long width = 1 + static_cast<long long>(random() % 4);
            const bool turnable = random() % 2 == 0;
            units.push_back({"R" + to_string(index), Hundredths(length), Hundredths(width), turnable, true});
            plain.push_back({length, width, turnable});
        }
        const FloorResult result =
            check(units, Hundredths(floorLength), Hundredths(floorWidth), onlyStages(false, false, false, true));
        CAPTURE(trial);
        REQUIRE(result.complete);
        CHECK((result.verdict == FloorVerdict::Fits) == m6Oracles::gridPacks(plain, floorLength, floorWidth));
    }
}

TEST_CASE("m6FloorChecker: identical turnable units agree with an exhaustive grid search, with no internal error") {
    mt19937 random(20261202);
    for (int trial = 0; trial < 150; ++trial) {
        const long long floorLength = 4 + static_cast<long long>(random() % 4);
        const long long floorWidth = 3 + static_cast<long long>(random() % 4);
        const long long shortSide = 1 + static_cast<long long>(random() % 2);
        const long long longSide = shortSide + 1 + static_cast<long long>(random() % 2);
        const size_t count = 2 + static_cast<size_t>(random() % 5);
        const vector<FloorItem> units = m6Fixtures::identicalUnits("I", count, longSide, shortSide);
        const vector<m6Oracles::PlainRectangle> plain(count, {longSide, shortSide, true});
        const FloorResult result = check(units, Hundredths(floorLength), Hundredths(floorWidth));
        CAPTURE(trial);
        CHECK_FALSE(result.internalError);
        REQUIRE(result.complete);
        CHECK((result.verdict == FloorVerdict::Fits) == m6Oracles::gridPacks(plain, floorLength, floorWidth));
    }
}

TEST_CASE("m6FloorChecker: invalid requests are refused") {
    CHECK_FALSE(checkFloor(m6Fixtures::pinUnits(), Hundredths(0), hundredInches).ok());
    vector<FloorItem> duplicate = m6Fixtures::pinUnits();
    duplicate[1].unitId = duplicate[0].unitId;
    CHECK_FALSE(checkFloor(duplicate, hundredInches, hundredInches).ok());
    vector<FloorItem> negative = m6Fixtures::pinUnits();
    negative[0].width = Hundredths(-1);
    CHECK_FALSE(checkFloor(negative, hundredInches, hundredInches).ok());
    FloorConfig config;
    config.budget.templates = -1;
    CHECK_FALSE(checkFloor(m6Fixtures::pinUnits(), hundredInches, hundredInches, config).ok());
}

TEST_CASE("UT-43-22 PROPOSED: a pinwheel side equal to the floor fits and an overflowing side is skipped") {
    const int64_t half = int64_t{1} << 62;
    const Hundredths floor(numeric_limits<int64_t>::max());
    FloorConfig settings;
    settings.stagesEnabled = {false, false, true, false};
    settings.budget.templates = 2;
    const auto exactItems = m6Fixtures::identicalUnits("wide", 4, half, half - 1);
    const auto fits = checkFloor(exactItems, floor, floor, settings);
    REQUIRE(fits.ok());
    CHECK(fits.value->verdict == FloorVerdict::Fits);
    CHECK(fits.value->witness.size() == 4);
    CHECK_FALSE(fits.value->internalError);

    const auto hugeItems = m6Fixtures::identicalUnits("wide", 4, half + 1, half);
    const auto unproven = checkFloor(hugeItems, floor, floor, settings);
    REQUIRE(unproven.ok());
    CHECK(unproven.value->verdict == FloorVerdict::Undecided);
    CHECK(unproven.value->witness.empty());
    CHECK_FALSE(unproven.value->internalError);
}

}  // TEST_SUITE
