#pragma once
// ============================================================================
// m6Equipment.hpp - MOD-50: one compatible trailer type per lane-date (EQP-01, EQP-02, EQP-04).
//
// The approved default applies only to a blank legacy code (W_DEFAULT_EQUIPMENT); any other code
// not in the catalogue, "?" included, is E_UNKNOWN_EQUIPMENT and no capacity is guessed. A missing
// capability field is E_CAPABILITY_MISSING naming it. Two types on one lane-date are refused
// (E_MIXED_EQUIPMENT, M5 C9). Least-cost selection is out of scope and refused.
// ============================================================================

#include "m6Diagnostics.hpp"
#include "m6Footprint.hpp"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct CapabilityInput {
    std::optional<Hundredths> usableLength;
    std::optional<Hundredths> usableWidth;
    std::optional<Hundredths> insideHeight;
    std::optional<Hundredths> payload;
    std::optional<std::int64_t> unitLoadCapHundredths;  // empty with unlimitedCap set means no cap
    bool unlimitedCap = false;
    bool unlimitedCapPermitted = false;  // the approved profile allows an explicit unlimited cap
};

enum class EquipmentMode { HomogeneousFixedSlots, LeastCost };

struct EquipmentSettings {
    std::map<std::string, CapabilityInput> catalogue;
    std::string defaultCode;  // for a blank legacy code only
    EquipmentMode mode = EquipmentMode::HomogeneousFixedSlots;
};

struct ResolvedEquipment {
    std::string code;
    bool defaulted;
    TrailerProfile profile;
    std::string capabilityFingerprint;
};

struct EquipmentResult {
    std::optional<ResolvedEquipment> equipment;  // empty when the lane-date's slots are refused
    std::vector<Message> messages;
};

// `slotCodes` are the raw codes on the lane-date's bookings, "" for blank. Refused outright, with
// X_CONFIGURATION_REFUSED, only for a mode other than homogeneous fixed slots.
Parsed<EquipmentResult> resolveEquipment(const std::string& laneId, CalendarDate date, const std::vector<std::string>& slotCodes,
                                         const EquipmentSettings& settings);

// Payload legality through the one limit comparison.
bool payloadFits(Hundredths gross, const TrailerProfile& profile);

}  // namespace ob::m6
