#pragma once
// ============================================================================
// m6T3Projection.hpp - MOD-82: a candidate projected for T3 (CARGO-04, spec 8.3).
//
// The projection carries the content spec 8.3 requires: the full candidate key, the slot and its
// capability, every handling unit with its constituent source rows and native quantities, cargo
// form, effective dimensions, gross, tare, deck count, CRI, allowed orientations and the advisory
// witness position. It is checked against an M6 contract stub, not the real T3 schema: mapping onto
// T3's TrailerRequest field by field is internal item I2. Live T3 calls are M7.
// ============================================================================

#include "m6Candidate.hpp"
#include "m6Diagnostics.hpp"

#include <optional>
#include <string>

namespace ob::m6 {

inline constexpr const char* t3ProjectionSchemaVersion = "M6-T3-PROJECTION-STUB-0.2";

struct T3Projection {
    std::optional<std::string> json;    // canonical JSON; empty when refused
    std::optional<MessageCode> refusal;  // E_CARGO_FORM_UNMAPPED, E_VERDICT_KEY_MISMATCH
};

// Refuses a candidate that is not live in this store, and one holding a NEEDS_MAPPING unit
// (PROPOSED, UT-82-03): a unit with no known form is never sent as if it fits.
T3Projection projectForT3(const CandidateStore& store, const CandidateKey& key);

// Checks projection JSON against the stub contract; names the first missing or mistyped field by
// its path. A floating-point number anywhere is refused.
std::optional<UnitError> validateT3Projection(const std::string& json);

}  // namespace ob::m6
