#pragma once
// ============================================================================
// m6Stacks.hpp - MOD-32: stacks rebuilt from whole handling units (STACK-01, STACK-02, spec 8.4).
//
// Tom's rule: a double stack must be strictly below the inside height. M2's stacker accepts a
// stack exactly at the ceiling; M6 does not, and reports that difference without changing M2. A
// stack exactly at the limit is E_HEIGHT_AT_LIMIT_UNRESOLVED and never admissible: it is split
// into single positions where the floor has room, and its units are reported not held otherwise.
// m6.stacking.allowExactInsideHeight (default false) admits a stack exactly at the inside height,
// as M2 does; a stack above it is always refused.
// Every check is on integers: hundredths of an inch and of a pound.
// ============================================================================

#include "m6Candidate.hpp"
#include "m6Diagnostics.hpp"
#include "m6Units.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ob::m6 {

struct StackUnit {
    HandlingUnitRecord unit;
    int cri;                           // 0: blank in the product master
    Hundredths ownWeightAbove;         // weight its own upper layers carry
    bool rotationAllowed;
    bool needsRotationInStack = false;
    std::string segregationKey;        // planner and origin, for do-not-mix pairs
    // The most this unit load may carry above it (product master UL_Max_Weight_Above), when given.
    std::optional<Hundredths> maxWeightAbove = std::nullopt;
};

struct StackRules {
    Hundredths insideHeight;
    std::vector<Hundredths> criSafeLimit;  // index = CRI, 0.01 lb, rounded toward the smaller limit
    bool blankCriIsStackable = false;
    std::set<std::pair<std::string, std::string>> doNotMix;  // segregation keys that never share a stack
    bool allowExactInsideHeight = false;
};

enum class StackRefusal { None, AboveHeight, HeightAtLimit, CriExceeded, BlankCri, DoNotMix, OrientationNotAllowed, UnitLimitExceeded };

struct StackCheck {
    bool admissible;
    StackRefusal refusal;
    Hundredths height;
    Hundredths gross;
    Hundredths tare;
    bool m2WouldAccept;  // M2's stacker accepts a stack exactly at the ceiling
};

// One stack, bottom first. The units' constituents are never altered.
StackCheck checkStack(const std::vector<StackUnit>& bottomFirst, const StackRules& rules);

struct RebuildResult {
    std::vector<std::vector<StackUnit>> positions;  // admissible stacks and single units
    std::vector<std::string> notHeld;               // unit IDs that found no position
    std::vector<Message> messages;
    std::vector<std::string> m2Differences;         // one line per stack M2 would accept and M6 does not
};

// Keeps each admissible stack; a stack at the height limit becomes single positions while
// `freePositions` lasts, else its units are not held. Any other refused stack is reported and its
// units not held.
RebuildResult rebuildStacks(const std::vector<std::vector<StackUnit>>& proposed, const StackRules& rules, std::size_t freePositions,
                            const std::string& laneId, CalendarDate date);

}  // namespace ob::m6
