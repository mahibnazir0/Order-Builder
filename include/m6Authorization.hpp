#pragma once
// ============================================================================
// m6Authorization.hpp - MOD-21: which lane-dates are authorized (CAL-02, CAL-03, spec 4.2).
//
// Requested R and CTL-eligible C per lane. A date in both is AUTHORIZED. Requested but not
// CTL-eligible is CALENDAR_UNRESOLVED with E_CALENDAR_CONFLICT: no precedence is applied either
// way, because none is approved (TD-06). CTL-eligible but not requested is NOT_REQUESTED with
// I_CTL_ELIGIBLE_NOT_REQUESTED, and is not a conflict. Legacy mode keeps M5's behaviour (the CTL
// window plus bookings) and never takes the conflict branch.
// ============================================================================

#include "m6Candidate.hpp"
#include "m6Ctl.hpp"
#include "m6Diagnostics.hpp"
#include "m6Slots.hpp"

#include <map>
#include <set>
#include <string>
#include <vector>

namespace ob::m6 {

using DatesByLane = std::map<std::string, std::set<CalendarDate>>;

struct CalendarInputs {
    DatesByLane requested;
    DatesByLane ctlEligible;
    std::string requestedSource;  // the field R came from, recorded in E_CALENDAR_CONFLICT
    std::string policy = "NONE_REPORT_CONFLICT";
};

struct LaneDateStatus {
    std::string laneId;
    CalendarDate date;
    DateStatus status;
};

struct AuthorizationResult {
    std::vector<LaneDateStatus> statuses;  // sorted by lane, then date
    LaneDateSet authorized;
    std::vector<Message> messages;
};

// Refuses any policy other than NONE_REPORT_CONFLICT, with X_CONFIGURATION_REFUSED in the error.
Parsed<AuthorizationResult> authorize(const CalendarInputs& inputs);

// Legacy mode: every date of the run-wide CTL window is authorized on every lane given. Raises
// no calendar message.
AuthorizationResult authorizeLegacy(const CtlWindow& window, const std::vector<std::string>& laneIds);

struct DueRow {
    std::string sourceRowId;
    std::string laneId;
    CalendarDate due;
};

struct UnservedRow {
    std::string sourceRowId;
    std::string reason;  // "CALENDAR_UNRESOLVED"
};

// Required rows due on a CALENDAR_UNRESOLVED lane-date, reported apart from slot shortage.
std::vector<UnservedRow> unservedByCalendar(const AuthorizationResult& result, const std::vector<DueRow>& rows);

}  // namespace ob::m6
