// MOD-90 board, MOD-91 ledger report, MOD-92 machine JSON, MOD-93 evidence manifest and MOD-13
// default parameter, on the UFX-7D holiday run.
#include "doctest.h"
#include "m6Authorization.hpp"
#include "m6Board.hpp"
#include "m6DefaultParameter.hpp"
#include "m6EvidenceManifest.hpp"
#include "m6Fixtures.hpp"
#include "m6LedgerReport.hpp"
#include "m6M7Interface.hpp"
#include "m6MachineJson.hpp"
#include "m6SevenDayView.hpp"
#include "m6T3Projection.hpp"

#include <algorithm>
#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;
using m6Fixtures::cases;

namespace {

const CalendarDate friday = m6Fixtures::day7D;
CalendarDate plusDays(int days) { return addDays(friday, days); }

// Requested = CTL-eligible = the booked lane-dates: every booked date authorized, no conflict.
AuthorizationResult authorizationFor(const RunInputs& inputs) {
    CalendarInputs calendar;
    for (const PlannedSlot& slot : inputs.slots) {
        calendar.requested[slot.slot.laneId].insert(slot.slot.date);
        calendar.ctlEligible[slot.slot.laneId].insert(slot.slot.date);
    }
    return *authorize(calendar).value;
}

struct Outputs {
    RunInputs inputs;
    RunConfig config;
    RunResult run;
    AuthorizationResult authorization;
    Board board;
    LedgerReport ledger;
    DefaultParameterRecord parameter;

    string hash() const { return semanticHash(RunOutputs{run, config, board, ledger, parameter}); }
    string semanticText() const { return *canonicalJson(semanticOutput(RunOutputs{run, config, board, ledger, parameter})).value; }
};

// `calendar`, when given, is the explicit-calendar authorization the board shows instead of the
// booked lane-dates.
Outputs outputsFor(RunInputs inputs, RunConfig config = m6Fixtures::config7D(),
                   const optional<DefaultParameterInput>& parameter = nullopt, const optional<AuthorizationResult>& calendar = nullopt) {
    Parsed<RunResult> run = runPlan(inputs, config);
    REQUIRE(run.ok());
    AuthorizationResult authorization = calendar ? *calendar : authorizationFor(inputs);
    const SevenDayView view = sevenDayView(m6Fixtures::runDate7D, authorization.authorized, [&] {
        vector<Slot> slots;
        for (const PlannedSlot& slot : inputs.slots) slots.push_back(slot.slot);
        return slots;
    }());
    Board board = buildBoard(*run.value, inputs, authorization, view, "to be confirmed");
    LedgerReport ledger = buildLedgerReport(*run.value, inputs);
    return Outputs{std::move(inputs), std::move(config), std::move(*run.value), std::move(authorization), std::move(board), std::move(ledger),
                   recordDefaultParameter(parameter)};
}

BoardRow rowOf(const Board& board, const string& lane, int dayOffset) {
    for (const BoardRow& row : board.rows) {
        if (row.laneId == lane && row.date == plusDays(dayOffset)) return row;
    }
    FAIL("no board row");
    return board.rows.front();
}

LedgerReportRow ledgerRow(const LedgerReport& report, const string& source) {
    for (const LedgerReportRow& row : report.rows) {
        if (row.sourceRowId == source) return row;
    }
    FAIL("no ledger row");
    return report.rows.front();
}

// A candidate's whole content except its ID, which carries the snapshot fingerprint.
string contentText(const CandidateContent& content) {
    string text = content.laneId + ' ' + isoText(content.departureDate) + ' ' + content.slot.slotId + ' ' + to_string(content.slot.slotPosition);
    for (const HandlingUnitRecord& unit : content.handlingUnits) {
        text += " [" + unit.huId + ' ' + to_string(static_cast<int>(unit.cargoForm)) + ' ' + to_string(unit.gross.count()) + ' ' +
                to_string(unit.tare.count()) + ' ' + to_string(unit.deckCount) + ' ' + unit.palletId;
        for (const Constituent& part : unit.constituents) {
            text += ' ' + part.sourceRowId + '/' + part.nativeUom + '/' + part.quantity.canonicalText() + '/' + isoText(part.originalDue) + '/' +
                    to_string(static_cast<int>(part.serviceClass)) + '/' + to_string(static_cast<int>(part.reason));
        }
        text += ']';
    }
    return text;
}

// Every ledger row's holds (departure and quantity), unheld quantity and reason, without candidate IDs.
string holdsText(const LedgerReport& report) {
    string text;
    for (const LedgerReportRow& row : report.rows) {
        text += row.sourceRowId + ':';
        for (const LedgerReportHold& hold : row.holds) text += ' ' + isoText(hold.departure) + '=' + hold.quantity.canonicalText();
        text += " unheld " + row.unheld.canonicalText() + ' ' + row.reason + '\n';
    }
    return text;
}

size_t occurrences(const string& text, const string& part) {
    size_t count = 0;
    for (size_t at = text.find(part); at != string::npos; at = text.find(part, at + 1)) ++count;
    return count;
}

BuildIdentity cleanBuild() { return BuildIdentity{string(40, 'c'), true, "macOS", "AppleClang", "build-1"}; }

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-90-01: the board header gives run, Wednesday run date, date source, 4 slots used of 4, 19 UL held, 8 not") {
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D());
    const BoardHeader& header = outputs.board.header;
    CHECK(header.runId == "run-1");
    CHECK(weekdayIndex(header.runDate) == 2);
    CHECK(header.dateSource == "to be confirmed");
    CHECK(header.requestedOutsideLevelLoadWindow == 0);
    CHECK(header.authorizedSlots == 4);
    CHECK(header.usedSlots == 4);
    CHECK(header.heldUnitLoadHundredths == 1900);
    CHECK(header.notHeldUnitLoadHundredths == 800);
}

TEST_CASE("UT-90-02: seven dates per lane, with slots, due and early cargo held, result and T3 status") {
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D());
    CHECK(outputs.board.dates.size() == 7);
    CHECK(outputs.board.rows.size() == 21);
    const BoardRow fridayL1 = rowOf(outputs.board, "L1", 0);
    CHECK(fridayL1.status == "AUTHORIZED");
    CHECK(fridayL1.slots == 1);
    CHECK(fridayL1.dueHeldHundredths == 800);
    CHECK(fridayL1.earlyHeldHundredths == 200);
    CHECK(fridayL1.result == "FULL");
    CHECK(fridayL1.t3 == "PENDING");
    CHECK(rowOf(outputs.board, "L1", 3).dueHeldHundredths == 400);
}

TEST_CASE("UT-90-03: Tuesday to Thursday are shown with 0 slots and no truck invented") {
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D());
    for (int day = 4; day < 7; ++day) {
        for (const char* lane : {"L1", "L2", "L3"}) {
            const BoardRow row = rowOf(outputs.board, lane, day);
            CHECK(row.slots == 0);
            CHECK(row.result == "no truck invented");
        }
    }
    CHECK(renderBoardText(outputs.board).find("no truck invented") != string::npos);
}

TEST_CASE("UT-90-04: Sunday shows authorized with its CTL relation as evidence; Monday shows NOT_REQUESTED") {
    CalendarInputs calendar;
    calendar.requested["L1"] = {friday, plusDays(1), plusDays(2)};
    calendar.ctlEligible["L1"] = {friday, plusDays(1), plusDays(3)};
    const AuthorizationResult authorization = *authorize(calendar).value;
    const RunInputs inputs{{}, {}, "UFX-CAL requested dates"};
    const RunResult run = std::move(*runPlan(inputs, m6Fixtures::config7D()).value);
    const SevenDayView view = sevenDayView(m6Fixtures::runDate7D, authorization.authorized, {});
    const Board board = buildBoard(run, inputs, authorization, view, "UFX-CAL requested dates");
    CHECK(rowOf(board, "L1", 2).status == "AUTHORIZED");
    CHECK(rowOf(board, "L1", 2).outsideLevelLoadWindow);
    CHECK(rowOf(board, "L1", 3).status == "NOT_REQUESTED");
    CHECK_FALSE(rowOf(board, "L1", 0).outsideLevelLoadWindow);
    CHECK(board.header.requestedOutsideLevelLoadWindow == 1);
    CHECK(renderBoardText(board).find("(outside level-loading window)") != string::npos);
}

TEST_CASE("UT-90-05: Saturday L2 reads not full - no goods left") {
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D());
    CHECK(rowOf(outputs.board, "L2", 1).result == "not full - no goods left");
    CHECK(rowOf(outputs.board, "L2", 1).laneId == "L2");
}

TEST_CASE("UT-90-06: T3 is PENDING on every candidate and the board never says approved") {
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D());
    for (const BoardRow& row : outputs.board.rows) CHECK((row.t3 == "PENDING" || row.t3 == "-"));
    const string text = renderBoardText(outputs.board);
    CHECK(text.find("approved") == string::npos);
    CHECK(text.find("APPROVED") == string::npos);
    CHECK(text.find("authorizes nothing") != string::npos);
}

TEST_CASE("UT-91-01: the ledger report has six source rows with opening, holds by date and candidate, published, not held") {
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D());
    CHECK(outputs.ledger.rows.size() == 6);
    const LedgerReportRow f002 = ledgerRow(outputs.ledger, "F-002");
    CHECK(f002.opening == cases("60"));
    REQUIRE(f002.holds.size() == 2);
    CHECK(f002.holds[0].departure == friday);
    CHECK(f002.holds[0].quantity == cases("20"));
    CHECK(f002.holds[1].departure == plusDays(3));
    CHECK(f002.holds[1].quantity == cases("40"));
    CHECK(f002.published.isZero());
    CHECK_FALSE(f002.publicationReported);
    CHECK(f002.unheld.isZero());
}

TEST_CASE("UT-91-02: CS, PAL and DIS sources reconcile each in its own unit, with no cross-unit total") {
    RunInputs inputs{{}, {}, "synthetic"};
    const auto source = [](const string& id, const string& uom, const char* opening) {
        UnitLoadModel model = m6Fixtures::model7D();
        model.casesPerUnitLoad = 1;
        return PlanSource{id, "L1", uom, cases(opening), friday, friday, model, {"G", "B", "S"}, false, {}};
    };
    inputs.sources = {source("S-CS", "CS", "25"), source("S-PAL", "PAL", "2"), source("S-DIS", "DIS", "12")};
    RunResult run = std::move(*runPlan(inputs, m6Fixtures::config7D()).value);
    REQUIRE(run.ledger.hold({"c", 1}, friday,
                            {{{"S-CS", "CS"}, cases("10")}, {{"S-PAL", "PAL"}, cases("1")}, {{"S-DIS", "DIS"}, cases("6")}}, run.ledger.version())
                .committed);
    const LedgerReport report = buildLedgerReport(run, inputs);
    CHECK(ledgerRow(report, "S-CS").unheld == cases("15"));
    CHECK(ledgerRow(report, "S-PAL").unheld == cases("1"));
    CHECK(ledgerRow(report, "S-DIS").unheld == cases("6"));
    const string text = renderLedgerReportText(report);
    CHECK(text.find("S-CS [CS] opening 25") != string::npos);
    CHECK(text.find("S-PAL [PAL] opening 2") != string::npos);
    CHECK(text.find("S-DIS [DIS] opening 12") != string::npos);
    CHECK(text.find("total") == string::npos);
    CHECK(report.allBalance);
}

TEST_CASE("UT-91-03: the invariant result is printed per key and in total") {
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D());
    for (const LedgerReportRow& row : outputs.ledger.rows) CHECK(row.balances);
    CHECK(outputs.ledger.allBalance);
    const string text = renderLedgerReportText(outputs.ledger);
    CHECK(text.find("invariant over all keys: OK") != string::npos);
}

TEST_CASE("UT-91-04: G-004 and H-005 are not held because they are not yet available") {
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D());
    CHECK(ledgerRow(outputs.ledger, "G-004").reason == "not yet available");
    CHECK(ledgerRow(outputs.ledger, "G-004").reasonDetail == "available 2026-12-01, due 2026-12-02");
    CHECK(ledgerRow(outputs.ledger, "H-005").reason == "not yet available");
}

TEST_CASE("UT-92-01: two replays with different run IDs and worker counts have the same semantic hash") {
    RunConfig other = m6Fixtures::config7D(4);
    other.runId = "run-replay";
    const Outputs first = outputsFor(m6Fixtures::holiday7D());
    const Outputs second = outputsFor(m6Fixtures::holiday7D(), other);
    CHECK(first.hash() == second.hash());
    const string semantic = first.semanticText();
    for (const char* volatileField : {"run_id", "run_timestamp", "duration_ms", "workers", "host", "platform"}) {
        CAPTURE(volatileField);
        CHECK(semantic.find(string("\"") + volatileField + "\"") == string::npos);
    }
}

TEST_CASE("UT-92-02: the semantic output keeps the fingerprint, configuration, default parameter, quantities, statuses and witnesses") {
    const string semantic = outputsFor(m6Fixtures::holiday7D()).semanticText();
    for (const char* kept : {"\"snapshot_fingerprint\":\"snapshot-7D\"", "\"configuration\"", "\"default_parameter\"", "\"qty_native\":\"80\"",
                             "\"m6_floor\":\"Fits\"", "\"t3\":\"PENDING\"", "\"witness\"", "\"code\":\"W_FUTURE_UNAVAILABLE\""}) {
        CAPTURE(kept);
        CHECK(semantic.find(kept) != string::npos);
    }
}

TEST_CASE("UT-92-03: changing an unused source changes the fingerprint and hash, not the selection, and stale verdicts stay refused") {
    RunInputs changed = m6Fixtures::holiday7D();
    changed.sources[2].opening = cases("51");  // G-004: available after every slot, so never selected
    RunConfig baseConfig = m6Fixtures::config7D();
    baseConfig.snapshotFingerprint = runInputsFingerprint(m6Fixtures::holiday7D());
    RunConfig changedConfig = m6Fixtures::config7D();
    changedConfig.snapshotFingerprint = runInputsFingerprint(changed);
    CHECK(baseConfig.snapshotFingerprint != changedConfig.snapshotFingerprint);
    const Outputs base = outputsFor(m6Fixtures::holiday7D(), baseConfig);
    const Outputs other = outputsFor(changed, changedConfig);
    CHECK(base.hash() != other.hash());
    REQUIRE(base.run.laneDates.size() == other.run.laneDates.size());
    for (size_t index = 0; index < base.run.laneDates.size(); ++index) {
        const LaneDateOutcome& before = base.run.laneDates[index];
        const LaneDateOutcome& after = other.run.laneDates[index];
        CHECK(before.laneDate == after.laneDate);
        REQUIRE(before.candidates.size() == after.candidates.size());
        for (size_t candidate = 0; candidate < before.candidates.size(); ++candidate) {
            CHECK(contentText(base.run.store.find(before.candidates[candidate])->content()) ==
                  contentText(other.run.store.find(after.candidates[candidate])->content()));
        }
    }
    // The holds are the same too; only G-004's opening and unheld quantity move by the 1 CS.
    LedgerReport otherLedger = other.ledger;
    for (LedgerReportRow& row : otherLedger.rows) {
        if (row.sourceRowId == "G-004") row.unheld = cases("50");
    }
    CHECK(holdsText(base.ledger) == holdsText(otherLedger));
    RunResult current = std::move(*runPlan(changed, changedConfig).value);
    M7Interface m7(current.store, current.ledger);
    const CandidateKey staleKey = base.run.laneDates.front().candidates.front();
    CHECK_FALSE(m7.reportAcceptance(staleKey, base.run.store.find(staleKey)->content().witness).applied);
}

TEST_CASE("UT-92-04: a run that hit the wall-clock safety stop is not replay-comparable") {
    RunConfig config = m6Fixtures::config7D();
    config.floor.safetyStop = [] { return true; };
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D(), config);
    CHECK_FALSE(replayComparable(outputs.run));
    CHECK(outputs.semanticText().find("\"replay_comparable\":false") != string::npos);
    CHECK(replayComparable(outputsFor(m6Fixtures::holiday7D()).run));
}

TEST_CASE("UT-92-05: the raw output keeps the run ID and times") {
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D());
    const string raw = rawOutputJson(RunOutputs{outputs.run, outputs.config, outputs.board, outputs.ledger, outputs.parameter},
                                     RunVolatile{"2026-11-25T15:44:58", 1234, 4, "host-1", "macOS"});
    CHECK(raw.find("\"run_id\":\"run-1\"") != string::npos);
    CHECK(raw.find("\"run_timestamp\":\"2026-11-25T15:44:58\"") != string::npos);
    CHECK(raw.find("\"semantic_hash\":\"" + outputs.hash() + "\"") != string::npos);
}

TEST_CASE("UT-92-06: every output carries a schema_version") {
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D());
    CHECK(outputs.semanticText().find("\"schema_version\":\"M6-OUT-0.1-PROPOSED\"") != string::npos);
    CHECK(canonicalJson(EvidenceManifest(cleanBuild()).value()).value->find("\"schema_version\"") != string::npos);
    const CandidateKey key = outputs.run.laneDates.front().candidates.front();
    CHECK(projectForT3(outputs.run.store, key).json->find("\"schema_version\"") != string::npos);
}

TEST_CASE("UT-92-07: the UFX-7D semantic hash is the same on every compiler") {
    // Recorded on AppleClang 21; the GCC, Clang and MSVC builds in CI must reproduce it.
    CHECK(outputsFor(m6Fixtures::holiday7D()).hash() == "71e8816bc26279a8da7e50ab89b8eb5d79e5174f136e40a2af78ea60184df1be");
}

TEST_CASE("UT-92-08: board, ledger and JSON agree for the holiday run and a separate explicit-calendar run") {
    // UFX-7D-CAL (synthetic): requested includes L3 D+2, which the CTL input excludes; the CTL input
    // includes L1 D+4, which is not requested. Its run takes only slots on the lane-dates it authorizes.
    CalendarInputs calendar;
    calendar.requested = {{"L1", {friday, plusDays(3)}}, {"L2", {plusDays(1)}}, {"L3", {plusDays(2)}}};
    calendar.ctlEligible = {{"L1", {friday, plusDays(3), plusDays(4)}}, {"L2", {plusDays(1)}}, {"L3", {}}};
    const AuthorizationResult explicitAuthorization = *authorize(calendar).value;
    CHECK(explicitAuthorization.authorized.count({"L3", plusDays(2)}) == 1);
    CHECK(explicitAuthorization.authorized.count({"L1", plusDays(4)}) == 0);
    RunInputs explicitInputs = m6Fixtures::holiday7D();
    explicitInputs.slots.erase(remove_if(explicitInputs.slots.begin(), explicitInputs.slots.end(),
                                         [&](const PlannedSlot& slot) {
                                             return explicitAuthorization.authorized.count({slot.slot.laneId, slot.slot.date}) == 0;
                                         }),
                               explicitInputs.slots.end());

    for (const bool explicitCalendar : {false, true}) {
        CAPTURE(explicitCalendar);
        const Outputs outputs = explicitCalendar ? outputsFor(explicitInputs, m6Fixtures::config7D(), nullopt, explicitAuthorization)
                                                 : outputsFor(m6Fixtures::holiday7D());
        ExactQty opening = cases("0");
        ExactQty held = cases("0");
        ExactQty published = cases("0");
        ExactQty unheld = cases("0");
        for (const LedgerReportRow& row : outputs.ledger.rows) {
            opening = *opening.plus(row.opening);
            for (const LedgerReportHold& hold : row.holds) held = *held.plus(hold.quantity);
            published = *published.plus(row.published);
            unheld = *unheld.plus(row.unheld);
        }
        CHECK(opening == cases("270"));
        CHECK(held == cases("190"));
        CHECK(published == cases("0"));
        CHECK(unheld == cases("80"));
        CHECK(outputs.ledger.allBalance);
        CHECK(outputs.board.header.heldUnitLoadHundredths == 1900);
        CHECK(outputs.board.header.notHeldUnitLoadHundredths == 800);
        CHECK(ledgerRow(outputs.ledger, "C-003").unheld == cases("0"));
        CHECK(rowOf(outputs.board, "L3", 2).status == "AUTHORIZED");
        CHECK(rowOf(outputs.board, "L1", 4).slots == 0);
        CHECK(rowOf(outputs.board, "L1", 4).status == (explicitCalendar ? "NOT_REQUESTED" : "NOT_AUTHORIZED"));

        // Every hold in the ledger report is in the JSON, and equals what its candidate carries.
        const string json = outputs.semanticText();
        for (const LedgerReportRow& row : outputs.ledger.rows) {
            CAPTURE(row.sourceRowId);
            for (const LedgerReportHold& hold : row.holds) {
                CHECK(json.find(R"({"candidate_id":")" + hold.candidateId + R"(","departure_date":")" + isoText(hold.departure) +
                                R"(","qty_native":")" + hold.quantity.canonicalText() + R"("})") != string::npos);
                ExactQty carried = cases("0");
                for (const LaneDateOutcome& outcome : outputs.run.laneDates) {
                    for (const CandidateKey& key : outcome.candidates) {
                        if (key.candidateId != hold.candidateId) continue;
                        for (const HandlingUnitRecord& unit : outputs.run.store.find(key)->content().handlingUnits) {
                            for (const Constituent& part : unit.constituents) {
                                if (part.sourceRowId == row.sourceRowId) carried = *carried.plus(part.quantity);
                            }
                        }
                    }
                }
                CHECK(carried == hold.quantity);
            }
            if (!row.reason.empty()) CHECK(json.find(R"("reason":")" + row.reason + R"(")") != string::npos);
        }
        // T3 stays pending for every candidate, on the board and in the JSON.
        size_t candidates = 0;
        for (const LaneDateOutcome& outcome : outputs.run.laneDates) {
            candidates += outcome.candidates.size();
            if (!outcome.candidates.empty()) {
                CHECK(rowOf(outputs.board, outcome.laneDate.first, static_cast<int>(daysBetween(friday, outcome.laneDate.second))).t3 == "PENDING");
            }
        }
        CHECK(candidates == 4);
        CHECK(occurrences(json, R"("stale":false,"t3":"PENDING")") == candidates);
        CHECK(json.find("\"DoesNotFit\"") == string::npos);
    }
}

TEST_CASE("UT-92-08: a geometry result with no completed full-model proof is not DoesNotFit in any format") {
    // Synthetic UFX-PIN lane-date: four 48 x 40 in units; three fit as rows, the fourth needs the
    // pinwheel, which is switched off, so the full set stays Undecided.
    PlannedSlot slot = m6Fixtures::slot7D("LP", 0);
    slot.profile = TrailerProfile{"UFX-PIN", m6Fixtures::pinSide, m6Fixtures::pinSide, Hundredths(11000), Hundredths(10000000), nullopt, {}};
    slot.capabilityFingerprint = capabilityFingerprint(slot.profile);
    const PlanSource source{"P-001", "LP", "CS", cases("40"), friday, friday, m6Fixtures::model7D(), {"G-LP", "B1", "SITE-1"}, true, {}};
    RunConfig config = m6Fixtures::config7D();
    config.floor.stagesEnabled = {true, true, false, true};
    config.floor.budget.searchNodes = 10;
    const Outputs outputs = outputsFor(RunInputs{{source}, {slot}, "UNMAPPED"}, config);
    REQUIRE(outputs.run.laneDates.size() == 1);
    REQUIRE(outputs.run.laneDates[0].candidates.size() == 1);
    CHECK(outputs.run.laneDates[0].fullness[0] == FullnessLabel::FitCheckIncomplete);
    CHECK(outputs.run.store.find(outputs.run.laneDates[0].candidates[0])->content().handlingUnits.size() == 3);
    CHECK(ledgerRow(outputs.ledger, "P-001").unheld == cases("10"));
    const BoardRow row = rowOf(outputs.board, "LP", 0);
    CHECK(row.result == "not full - fit check incomplete");
    CHECK(row.t3 == "PENDING");
    const string json = outputs.semanticText();
    CHECK(json.find("\"DoesNotFit\"") == string::npos);
    CHECK(json.find(R"("code":"W_GEOMETRY_UNDECIDED")") != string::npos);
    CHECK(occurrences(json, R"("stale":false,"t3":"PENDING")") == 1);
}

TEST_CASE("UT-92-09: the same injected conflict and the same logical input give the same IDs and hash at any worker count") {
    const auto injected = [](size_t workers, bool reversedInput) {
        RunInputs inputs = m6Fixtures::holiday7D();
        if (reversedInput) {
            reverse(inputs.sources.begin(), inputs.sources.end());
            reverse(inputs.slots.begin(), inputs.slots.end());
        }
        RunConfig config = m6Fixtures::config7D(workers);
        config.snapshotFingerprint = runInputsFingerprint(inputs);
        bool fired = false;
        config.beforeCommitForTest = [fired](const LaneDate& laneDate, RunLedger& ledger) mutable {
            if (fired || laneDate.first != "L1") return;
            fired = true;
            ledger.hold({"competitor", 1}, laneDate.second, {{{"F-002", "CS"}, m6Fixtures::cases("10")}}, ledger.version());
        };
        return outputsFor(inputs, config).hash();
    };
    const string reference = injected(1, false);
    for (const size_t workers : {2, 4, 8}) {
        CAPTURE(workers);
        CHECK(injected(workers, false) == reference);
    }
    CHECK(injected(1, true) == reference);
}

TEST_CASE("UT-13-01: with no default parameter the run records DEFAULT_PARAMETER_UNKNOWN") {
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D());
    CHECK_FALSE(outputs.parameter.known);
    CHECK(outputs.semanticText().find("DEFAULT_PARAMETER_UNKNOWN") != string::npos);
    CHECK(canonicalJson(EvidenceManifest(cleanBuild()).value()).value->find("DEFAULT_PARAMETER_UNKNOWN") != string::npos);
}

TEST_CASE("UT-13-02: a recorded parameter appears with its name, value and source in the output and the manifest") {
    const DefaultParameterInput input{"PALLET_DEFAULT", "TLD", "Pallet-Defaults package (synthetic)", nullopt};
    const Outputs outputs = outputsFor(m6Fixtures::holiday7D(), m6Fixtures::config7D(), input);
    CHECK(outputs.semanticText().find("\"name\":\"PALLET_DEFAULT\"") != string::npos);
    EvidenceManifest manifest(cleanBuild());
    manifest.setDefaultParameter(outputs.parameter);
    const string text = *canonicalJson(manifest.value()).value;
    CHECK(text.find("\"value\":\"TLD\"") != string::npos);
    CHECK(text.find("Pallet-Defaults package (synthetic)") != string::npos);
}

TEST_CASE("UT-13-03: a different parameter value gives a different semantic hash") {
    const Outputs tld = outputsFor(m6Fixtures::holiday7D(), m6Fixtures::config7D(), DefaultParameterInput{"PALLET_DEFAULT", "TLD", "s", nullopt});
    const Outputs gma = outputsFor(m6Fixtures::holiday7D(), m6Fixtures::config7D(), DefaultParameterInput{"PALLET_DEFAULT", "GMA", "s", nullopt});
    CHECK(tld.hash() != gma.hash());
}

TEST_CASE("UT-13-04: a run override beats the params-file value, an empty override included, and both are recorded") {
    const DefaultParameterRecord fileOnly = recordDefaultParameter(DefaultParameterInput{"PALLET_DEFAULT", "TLD", "params-file", nullopt});
    CHECK(effectiveDefaultParameterValue(fileOnly) == "TLD");
    CHECK(effectiveDefaultParameterSource(fileOnly) == "params-file");
    const DefaultParameterRecord overridden = recordDefaultParameter(DefaultParameterInput{"PALLET_DEFAULT", "TLD", "params-file", string("GMA")});
    CHECK(effectiveDefaultParameterValue(overridden) == "GMA");
    CHECK(effectiveDefaultParameterSource(overridden) == "run-override");
    const DefaultParameterRecord emptied = recordDefaultParameter(DefaultParameterInput{"PALLET_DEFAULT", "TLD", "params-file", string()});
    CHECK(effectiveDefaultParameterValue(emptied).empty());
    CHECK(effectiveDefaultParameterSource(emptied) == "run-override");
    const DefaultParameterRecord unknown = recordDefaultParameter(nullopt);
    CHECK(effectiveDefaultParameterValue(unknown).empty());

    const Outputs outputs = outputsFor(m6Fixtures::holiday7D(), m6Fixtures::config7D(),
                                       DefaultParameterInput{"PALLET_DEFAULT", "TLD", "params-file", string("GMA")});
    const string text = outputs.semanticText();
    CHECK(text.find(R"("effective_source":"run-override","effective_value":"GMA")") != string::npos);
    CHECK(text.find(R"("precedence_applied":true)") != string::npos);
    // An unknown parameter keeps its old record: no effective fields, precedence not applied.
    const string unknownText = outputsFor(m6Fixtures::holiday7D()).semanticText();
    CHECK(unknownText.find("effective_value") == string::npos);
    CHECK(unknownText.find(R"("precedence_applied":false)") != string::npos);
}

TEST_CASE("UT-93-01: the manifest holds every required field") {
    EvidenceManifest manifest(cleanBuild());
    manifest.addInput({"tests/m6/support/m6Fixtures.hpp", string(64, '1')});
    manifest.setProductMasterHash(string(64, '2'));
    manifest.setConfiguration(string(64, '3'));
    manifest.addCommand("ctest -R m6Core");
    manifest.addOutput({"evidence/semantic.json", string(64, '4')});
    manifest.setTimes("2026-11-30T10:00:00", "2026-11-30T10:00:02");
    manifest.expect("UT-41-01", "UFX-PAPER");
    const string text = *canonicalJson(manifest.value()).value;
    for (const char* field : {"commit", "clean", "platform", "compiler", "inputs", "product_master_sha256", "configuration", "default_parameter",
                              "commands", "outputs", "results", "start_time", "end_time"}) {
        CAPTURE(field);
        CHECK(text.find(string("\"") + field + "\"") != string::npos);
    }
}

TEST_CASE("UT-93-02: a dirty working tree can never be acceptance evidence") {
    BuildIdentity dirty = cleanBuild();
    dirty.clean = false;
    const EvidenceManifest manifest(dirty);
    CHECK_FALSE(manifest.acceptanceEligible());
    CHECK(canonicalJson(manifest.value()).value->find("\"acceptance_eligible\":false") != string::npos);
}

TEST_CASE("UT-93-03: a missing fixture is BLOCKED and a PASS record does not change that") {
    EvidenceManifest manifest(cleanBuild());
    manifest.expect("UT-41-15", "FX-HIST-331");
    manifest.blockMissingFixture("UT-41-15", "A4: original 331-pattern input not recovered");
    manifest.record({"UT-41-15", string(40, 'c'), "build-1", "FX-HIST-331", true});
    CHECK(manifest.entries().at("UT-41-15").status == EvidenceStatus::Blocked);
    CHECK(manifest.entries().at("UT-41-15").ineligible.size() == 1);
}

TEST_CASE("UT-93-04: a test with no execution record stays NOT_RUN") {
    EvidenceManifest manifest(cleanBuild());
    manifest.expect("UT-41-01", "UFX-PAPER");
    CHECK(manifest.entries().at("UT-41-01").status == EvidenceStatus::NotRun);
    manifest.record({"UT-41-01", string(40, 'c'), "build-1", "UFX-PAPER", true});
    CHECK(manifest.entries().at("UT-41-01").status == EvidenceStatus::Pass);
}

TEST_CASE("UT-93-05: a 470 s timing is recorded with its boundary, workload and workers, and never judged") {
    EvidenceManifest manifest(cleanBuild());
    manifest.setTimes("2026-11-30T10:00:00", "2026-11-30T10:07:50");
    manifest.addTiming({"input read to candidates committed", "synthetic UFX-7D holiday", 4, 470000, "about four equivalent cores (synthetic note)"});
    const string text = *canonicalJson(manifest.value()).value;
    CHECK(text.find("\"duration_ms\":470000") != string::npos);
    CHECK(text.find("\"workers\":4") != string::npos);
    CHECK(text.find("\"boundary\":\"input read to candidates committed\"") != string::npos);
    CHECK(text.find("\"timing_judged\":false") != string::npos);
    CHECK(text.find("threshold") == string::npos);
}

TEST_CASE("UT-93-06: a PASS from another commit, build or fixture is kept but never counted") {
    for (int field = 0; field < 3; ++field) {
        EvidenceManifest manifest(cleanBuild());
        manifest.expect("UT-41-01", "UFX-PAPER");
        ExecutionRecord record{"UT-41-01", string(40, 'c'), "build-1", "UFX-PAPER", true};
        if (field == 0) record.commit = string(40, 'd');
        if (field == 1) record.buildId = "build-2";
        if (field == 2) record.fixtureKey = "UFX-PAPER-OLD";
        manifest.record(record);
        CAPTURE(field);
        CHECK(manifest.entries().at("UT-41-01").status == EvidenceStatus::NotRun);
        CHECK(manifest.entries().at("UT-41-01").ineligible.size() == 1);
    }
}

}  // TEST_SUITE
