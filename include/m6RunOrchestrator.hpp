#pragma once
// ============================================================================
// m6RunOrchestrator.hpp - MOD-64: the whole run, wave by departure date (ALLOC-01, LEDG-02, spec 6.2).
//
// Each source's physical handling units are built once from its opening, so a source split across
// departures keeps the same unit IDs; a lane-date offers only the units no active hold names.
// Departure dates are planned earliest first, so a source offered to an earlier date is gone for a
// later one. Inside a wave every lane-date plans in parallel against the ledger after the earlier
// waves; commits then go one at a time in lane order (a technical order, not a business priority),
// each checked against the ledger version its plan read. A rejected commit raises
// W_CLAIM_CONFLICT_REPLANNED and that lane-date is replanned and committed in the same position, at
// most `maxReplans` times. The result does not depend on the worker count.
// ============================================================================

#include "m6Candidate.hpp"
#include "m6Diagnostics.hpp"
#include "m6HandlingUnits.hpp"
#include "m6LaneDatePlanner.hpp"
#include "m6RunLedger.hpp"
#include "m6Segregation.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct PlanSource {
    std::string sourceRowId;
    std::string laneId;  // its own lane key; empty when it has none
    std::string nativeUom;
    ExactQty opening;
    std::optional<CalendarDate> available;
    CalendarDate due;
    UnitLoadModel model;
    SegregationGroup group;
    bool rotationAllowed = false;
    std::vector<std::string> otherEligibleLanes;  // new feed only; legacy rows have none
};

struct RunInputs {
    std::vector<PlanSource> sources;
    std::vector<PlannedSlot> slots;  // only slots on authorized lane-dates
    std::string requestedSource = "UNMAPPED";
};

struct RunConfig {
    std::string runId;
    std::string snapshotFingerprint;
    int pullForwardDays = 10;
    std::size_t workers = 1;
    std::size_t maxReplans = 3;  // PROPOSED bound (UT-64-08), needs agreement
    BindingMeasure binding = BindingMeasure::Cube;
    SegregationRules segregation;
    FloorConfig floor;
    StackingConfig stacking{};  // off unless the params enable it
    // Test seam: runs after a lane-date has planned and before it commits, to inject a competing hold.
    std::function<void(const LaneDate&, RunLedger&)> beforeCommitForTest;
    // Test seam: true makes the commit of that lane-date's attempt fail after its trucks are
    // prepared, with no hold added, as a late claim failure would.
    std::function<bool(const LaneDate&, std::size_t attempt)> failCommitForTest;
};

struct NotHeld {
    std::string sourceRowId;
    ExactQty quantity;
    std::string reason;  // NO_AUTHORIZED_SLOT, NOT_YET_AVAILABLE, NO_ROOM_IN_SLOTS, QUARANTINED
};

struct LaneDateOutcome {
    LaneDate laneDate;
    std::vector<CandidateKey> candidates;
    std::vector<FullnessLabel> fullness;  // parallel to candidates
    std::size_t replans = 0;
};

struct RunResult {
    RunLedger ledger;
    CandidateStore store;
    std::vector<LaneDateOutcome> laneDates;  // in commit order
    std::vector<Message> messages;
    std::vector<NotHeld> notHeld;            // sorted by source row
    std::vector<std::string> events;         // "plan <lane> <date>" and "commit <lane> <date>"
};

// Refuses a source opened twice and a negative opening.
Parsed<RunResult> runPlan(const RunInputs& inputs, const RunConfig& config);

// SHA-256 of every source and slot field the run reads, independent of their order, so any input
// change gives a new snapshot fingerprint (and new candidate IDs) even when the selection is the
// same (UT-92-03). Each slot's capability is fingerprinted from its profile, not taken from
// PlannedSlot::capabilityFingerprint. Not included, because the run does not read them:
// Slot::placeholderIndex and UnitLoadModel::rotationAllowed (the source's rotationAllowed is used).
std::string runInputsFingerprint(const RunInputs& inputs);

}  // namespace ob::m6
