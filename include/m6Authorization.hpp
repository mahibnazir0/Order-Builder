#pragma once
// ============================================================================
// m6Authorization.hpp - MOD-21: which lane-dates are authorized (CAL-02, CAL-03).
//
// Policy FOLLOW_REQUESTED_DEPARTURES (30 Nov customer-engineer guidance, plan Appendix A.1): a
// requested departure is AUTHORIZED, inside the CTL level-loading window or not; outside it, the
// CTL relation is recorded as evidence only (X_OUTSIDE_LEVEL_LOAD_WINDOW) and nothing is held back.
// A CTL date nobody requested is NOT_REQUESTED (I_CTL_ELIGIBLE_NOT_REQUESTED) and gets no slot.
// CTL neither removes a requested date nor adds an unrequested one. The retired
// NONE_REPORT_CONFLICT policy, like any other value, refuses the run. Production confirmation of
// the policy is A2.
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

inline constexpr const char* followRequestedDepartures = "FOLLOW_REQUESTED_DEPARTURES";

struct CalendarInputs {
    DatesByLane requested;
    DatesByLane ctlEligible;
    std::string requestedSource;  // the field R came from, recorded as evidence
    std::string policy = followRequestedDepartures;
};

struct LaneDateStatus {
    std::string laneId;
    CalendarDate date;
    DateStatus status;
    bool outsideLevelLoadWindow;  // evidence only; never changes the status
};

struct AuthorizationResult {
    std::vector<LaneDateStatus> statuses;  // sorted by lane, then date
    LaneDateSet authorized;
    std::vector<Message> messages;
};

// Refuses any policy other than FOLLOW_REQUESTED_DEPARTURES, with X_CONFIGURATION_REFUSED.
Parsed<AuthorizationResult> authorize(const CalendarInputs& inputs);

// Legacy mode: the requested departures are the valid bookings' lane-dates, and the CTL window is
// the run-wide one. Same policy, same evidence.
AuthorizationResult authorizeLegacy(const CtlWindow& window, const std::vector<Slot>& bookedSlots);

}  // namespace ob::m6
