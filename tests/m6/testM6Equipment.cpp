// MOD-50 m6Equipment: one compatible type per lane-date.
#include "doctest.h"
#include "m6Equipment.hpp"
#include "m6Fixtures.hpp"

#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

const CalendarDate friday = m6Fixtures::day7D;

CapabilityInput fiftyThree() {
    return CapabilityInput{Hundredths(63000), Hundredths(10000), Hundredths(11000), Hundredths(4500000), int64_t{2600}, false, false};
}

// UFX-EQP (synthetic): a known 53F type and a 48F type; the approved default is 53F.
EquipmentSettings ufxEqp() {
    EquipmentSettings settings;
    settings.catalogue["53F"] = fiftyThree();
    CapabilityInput fortyEight = fiftyThree();
    fortyEight.usableLength = Hundredths(57000);
    settings.catalogue["48F"] = fortyEight;
    CapabilityInput noPayload = fiftyThree();
    noPayload.payload.reset();
    settings.catalogue["NOPAY"] = noPayload;
    settings.defaultCode = "53F";
    return settings;
}

EquipmentResult resolve(const vector<string>& codes, const EquipmentSettings& settings = ufxEqp()) {
    const Parsed<EquipmentResult> result = resolveEquipment("L1", friday, codes, settings);
    REQUIRE(result.ok());
    return *result.value;
}

MessageCode onlyCode(const EquipmentResult& result) {
    REQUIRE(result.messages.size() == 1);
    return result.messages.front().code;
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-50-01: a known type resolves with its capability fingerprint") {
    const EquipmentResult result = resolve({"53F", "53F"});
    REQUIRE(result.equipment);
    CHECK(result.equipment->code == "53F");
    CHECK_FALSE(result.equipment->defaulted);
    CHECK(result.equipment->capabilityFingerprint == capabilityFingerprint(result.equipment->profile));
    CHECK(result.messages.empty());
}

TEST_CASE("UT-50-02: a blank legacy code takes the approved default with W_DEFAULT_EQUIPMENT") {
    const EquipmentResult result = resolve({""});
    REQUIRE(result.equipment);
    CHECK(result.equipment->code == "53F");
    CHECK(result.equipment->defaulted);
    CHECK(onlyCode(result) == MessageCode::W_DEFAULT_EQUIPMENT);
    CHECK(codeSpec(MessageCode::W_DEFAULT_EQUIPMENT).severity == Severity::Info);
}

TEST_CASE("UT-50-03: an unknown code is E_UNKNOWN_EQUIPMENT and the slots are refused") {
    const EquipmentResult result = resolve({"60F"});
    CHECK_FALSE(result.equipment);
    CHECK(onlyCode(result) == MessageCode::E_UNKNOWN_EQUIPMENT);
}

TEST_CASE("UT-50-04: a missing payload is E_CAPABILITY_MISSING naming the field") {
    const EquipmentResult result = resolve({"NOPAY"});
    CHECK_FALSE(result.equipment);
    CHECK(onlyCode(result) == MessageCode::E_CAPABILITY_MISSING);
    CHECK(result.messages.front().evidence.at("field") == "payload");
}

TEST_CASE("UT-50-05: two types on one lane-date are E_MIXED_EQUIPMENT") {
    const EquipmentResult result = resolve({"53F", "48F"});
    CHECK_FALSE(result.equipment);
    CHECK(onlyCode(result) == MessageCode::E_MIXED_EQUIPMENT);
    CHECK(resolve({"", "48F"}).messages.front().code == MessageCode::E_MIXED_EQUIPMENT);
}

TEST_CASE("UT-50-06: an explicit unlimited cap is accepted where the profile permits it") {
    EquipmentSettings settings = ufxEqp();
    settings.catalogue["53F"].unitLoadCapHundredths.reset();
    settings.catalogue["53F"].unlimitedCap = true;
    settings.catalogue["53F"].unlimitedCapPermitted = true;
    const EquipmentResult result = resolve({"53F"}, settings);
    REQUIRE(result.equipment);
    CHECK_FALSE(result.equipment->profile.unitLoadCapHundredths);
}

TEST_CASE("UT-50-07: an unlimited cap is refused where the profile does not permit it, as is a missing cap") {
    EquipmentSettings settings = ufxEqp();
    settings.catalogue["53F"].unlimitedCap = true;
    CHECK(onlyCode(resolve({"53F"}, settings)) == MessageCode::E_CAPABILITY_MISSING);
    EquipmentSettings noCap = ufxEqp();
    noCap.catalogue["53F"].unitLoadCapHundredths.reset();
    CHECK(onlyCode(resolve({"53F"}, noCap)) == MessageCode::E_CAPABILITY_MISSING);
    EquipmentSettings zeroCap = ufxEqp();
    zeroCap.catalogue["53F"].unitLoadCapHundredths = 0;
    CHECK(onlyCode(resolve({"53F"}, zeroCap)) == MessageCode::E_CAPABILITY_MISSING);
}

TEST_CASE("UT-50-08: a blank code is not \"?\"") {
    CHECK(resolve({""}).equipment);
    CHECK(onlyCode(resolve({"?"})) == MessageCode::E_UNKNOWN_EQUIPMENT);
}

TEST_CASE("UT-50-09: a load 0.01 lb under the payload fits and 0.01 lb over does not") {
    const TrailerProfile profile = resolve({"53F"}).equipment->profile;
    CHECK(payloadFits(Hundredths(4499999), profile));
    CHECK(payloadFits(Hundredths(4500000), profile));
    CHECK_FALSE(payloadFits(Hundredths(4500001), profile));
}

TEST_CASE("UT-50-10: ordered fleet slots kept in order" * doctest::skip() * doctest::description("SKIP: conditional on C1 - ordered fleet not approved")) {
    FAIL("conditional on C1 - ordered fleet not approved");
}

TEST_CASE("UT-50-11: no cap-only sort in ordered fleet mode" * doctest::skip() * doctest::description("SKIP: conditional on C1 - ordered fleet not approved")) {
    FAIL("conditional on C1 - ordered fleet not approved");
}

TEST_CASE("UT-50-12: least-cost container selection is refused") {
    EquipmentSettings settings = ufxEqp();
    settings.mode = EquipmentMode::LeastCost;
    const Parsed<EquipmentResult> result = resolveEquipment("L1", friday, {"53F"}, settings);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error->reason.find("X_CONFIGURATION_REFUSED") == 0);
}

TEST_CASE("m6Equipment: a catalogue entry with a negative dimension is refused") {
    EquipmentSettings settings = ufxEqp();
    settings.catalogue["53F"].usableWidth = Hundredths(-1);
    CHECK(onlyCode(resolve({"53F"}, settings)) == MessageCode::E_CAPABILITY_MISSING);
    CHECK(resolve({}).messages.empty());
}

}  // TEST_SUITE
