// MOD-02 m6Canonical: canonical JSON, SHA-256 and content-only IDs.
#include "doctest.h"
#include "m5Sha256.hpp"
#include "m6Canonical.hpp"
#include "m6Footprint.hpp"

#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

string textOf(const CanonicalValue& value) {
    const Parsed<string> text = canonicalJson(value);
    REQUIRE(text.ok());
    return *text.value;
}

CanonicalValue candidate(const string& id, int64_t revision) {
    return CanonicalValue::object()
        .set("candidate_id", CanonicalValue::string(id))
        .set("candidate_revision", CanonicalValue::integer(revision));
}

TrailerProfile paperProfile() {
    return TrailerProfile{"paper", Hundredths(63600), Hundredths(10000), Hundredths(11000), Hundredths(4500000), nullopt, {}};
}

const CalendarDate friday{2026, 11, 27};

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-02-01: SHA-256 of the empty string is the known answer") {
    CHECK(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
}

TEST_CASE("UT-02-01: SHA-256 matches an independent implementation across block boundaries") {
    for (const size_t length : {1, 3, 55, 56, 57, 63, 64, 65, 119, 120, 1000}) {
        string message;
        for (size_t index = 0; index < length; ++index) message.push_back(static_cast<char>('a' + index % 26));
        CAPTURE(length);
        CHECK(sha256Hex(message) == m5Checksum::sha256Hex(message));
    }
    CHECK(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST_CASE("UT-02-02: the same object built with keys in two orders gives identical text") {
    const CanonicalValue first = CanonicalValue::object()
                                     .set("lane_id", CanonicalValue::string("L1"))
                                     .set("slots", CanonicalValue::integer(1))
                                     .set("authorized", CanonicalValue::boolean(true));
    const CanonicalValue second = CanonicalValue::object()
                                      .set("authorized", CanonicalValue::boolean(true))
                                      .set("slots", CanonicalValue::integer(1))
                                      .set("lane_id", CanonicalValue::string("L1"));
    CHECK(textOf(first) == textOf(second));
    CHECK(textOf(first) == R"({"authorized":true,"lane_id":"L1","slots":1})");
}

TEST_CASE("UT-02-03: candidates inserted in two orders give identical text") {
    const CanonicalValue first = CanonicalValue::sortedArray({candidate("b", 1), candidate("a", 2), candidate("a", 1)});
    const CanonicalValue second = CanonicalValue::sortedArray({candidate("a", 1), candidate("b", 1), candidate("a", 2)});
    CHECK(textOf(first) == textOf(second));
    CHECK(textOf(CanonicalValue::orderedArray({CanonicalValue::integer(2), CanonicalValue::integer(1)})) == "[2,1]");
}

TEST_CASE("UT-02-04: a floating-point value is refused with a typed error") {
    for (const char* text : {R"({"qty": 2.5})", R"([1e3])", R"({"a": {"b": [1, 0.0]}})", "18446744073709551615"}) {
        CAPTURE(text);
        const Parsed<CanonicalValue> parsed = parseJsonValue(text);
        REQUIRE_FALSE(parsed.ok());
    }
    CHECK(parseJsonValue(R"({"qty": 2.5})").error->reason == "floating-point number refused");
    CHECK(parseJsonValue(R"({"a": {"b": [1, 0.0]}})").error->field == "$.a.b[1]");
    CHECK_FALSE(parseJsonValue("{").ok());
}

TEST_CASE("UT-02-04: integer JSON reads into the same canonical text") {
    const Parsed<CanonicalValue> parsed = parseJsonValue(R"({ "b": [3, 1], "a": {"z": null, "y": false} })");
    REQUIRE(parsed.ok());
    CHECK(textOf(*parsed.value) == R"({"a":{"y":false,"z":null},"b":[3,1]})");
}

TEST_CASE("UT-02-05: a native quantity is written as its canonical decimal string") {
    const ExactQty quantity = *ExactQty::parse("2.50").value;
    CHECK(textOf(CanonicalValue::object().set("qty_native", CanonicalValue::quantity(quantity))) == R"({"qty_native":"2.5"})");
}

TEST_CASE("UT-02-06: accented text is written as raw UTF-8 bytes") {
    const string accented = "S\xC3\xA3o-Paulo-001";
    CHECK(textOf(CanonicalValue::string(accented)) == "\"" + accented + "\"");
    CHECK_FALSE(canonicalJson(CanonicalValue::string("bad\xC3")).ok());
    CHECK_FALSE(canonicalJson(CanonicalValue::string("\xED\xA0\x80")).ok());
    CHECK_FALSE(canonicalJson(CanonicalValue::string("\xC0\xAF")).ok());
}

TEST_CASE("UT-02-07: line endings and control characters are escaped, so output has no CR or LF") {
    const string text = textOf(CanonicalValue::object().set("note", CanonicalValue::string("a\r\nb\tc\x01")));
    CHECK(text == R"({"note":"a\r\nb\tc\u0001"})");
    CHECK(text.find('\r') == string::npos);
    CHECK(text.find('\n') == string::npos);
}

TEST_CASE("UT-02-08: the candidate ID depends on content only") {
    const string first = candidateId("fp", "L1", friday, "S1", 0);
    CHECK(first == candidateId("fp", "L1", friday, "S1", 0));
    CHECK(first.size() == 64);
    CHECK(first == contentId({"fp", "L1", "2026-11-27", "S1", "0"}));
}

TEST_CASE("UT-02-09: changing any one of the five fields changes the candidate ID") {
    const string base = candidateId("fp", "L1", friday, "S1", 0);
    CHECK(candidateId("fq", "L1", friday, "S1", 0) != base);
    CHECK(candidateId("fp", "L2", friday, "S1", 0) != base);
    CHECK(candidateId("fp", "L1", CalendarDate{2026, 11, 28}, "S1", 0) != base);
    CHECK(candidateId("fp", "L1", friday, "S2", 0) != base);
    CHECK(candidateId("fp", "L1", friday, "S1", 1) != base);
    CHECK(contentId({"ab", "c"}) != contentId({"a", "bc"}));
}

TEST_CASE("UT-40-09: the capability fingerprint does not depend on field order") {
    CHECK(capabilityFingerprint(paperProfile()) == capabilityFingerprint(paperProfile()));
    const CanonicalValue record = capabilityRecord(paperProfile());
    const CanonicalValue reordered = CanonicalValue::object()
                                         .set("conversions", CanonicalValue::sortedArray())
                                         .set("ul_cap_hundredths", CanonicalValue::null())
                                         .set("payload_hundredths_lb", CanonicalValue::integer(4500000))
                                         .set("inside_height_hundredths_in", CanonicalValue::integer(11000))
                                         .set("usable_width_hundredths_in", CanonicalValue::integer(10000))
                                         .set("usable_length_hundredths_in", CanonicalValue::integer(63600))
                                         .set("name", CanonicalValue::string("paper"));
    CHECK(textOf(record) == textOf(reordered));
    CHECK(capabilityFingerprint(paperProfile()) == sha256Hex(textOf(reordered)));
}

TEST_CASE("UT-40-10: the capability fingerprint changes with a 0.01 lb payload change") {
    TrailerProfile heavier = paperProfile();
    heavier.payload = Hundredths(4500001);
    CHECK(capabilityFingerprint(heavier) != capabilityFingerprint(paperProfile()));
    TrailerProfile capped = paperProfile();
    capped.unitLoadCapHundredths = 2600;
    CHECK(capabilityFingerprint(capped) != capabilityFingerprint(paperProfile()));
}

TEST_CASE("UT-02-10 PROPOSED: duplicate keys cannot hide a refused JSON value") {
    CHECK_FALSE(parseJsonValue(R"({"qty":1.25,"qty":2})").ok());
    CHECK_FALSE(parseJsonValue(R"([{"qty":1,"\u0071ty":2}])").ok());
    const auto distinct = parseJsonValue(R"({"left":{"qty":1},"right":{"qty":2}})");
    REQUIRE(distinct.ok());
    CHECK(textOf(*distinct.value) == R"({"left":{"qty":1},"right":{"qty":2}})");
}

TEST_CASE("UT-02-11 PROPOSED: nested signed integers stay exact at the JSON boundary") {
    const string boundary = "[-9223372036854775808,9223372036854775807]";
    const string nested = string(maxJsonNestingDepth - 1, '[') + boundary + string(maxJsonNestingDepth - 1, ']');
    const auto parsed = parseJsonValue(nested);
    REQUIRE(parsed.ok());
    CHECK(textOf(*parsed.value) == nested);
    CHECK_FALSE(parseJsonValue("[-9223372036854775809]").ok());
    CHECK_FALSE(parseJsonValue("[9223372036854775808]").ok());
    CHECK_FALSE(parseJsonValue("[18446744073709551616]").ok());
}

TEST_CASE("UT-02-12: input nested deeper than 64 levels is refused with E_INPUT_SCHEMA") {
    CHECK(maxJsonNestingDepth == 64);
    const auto nestedTo = [](size_t depth, const string& open, const string& inner, const string& close) {
        string text;
        for (size_t level = 0; level < depth; ++level) text += open;
        text += inner;
        for (size_t level = 0; level < depth; ++level) text += close;
        return text;
    };
    CHECK(parseJsonValue(nestedTo(64, "[", "0", "]")).ok());
    CHECK(parseJsonValue(nestedTo(63, "{\"k\":", "[\"[[[{\\\"\"]", "}")).ok());
    for (const string& refused : {nestedTo(65, "[", "0", "]"), nestedTo(65, "{\"k\":", "0", "}"), nestedTo(10000, "[", "0", "]")}) {
        const auto parsed = parseJsonValue(refused);
        REQUIRE_FALSE(parsed.ok());
        CHECK(parsed.error->field == "json_depth");
        CHECK(parsed.error->text == "65");
        CHECK(parsed.error->reason.rfind("E_INPUT_SCHEMA:", 0) == 0);
    }
}

}  // TEST_SUITE
