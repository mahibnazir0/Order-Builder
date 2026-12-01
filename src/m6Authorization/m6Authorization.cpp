#include "m6Authorization.hpp"

#include <algorithm>

using namespace std;

namespace ob::m6 {

Parsed<AuthorizationResult> authorize(const CalendarInputs& inputs) {
    if (inputs.policy != followRequestedDepartures) {
        return Parsed<AuthorizationResult>::failure("calendar_policy", inputs.policy,
                                                    "X_CONFIGURATION_REFUSED: only FOLLOW_REQUESTED_DEPARTURES is implemented");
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
            const bool insideWindow = eligible.count(date) > 0;
            if (requested.count(date) > 0) {
                result.statuses.push_back({lane, date, DateStatus::Authorized, !insideWindow});
                result.authorized.insert({lane, date});
                if (!insideWindow) {
                    result.messages.push_back(Message{MessageCode::X_OUTSIDE_LEVEL_LOAD_WINDOW, lane, date, {},
                                                      {{"requested_source", inputs.requestedSource}}});
                }
            } else {
                result.statuses.push_back({lane, date, DateStatus::NotRequested, false});
                result.messages.push_back(Message{MessageCode::I_CTL_ELIGIBLE_NOT_REQUESTED, lane, date, {}, {}});
            }
        }
    }
    return Parsed<AuthorizationResult>::success(std::move(result));
}

AuthorizationResult authorizeLegacy(const CtlWindow& window, const vector<Slot>& bookedSlots) {
    CalendarInputs inputs;
    inputs.requestedSource = "PlaceHolder bookings";
    for (const Slot& slot : bookedSlots) {
        inputs.requested[slot.laneId].insert(slot.date);
        for (const CalendarDate date : window.eligibleDates()) inputs.ctlEligible[slot.laneId].insert(date);
    }
    return *authorize(inputs).value;
}

}  // namespace ob::m6
