#pragma once
// ============================================================================
// m6LegacyRun.hpp - the production entry for a legacy run (CR-01; MOD-10, MOD-12, MOD-22, MOD-30,
// MOD-50 and MOD-64 in order).
//
// Freezes the three legacy files, joins and converts every demand line (an explicit order-item
// PalletID wins, MOD-30), builds the slots from the valid bookings with their resolved trailer
// profile, computes the run fingerprint itself from the frozen snapshot and the run inputs, and
// plans. Nothing here guesses a physical fact the inputs do not give: the unit-load measures per
// product and pallet type, the trailer catalogue and any trusted building IDs are settings.
// A line with no measures becomes a NEEDS_MAPPING unit (E_CARGO_FORM_UNMAPPED), never a guessed
// size. A line the join or conversion refuses is not planned and is reported in `messages`, as the
// join reports it (E_JOIN_MISSING, X_LEGACY_ROW_EXCLUDED, ...); an explicit PalletID the product
// does not list is X_PALLET_ASSIGNMENT_UNKNOWN (D5, decided 5 Dec 2026).
// ============================================================================

#include "m6Equipment.hpp"
#include "m6RunOrchestrator.hpp"
#include "m6Snapshot.hpp"
#include "paramsTypes.hpp"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ob::m6 {

// One unit load of a product on one pallet type, in exact hundredths. Supplied, because the
// legacy master holds these as floating-point values and the rule for reading them exactly is not
// fixed by the plan.
struct UnitLoadMeasures {
    Hundredths caseWeight;               // 0.01 lb per native unit
    std::optional<Hundredths> deckTare;  // only with deck evidence
    Hundredths footprintLength;
    Hundredths footprintWidth;
    Hundredths height;
    int cri = 0;
    bool rotationAllowed = false;
    Hundredths ownWeightAbove{0};
    std::optional<Hundredths> maxWeightAbove{};
};

struct LegacyRunSettings {
    LegacyConfig config;
    EquipmentSettings equipment;
    std::map<std::pair<std::string, std::string>, UnitLoadMeasures> measures;  // (product ID, pallet ID)
    // Trusted building IDs by "<PLANNER_SNP>|<LOCFRNO>"; an entry keeps its lines in its building
    // (UT-62-01). Lines without one are grouped as M5 groups them: M2's segregate over the demand
    // file's DNM block with doNotMixReading, so unflagged planners on a lane may share a truck and a
    // flagged planner (Strict) shares none.
    std::map<std::string, SegregationGroup> groups;
    ob::SegregationReading doNotMixReading = ob::SegregationReading::Strict;  // M2Params' default
    // Explicit order-item PalletID by source row ID ("<IDPR>/<BNFPO>"); the STR feed carries none.
    std::map<std::string, std::string> assignedPalletIds;
    // Days added to a line's AVAIL_DATE to give the first day it may depart. The client's own
    // solver feed has AvailableBy = AVAIL_DATE + 1 day on every November line, so 1 is the
    // default; 0 is M5's legacy reading (available on the AVAIL_DATE day itself).
    int availabilityOffsetDays = 1;
    // Optional fingerprints of the files and overrides used to resolve these settings, by role.
    std::map<std::string, std::string> settingsFingerprints;
};

struct LegacyRun {
    LegacySnapshot snapshot;
    RunInputs inputs;
    RunConfig config;  // config.snapshotFingerprint is the computed run fingerprint
    RunResult run;
    std::vector<Message> messages;  // join, conversion, slot and equipment messages
};

// SHA-256 of the frozen snapshot's fingerprint and runInputsFingerprint(inputs).
std::string legacyRunFingerprint(const std::string& snapshotFingerprint, const RunInputs& inputs);

// Refuses what freezeLegacy, buildSlots or runPlan refuse. `config.snapshotFingerprint` and
// `config.pullForwardDays` are replaced: the first is computed here, the second is the legacy
// configuration's.
Parsed<LegacyRun> runLegacy(const LegacyInputPaths& paths, const LegacyRunSettings& settings, RunConfig config);

}  // namespace ob::m6
