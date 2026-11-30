// MOD-44 m6LayoutValidator: a witness checked from its coordinates alone.
#include "doctest.h"
#include "m6Fixtures.hpp"
#include "m6LayoutValidator.hpp"

#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

ValidatorRequest pinRequest() {
    ValidatorRequest request{{}, m6Fixtures::pinSide, m6Fixtures::pinSide};
    for (const FloorItem& unit : m6Fixtures::pinUnits()) request.items.push_back({unit.unitId, unit.length, unit.width, true});
    return request;
}

ValidatorRequest twoBoxes(Hundredths length) {
    return ValidatorRequest{{{"A", Hundredths(4000), Hundredths(4800), false}, {"B", Hundredths(4000), Hundredths(4800), false}},
                            length, Hundredths(4800)};
}

Placement at(const string& unitId, int64_t x, int64_t y, int64_t xExtent = 4000, int64_t yExtent = 4800, bool rotated = false) {
    return Placement{unitId, Hundredths(x), Hundredths(y), Hundredths(xExtent), Hundredths(yExtent), rotated};
}

string fileText(const string& path) {
    ifstream file(path);
    REQUIRE_MESSAGE(file, path);
    stringstream text;
    text << file.rdbuf();
    return text.str();
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-44-01: the constructed 21-position witness is accepted after 210 pair checks") {
    const WitnessVerdict verdict = validateWitness(m6Fixtures::con21Request(), m6Fixtures::con21Witness());
    CHECK(verdict.accepted);
    CHECK(verdict.pairChecks == 210);
}

TEST_CASE("UT-44-02: the pinwheel witness is accepted after 6 pair checks") {
    const WitnessVerdict verdict = validateWitness(pinRequest(), m6Fixtures::pinWitness());
    CHECK(verdict.accepted);
    CHECK(verdict.pairChecks == 6);
}

TEST_CASE("UT-44-03: two rectangles sharing an edge are accepted") {
    CHECK(validateWitness(twoBoxes(Hundredths(8000)), {at("A", 0, 0), at("B", 4000, 0)}).accepted);
}

TEST_CASE("UT-44-04: a rectangle moved 0.01 in into its neighbour is rejected, naming the pair") {
    vector<Placement> witness = m6Fixtures::con21Witness();
    witness[1].x = Hundredths(witness[1].x.count() - 1);
    const WitnessVerdict verdict = validateWitness(m6Fixtures::con21Request(), witness);
    REQUIRE_FALSE(verdict.accepted);
    CHECK(verdict.fault == WitnessFault::Overlap);
    CHECK(verdict.unitIds == vector<string>{"C01", "C02"});
}

TEST_CASE("UT-44-05: a rectangle ending 0.01 in past the floor is rejected, naming the item") {
    const WitnessVerdict verdict = validateWitness(twoBoxes(Hundredths(7999)), {at("A", 0, 0), at("B", 4000, 0)});
    REQUIRE_FALSE(verdict.accepted);
    CHECK(verdict.fault == WitnessFault::OutsideFloor);
    CHECK(verdict.unitIds == vector<string>{"B"});
}

TEST_CASE("UT-44-06: a rectangle ending exactly at the floor length is accepted") {
    CHECK(validateWitness(twoBoxes(Hundredths(8000)), {at("A", 0, 0), at("B", 4000, 0)}).accepted);
}

TEST_CASE("UT-44-07: a missing or repeated unit is rejected") {
    vector<Placement> missing = m6Fixtures::con21Witness();
    missing.pop_back();
    CHECK(validateWitness(m6Fixtures::con21Request(), missing).fault == WitnessFault::CountMismatch);
    vector<Placement> repeated = m6Fixtures::con21Witness();
    repeated.back().unitId = repeated.front().unitId;
    CHECK(validateWitness(m6Fixtures::con21Request(), repeated).fault == WitnessFault::DuplicateUnit);
}

TEST_CASE("UT-44-08: a unit turned when it may not turn is rejected") {
    const WitnessVerdict verdict =
        validateWitness(twoBoxes(Hundredths(9600)), {at("A", 0, 0), at("B", 4000, 0, 4800, 4000, true)});
    CHECK(verdict.fault == WitnessFault::RotationNotAllowed);
}

TEST_CASE("UT-44-09: a rectangle not equal to the unit's footprint is rejected") {
    CHECK(validateWitness(twoBoxes(Hundredths(8000)), {at("A", 0, 0, 3999, 4800), at("B", 4000, 0)}).fault ==
          WitnessFault::WrongRectangle);
}

TEST_CASE("UT-44-10: the validator's sources include no geometry header") {
    for (const char* path : {"include/m6LayoutValidator.hpp", "src/m6LayoutValidator/m6LayoutValidator.cpp"}) {
        const string text = fileText(path);
        for (const char* forbidden : {"m6Footprint", "m6Row", "m6Floor", "m6ProofRecord"}) {
            CAPTURE(path);
            CAPTURE(forbidden);
            CHECK(text.find(forbidden) == string::npos);
        }
    }
}

TEST_CASE("UT-44-11: a negative coordinate is rejected") {
    CHECK(validateWitness(twoBoxes(Hundredths(8000)), {at("A", -1, 0), at("B", 4000, 0)}).fault ==
          WitnessFault::NegativeCoordinate);
}

TEST_CASE("UT-44-12: a different unit ID with the same count and size is rejected") {
    vector<Placement> witness = m6Fixtures::con21Witness();
    witness[5].unitId = "C99";
    const WitnessVerdict verdict = validateWitness(m6Fixtures::con21Request(), witness);
    REQUIRE_FALSE(verdict.accepted);
    CHECK(verdict.fault == WitnessFault::UnexpectedUnit);
    CHECK(verdict.unitIds == vector<string>{"C99"});
}

TEST_CASE("UT-44-13: a coordinate whose extent overflows int64 is rejected on x and on y") {
    const int64_t largest = numeric_limits<int64_t>::max();
    const ValidatorRequest request{{{"A", Hundredths(4000), Hundredths(4800), false}}, Hundredths(largest), Hundredths(largest)};
    CHECK(validateWitness(request, {at("A", largest - 100, 0)}).fault == WitnessFault::ExtentOverflow);
    CHECK(validateWitness(request, {at("A", 0, largest - 100)}).fault == WitnessFault::ExtentOverflow);
}

TEST_CASE("m6LayoutValidator: a request naming one unit twice is rejected") {
    const ValidatorRequest request{{{"A", Hundredths(4000), Hundredths(4800), false}, {"A", Hundredths(4000), Hundredths(4800), false}},
                                   Hundredths(8000), Hundredths(4800)};
    CHECK(validateWitness(request, {at("A", 0, 0), at("A", 4000, 0)}).fault == WitnessFault::DuplicateUnit);
}

}  // TEST_SUITE
