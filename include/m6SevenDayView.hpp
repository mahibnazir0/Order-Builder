#pragma once
// ============================================================================
// m6SevenDayView.hpp - MOD-23: seven consecutive displayed dates (CAL-04).
//
// A read-only view over authorization and slots: it never authorizes or plans anything. Dates
// with no slot are shown. The anchor rule is a configuration value because it is still open.
// ============================================================================

#include "m6Slots.hpp"
#include "m6Units.hpp"

#include <cstdint>
#include <map>
#include <vector>

namespace ob::m6 {

// PROPOSED (UT-23-04/05, needs agreement): anchor on the first authorized departure; with none,
// anchor on the run date and say so.
enum class AnchorRule { FirstAuthorizedDeparture };

struct DisplayedDate {
    CalendarDate date;
    bool authorized;      // on any lane
    std::int64_t slots;   // across lanes
};

struct SevenDayView {
    CalendarDate runDate;
    CalendarDate anchor;
    bool noAuthorizedDepartures;
    std::vector<DisplayedDate> dates;  // exactly seven
    std::vector<CalendarDate> authorizedOutsideWindow;  // still planned, listed apart
};

SevenDayView sevenDayView(CalendarDate runDate, const LaneDateSet& authorized, const std::vector<Slot>& slots,
                          AnchorRule rule = AnchorRule::FirstAuthorizedDeparture);

}  // namespace ob::m6
