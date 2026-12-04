// MOD-00 m6Units: hundredths, exact quantities, metric conversion and calendar dates.
#include "doctest.h"
#include "m6Boundary.hpp"
#include "m6Oracles.hpp"
#include "m6Units.hpp"

#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>

using namespace std;
using namespace ob::m6;

namespace {

int64_t inchesOf(const string& text, RoundingRule rule = RoundingRule::RejectExtraPrecision) {
    const Parsed<Hundredths> parsed = parseInches(text, rule);
    REQUIRE_MESSAGE(parsed.ok(), text);
    return parsed.value->count();
}

ExactQty quantity(const string& text) {
    const Parsed<ExactQty> parsed = ExactQty::parse(text);
    REQUIRE_MESSAGE(parsed.ok(), text);
    return *parsed.value;
}

CalendarDate date(const string& text) {
    const Parsed<CalendarDate> parsed = parseIsoDate(text);
    REQUIRE_MESSAGE(parsed.ok(), text);
    return *parsed.value;
}

}  // namespace

static_assert(!is_constructible_v<Hundredths, double>, "UT-00-12: no Hundredths from double");
static_assert(!is_constructible_v<Hundredths, float>, "UT-00-12: no Hundredths from float");
static_assert(!is_constructible_v<ExactQty, double>, "UT-00-12: no ExactQty from double");
static_assert(!is_constructible_v<ExactQty, float>, "UT-00-12: no ExactQty from float");
static_assert(is_constructible_v<Hundredths, int>, "an int literal still builds Hundredths");

TEST_SUITE("m6") {

TEST_CASE("UT-00-01: a whole number of inches parses to hundredths") { CHECK(inchesOf("48") == 4800); }

TEST_CASE("UT-00-02: two decimal places parse exactly") {
    CHECK(inchesOf("47.24") == 4724);
    CHECK(inchesOf("47.2") == 4720);
    CHECK(inchesOf("47.240") == 4724);
}

TEST_CASE("UT-00-03: extra precision follows the named rule (proposal, needs agreement)") {
    CHECK(inchesOf("92.519", RoundingRule::TowardCapacity) == 9251);
    CHECK(inchesOf("92.519", RoundingRule::TowardUse) == 9252);
    CHECK(inchesOf("92.514", RoundingRule::Nearest) == 9251);
    CHECK(inchesOf("92.515", RoundingRule::Nearest) == 9252);
    const Parsed<Hundredths> refused = parseInches("92.519", RoundingRule::RejectExtraPrecision);
    REQUIRE_FALSE(refused.ok());
    CHECK(refused.error->text == "92.519");
}

TEST_CASE("UT-00-03: 47.245 in is 4725 as a use and 4724 as a capacity (proposal, needs agreement)") {
    CHECK(inchesOf("47.245", RoundingRule::TowardUse) == 4725);
    CHECK(inchesOf("47.245", RoundingRule::TowardCapacity) == 4724);
    CHECK_FALSE(parseInches("47.245", RoundingRule::RejectExtraPrecision).ok());
}

TEST_CASE("UT-00-04: 12,032 mm is 473.70 in as a capacity and as a display") {
    const Parsed<MetricConversion> capacity = fromMillimetres(12032, RoundingRule::TowardCapacity);
    const Parsed<MetricConversion> display = fromMillimetres(12032, RoundingRule::Nearest);
    REQUIRE(capacity.ok());
    REQUIRE(display.ok());
    CHECK(capacity.value->inches.count() == 47370);
    CHECK(display.value->inches.count() == 47370);
    CHECK(capacity.value->millimetres == 12032);
    CHECK(capacity.value->rule == RoundingRule::TowardCapacity);
}

TEST_CASE("UT-00-05: 2,350 mm is 92.51 in as a capacity and 92.52 in as a display") {
    CHECK(fromMillimetres(2350, RoundingRule::TowardCapacity).value->inches.count() == 9251);
    CHECK(fromMillimetres(2350, RoundingRule::Nearest).value->inches.count() == 9252);
    CHECK(fromMillimetres(2350, RoundingRule::TowardUse).value->inches.count() == 9252);
    CHECK_FALSE(fromMillimetres(2350, RoundingRule::RejectExtraPrecision).ok());
    CHECK(fromMillimetres(254, RoundingRule::RejectExtraPrecision).value->inches.count() == 1000);
}

TEST_CASE("UT-00-14: per-item versus aggregate rounding of metric widths" * doctest::skip() *
          doctest::description("SKIP: blocked by engineering - metric comparison policy not chosen")) {
    FAIL("blocked by engineering - metric comparison policy not chosen");
}

TEST_CASE("UT-00-15: a metric conversion whose result fits int64 never overflows on the way") {
    const Parsed<MetricConversion> inward = fromMillimetres(100000000000000000, RoundingRule::TowardCapacity);
    const Parsed<MetricConversion> outward = fromMillimetres(100000000000000000, RoundingRule::TowardUse);
    REQUIRE(inward.ok());
    REQUIRE(outward.ok());
    CHECK(inward.value->inches.count() == 393700787401574803);
    CHECK(outward.value->inches.count() == 393700787401574804);
    CHECK_FALSE(fromMillimetres(3000000000000000000, RoundingRule::TowardCapacity).ok());
    CHECK_FALSE(fromMillimetres(3000000000000000000, RoundingRule::TowardUse).ok());
    // Against a rational check on values small enough to multiply directly.
    for (const int64_t millimetres : {0, 1, 126, 127, 128, 2350, 12032, 1000000007}) {
        CAPTURE(millimetres);
        CHECK(fromMillimetres(millimetres, RoundingRule::TowardCapacity).value->inches.count() == millimetres * 500 / 127);
        CHECK(fromMillimetres(millimetres, RoundingRule::TowardUse).value->inches.count() == (millimetres * 500 + 126) / 127);
    }
}

TEST_CASE("UT-00-05: nearest-rounded millimetres match the rational value, halves rounding up") {
    for (int64_t millimetres = 0; millimetres <= 2000; ++millimetres) {
        CAPTURE(millimetres);
        // hundredths = mm * 500 / 127; nearest with halves up is floor((2 * mm * 500 + 127) / 254).
        CHECK(fromMillimetres(millimetres, RoundingRule::Nearest).value->inches.count() == (2 * millimetres * 500 + 127) / 254);
    }
}

TEST_CASE("UT-00-06: a negative value is refused with a typed error") {
    const Parsed<Hundredths> inches = parseInches("-1", RoundingRule::Nearest);
    REQUIRE_FALSE(inches.ok());
    CHECK(inches.error->field == "inches");
    CHECK(inches.error->text == "-1");
    CHECK_FALSE(fromMillimetres(-1, RoundingRule::TowardCapacity).ok());
}

TEST_CASE("UT-00-07: a value above int64 is refused, never wrapped") {
    CHECK(inchesOf("92233720368547758.07") == numeric_limits<int64_t>::max());
    CHECK_FALSE(parseInches("92233720368547758.08", RoundingRule::Nearest).ok());
    CHECK_FALSE(parseInches("92233720368547758.079", RoundingRule::TowardUse).ok());
    CHECK_FALSE(parseInches("99999999999999999999999", RoundingRule::Nearest).ok());
    CHECK_FALSE(fromMillimetres(numeric_limits<int64_t>::max(), RoundingRule::TowardCapacity).ok());
    CHECK_FALSE(ExactQty::parse("9223372036854775808").ok());
    CHECK(ExactQty::parse("9223372036854775807").ok());
}

TEST_CASE("UT-00-08: exponents, commas, blanks and words are refused") {
    for (const char* text : {"1e3", "12,5", "", "nan", "inf", " 48", "48 ", "+48", "48.", ".5", "4..8", "0x10"}) {
        CAPTURE(text);
        CHECK_FALSE(parseInches(text, RoundingRule::Nearest).ok());
        CHECK_FALSE(ExactQty::parse(text).ok());
    }
    CHECK_FALSE(ExactQty::parse("-").ok());
    CHECK_FALSE(ExactQty::parse("0.0000000000000000001").ok());
}

TEST_CASE("UT-00-09: 0.1 + 0.2 equals 0.3 exactly") {
    const optional<ExactQty> sum = quantity("0.1").plus(quantity("0.2"));
    REQUIRE(sum);
    CHECK(*sum == quantity("0.3"));
    CHECK(sum->canonicalText() == "0.3");
}

TEST_CASE("UT-00-10: 2026-11-25 is a Wednesday") {
    CHECK(weekdayIndex(date("2026-11-25")) == 2);
    CHECK(m6Oracles::walkedWeekday({2026, 11, 25}) == 2);
}

TEST_CASE("UT-00-11: three days after 2026-12-30 is 2027-01-02") {
    CHECK(isoText(addDays(date("2026-12-30"), 3)) == "2027-01-02");
    CHECK(isoText(addDays(date("2027-01-02"), -3)) == "2026-12-30");
    CHECK(daysBetween(date("2026-12-30"), date("2027-01-02")) == 3);
}

TEST_CASE("UT-00-13: 92.52 in refused on a 2,350 mm floor, accepted on a declared 92.52 in floor") {
    const Hundredths metricWidth = fromMillimetres(2350, RoundingRule::TowardCapacity).value->inches;
    const Hundredths declaredWidth(inchesOf("92.52"));
    const Hundredths used(inchesOf("92.52"));
    CHECK_FALSE(fitsWithin(used, metricWidth));
    CHECK(fitsWithin(Hundredths(9251), metricWidth));
    CHECK(fitsWithin(used, declaredWidth));
    CHECK(fromMillimetres(2350, RoundingRule::Nearest).value->inches == declaredWidth);
}

TEST_CASE("m6Units: dates match a day-by-day walk across leap years and year ends") {
    m6Oracles::PlainDate walked{2000, 1, 1};
    CalendarDate stepped = date("2000-01-01");
    for (int day = 0; day < 12000; ++day) {
        CHECK(weekdayIndex(stepped) == m6Oracles::walkedWeekday(walked));
        walked = m6Oracles::stepOneDay(walked);
        stepped = addDays(stepped, 1);
        REQUIRE(stepped == CalendarDate{walked.year, walked.month, walked.day});
        if (day % 997 == 0) {
            const m6Oracles::PlainDate ahead = m6Oracles::walkedAddDays(walked, 400);
            CHECK(addDays(stepped, 400) == CalendarDate{ahead.year, ahead.month, ahead.day});
        }
    }
}

TEST_CASE("m6Units: a date that does not exist is refused") {
    for (const char* text : {"2026-02-29", "2026-13-01", "2026-00-10", "2026-04-31", "0000-01-01", "2026-1-01",
                             "2026/01/01", "2026-01-01T00:00", "", "abcd-ef-gh"}) {
        CAPTURE(text);
        CHECK_FALSE(parseIsoDate(text).ok());
    }
    CHECK(parseIsoDate("2028-02-29").ok());
    CHECK(parseIsoDate("2000-02-29").ok());
    CHECK_FALSE(parseIsoDate("2100-02-29").ok());
}

TEST_CASE("m6Units: exact quantities keep one canonical text") {
    CHECK(quantity("2.50").canonicalText() == "2.5");
    CHECK(quantity("3.00").canonicalText() == "3");
    CHECK(quantity("-0.0").canonicalText() == "0");
    CHECK(quantity("0.05").canonicalText() == "0.05");
    CHECK(quantity("-12.340").canonicalText() == "-12.34");
    CHECK(quantity("2.50") == quantity("2.5"));
}

TEST_CASE("m6Units: exact quantities compare and subtract without rounding") {
    CHECK(quantity("0.3").minus(quantity("0.1"))->canonicalText() == "0.2");
    CHECK(quantity("1").minus(quantity("1.5"))->canonicalText() == "-0.5");
    CHECK(quantity("0.000000000000000001") < quantity("1"));
    CHECK(quantity("-2") < quantity("-1.5"));
    // Aligning 100 to 18 decimal places overflows int64; the comparison stays exact.
    CHECK(quantity("0.000000000000000001") < quantity("100"));
    CHECK(quantity("-100") < quantity("-0.000000000000000001"));
    CHECK(quantity("100").compare(quantity("9.223372036854775807")) == 1);
}

TEST_CASE("m6Units: exact quantity overflow gives no value") {
    CHECK_FALSE(quantity("9223372036854775807").plus(quantity("1")));
    CHECK_FALSE(quantity("-9223372036854775807").minus(quantity("1")));
    CHECK_FALSE(quantity("100").plus(quantity("0.000000000000000001")));
}

TEST_CASE("m6Units: checked arithmetic refuses every overflow") {
    constexpr int64_t largest = numeric_limits<int64_t>::max();
    constexpr int64_t smallest = numeric_limits<int64_t>::min();
    CHECK_FALSE(checkedAdd(largest, 1));
    CHECK_FALSE(checkedAdd(smallest, -1));
    CHECK(*checkedAdd(largest, -1) == largest - 1);
    CHECK_FALSE(checkedMultiply(largest, 2));
    CHECK_FALSE(checkedMultiply(smallest, -1));
    CHECK_FALSE(checkedMultiply(-1, smallest));
    CHECK(*checkedMultiply(-3, 4) == -12);
    CHECK(*checkedMultiply(largest, 1) == largest);
    CHECK(*checkedMultiply(0, smallest) == 0);
}

TEST_CASE("UT-00-16 PROPOSED: checked arithmetic rejects one past each signed limit") {
    const int64_t low = numeric_limits<int64_t>::min();
    const int64_t high = numeric_limits<int64_t>::max();
    CHECK(checkedAdd(low + 1, -1) == low);
    CHECK(checkedAdd(high - 1, 1) == high);
    CHECK_FALSE(checkedAdd(low, -1));
    CHECK_FALSE(checkedAdd(high, 1));
    CHECK(checkedMultiply(low / 2, 2) == low);
    CHECK_FALSE(checkedMultiply(low / 2 - 1, 2));
    CHECK_FALSE(checkedMultiply(low, -1));
    CHECK_FALSE(checkedMultiply(-1, low));
    CHECK_FALSE(checkedMultiply(high, high));
    CHECK(checkedMultiply(high, 0) == 0);
    CHECK((quantity("9223372036854775806").plus(quantity("1"))) == quantity("9223372036854775807"));
    CHECK_FALSE(quantity("9223372036854775807").plus(quantity("1")));
    CHECK_FALSE(quantity("-9223372036854775807").minus(quantity("1")));
}

TEST_CASE("UT-00-17 PROPOSED: decimal aliases normalize and oversized tokens are refused") {
    CHECK(quantity("-000.00").canonicalText() == "0");
    CHECK(quantity("000.10") == quantity("0.1"));
    CHECK(quantity("000.10").canonicalText() == "0.1");
    CHECK(inchesOf("000.10") == 10);
    const string tooLarge(4096, '9');
    CHECK_FALSE(ExactQty::parse(tooLarge).ok());
    CHECK_FALSE(parseInches(tooLarge, RoundingRule::RejectExtraPrecision).ok());
}

}  // TEST_SUITE
