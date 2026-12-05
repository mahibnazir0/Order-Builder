// MOD-40 m6Footprint: effective footprints, orientations and trailer profiles.
#include "doctest.h"
#include "m6Footprint.hpp"

#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

Footprint inches(int64_t length, int64_t width) { return Footprint{Hundredths(length * 100), Hundredths(width * 100)}; }

EffectiveFootprint effective(const Footprint& layer, const Footprint& pallet, bool rotationAllowed = true) {
    const Parsed<EffectiveFootprint> parsed = effectiveFootprint(FootprintSource{"ITEM-1", layer, pallet, rotationAllowed});
    REQUIRE(parsed.ok());
    return *parsed.value;
}

void checkInches(const Footprint& footprint, int64_t length, int64_t width) {
    CHECK(footprint.length.count() == length * 100);
    CHECK(footprint.width.count() == width * 100);
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-40-01: a layer overhanging the pallet both ways sets both dimensions") {
    checkInches(effective(inches(49, 41), inches(48, 40)).footprint, 49, 41);
}

TEST_CASE("UT-40-02: a layer inside the pallet takes the pallet's footprint") {
    checkInches(effective(inches(46, 38), inches(48, 40)).footprint, 48, 40);
}

TEST_CASE("UT-40-03: the larger of layer and pallet is taken per dimension") {
    checkInches(effective(inches(49, 39), inches(48, 40)).footprint, 49, 40);
}

TEST_CASE("UT-40-04: missing pallet dimensions are refused, not defaulted to 48 x 40") {
    const Parsed<EffectiveFootprint> refused = effectiveFootprint(FootprintSource{"ITEM-1", inches(46, 38), nullopt, true});
    REQUIRE_FALSE(refused.ok());
    CHECK(refused.error->field == "pallet");
    CHECK(refused.error->text == "ITEM-1");
}

TEST_CASE("UT-40-04: a zero or negative dimension is refused, naming the field") {
    CHECK(effectiveFootprint(FootprintSource{"ITEM-1", Footprint{Hundredths(0), Hundredths(3800)}, inches(48, 40), true})
              .error->field == "layer.length");
    CHECK(effectiveFootprint(FootprintSource{"ITEM-1", inches(46, 38), Footprint{Hundredths(4800), Hundredths(-1)}, true})
              .error->field == "pallet.width");
    CHECK(effectiveFootprint(FootprintSource{"", inches(46, 38), inches(48, 40), true}).error->field == "itemId");
}

TEST_CASE("UT-40-05: an item that may not turn has one orientation") {
    const vector<OrientedItem> items = orientedItems(effective(inches(48, 40), inches(48, 40), false));
    REQUIRE(items.size() == 1);
    CHECK(items[0].across.count() == 4000);
    CHECK(items[0].along.count() == 4800);
}

TEST_CASE("UT-40-05: a turnable item has both orientations") {
    const vector<OrientedItem> items = orientedItems(effective(inches(48, 40), inches(48, 40)));
    REQUIRE(items.size() == 2);
    CHECK(items[0].orientation == 0);
    CHECK(items[1].orientation == 1);
    CHECK(items[1].across.count() == 4800);
    CHECK(items[1].along.count() == 4000);
}

TEST_CASE("UT-40-06: a square footprint gives one orientation (proposal, needs agreement)") {
    CHECK(orientedItems(effective(inches(40, 40), inches(40, 40)), SquareFootprint::OneOrientation).size() == 1);
}

TEST_CASE("UT-40-07: 53-ft and paper profiles keep length and width where they were given") {
    const Parsed<TrailerProfile> fiftyThree = validatedTrailerProfile(
        TrailerProfile{"53ft", Hundredths(63000), Hundredths(10000), Hundredths(11000), Hundredths(4500000), nullopt, {}});
    const Parsed<TrailerProfile> paper = validatedTrailerProfile(
        TrailerProfile{"paper", Hundredths(63600), Hundredths(10000), Hundredths(11000), Hundredths(4500000), nullopt, {}});
    REQUIRE(fiftyThree.ok());
    REQUIRE(paper.ok());
    CHECK(fiftyThree.value->usableLength.count() == 63000);
    CHECK(fiftyThree.value->usableWidth.count() == 10000);
    CHECK(paper.value->usableLength.count() == 63600);
    CHECK(paper.value->usableWidth.count() == 10000);
    CHECK(fiftyThree.value->conversions.empty());
}

TEST_CASE("UT-40-08: a metric high-cube profile is held in hundredths with each conversion recorded") {
    const Parsed<TrailerProfile> highCube =
        metricTrailerProfile(MetricTrailerInput{"40ft-HC", 12032, 2350, 2698, Hundredths(2865000), nullopt});
    REQUIRE(highCube.ok());
    CHECK(highCube.value->usableLength.count() == 47370);
    CHECK(highCube.value->usableWidth.count() == 9251);
    CHECK(highCube.value->insideHeight.count() == 10622);
    REQUIRE(highCube.value->conversions.size() == 3);
    CHECK(highCube.value->conversions[1].field == "usableWidth");
    CHECK(highCube.value->conversions[1].conversion.millimetres == 2350);
    CHECK(highCube.value->conversions[1].conversion.rule == RoundingRule::TowardCapacity);
}

TEST_CASE("UT-40-08: a metric profile with a negative or zero dimension is refused") {
    CHECK(metricTrailerProfile(MetricTrailerInput{"bad", 12032, -1, 2698, Hundredths(2865000), nullopt}).error->field ==
          "usableWidth");
    CHECK(metricTrailerProfile(MetricTrailerInput{"bad", 0, 2350, 2698, Hundredths(2865000), nullopt}).error->field ==
          "usableLength");
}

}  // TEST_SUITE
