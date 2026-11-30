#pragma once
// ============================================================================
// m6ProofRecord.hpp - MOD-45: what a floor result rests on, and fixture provenance (GEO-07, GEO-08).
// ============================================================================

#include "m6Canonical.hpp"
#include "m6FloorChecker.hpp"
#include "m6Footprint.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct ProofRecord {
    std::string model = "ORTHO_2D";
    std::string orientations;  // "AS_GIVEN_OR_QUARTER_TURN_WHERE_ALLOWED"
    std::string profileName;
    std::string capabilityFingerprint;
    std::string inputFingerprint;
    CatalogueKind catalogueKind = CatalogueKind::Full;
    std::string catalogueIdentity;
    FloorVerdict verdict = FloorVerdict::Undecided;
    std::optional<FloorStage> decidedAt;
    std::string evidence;  // the proof text, or the stop reason when undecided
    std::vector<Placement> witness;
    FloorBudget budget;
    std::array<StageRecord, 4> stages{};
    std::string stopReason;
    bool complete = false;
    std::string proofId;  // SHA-256 of everything above
};

// SHA-256 of the canonical request: every unit's ID, size, rotation permission and geometry flag,
// and the floor size.
std::string floorInputFingerprint(const std::vector<FloorItem>& items, Hundredths floorLength, Hundredths floorWidth);

ProofRecord buildProofRecord(const std::vector<FloorItem>& items, const TrailerProfile& profile, const FloorConfig& config,
                             const FloorResult& result);

CanonicalValue proofRecordValue(const ProofRecord& record);

enum class FixtureProvenance { Constructed, Historical, ApprovedReplacement };

struct LabelledFixture {
    std::string name;
    FixtureProvenance provenance;
    std::string expectedResult;
    std::string source;
};

// A fixture's label never changes: any other label is refused.
Parsed<LabelledFixture> relabel(const LabelledFixture& fixture, FixtureProvenance requested);

}  // namespace ob::m6
