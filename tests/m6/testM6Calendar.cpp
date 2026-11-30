// MOD-21 m6Authorization and MOD-23 m6SevenDayView.
#include "doctest.h"
#include "m6Authorization.hpp"
#include "m6Fixtures.hpp"
#include "m6LegacyDay.hpp"
#include "m6SevenDayView.hpp"

#include <algorithm>
#include <string>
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
    CHECK(result.authorized.size() == 2);
}

TEST_CASE("UT-21-02: a requested date CTL does not allow is CALENDAR_UNRESOLVED with E_CALENDAR_CONFLICT") {
    const AuthorizationResult result = authorized(ufxCal());
    CHECK(statusOf(result, "L1", plusDays(2)) == DateStatus::CalendarUnresolved);
    CHECK(result.authorized.count({"L1", plusDays(2)}) == 0);
    const auto conflict = find_if(result.messages.begin(), result.messages.end(),
                                  [](const Message& message) { return message.code == MessageCode::E_CALENDAR_CONFLICT; });
    REQUIRE(conflict != result.messages.end());
    CHECK(conflict->lane == "L1");
    CHECK(conflict->date == plusDays(2));
    CHECK(conflict->evidence.at("requested_source") == "UFX-CAL requested dates");
    CHECK(conflict->evidence.at("ctl_dates_checked") == "3");
}

TEST_CASE("UT-21-03: a CTL-eligible date not requested is NOT_REQUESTED, an Info and not a conflict") {
    const AuthorizationResult result = authorized(ufxCal());
    CHECK(statusOf(result, "L1", plusDays(3)) == DateStatus::NotRequested);
    CHECK(countOf(result.messages, MessageCode::I_CTL_ELIGIBLE_NOT_REQUESTED) == 1);
    CHECK(countOf(result.messages, MessageCode::E_CALENDAR_CONFLICT) == 1);
}

TEST_CASE("UT-21-04: neither the client nor CTL wins the Sunday conflict") {
    const AuthorizationResult result = authorized(ufxCal());
    CHECK(statusOf(result, "L1", plusDays(2)) == DateStatus::CalendarUnresolved);
    CHECK(result.authorized.count({"L1", plusDays(2)}) == 0);
    for (const char* policy : {"CLIENT_WINS", "CTL_WINS"}) {
        CalendarInputs inputs = ufxCal();
        inputs.policy = policy;
        CHECK_FALSE(authorize(inputs).ok());
    }
}

TEST_CASE("UT-21-05: an unknown policy value refuses the run") {
    CalendarInputs inputs = ufxCal();
    inputs.policy = "SOMETHING_ELSE";
    const Parsed<AuthorizationResult> result = authorize(inputs);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error->field == "calendar_precedence_policy");
    CHECK(result.error->reason.find("X_CONFIGURATION_REFUSED") == 0);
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
    const AuthorizationResult result = authorized(inputs);
    CHECK(result.authorized == LaneDateSet{{"L1", friday}});
}

TEST_CASE("UT-21-08: a holiday Wednesday authorizes Fri, Sat, Sun and Mon, and nothing on Tue to Thu") {
    CalendarInputs inputs;
    inputs.requested["L1"] = {friday, plusDays(1), plusDays(2), plusDays(3)};
    for (int day = 0; day < 7; ++day) inputs.ctlEligible["L1"].insert(plusDays(day));
    const AuthorizationResult result = authorized(inputs);
    CHECK(result.authorized.size() == 4);
    for (int day = 4; day < 7; ++day) CHECK(statusOf(result, "L1", plusDays(day)) == DateStatus::NotRequested);
}

TEST_CASE("UT-21-09: cargo due on a CALENDAR_UNRESOLVED date is reported with that reason") {
    const AuthorizationResult result = authorized(ufxCal());
    const vector<UnservedRow> unserved =
        unservedByCalendar(result, {{"S-SUN", "L1", plusDays(2)}, {"S-FRI", "L1", friday}, {"S-MON", "L1", plusDays(3)}});
    REQUIRE(unserved.size() == 1);
    CHECK(unserved.front().sourceRowId == "S-SUN");
    CHECK(unserved.front().reason == "CALENDAR_UNRESOLVED");
}

TEST_CASE("UT-21-10: legacy mode authorizes the run-wide CTL window and never raises a calendar conflict") {
    const CtlWindow window{CalendarDate{2026, 11, 25}, friday, plusDays(4), false};
    const AuthorizationResult result = authorizeLegacy(window, {"L2", "L1", "L1"});
    CHECK(result.authorized.size() == 10);
    CHECK(result.messages.empty());
    for (const LaneDateStatus& status : result.statuses) CHECK(status.status == DateStatus::Authorized);
}

TEST_CASE("UT-21-11: with no requested dates nothing is authorized and every CTL date is NOT_REQUESTED") {
    CalendarInputs inputs;
    inputs.ctlEligible["L1"] = {friday, plusDays(1)};
    const AuthorizationResult result = authorized(inputs);
    CHECK(result.authorized.empty());
    CHECK(countOf(result.messages, MessageCode::I_CTL_ELIGIBLE_NOT_REQUESTED) == 2);
}

TEST_CASE("UT-21-12: real ship-date field and Wednesday inputs" * doctest::skip() *
          doctest::description("SKIP: blocked by A2 - CTL fields and real departures not verified")) {
    FAIL("blocked by A2 - CTL fields and real departures not verified");
}

TEST_CASE("UT-21-13: an approved precedence rule" * doctest::skip() * doctest::description("SKIP: blocked by A2 - no precedence rule approved")) {
    FAIL("blocked by A2 - no precedence rule approved");
}

TEST_CASE("UT-21-14: UFX-7D-CAL holds a conflict and a not-requested date in one run") {
    const AuthorizationResult result = authorized(ufx7dCal());
    CHECK(statusOf(result, "L3", plusDays(2)) == DateStatus::CalendarUnresolved);
    CHECK(statusOf(result, "L1", plusDays(4)) == DateStatus::NotRequested);
    CHECK(result.authorized == LaneDateSet{{"L1", friday}, {"L1", plusDays(3)}, {"L2", plusDays(1)}});
    CHECK(countOf(result.messages, MessageCode::E_CALENDAR_CONFLICT) == 1);
    CHECK(countOf(result.messages, MessageCode::I_CTL_ELIGIBLE_NOT_REQUESTED) == 1);
    const vector<UnservedRow> unserved = unservedByCalendar(result, {{"C-003", "L3", plusDays(2)}, {"B-001", "L2", plusDays(1)}});
    REQUIRE(unserved.size() == 1);
    CHECK(unserved.front().sourceRowId == "C-003");
}

TEST_CASE("UT-21-15: one booking gets its slot under legacy authority and none under the explicit resolver") {
    m6LegacyDay::Day day;
    day.demandRows = {m6LegacyDay::strRow("C-003", "UFX-PROD", "2026-11-29", "30")};
    day.bookings = {m6LegacyDay::booking("2026-11-29", "1")};
    const LegacySnapshot snapshot = m6LegacyDay::freeze("twoAuthorities", day);
    const string lane = laneIdOf("2027", "2528", "TL");
    const CtlWindow window = *ctlWindow(snapshot.demand.ctl, snapshot.runDate).value;
    const AuthorizationResult legacy = authorizeLegacy(window, {lane});
    CHECK(buildSlots(snapshot, {}, legacy.authorized).value->slots.size() == 1);

    CalendarInputs explicitInputs;
    explicitInputs.requested[lane] = {plusDays(2)};
    explicitInputs.ctlEligible[lane] = {friday};
    const AuthorizationResult explicitResult = authorized(explicitInputs);
    CHECK(statusOf(explicitResult, lane, plusDays(2)) == DateStatus::CalendarUnresolved);
    CHECK(buildSlots(snapshot, {}, explicitResult.authorized).value->slots.empty());
    m6LegacyDay::Day unbooked = day;
    unbooked.bookings = {};
    CHECK(buildSlots(m6LegacyDay::freeze("noBooking", unbooked), {}, legacy.authorized).value->slots.empty());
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

}  // TEST_SUITE
