// MOD-81 m6M7Interface and MOD-82 m6T3Projection: the full-key handoff to M7 and T3.
#include "doctest.h"
#include "json.hpp"
#include "m6Fixtures.hpp"
#include "m6M7Interface.hpp"
#include "m6RunOrchestrator.hpp"
#include "m6Stacks.hpp"
#include "m6T3Projection.hpp"

#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;
using m6Fixtures::cases;

namespace {

RunResult holidayRun() {
    Parsed<RunResult> result = runPlan(m6Fixtures::holiday7D(), m6Fixtures::config7D());
    REQUIRE(result.ok());
    return std::move(*result.value);
}

CandidateKey fridayL1(const RunResult& run) {
    for (const LaneDateOutcome& outcome : run.laneDates) {
        if (outcome.laneDate.first == "L1" && outcome.laneDate.second == m6Fixtures::day7D) return outcome.candidates.front();
    }
    FAIL("no Friday L1 candidate");
    return {};
}

bool logged(const M7Interface& m7, MessageCode code) {
    for (const Message& message : m7.log()) {
        if (message.code == code) return true;
    }
    return false;
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-81-01: getCandidate returns the exact checked revision and its witness") {
    RunResult run = holidayRun();
    M7Interface m7(run.store, run.ledger);
    const CandidateKey key = fridayL1(run);
    const CandidateRecord* record = m7.getCandidate(key);
    REQUIRE(record == run.store.find(key));
    CHECK(record->content().witness.size() == 10);
    CHECK(record->content().handlingUnits.size() == 10);
}

TEST_CASE("UT-81-02 to UT-81-04: a rejection with a wrong run, snapshot or candidate ID is refused and changes nothing") {
    RunResult run = holidayRun();
    M7Interface m7(run.store, run.ledger);
    const CandidateKey key = fridayL1(run);
    const uint64_t version = run.ledger.version();
    for (int field = 0; field < 3; ++field) {
        CandidateKey wrong = key;
        if (field == 0) wrong.runId = "run-2";
        if (field == 1) wrong.snapshotFingerprint = "other";
        if (field == 2) wrong.candidateId = string(64, 'a');
        CAPTURE(field);
        const IntakeResult result = m7.reportRejection(wrong);
        CHECK_FALSE(result.applied);
        CHECK(result.messages.front().code == MessageCode::E_VERDICT_KEY_MISMATCH);
    }
    CHECK(run.ledger.version() == version);
    CHECK(run.store.find(key)->statuses().t3 == T3Status::Pending);
    CHECK(m7.log().size() == 3);
}

TEST_CASE("UT-81-05: a verdict for revision 1 while revision 2 is live is refused") {
    RunResult run = holidayRun();
    M7Interface m7(run.store, run.ledger);
    const CandidateKey first = fridayL1(run);
    const CandidateKey second = *run.store.revise(first, run.store.find(first)->content()).value;
    CHECK_FALSE(m7.reportRejection(first).applied);
    CHECK_FALSE(m7.reportAcceptance(first, run.store.find(first)->content().witness).applied);
    CHECK(run.store.find(second)->statuses().t3 == T3Status::Pending);
}

TEST_CASE("UT-81-06: a valid rejection invalidates, releases the holds and reports the unresolved cargo") {
    RunResult run = holidayRun();
    M7Interface m7(run.store, run.ledger);
    const CandidateKey key = fridayL1(run);
    const IntakeResult result = m7.reportRejection(key);
    REQUIRE(result.applied);
    CHECK(run.store.find(key)->statuses().t3 == T3Status::Rejected);
    CHECK(run.store.find(key)->statuses().stale);
    CHECK(run.ledger.entry({"A-001", "CS"})->unheld == cases("80"));
    REQUIRE(result.messages.size() == 1);
    CHECK(result.messages[0].code == MessageCode::W_T3_REJECTED);
    CHECK(result.messages[0].sourceRows == vector<string>{"A-001", "F-002"});
    CHECK(logged(m7, MessageCode::W_T3_REJECTED));
}

TEST_CASE("UT-81-07: a rearranged layout under the same revision is refused; the exact one is accepted") {
    RunResult run = holidayRun();
    M7Interface m7(run.store, run.ledger);
    const CandidateKey key = fridayL1(run);
    vector<Placement> rearranged = run.store.find(key)->content().witness;
    swap(rearranged[0].unitId, rearranged[1].unitId);
    CHECK_FALSE(m7.reportAcceptance(key, rearranged).applied);
    CHECK(run.store.find(key)->statuses().t3 == T3Status::Pending);
    CHECK(m7.reportAcceptance(key, run.store.find(key)->content().witness).applied);
    CHECK(run.store.find(key)->statuses().t3 == T3Status::Accepted);
}

TEST_CASE("UT-81-08: a verdict from run 1 is refused by run 2, although the candidate ID is the same") {
    RunResult first = holidayRun();
    RunConfig secondConfig = m6Fixtures::config7D();
    secondConfig.runId = "run-2";
    RunResult second = std::move(*runPlan(m6Fixtures::holiday7D(), secondConfig).value);
    const CandidateKey fromFirst = fridayL1(first);
    CHECK(fromFirst.candidateId == fridayL1(second).candidateId);
    M7Interface m7(second.store, second.ledger);
    CHECK_FALSE(m7.reportRejection(fromFirst).applied);
    CHECK(second.store.find(fridayL1(second))->statuses().t3 == T3Status::Pending);
}

TEST_CASE("UT-81-09: a rejection redelivered after revision 2 holds releases nothing a second time") {
    RunResult run = holidayRun();
    M7Interface m7(run.store, run.ledger);
    const CandidateKey first = fridayL1(run);
    REQUIRE(m7.reportRejection(first).applied);
    const CandidateKey second = *run.store.revise(first, run.store.find(first)->content()).value;
    REQUIRE(run.ledger.hold({second.candidateId, second.revision}, m6Fixtures::day7D, {{{"A-001", "CS"}, cases("80")}}, run.ledger.version()).committed);
    const uint64_t version = run.ledger.version();
    CHECK_FALSE(m7.reportRejection(first).applied);
    CHECK(run.ledger.version() == version);
    CHECK(run.ledger.entry({"A-001", "CS"})->unheld.isZero());
    CHECK(run.store.find(second)->statuses().t3 == T3Status::Pending);
}

TEST_CASE("UT-81-10 R10: old, duplicate and delayed notices after two replacements change nothing but their own revision") {
    RunResult run = holidayRun();
    M7Interface m7(run.store, run.ledger);
    const CandidateKey first = fridayL1(run);
    const vector<HoldLine> lines = {{{"A-001", "CS"}, cases("80")}, {{"F-002", "CS"}, cases("20")}};
    REQUIRE(m7.reportRejection(first).applied);
    const CandidateKey second = *run.store.revise(first, run.store.find(first)->content()).value;
    REQUIRE(run.ledger.hold({second.candidateId, second.revision}, m6Fixtures::day7D, lines, run.ledger.version()).committed);
    REQUIRE(m7.reportRejection(second).applied);
    const CandidateKey third = *run.store.revise(second, run.store.find(second)->content()).value;
    REQUIRE(run.ledger.hold({third.candidateId, third.revision}, m6Fixtures::day7D, lines, run.ledger.version()).committed);
    const uint64_t version = run.ledger.version();

    CHECK_FALSE(m7.reportRejection(second).applied);
    CHECK_FALSE(m7.reportRejection(first).applied);
    CHECK_FALSE(m7.reportAcceptance(first, run.store.find(first)->content().witness).applied);
    CHECK(projectForT3(run.store, first).refusal == MessageCode::E_VERDICT_KEY_MISMATCH);
    CHECK(run.ledger.version() == version);
    const CandidateStatuses& live = run.store.find(third)->statuses();
    CHECK(live.m6Floor == FloorVerdict::Fits);
    CHECK(live.t3 == T3Status::Pending);
    CHECK(live.publication == PublicationStatus::NotPublished);
    CHECK(live.hostCommitment == HostCommitment::NotReported);
    CHECK(run.ledger.entry({"A-001", "CS"})->heldTotal == cases("80"));
    CHECK(run.store.find(first)->statuses().t3 == T3Status::Rejected);
    CHECK(run.store.find(second)->statuses().t3 == T3Status::Rejected);

    RunConfig freshConfig = m6Fixtures::config7D();
    freshConfig.runId = "run-2";
    RunResult fresh = std::move(*runPlan(m6Fixtures::holiday7D(), freshConfig).value);
    M7Interface freshM7(fresh.store, fresh.ledger);
    CHECK_FALSE(freshM7.reportAcceptance(first, run.store.find(first)->content().witness).applied);
    CHECK(fresh.store.find(fridayL1(fresh))->statuses().t3 == T3Status::Pending);
}

TEST_CASE("UT-81-11: a witness from another candidate or a shorter slot is never accepted (proposal, needs agreement)") {
    RunResult run = holidayRun();
    M7Interface m7(run.store, run.ledger);
    vector<CandidateKey> keys;
    for (const LaneDateOutcome& outcome : run.laneDates) keys.insert(keys.end(), outcome.candidates.begin(), outcome.candidates.end());
    REQUIRE(keys.size() >= 2);
    CHECK(run.store.find(keys[0])->content().slot.capabilityFingerprint == run.store.find(keys[1])->content().slot.capabilityFingerprint);
    CHECK_FALSE(m7.reportAcceptance(keys[1], run.store.find(keys[0])->content().witness).applied);
    const ValidatorRequest longer{{{"P", Hundredths(62900), Hundredths(6000), false}}, Hundredths(63000), Hundredths(10000)};
    const vector<Placement> placement = {{"P", Hundredths(0), Hundredths(0), Hundredths(62900), Hundredths(6000), false}};
    CHECK(validateWitness(longer, placement).accepted);
    ValidatorRequest shorter = longer;
    shorter.floorLength = Hundredths(62800);
    CHECK(validateWitness(shorter, placement).fault == WitnessFault::OutsideFloor);
}

TEST_CASE("UT-82-08: advisory witness kept outside the real T3 payload" * doctest::skip() *
          doctest::description("SKIP: blocked by I2 - T3 schema mapping not done")) {
    FAIL("blocked by I2");
}

TEST_CASE("UT-82-01: the Friday L1 projection carries every required field and passes the stub contract") {
    RunResult run = holidayRun();
    const T3Projection projection = projectForT3(run.store, fridayL1(run));
    REQUIRE(projection.json);
    CHECK_FALSE(validateT3Projection(*projection.json));
    const nlohmann::json json = nlohmann::json::parse(*projection.json);
    CHECK(json.at("candidate_key").at("run_id") == "run-1");
    CHECK(json.at("candidate_key").at("candidate_revision") == 1);
    REQUIRE(json.at("handling_units").size() == 10);
    const nlohmann::json& unit = json.at("handling_units").at(0);
    CHECK(unit.at("constituents").at(0).at("native_uom") == "CS");
    CHECK(unit.at("constituents").at(0).at("qty_native") == "10");
    CHECK(unit.at("gross_hundredths_lb") == 21000);
    CHECK(unit.at("deck_count") == 1);
    CHECK(unit.at("pallet_id") == "TLD");
    CHECK(unit.at("advisory_position").is_object());
}

TEST_CASE("UT-82-02: a projection missing one required field fails, naming it") {
    RunResult run = holidayRun();
    nlohmann::json json = nlohmann::json::parse(*projectForT3(run.store, fridayL1(run)).json);
    json["handling_units"][0].erase("tare_hundredths_lb");
    const optional<UnitError> error = validateT3Projection(json.dump());
    REQUIRE(error);
    CHECK(error->field == "$.handling_units[0].tare_hundredths_lb");
    json = nlohmann::json::parse(*projectForT3(run.store, fridayL1(run)).json);
    json["candidate_key"].erase("snapshot_fingerprint");
    CHECK(validateT3Projection(json.dump())->field == "$.candidate_key.snapshot_fingerprint");
    json = nlohmann::json::parse(*projectForT3(run.store, fridayL1(run)).json);
    json["handling_units"][0]["gross_hundredths_lb"] = 210.5;
    CHECK(validateT3Projection(json.dump())->reason == "floating-point number refused");
}

TEST_CASE("UT-82-03: a candidate holding a NEEDS_MAPPING unit is not projected (proposal, needs agreement)") {
    CandidateStore store("run-1", "snapshot-F");
    HandlingUnitRecord unmapped{"MAP-1", CargoForm::NeedsMapping, {{"S-1", "CS", cases("10"), nullopt, m6Fixtures::day7D, ServiceClass::MustGo, HoldReason::Due}},
                                Hundredths(0), Hundredths(0), Hundredths(0), Hundredths(0), Hundredths(0), 0};
    const CandidateKey key = *store.create(CandidateContent{"L1", m6Fixtures::day7D, {"UNMAPPED", "AUTHORIZED", DateStatus::Authorized},
                                                            {"S", 0, "53F", nullopt, "fp"}, BindingMeasure::Cube, {unmapped},
                                                            {true, FloorVerdict::Undecided, true, true}, "", {}}).value;
    const T3Projection projection = projectForT3(store, key);
    CHECK_FALSE(projection.json);
    CHECK(projection.refusal == MessageCode::E_CARGO_FORM_UNMAPPED);
}

TEST_CASE("UT-82-04: a stack exactly at the inside height never reaches a projection") {
    HandlingUnitRecord unit{"A", CargoForm::WholeUnitLoad, {{"S", "CS", cases("10"), nullopt, m6Fixtures::day7D, ServiceClass::MustGo, HoldReason::Due}},
                            Hundredths(4800), Hundredths(4000), Hundredths(5500), Hundredths(20000), Hundredths(1000), 1};
    HandlingUnitRecord top = unit;
    top.huId = "B";
    const StackRules rules{Hundredths(11000), vector<Hundredths>(11, Hundredths(500000)), false, {}, false};
    const RebuildResult rebuilt = rebuildStacks({{{unit, 5, Hundredths(0), true, false, "S1"}, {top, 5, Hundredths(0), true, false, "S1"}}}, rules, 0, "L1", m6Fixtures::day7D);
    CHECK(rebuilt.positions.empty());
    CHECK(rebuilt.notHeld.size() == 2);
}

TEST_CASE("UT-82-05: trucks take a lane-date's slots in booking order and the projection passes that order unchanged") {
    // 200 CS of 10 CS unit loads is 20 unit loads: two full trucks on three booked slots.
    RunInputs inputs{{PlanSource{"R1", "L1", "CS", cases("200"), m6Fixtures::day7D, m6Fixtures::day7D, m6Fixtures::model7D(), {"G1", "B1", "SITE-1"}, false, {}}},
                     {},
                     "synthetic"};
    for (const int64_t position : {0, 1, 2}) {
        const Slot slot{"S" + to_string(position), "L1", m6Fixtures::day7D, position, "53F", false, 0};
        inputs.slots.push_back(PlannedSlot{slot, m6Fixtures::profile7D(), capabilityFingerprint(m6Fixtures::profile7D())});
    }
    Parsed<RunResult> parsed = runPlan(inputs, m6Fixtures::config7D());
    REQUIRE(parsed.ok());
    const RunResult& run = *parsed.value;
    REQUIRE(run.laneDates.size() == 1);
    const vector<CandidateKey>& candidates = run.laneDates[0].candidates;
    REQUIRE(candidates.size() == 2);
    for (size_t index = 0; index < candidates.size(); ++index) {
        const CandidateContent& content = run.store.find(candidates[index])->content();
        CHECK(content.slot.slotId == "S" + to_string(index));
        CHECK(content.slot.slotPosition == static_cast<int64_t>(index));
        const nlohmann::json projected = nlohmann::json::parse(*projectForT3(run.store, candidates[index]).json);
        CHECK(projected.at("slot").at("slot_id") == "S" + to_string(index));
        CHECK(projected.at("slot").at("slot_position") == index);
        CHECK(projected.at("slot").at("sequence_ordinal").is_null());
    }
}

TEST_CASE("UT-82-06: projection against the real T3 schema" * doctest::skip() * doctest::description("SKIP: M7: LoadPlan interface")) {
    FAIL("M7: LoadPlan interface");
}

TEST_CASE("UT-82-07: a part pallet reaches the projection on its own full deck, with the full tare and footprint") {
    // 250 CS at 100 per unit load, 2 lb per case and a 10 lb deck: the 50 CS part pallet weighs 110 lb.
    const UnitLoadModel model{true, 100, Hundredths(200), Hundredths(1000), "TLD", Hundredths(4800), Hundredths(4000), Hundredths(5000)};
    RunInputs inputs{{PlanSource{"R1", "L1", "CS", cases("250"), m6Fixtures::day7D, m6Fixtures::day7D, model, {"G1", "B1", "SITE-1"}, false, {}}},
                     {m6Fixtures::slot7D("L1", 0)},
                     "synthetic"};
    Parsed<RunResult> parsed = runPlan(inputs, m6Fixtures::config7D());
    REQUIRE(parsed.ok());
    const RunResult& run = *parsed.value;
    REQUIRE(run.laneDates.size() == 1);
    REQUIRE(run.laneDates[0].candidates.size() == 1);
    const nlohmann::json projected = nlohmann::json::parse(*projectForT3(run.store, run.laneDates[0].candidates[0]).json);
    REQUIRE(projected.at("handling_units").size() == 3);
    size_t partials = 0;
    for (const nlohmann::json& unit : projected.at("handling_units")) {
        CHECK(unit.at("tare_hundredths_lb") == 1000);
        CHECK(unit.at("deck_count") == 1);
        CHECK(unit.at("effective_footprint_hundredths_in") == nlohmann::json::array({4800, 4000}));
        if (unit.at("cargo_form") != "PARTIAL_UNIT_LOAD_ON_DECK") continue;
        ++partials;
        REQUIRE(unit.at("constituents").size() == 1);
        CHECK(unit.at("constituents").at(0).at("qty_native") == "50");
        CHECK(unit.at("gross_hundredths_lb") == 11000);
        CHECK(unit.at("height_hundredths_in") == 5000);
    }
    CHECK(partials == 1);
}

TEST_CASE("m6T3Projection: a stale or unknown candidate is not projected") {
    RunResult run = holidayRun();
    const CandidateKey key = fridayL1(run);
    invalidate(run.store, run.ledger, key, "test");
    CHECK(projectForT3(run.store, key).refusal == MessageCode::E_VERDICT_KEY_MISMATCH);
    CHECK(validateT3Projection("[]")->field == "$");
}

}  // TEST_SUITE
