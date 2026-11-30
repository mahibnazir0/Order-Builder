#pragma once
// ============================================================================
// m6ServiceClass.hpp - MOD-60: required or early filler, judged per departure (ALLOC-02, 03).
//
// A row is required for departure d when it is due on or before d (M5's must-go rule in the
// synthetic fixtures, an overdue row included). A row due later can only be early filler on d and
// stays required for its own due date.
// ============================================================================

#include "m6Candidate.hpp"
#include "m6Units.hpp"

namespace ob::m6 {

ServiceClass serviceClassFor(CalendarDate due, CalendarDate departure);

}  // namespace ob::m6
