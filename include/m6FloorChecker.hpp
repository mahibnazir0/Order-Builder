#pragma once
// ============================================================================
// m6FloorChecker.hpp - MOD-43: checkFloor under model ORTHO_2D (GEO-05, spec 7.5).
//
// Four deterministic stages, each with its own budget in work units:
//   0 necessary conditions -> DoesNotFit (universal)
//   1 row model over the FULL catalogue -> Fits, or a row-model-only no-fit (never universal)
//   2 block templates (pinwheel, two-lane interlock) -> Fits or nothing
//   3 branch and bound over normal-pattern positions -> Fits, DoesNotFit only when exhausted
// Fits always carries a witness the independent validator (MOD-44) accepted. Anything not proven
// either way is Undecided.
// ============================================================================

#include "m6Diagnostics.hpp"
#include "m6LayoutValidator.hpp"
#include "m6RowEnumerator.hpp"
#include "m6Units.hpp"

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct FloorItem {
    std::string unitId;
    Hundredths length;
    Hundredths width;
    bool rotationAllowed;
    bool geometryKnown = true;  // false for a NEEDS_MAPPING unit
};

enum class FloorVerdict { Fits, DoesNotFit, Undecided };
enum class FloorStage { NecessaryConditions = 0, RowModel = 1, BlockTemplates = 2, GeneralSearch = 3 };
enum class StageOutcome { NotRun, Skipped, FitsFound, NoFitProven, RowModelNoFit, NoResult, BudgetStop, SafetyStop };

struct StageRecord {
    bool ran = false;
    bool completed = false;
    long long workCount = 0;
    StageOutcome outcome = StageOutcome::NotRun;
};

struct FloorBudget {
    long long rowSequences = 2000000;  // stage 1: (state, row) evaluations
    long long templates = 10000;       // stage 2: template layouts tried
    long long searchNodes = 2000000;   // stage 3: placements tried
};

struct Incumbent {
    std::vector<std::string> unitIds;
    std::vector<Placement> witness;
};

struct FloorConfig {
    std::array<bool, 4> stagesEnabled{true, true, true, true};
    FloorBudget budget;
    CatalogueKind stage1Catalogue = CatalogueKind::Full;  // Optimized is refused
    // Wall-clock safety stop, polled during the search. When it fires the result is Undecided,
    // W_TIME_LIMIT_HIT is raised and the run is not replay-comparable.
    std::function<bool()> safetyStop;
    // A checked partial layout to keep when the full request stays Undecided.
    std::optional<Incumbent> incumbent;
    // Test seam: alters a witness before validation, to show a rejected witness never gives Fits.
    std::function<void(std::vector<Placement>&)> corruptWitnessForTest;
};

struct FloorResult {
    FloorVerdict verdict = FloorVerdict::Undecided;
    std::optional<FloorStage> decidedAt;
    std::string proof;  // what Fits or DoesNotFit rests on
    std::vector<Placement> witness;
    std::array<StageRecord, 4> stages{};
    bool rowModelNoFit = false;  // stage 1 completed without a row layout: scoped, never universal
    bool complete = false;       // true only for a proven Fits or DoesNotFit
    std::string stopReason;
    bool internalError = false;
    bool replayComparable = true;
    std::vector<MessageCode> raised;  // the caller adds lane and date
    std::optional<Incumbent> incumbent;
};

// Refuses an empty item set (PROPOSED, UT-43-15), duplicate unit IDs, a dimension or floor size
// that is not positive, a negative budget, an optimized stage-1 catalogue and an incumbent the
// validator rejects.
Parsed<FloorResult> checkFloor(const std::vector<FloorItem>& items, Hundredths floorLength, Hundredths floorWidth,
                               const FloorConfig& config = {});

}  // namespace ob::m6
