#include "m6SevenDayView.hpp"

#include <set>

using namespace std;

namespace ob::m6 {

SevenDayView sevenDayView(CalendarDate runDate, const LaneDateSet& authorized, const vector<Slot>& slots, AnchorRule rule) {
    set<CalendarDate> authorizedDates;
    for (const LaneDate& laneDate : authorized) authorizedDates.insert(laneDate.second);
    map<CalendarDate, int64_t> slotsByDate;
    for (const Slot& slot : slots) {
        if (authorized.count({slot.laneId, slot.date}) > 0) ++slotsByDate[slot.date];
    }

    SevenDayView view{runDate, runDate, authorizedDates.empty(), {}, {}};
    switch (rule) {
        case AnchorRule::FirstAuthorizedDeparture:
            if (!authorizedDates.empty()) view.anchor = *authorizedDates.begin();
            break;
    }
    const CalendarDate lastShown = addDays(view.anchor, 6);
    for (int offset = 0; offset < 7; ++offset) {
        const CalendarDate date = addDays(view.anchor, offset);
        const auto found = slotsByDate.find(date);
        view.dates.push_back({date, authorizedDates.count(date) > 0, found == slotsByDate.end() ? 0 : found->second});
    }
    for (const CalendarDate date : authorizedDates) {
        if (date < view.anchor || lastShown < date) view.authorizedOutsideWindow.push_back(date);
    }
    return view;
}

}  // namespace ob::m6
