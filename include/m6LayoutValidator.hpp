#pragma once
// ============================================================================
// m6LayoutValidator.hpp - MOD-44: checks a floor witness from its coordinates alone (GEO-06).
//
// Shares no geometry code with the solver: it includes only m6Units and m6Boundary, and its
// library links ob_m6_core alone, so a solver defect cannot pass through its own checker.
// x runs along the floor length, y across its width. Touching is allowed; overlap is not.
// ============================================================================

#include "m6Units.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace ob::m6 {

struct ValidatorItem {
    std::string unitId;
    Hundredths length;  // x extent when not rotated
    Hundredths width;   // y extent when not rotated
    bool rotationAllowed;
};

struct ValidatorRequest {
    std::vector<ValidatorItem> items;
    Hundredths floorLength;
    Hundredths floorWidth;
};

struct Placement {
    std::string unitId;
    Hundredths x;
    Hundredths y;
    Hundredths xExtent;
    Hundredths yExtent;
    bool rotated;
};

enum class WitnessFault {
    None,
    CountMismatch,
    DuplicateUnit,
    UnexpectedUnit,
    MissingUnit,
    RotationNotAllowed,
    WrongRectangle,
    NegativeCoordinate,
    OutsideFloor,
    ExtentOverflow,
    Overlap,
};

struct WitnessVerdict {
    bool accepted;
    WitnessFault fault;
    std::vector<std::string> unitIds;  // the item, or the pair, the fault names
    std::size_t pairChecks;
};

WitnessVerdict validateWitness(const ValidatorRequest& request, const std::vector<Placement>& witness);

}  // namespace ob::m6
