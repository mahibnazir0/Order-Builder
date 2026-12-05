#include "m6Ctl.hpp"

#include "shipCalendar.hpp"

#include <stdexcept>

using namespace std;

namespace ob::m6 {

vector<CalendarDate> CtlWindow::eligibleDates() const {
    vector<CalendarDate> dates;
    for (CalendarDate date = firstShipDate; !(lastShipDate < date); date = addDays(date, 1)) dates.push_back(date);
    return dates;
}

bool CtlWindow::contains(CalendarDate date) const { return !(date < firstShipDate) && !(lastShipDate < date); }

Parsed<CtlWindow> ctlWindow(const vector<ob::CTLRecord>& ctl, CalendarDate planDate) {
    try {
        const ob::PlanningWindow window = ob::planningWindow(ctl, isoText(planDate));
        const Parsed<CalendarDate> first = parseIsoDate(window.firstShipDate);
        const Parsed<CalendarDate> last = parseIsoDate(window.lastShipDate);
        if (!first.ok() || !last.ok()) return Parsed<CtlWindow>::failure("CTL", window.firstShipDate, "window is not two real dates");
        return Parsed<CtlWindow>::success(CtlWindow{planDate, *first.value, *last.value, window.fromDatedRow});
    } catch (const invalid_argument& error) {
        return Parsed<CtlWindow>::failure("CTL", isoText(planDate), error.what());
    }
}

}  // namespace ob::m6
