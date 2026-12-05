// MOD-21 m6Authorization and MOD-23 m6SevenDayView.
#include "doctest.h"
#include "m6Ctl.hpp"
#include "m6Authorization.hpp"
#include "m6Fixtures.hpp"
#include "m6LegacyDay.hpp"
#include "m6RunOrchestrator.hpp"
#include "m6SevenDayView.hpp"

#include <algorithm>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

const CalendarDate friday = m6Fixtures::day7D;
CalendarDate plusDays(int days) { return addDays(friday, days); }

// UFX-CAL (synthetic): one lane; Fri and Sat requested and CTL-eligible, Sun requested only, Mon CTL only.
CalendarInputs ufxCal() {
    CalendarInputs inputs;
    inputs.requested["L1"] = {friday, plusDays(1), plusDays(2)};
    inputs.ctlEligible["L1"] = {friday, plusDays(1), plusDays(3)};
    inputs.requestedSource = "UFX-CAL requested dates";
    return inputs;
}

// UFX-7D-CAL (synthetic): UFX-7D holiday requests; CTL excludes L3 D+2 and adds L1 D+4.
CalendarInputs ufx7dCal() {
    CalendarInputs inputs;
    inputs.requested = {{"L1", {friday, plusDays(3)}}, {"L2", {plusDays(1)}}, {"L3", {plusDays(2)}}};
    inputs.ctlEligible = {{"L1", {friday, plusDays(3), plusDays(4)}}, {"L2", {plusDays(1)}}, {"L3", {}}};
    inputs.requestedSource = "UFX-7D-CAL requested dates";
    return inputs;
}

AuthorizationResult authorized(const CalendarInputs& inputs) {
    const Parsed<AuthorizationResult> result = authorize(inputs);
    REQUIRE(result.ok());
    return *result.value;
}

DateStatus statusOf(const AuthorizationResult& result, const string& lane, CalendarDate date) {
    for (const LaneDateStatus& status : result.statuses) {
        if (status.laneId == lane && status.date == date) return status.status;
    }
    FAIL("no status for " << lane << " " << isoText(date));
    return DateStatus::NotRequested;
}

size_t countOf(const vector<Message>& messages, MessageCode code) {
    return static_cast<size_t>(count_if(messages.begin(), messages.end(), [&](const Message& message) { return message.code == code; }));
}

Slot slotOn(const string& lane, CalendarDate date) { return Slot{"slot-" + lane + isoText(date), lane, date, 0, "53F", false, 0}; }

// UFX-7D holiday: one slot each on L1 D, L2 D+1, L3 D+2, L1 D+3.
LaneDateSet holidayAuthorized() { return {{"L1", friday}, {"L2", plusDays(1)}, {"L3", plusDays(2)}, {"L1", plusDays(3)}}; }
vector<Slot> holidaySlots() { return {slotOn("L1", friday), slotOn("L2", plusDays(1)), slotOn("L3", plusDays(2)), slotOn("L1", plusDays(3))}; }

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-21-01: dates both requested and CTL-eligible are authorized") {
    const AuthorizationResult result = authorized(ufxCal());
    CHECK(statusOf(result, "L1", friday) == DateStatus::Authorized);
    CHECK(statusOf(result, "L1", plusDays(1)) == DateStatus::Authorized);
}

TEST_CASE("UT-21-02: a requested date outside the CTL window is AUTHORIZED, the relation kept as evidence, no conflict") {
    const AuthorizationResult result = authorized(ufxCal());
    CHECK(statusOf(result, "L1", plusDays(2)) == DateStatus::Authorized);
    CHECK(result.authorized.count({"L1", plusDays(2)}) == 1);
    CHECK(countOf(result.messages, MessageCode::E_CALENDAR_CONFLICT) == 0);
    REQUIRE(countOf(result.messages, MessageCode::X_OUTSIDE_LEVEL_LOAD_WINDOW) == 1);
    for (const LaneDateStatus& status : result.statuses) CHECK(status.outsideLevelLoadWindow == (status.date == plusDays(2)));
    CHECK(codeSpec(MessageCode::X_OUTSIDE_LEVEL_LOAD_WINDOW).severity == Severity::Info);

    // No cargo held back because of CTL: a source available and due on Sunday is held on Sunday's
    // slot, one slot per authorized date (synthetic, on the UFX-7D truck).
    RunInputs inputs{{PlanSource{"S-001", "L1", "CS", m6Fixtures::cases("30"), plusDays(2), plusDays(2), m6Fixtures::model7D(),
                                 {"G-L1", "B1", "SITE-1"}, false, {}}},
                     {},
                     "UFX-CAL requested dates"};
    for (const LaneDate& laneDate : result.authorized) inputs.slots.push_back(m6Fixtures::slot7D(laneDate.first, static_cast<int>(daysBetween(friday, laneDate.second))));
    const RunResult run = std::move(*runPlan(inputs, m6Fixtures::config7D()).value);
    CHECK(run.ledger.entry({"S-001", "CS"})->unheld.isZero());
    CHECK(run.notHeld.empty());
    for (const LaneDateOutcome& outcome : run.laneDates) {
        CAPTURE(isoText(outcome.laneDate.second));
        CHECK(outcome.candidates.size() == (outcome.laneDate.second == plusDays(2) ? 1u : 0u));
    }
}

TEST_CASE("UT-21-03: a CTL-eligible date not requested is NOT_REQUESTED, an Info and not a conflict") {
    const AuthorizationResult result = authorized(ufxCal());
    CHECK(statusOf(result, "L1", plusDays(3)) == DateStatus::NotRequested);
    CHECK(result.authorized.count({"L1", plusDays(3)}) == 0);
    CHECK(countOf(result.messages, MessageCode::I_CTL_ELIGIBLE_NOT_REQUESTED) == 1);
    CHECK(countOf(result.messages, MessageCode::E_CALENDAR_CONFLICT) == 0);
}

TEST_CASE("UT-21-04: CTL neither removes the requested Sunday nor adds the unrequested Monday") {
    const AuthorizationResult result = authorized(ufxCal());
    CHECK(result.authorized == LaneDateSet{{"L1", friday}, {"L1", plusDays(1)}, {"L1", plusDays(2)}});
    CalendarInputs narrowed = ufxCal();
    narrowed.ctlEligible["L1"] = {friday};
    CHECK(authorized(narrowed).authorized == result.authorized);
    CalendarInputs widened = ufxCal();
    for (int day = 0; day < 7; ++day) widened.ctlEligible["L1"].insert(plusDays(day));
    CHECK(authorized(widened).authorized == result.authorized);
}

TEST_CASE("UT-21-05: any policy but FOLLOW_REQUESTED_DEPARTURES refuses the run, the retired one included") {
    for (const char* policy : {"NONE_REPORT_CONFLICT", "CLIENT_WINS", "CTL_WINS", ""}) {
        CalendarInputs inputs = ufxCal();
        inputs.policy = policy;
        const Parsed<AuthorizationResult> result = authorize(inputs);
        CAPTURE(policy);
        REQUIRE_FALSE(result.ok());
        CHECK(result.error->field == "calendar_policy");
        CHECK(result.error->reason.find("X_CONFIGURATION_REFUSED") == 0);
    }
}

TEST_CASE("UT-21-06: weekend dates requested and eligible are authorized") {
    CalendarInputs inputs;
    inputs.requested["L1"] = {plusDays(1), plusDays(2)};
    inputs.ctlEligible["L1"] = {plusDays(1), plusDays(2)};
    CHECK(authorized(inputs).authorized.size() == 2);
    CHECK(weekdayIndex(plusDays(1)) == 5);
    CHECK(weekdayIndex(plusDays(2)) == 6);
}

TEST_CASE("UT-21-07: an ordinary Wednesday authorizes only the requested Friday") {
    CalendarInputs inputs;
    inputs.requested["L1"] = {friday};
    inputs.ctlEligible["L1"] = {friday};
    CHECK(authorized(inputs).authorized == LaneDateSet{{"L1", friday}});
}

TEST_CASE("UT-21-08: a holiday Wednesday authorizes Fri, Sat, Sun and Mon, and nothing on Tue to Thu") {
    CalendarInputs inputs;
    inputs.requested["L1"] = {friday, plusDays(1), plusDays(2), plusDays(3)};
    for (int day = 0; day < 7; ++day) inputs.ctlEligible["L1"].insert(plusDays(day));
    const AuthorizationResult result = authorized(inputs);
    CHECK(result.authorized.size() == 4);
    for (int day = 4; day < 7; ++day) CHECK(statusOf(result, "L1", plusDays(day)) == DateStatus::NotRequested);
}

TEST_CASE("UT-21-09: required cargo due on a requested date outside the CTL window is planned there") {
    RunInputs inputs = m6Fixtures::holiday7D();
    const Parsed<RunResult> run = runPlan(inputs, m6Fixtures::config7D());
    REQUIRE(run.ok());
    bool sundayPlanned = false;
    for (const LaneDateOutcome& outcome : run.value->laneDates) {
        sundayPlanned = sundayPlanned || (outcome.laneDate.first == "L3" && outcome.laneDate.second == plusDays(2) && outcome.candidates.size() == 1);
    }
    CHECK(sundayPlanned);
    CHECK(run.value->ledger.entry({"C-003", "CS"})->unheld.isZero());
}

TEST_CASE("UT-21-10: legacy mode keeps every valid booking's slots, outside the CTL window too, and reports M5's skip") {
    m6LegacyDay::Day day;
    day.bookings = {m6LegacyDay::booking("2026-11-26", "1"), m6LegacyDay::booking("2026-11-28", "1"), m6LegacyDay::booking("2026-12-02", "2")};
    const LegacySnapshot snapshot = m6LegacyDay::freeze("legacyWindow", day);
    const SlotResult slots = *buildSlots(snapshot, {}).value;
    CHECK(slots.slots.size() == 4);
    REQUIRE(slots.m5Book);
    CHECK(slots.m5Book->reservations.size() == 1);
    CHECK(countOf(slots.messages, MessageCode::X_KNOWN_M5_DIFFERENCE) == 2);
    CHECK(countOf(slots.messages, MessageCode::E_CALENDAR_CONFLICT) == 0);
    const AuthorizationResult legacy = authorizeLegacy(*slots.ctlWindow, slots.slots);
    CHECK(legacy.authorized.size() == 3);
    for (const LaneDateStatus& status : legacy.statuses) {
        if (status.status == DateStatus::Authorized) CHECK(status.outsideLevelLoadWindow == (status.date != plusDays(1)));
    }
}

TEST_CASE("UT-21-11: with no requested dates nothing is authorized and every CTL date is NOT_REQUESTED") {
    CalendarInputs inputs;
    inputs.ctlEligible["L1"] = {friday, plusDays(1)};
    const AuthorizationResult result = authorized(inputs);
    CHECK(result.authorized.empty());
    CHECK(countOf(result.messages, MessageCode::I_CTL_ELIGIBLE_NOT_REQUESTED) == 2);
}

TEST_CASE("UT-21-12: real ship-date field and Wednesday inputs" * doctest::skip() *
          doctest::description("SKIP: blocked by A2 - production confirmation of the calendar policy")) {
    FAIL("blocked by A2 - production confirmation of the calendar policy");
}

TEST_CASE("UT-21-13: production confirmation of the calendar policy" * doctest::skip() *
          doctest::description("SKIP: blocked by A2 - deployed handling outside LEVEL_LOAD not verified")) {
    FAIL("blocked by A2 - deployed handling outside LEVEL_LOAD not verified");
}

TEST_CASE("UT-21-14: UFX-7D-CAL authorizes L3 D+2 with its CTL exclusion as evidence, and leaves L1 D+4 unrequested") {
    const AuthorizationResult result = authorized(ufx7dCal());
    CHECK(statusOf(result, "L3", plusDays(2)) == DateStatus::Authorized);
    CHECK(statusOf(result, "L1", plusDays(4)) == DateStatus::NotRequested);
    CHECK(result.authorized == LaneDateSet{{"L1", friday}, {"L1", plusDays(3)}, {"L2", plusDays(1)}, {"L3", plusDays(2)}});
    CHECK(countOf(result.messages, MessageCode::X_OUTSIDE_LEVEL_LOAD_WINDOW) == 1);
    CHECK(countOf(result.messages, MessageCode::I_CTL_ELIGIBLE_NOT_REQUESTED) == 1);
    const Parsed<RunResult> run = runPlan(m6Fixtures::holiday7D(), m6Fixtures::config7D());
    REQUIRE(run.ok());
    CHECK(run.value->ledger.entry({"C-003", "CS"})->heldTotal == m6Fixtures::cases("30"));
}

TEST_CASE("UT-21-15: one valid booking keeps its slot under both calendar authorities") {
    m6LegacyDay::Day day;
    day.demandRows = {m6LegacyDay::strRow("C-003", "UFX-PROD", "2026-11-29", "30")};
    day.bookings = {m6LegacyDay::booking("2026-11-29", "1")};
    const LegacySnapshot snapshot = m6LegacyDay::freeze("twoAuthorities", day);
    const SlotResult slots = *buildSlots(snapshot, {}).value;
    REQUIRE(slots.slots.size() == 1);
    const string lane = laneIdOf("2027", "2528", "TL");
    CHECK(authorizeLegacy(*slots.ctlWindow, slots.slots).authorized.count({lane, plusDays(2)}) == 1);
    CalendarInputs explicitInputs;
    explicitInputs.requested[lane] = {plusDays(2)};
    explicitInputs.ctlEligible[lane] = {friday};
    const AuthorizationResult explicitResult = authorized(explicitInputs);
    CHECK(statusOf(explicitResult, lane, plusDays(2)) == DateStatus::Authorized);
    CHECK(countOf(explicitResult.messages, MessageCode::X_OUTSIDE_LEVEL_LOAD_WINDOW) == 1);
    m6LegacyDay::Day unbooked = day;
    unbooked.bookings = {};
    CHECK(buildSlots(m6LegacyDay::freeze("noBooking", unbooked), {}).value->slots.empty());
}

TEST_CASE("UT-21-16: UFX-7D-HOLWIN - trucks booked before the holiday window keep their slots and their cargo is planned") {
    // Run Wednesday 2026-11-25; dated CTL window +6..+7 (1-2 Dec); L1 booked 3 trucks on +5 and 2 on +6.
    m6LegacyDay::Day day;
    day.ctlRows = {R"({"ZDATE":"2026-11-25","ZDAY":"","LEVEL_LOAD_START":6,"LEVEL_LOAD_END":7,"AUTO_O2":2})"};
    day.bookings = {m6LegacyDay::booking("2026-11-30", "3"), m6LegacyDay::booking("2026-12-01", "2")};
    day.demandRows = {m6LegacyDay::strRow("R1", "UFX-PROD", "2026-11-30", "100")};
    const LegacySnapshot snapshot = m6LegacyDay::freeze("holwin", day);
    const SlotResult slots = *buildSlots(snapshot, {}).value;
    const string lane = laneIdOf("2027", "2528", "TL");
    size_t onFifth = 0;
    size_t onSixth = 0;
    for (const Slot& slot : slots.slots) (slot.date == CalendarDate{2026, 11, 30} ? onFifth : onSixth)++;
    CHECK(onFifth == 3);
    CHECK(onSixth == 2);
    REQUIRE(slots.m5Book);
    CHECK(slots.m5Book->reservedTrucks == 2);
    CHECK(countOf(slots.messages, MessageCode::X_KNOWN_M5_DIFFERENCE) == 1);

    CalendarInputs explicitInputs;
    explicitInputs.requested[lane] = {CalendarDate{2026, 11, 30}, CalendarDate{2026, 12, 1}};
    explicitInputs.ctlEligible[lane] = {CalendarDate{2026, 12, 1}, CalendarDate{2026, 12, 2}};
    CHECK(authorized(explicitInputs).authorized.size() == 2);
    CHECK(authorizeLegacy(*slots.ctlWindow, slots.slots).authorized == authorized(explicitInputs).authorized);

    RunInputs inputs{{m6Fixtures::planSources7D().front()}, {}, "PlaceHolder bookings"};
    inputs.sources[0].available = CalendarDate{2026, 11, 30};
    inputs.sources[0].due = CalendarDate{2026, 11, 30};
    for (const Slot& slot : slots.slots) {
        PlannedSlot planned{slot, m6Fixtures::profile7D(), capabilityFingerprint(m6Fixtures::profile7D())};
        planned.slot.laneId = "L1";
        inputs.slots.push_back(planned);
    }
    const Parsed<RunResult> run = runPlan(inputs, m6Fixtures::config7D());
    REQUIRE(run.ok());
    CHECK(run.value->ledger.entry({"A-001", "CS"})->unheld.isZero());
}

TEST_CASE("UT-21-17: AUTO_O2 and the level-loading window never change the six booked slots") {
    const auto slotsWith = [](int start, int end, int autoO2) {
        m6LegacyDay::Day day;
        day.ctlRows = {R"({"ZDATE":"2026-11-25","ZDAY":"","LEVEL_LOAD_START":)" + to_string(start) + R"(,"LEVEL_LOAD_END":)" +
                       to_string(end) + R"(,"AUTO_O2":)" + to_string(autoO2) + "}"};
        day.bookings = {m6LegacyDay::booking("2026-11-30", "3"), m6LegacyDay::booking("2026-12-01", "2"), m6LegacyDay::booking("2026-12-03", "1")};
        return buildSlots(m6LegacyDay::freeze("auto" + to_string(start) + "_" + to_string(autoO2), day), {}).value->slots;
    };
    const vector<Slot> reference = slotsWith(6, 7, 1);
    REQUIRE(reference.size() == 6);
    set<CalendarDate> dates;
    for (const Slot& slot : reference) dates.insert(slot.date);
    CHECK(dates == set<CalendarDate>{CalendarDate{2026, 11, 30}, CalendarDate{2026, 12, 1}, CalendarDate{2026, 12, 3}});
    for (const tuple<int, int, int>& variant : vector<tuple<int, int, int>>{{6, 7, 25}, {6, 7, 50}, {5, 6, 1}}) {
        const vector<Slot> varied = slotsWith(get<0>(variant), get<1>(variant), get<2>(variant));
        CAPTURE(get<2>(variant));
        REQUIRE(varied.size() == reference.size());
        for (size_t index = 0; index < varied.size(); ++index) {
            CHECK(varied[index].slotId == reference[index].slotId);
            CHECK(varied[index].date == reference[index].date);
        }
    }
    // The +8 slot stays authorized while its cargo, available +9, is not held: no empty truck is sent.
    RunInputs inputs{{m6Fixtures::planSources7D().front()}, {}, "PlaceHolder bookings"};
    inputs.sources[0].due = CalendarDate{2026, 12, 3};
    inputs.sources[0].available = CalendarDate{2026, 12, 4};
    PlannedSlot eighth{reference.back(), m6Fixtures::profile7D(), capabilityFingerprint(m6Fixtures::profile7D())};
    eighth.slot.laneId = "L1";
    inputs.slots = {eighth};
    const Parsed<RunResult> run = runPlan(inputs, m6Fixtures::config7D());
    REQUIRE(run.ok());
    REQUIRE(run.value->laneDates.size() == 1);
    CHECK(run.value->laneDates[0].candidates.empty());
    CHECK(run.value->ledger.entry({"A-001", "CS"})->unheld == m6Fixtures::cases("80"));
}

TEST_CASE("UT-21-18: with missing or invalid CTL evidence every valid booking is kept and the CTL defect is recorded") {
    const auto slotsWith = [](const vector<string>& ctlRows, const string& name) {
        m6LegacyDay::Day day;
        day.ctlRows = ctlRows;
        day.bookings = {m6LegacyDay::booking("2026-11-30", "3"), m6LegacyDay::booking("2026-12-01", "2"), m6LegacyDay::booking("2026-12-03", "1")};
        return *buildSlots(m6LegacyDay::freeze(name, day), {}).value;
    };
    const SlotResult valid = slotsWith({m6LegacyDay::weekdayCtl}, "ctlValid");
    REQUIRE(valid.ctlWindow);
    CHECK(valid.ctlDefect.empty());
    REQUIRE(valid.slots.size() == 6);
    for (const pair<vector<string>, string>& ctlCase : vector<pair<vector<string>, string>>{
             {{}, "ctlMissing"},
             {{R"({"ZDATE":"2026-11-25","ZDAY":"","LEVEL_LOAD_START":7,"LEVEL_LOAD_END":6,"AUTO_O2":1})"}, "ctlInverted"}}) {
        const vector<string>& rows = ctlCase.first;
        const string& name = ctlCase.second;
        CAPTURE(name);
        const SlotResult defective = slotsWith(rows, name);
        CHECK_FALSE(defective.ctlWindow);
        CHECK_FALSE(defective.ctlDefect.empty());
        REQUIRE(defective.slots.size() == valid.slots.size());
        for (size_t index = 0; index < valid.slots.size(); ++index) CHECK(defective.slots[index].slotId == valid.slots[index].slotId);
        for (const BookingDisposition& booking : defective.bookings) CHECK(booking.authorized);
    }
}

TEST_CASE("UT-23-01: the seven dates run Friday to Thursday, empty days included") {
    const SevenDayView view = sevenDayView(m6Fixtures::runDate7D, holidayAuthorized(), holidaySlots());
    REQUIRE(view.dates.size() == 7);
    CHECK(view.dates.front().date == friday);
    CHECK(view.dates.back().date == plusDays(6));
    for (int day = 0; day < 4; ++day) CHECK(view.dates[static_cast<size_t>(day)].slots == 1);
    for (int day = 4; day < 7; ++day) CHECK(view.dates[static_cast<size_t>(day)].slots == 0);
}

TEST_CASE("UT-23-02: the run date is held apart from the first displayed date") {
    const SevenDayView view = sevenDayView(m6Fixtures::runDate7D, holidayAuthorized(), holidaySlots());
    CHECK(view.runDate == CalendarDate{2026, 11, 25});
    CHECK(weekdayIndex(view.runDate) == 2);
    CHECK(view.anchor == friday);
}

TEST_CASE("UT-23-03: a displayed date that is not authorized shows no slot, whatever is booked on it") {
    vector<Slot> slots = holidaySlots();
    slots.push_back(slotOn("L1", plusDays(5)));
    const LaneDateSet authorizedDates = holidayAuthorized();
    const SevenDayView view = sevenDayView(m6Fixtures::runDate7D, authorizedDates, slots);
    CHECK_FALSE(view.dates[5].authorized);
    CHECK(view.dates[5].slots == 0);
    CHECK(authorizedDates == holidayAuthorized());
}

TEST_CASE("UT-23-04: an authorized date beyond the seven is listed apart and still planned (proposal, needs agreement)") {
    LaneDateSet authorizedDates = holidayAuthorized();
    authorizedDates.insert({"L2", plusDays(8)});
    const SevenDayView view = sevenDayView(m6Fixtures::runDate7D, authorizedDates, holidaySlots());
    CHECK(view.authorizedOutsideWindow == vector<CalendarDate>{plusDays(8)});
    CHECK(authorizedDates.count({"L2", plusDays(8)}) == 1);
}

TEST_CASE("UT-23-05: with no authorized departure the view anchors on the run date and says so (proposal, needs agreement)") {
    const SevenDayView view = sevenDayView(m6Fixtures::runDate7D, {}, {});
    CHECK(view.noAuthorizedDepartures);
    CHECK(view.anchor == m6Fixtures::runDate7D);
    CHECK(view.dates.size() == 7);
}

TEST_CASE("UT-23-06: the approved anchor rule" * doctest::skip() * doctest::description("SKIP: blocked by A2 - anchor rule not approved")) {
    FAIL("blocked by A2 - anchor rule not approved");
}

TEST_CASE("UT-20-09 PROPOSED: one-day leap and year-end windows keep inclusive date boundaries") {
    const CalendarDate leap{2024, 2, 29};
    const CalendarDate yearEnd{2026, 12, 31};
    const CtlWindow one{leap, leap, leap, false};
    CHECK(one.eligibleDates() == vector<CalendarDate>{leap});
    CHECK_FALSE(one.contains(addDays(leap, -1)));
    CHECK(one.contains(leap));
    CHECK_FALSE(one.contains(addDays(leap, 1)));
    const CtlWindow empty{leap, addDays(leap, 1), leap, false};
    CHECK(empty.eligibleDates().empty());
    CHECK_FALSE(empty.contains(leap));
    const CtlWindow crossing{yearEnd, yearEnd, addDays(yearEnd, 1), false};
    CHECK(crossing.eligibleDates() == vector<CalendarDate>{yearEnd, {2027, 1, 1}});
    CHECK_FALSE(parseIsoDate("2024-02-30").ok());
    CHECK_FALSE(parseIsoDate("1900-02-29").ok());
    CHECK(parseIsoDate("2000-02-29").ok());
}

}  // TEST_SUITE
