#include "m6Filler.hpp"

namespace ob::m6 {

FillerVerdict fillerVerdict(const FillerCandidate& candidate, const std::string& truckLane, CalendarDate departure, int pullForwardDays) {
    if (!(departure < candidate.due)) return FillerVerdict::NotDueLater;
    if (candidate.laneId != truckLane) return FillerVerdict::WrongLane;
    if (!candidate.available || departure < *candidate.available) return FillerVerdict::NotYetAvailable;
    if (daysBetween(departure, candidate.due) > pullForwardDays) return FillerVerdict::OutsidePullForward;
    if (!candidate.segregationAllows) return FillerVerdict::Segregation;
    if (!candidate.hasUnheld) return FillerVerdict::NothingUnheld;
    return FillerVerdict::Eligible;
}

}  // namespace ob::m6
