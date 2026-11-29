#pragma once
// ============================================================================
// m6Boundary.hpp - MOD-01: the one limit comparison M6 uses (GEO-01).
//
// fitsWithin is the only comparison for width, length, payload and the unit-load cap. strictlyBelow
// is only for the double-stack height guard (spec 8.4). Neither stands in for the other.
// ============================================================================

#include "m6Units.hpp"

#include <optional>

namespace ob::m6 {

// I3: M5 accepts a value exactly at its limit (m5Physical.cpp refuses only `>`). One named setting,
// kept in one place, so a change of rule is one edit.
enum class LimitEquality { Accept };

bool fitsWithin(Hundredths used, Hundredths limit, LimitEquality rule = LimitEquality::Accept);

// Empty on int64 overflow, never wrapped.
std::optional<Hundredths> checkedSum(Hundredths left, Hundredths right);

// A double stack must be strictly below the inside height (high-cube rule).
bool strictlyBelow(Hundredths stackHeight, Hundredths insideHeight);

}  // namespace ob::m6
