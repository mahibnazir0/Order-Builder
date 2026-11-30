#pragma once
// ============================================================================
// m6Ctl.hpp - MOD-20: CTL-eligible dates, exactly as M5 computes them (CAL-03).
//
// Delegates to M5's planningWindow: a dated row beats the weekday row, LEVEL_LOAD_START/END are
// calendar-day offsets, and missing, malformed or conflicting CTL is refused. In legacy mode the
// window is run-wide, so every lane has the same eligible dates.
// ============================================================================

#include "demand_types.hpp"
#include "m6Units.hpp"

#include <vector>

namespace ob::m6 {

struct CtlWindow {
    CalendarDate planDate;
    CalendarDate firstShipDate;
    CalendarDate lastShipDate;
    bool fromDatedRow;

    std::vector<CalendarDate> eligibleDates() const;
    bool contains(CalendarDate date) const;
};

// Refused with M5's reason whenever planningWindow refuses.
Parsed<CtlWindow> ctlWindow(const std::vector<ob::CTLRecord>& ctl, CalendarDate planDate);

}  // namespace ob::m6
