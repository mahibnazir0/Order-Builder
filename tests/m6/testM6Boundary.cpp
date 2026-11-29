// MOD-01 m6Boundary: the inclusive limit check, the strict height guard and overflow-safe sums.
#include "doctest.h"
#include "m6Boundary.hpp"
#include "m6Footprint.hpp"

#include <cstdint>
#include <limits>

using namespace std;
using namespace ob::m6;

namespace {

TrailerProfile paperProfile() {
    return TrailerProfile{"paper", Hundredths(63600), Hundredths(10000), Hundredths(11000), Hundredths(4500000),
                          int64_t{2600}, {}};
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-01-01: one hundredth under the limit fits") { CHECK(fitsWithin(Hundredths(9999), Hundredths(10000))); }

TEST_CASE("UT-01-02: one hundredth over the limit does not fit") {
    CHECK_FALSE(fitsWithin(Hundredths(10001), Hundredths(10000)));
}

TEST_CASE("UT-01-03: a profile with a missing or invalid capacity is refused before any comparison") {
    TrailerProfile negativePayload = paperProfile();
    negativePayload.payload = Hundredths(-1);
    const Parsed<TrailerProfile> refused = validatedTrailerProfile(negativePayload);
    REQUIRE_FALSE(refused.ok());
    CHECK(refused.error->field == "payload");

    TrailerProfile zeroCap = paperProfile();
    zeroCap.unitLoadCapHundredths = 0;
    CHECK(validatedTrailerProfile(zeroCap).error->field == "unitLoadCapHundredths");

    TrailerProfile negativeCap = paperProfile();
    negativeCap.unitLoadCapHundredths = -2600;
    CHECK(validatedTrailerProfile(negativeCap).error->field == "unitLoadCapHundredths");

    TrailerProfile unnamed = paperProfile();
    unnamed.name.clear();
    CHECK(validatedTrailerProfile(unnamed).error->field == "name");

    TrailerProfile noCap = paperProfile();
    noCap.unitLoadCapHundredths.reset();
    CHECK(validatedTrailerProfile(noCap).ok());
}

TEST_CASE("UT-01-04: a value exactly at the limit fits for width, length, payload and the unit-load cap") {
    const TrailerProfile profile = paperProfile();
    CHECK(fitsWithin(profile.usableWidth, profile.usableWidth));
    CHECK(fitsWithin(profile.usableLength, profile.usableLength));
    CHECK(fitsWithin(profile.payload, profile.payload));
    CHECK(fitsWithin(Hundredths(*profile.unitLoadCapHundredths), Hundredths(*profile.unitLoadCapHundredths)));
}

TEST_CASE("UT-01-05: zero use fits a zero limit, but a zero-width profile is refused before packing") {
    CHECK(fitsWithin(Hundredths(0), Hundredths(0)));
    TrailerProfile zeroWidth = paperProfile();
    zeroWidth.usableWidth = Hundredths(0);
    const Parsed<TrailerProfile> refused = validatedTrailerProfile(zeroWidth);
    REQUIRE_FALSE(refused.ok());
    CHECK(refused.error->field == "usableWidth");
}

TEST_CASE("UT-01-07: a stack must be strictly below the inside height") {
    const Hundredths insideHeight(11000);
    CHECK(strictlyBelow(Hundredths(10999), insideHeight));
    CHECK_FALSE(strictlyBelow(Hundredths(11000), insideHeight));
    CHECK_FALSE(strictlyBelow(Hundredths(11001), insideHeight));
    CHECK(fitsWithin(Hundredths(11000), insideHeight));
}

TEST_CASE("m6Boundary: a sum that overflows int64 gives no value") {
    constexpr int64_t largest = numeric_limits<int64_t>::max();
    constexpr int64_t smallest = numeric_limits<int64_t>::min();
    CHECK_FALSE(checkedSum(Hundredths(largest), Hundredths(1)));
    CHECK_FALSE(checkedSum(Hundredths(smallest), Hundredths(-1)));
    CHECK(checkedSum(Hundredths(largest - 1), Hundredths(1))->count() == largest);
    CHECK(checkedSum(Hundredths(3800), Hundredths(5300))->count() == 9100);
}

}  // TEST_SUITE
