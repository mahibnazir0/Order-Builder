#pragma once
// ============================================================================
// m6Invalidation.hpp - MOD-71: invalidate a candidate inside the run (LEDG-03, spec 6.3).
//
// Releases the candidate's holds, marks the revision stale and returns the affected set: the same
// lane's later live candidates, whose plans could change, and any other live candidate holding a
// share of a released source. An unknown key releases nothing (E_VERDICT_KEY_MISMATCH); a second
// invalidation of the same key releases nothing twice (X_INVALIDATION_REPEATED). The rebuild scope
// after a T3 rejection is open (B1), so replanning refuses an unset scope rather than assume one.
// ============================================================================

#include "m6Candidate.hpp"
#include "m6Diagnostics.hpp"
#include "m6RunLedger.hpp"
#include "m6Slots.hpp"

#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct InvalidationResult {
    std::vector<CandidateKey> affected;  // sorted by lane, date, candidate ID
    std::vector<SourceKey> released;     // sorted
    std::optional<MessageCode> notice;   // set when nothing was released
};

InvalidationResult invalidate(CandidateStore& store, RunLedger& ledger, const CandidateKey& key, const std::string& reason);

// Invalidates every live candidate holding any of the changed sources, each with E_STALE_REVISION.
std::vector<Message> invalidateForChangedSources(CandidateStore& store, RunLedger& ledger, const std::vector<SourceKey>& changed);

// Invalidates every live candidate on a changed slot or capability (booking, profile or slot change).
std::vector<Message> invalidateForChangedSlots(CandidateStore& store, RunLedger& ledger, const std::vector<std::string>& slotIds,
                                               const std::vector<std::string>& capabilityFingerprints);

enum class RebuildScope { LaneDate, AllLanesOnDate };

// The lane-dates a replan covers. Refused when the scope is unset (X_CONFIGURATION_REFUSED).
Parsed<std::vector<LaneDate>> replanScope(const std::optional<RebuildScope>& scope, const LaneDate& rejected,
                                          const std::vector<LaneDate>& runLaneDates);

}  // namespace ob::m6
