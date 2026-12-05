#pragma once
// ============================================================================
// m6Footprint.hpp - MOD-40: effective footprints, orientations and trailer profiles (GEO-01).
//
// Every pallet has its own footprint (Tom, 26 Nov): items are never grouped into classes here.
// The caller names each item; two items with the same size but different ids stay two items.
// ============================================================================

#include "m6Canonical.hpp"
#include "m6Units.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct Footprint {
    Hundredths length;
    Hundredths width;
};

struct FootprintSource {
    std::string itemId;
    Footprint layer;
    std::optional<Footprint> pallet;  // required; there is no 48 x 40 default
    bool rotationAllowed;
};

struct EffectiveFootprint {
    std::string itemId;
    Footprint footprint;
    bool rotationAllowed;
};

// The larger of layer and pallet in each dimension. Refuses a missing pallet, an empty id, and any
// dimension that is zero or negative, naming the field.
Parsed<EffectiveFootprint> effectiveFootprint(const FootprintSource& source);

// PROPOSED (UT-40-06, needs agreement): a square footprint gives one orientation, as turning it
// changes nothing.
enum class SquareFootprint { OneOrientation };

// Orientation 0: width across the trailer, length along it. Orientation 1: turned a quarter.
struct OrientedItem {
    std::string itemId;
    int orientation;
    Hundredths across;
    Hundredths along;
};

std::vector<OrientedItem> orientedItems(const EffectiveFootprint& item,
                                        SquareFootprint rule = SquareFootprint::OneOrientation);

struct RecordedConversion {
    std::string field;
    MetricConversion conversion;
};

struct TrailerProfile {
    std::string name;
    Hundredths usableLength;
    Hundredths usableWidth;
    Hundredths insideHeight;
    Hundredths payload;  // 0.01 lb
    std::optional<std::int64_t> unitLoadCapHundredths;
    std::vector<RecordedConversion> conversions;
};

// Refuses an empty name, any dimension or payload that is zero or negative, and a cap below one
// hundredth, naming the field. Nothing is compared against a profile this refuses.
Parsed<TrailerProfile> validatedTrailerProfile(TrailerProfile profile);

struct MetricTrailerInput {
    std::string name;
    std::int64_t lengthMillimetres;
    std::int64_t widthMillimetres;
    std::int64_t heightMillimetres;
    Hundredths payload;
    std::optional<std::int64_t> unitLoadCapHundredths;
};

// Converts each dimension once, as a capacity (rounded toward the smaller limit), and records
// every conversion on the profile.
Parsed<TrailerProfile> metricTrailerProfile(const MetricTrailerInput& input);

// The canonical capability record: name, dimensions, payload, cap (null when unlimited) and the
// metric conversions it came from.
CanonicalValue capabilityRecord(const TrailerProfile& profile);
// SHA-256 of capabilityRecord's canonical text (spec 3.4).
std::string capabilityFingerprint(const TrailerProfile& profile);

}  // namespace ob::m6
