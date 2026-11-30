// MOD-45 m6ProofRecord: what a floor result rests on, and fixture provenance.
#include "doctest.h"
#include "m6Fixtures.hpp"
#include "m6ProofRecord.hpp"

#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

TrailerProfile pinProfile() {
    return TrailerProfile{"UFX-PIN", m6Fixtures::pinSide, m6Fixtures::pinSide, Hundredths(11000), Hundredths(4500000), nullopt, {}};
}

ProofRecord proofOf(const vector<FloorItem>& units) {
    const FloorConfig config;
    const Parsed<FloorResult> result = checkFloor(units, pinProfile().usableLength, pinProfile().usableWidth, config);
    REQUIRE(result.ok());
    return buildProofRecord(units, pinProfile(), config, *result.value);
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-45-01: a proof record carries every field it rests on") {
    const ProofRecord record = proofOf(m6Fixtures::pinUnits());
    CHECK(record.model == "ORTHO_2D");
    CHECK_FALSE(record.orientations.empty());
    CHECK(record.profileName == "UFX-PIN");
    CHECK(record.capabilityFingerprint == capabilityFingerprint(pinProfile()));
    CHECK(record.inputFingerprint.size() == 64);
    CHECK(record.catalogueKind == CatalogueKind::Full);
    CHECK(record.catalogueIdentity.size() == 64);
    CHECK(record.verdict == FloorVerdict::Fits);
    CHECK(record.evidence == "block template: pinwheel");
    CHECK(record.witness.size() == 4);
    CHECK(record.budget.searchNodes == FloorBudget{}.searchNodes);
    CHECK(record.stages[1].outcome == StageOutcome::RowModelNoFit);
    CHECK(record.complete);
    CHECK(record.proofId.size() == 64);
}

TEST_CASE("UT-45-02: changing one unit by 0.01 in gives a new input fingerprint and proof ID") {
    vector<FloorItem> changed = m6Fixtures::pinUnits();
    changed[2].width = Hundredths(changed[2].width.count() - 1);
    const ProofRecord before = proofOf(m6Fixtures::pinUnits());
    const ProofRecord after = proofOf(changed);
    CHECK(after.inputFingerprint != before.inputFingerprint);
    CHECK(after.proofId != before.proofId);
    CHECK(proofOf(m6Fixtures::pinUnits()).proofId == before.proofId);
}

TEST_CASE("UT-45-03: the constructed 21 fixture is labelled CONSTRUCTED and cannot be relabelled HISTORICAL") {
    const LabelledFixture con21{"UFX-CON21", FixtureProvenance::Constructed, "21 positions", "preview 8"};
    CHECK_FALSE(relabel(con21, FixtureProvenance::Historical).ok());
    CHECK_FALSE(relabel(con21, FixtureProvenance::ApprovedReplacement).ok());
    CHECK(relabel(con21, FixtureProvenance::Constructed).ok());
}

TEST_CASE("UT-45-04: an approved replacement fixture" * doctest::skip() *
          doctest::description("SKIP: blocked by A4 - no replacement fixture approved yet")) {
    FAIL("blocked by A4 - no replacement fixture approved yet");
}

}  // TEST_SUITE
