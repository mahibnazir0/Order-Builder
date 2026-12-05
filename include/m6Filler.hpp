#pragma once
// ============================================================================
// m6Filler.hpp - MOD-61: whether a later row may fill a truck early (ALLOC-04, CAL-06, spec 5.3).
//
// All five must hold: the row is on the truck's lane; it is available by the departure (legacy
// mode, as M5: available on the departure date counts); it is due after the departure and within
// the pull-forward limit; segregation allows it; and some of it is still unheld. The pull-forward
// window is its own setting and has nothing to do with the seven displayed dates.
// ============================================================================

#include "m6Units.hpp"

#include <optional>
#include <string>

namespace ob::m6 {

enum class FillerVerdict { Eligible, NotDueLater, WrongLane, NotYetAvailable, OutsidePullForward, Segregation, NothingUnheld };

struct FillerCandidate {
    std::string laneId;
    std::optional<CalendarDate> available;  // empty: availability unknown, never pulled forward
    CalendarDate due;
    bool segregationAllows;
    bool hasUnheld;
};

FillerVerdict fillerVerdict(const FillerCandidate& candidate, const std::string& truckLane, CalendarDate departure, int pullForwardDays);

}  // namespace ob::m6
