#include "m6Authorization.hpp"

#include <algorithm>

using namespace std;

namespace ob::m6 {

Parsed<AuthorizationResult> authorize(const CalendarInputs& inputs) {
    if (inputs.policy != "NONE_REPORT_CONFLICT") {
        return Parsed<AuthorizationResult>::failure("calendar_precedence_policy", inputs.policy,
                                                    "X_CONFIGURATION_REFUSED: only NONE_REPORT_CONFLICT is implemented");
    }
    set<string> lanes;
    for (const auto& [lane, dates] : inputs.requested) lanes.insert(lane);
    for (const auto& [lane, dates] : inputs.ctlEligible) lanes.insert(lane);

    AuthorizationResult result;
    const set<CalendarDate> none;
    for (const string& lane : lanes) {
        const auto requestedFound = inputs.requested.find(lane);
        const auto eligibleFound = inputs.ctlEligible.find(lane);
        const set<CalendarDate>& requested = requestedFound == inputs.requested.end() ? none : requestedFound->second;
        const set<CalendarDate>& eligible = eligibleFound == inputs.ctlEligible.end() ? none : eligibleFound->second;
        set<CalendarDate> dates = requested;
        dates.insert(eligible.begin(), eligible.end());
        for (const CalendarDate date : dates) {
            const bool isRequested = requested.count(date) > 0;
            const bool isEligible = eligible.count(date) > 0;
            if (isRequested && isEligible) {
                result.statuses.push_back({lane, date, DateStatus::Authorized});
                result.authorized.insert({lane, date});
            } else if (isRequested) {
                result.statuses.push_back({lane, date, DateStatus::CalendarUnresolved});
                result.messages.push_back(Message{MessageCode::E_CALENDAR_CONFLICT, lane, date, {},
                                                  {{"requested_source", inputs.requestedSource},
                                                   {"ctl_dates_checked", to_string(eligible.size())}}});
            } else {
                result.statuses.push_back({lane, date, DateStatus::NotRequested});
                result.messages.push_back(Message{MessageCode::I_CTL_ELIGIBLE_NOT_REQUESTED, lane, date, {}, {}});
            }
        }
    }
    return Parsed<AuthorizationResult>::success(std::move(result));
}

AuthorizationResult authorizeLegacy(const CtlWindow& window, const vector<string>& laneIds) {
    vector<string> lanes = laneIds;
    sort(lanes.begin(), lanes.end());
    lanes.erase(unique(lanes.begin(), lanes.end()), lanes.end());
    AuthorizationResult result;
    for (const string& lane : lanes) {
        for (const CalendarDate date : window.eligibleDates()) {
            result.statuses.push_back({lane, date, DateStatus::Authorized});
            result.authorized.insert({lane, date});
        }
    }
    return result;
}

vector<UnservedRow> unservedByCalendar(const AuthorizationResult& result, const vector<DueRow>& rows) {
    LaneDateSet unresolved;
    for (const LaneDateStatus& status : result.statuses) {
        if (status.status == DateStatus::CalendarUnresolved) unresolved.insert({status.laneId, status.date});
    }
    vector<UnservedRow> unserved;
    for (const DueRow& row : rows) {
        if (unresolved.count({row.laneId, row.due}) > 0) unserved.push_back({row.sourceRowId, "CALENDAR_UNRESOLVED"});
    }
    sort(unserved.begin(), unserved.end(), [](const UnservedRow& left, const UnservedRow& right) { return left.sourceRowId < right.sourceRowId; });
    return unserved;
}

}  // namespace ob::m6
