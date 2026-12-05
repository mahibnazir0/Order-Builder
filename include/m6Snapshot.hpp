#pragma once
// ============================================================================
// m6Snapshot.hpp - MOD-10: the frozen legacy input of one run (IN-08, CAL-01, LEDG-05).
//
// Reads demand, product master and bookings once with the unchanged M5 readers, records each
// file's SHA-256, and fingerprints the run from file content and configuration only, never paths
// or file times. The native quantity of each demand line is taken from the number's source text,
// because the M5 reader holds TRANS as a double (D7) and M6 keeps quantities exact (K2).
// ============================================================================

#include "demand_types.hpp"
#include "joiner.hpp"
#include "m6DefaultParameter.hpp"
#include "m6Units.hpp"
#include "placeholder_types.hpp"
#include "product_importer.hpp"
#include "reservationBook.hpp"
#include "validator.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct LegacyInputPaths {
    std::string demand;
    std::string product;
    std::string placeholder;
};

struct LegacyConfig {
    ob::ValidationConfig validation;
    ob::ReservationBookSettings reservations{"53F", {"53F"}};
    std::vector<std::string> palletPreference = ob::Joiner::default_pallet_preference();
    int pullForwardDays = 10;  // M5's run-wide limit
    // The UI default parameter, once known (A1). Pallet-selection settings above are separate and
    // never stand in for it.
    std::optional<DefaultParameterInput> defaultParameter;
};

struct InputFileRecord {
    std::string role;  // "demand", "product", "placeholder"
    std::string sha256;
    std::uintmax_t bytes;
};

struct LegacySnapshot {
    std::string fingerprint;
    std::string requestId;
    CalendarDate runDate;
    std::vector<InputFileRecord> files;
    std::string productMasterHash;
    std::string configFingerprint;
    ob::DemandFile demand;
    // Parallel to demand.str: the exact TRANS, or empty when it is missing or not a plain decimal.
    std::vector<std::optional<ExactQty>> nativeQuantities;
    ob::ProductLoadResult products;
    ob::PlaceholderLoadResult placeholders;
};

// SHA-256 of the configuration a run reads, the default-parameter record included, so a changed
// value changes the snapshot fingerprint and invalidates evidence tied to it. Floating-point
// settings are recorded as their exact integer mantissa and power of two, the same text on every
// compiler, never as numbers.
std::string legacyConfigFingerprint(const LegacyConfig& config);

// Refuses an unreadable file, a file M5's reader refuses, a REQUEST_ID M5 cannot date, and a
// file that changes while it is being frozen, naming the file or field.
Parsed<LegacySnapshot> freezeLegacy(const LegacyInputPaths& paths, const LegacyConfig& config);

// The roles whose bytes on disk now differ from the frozen copy. The run keeps the frozen copy;
// each listed role makes its candidates stale (E_STALE_REVISION, MOD-71).
std::vector<std::string> changedSinceFreeze(const LegacySnapshot& snapshot, const LegacyInputPaths& paths);

// A lane as M5 keys it: origin, destination, ship condition.
std::string laneIdOf(const std::string& origin, const std::string& destination, const std::string& shipCondition);

// A legacy demand row's identity: requisition and line item, or its file position when the
// requisition is blank.
std::string sourceRowIdOf(const ob::STRRecord& row, std::size_t lineIndex);

}  // namespace ob::m6
