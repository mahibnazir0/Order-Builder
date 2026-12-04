#pragma once
// ============================================================================
// m6Units.hpp - MOD-00: exact units for every M6 decision (GEO-01, LEDG-01).
//
// Lengths and weights are whole hundredths (0.01 in, 0.01 lb). Native quantities are exact
// decimals. Calendar dates carry no time zone. None of these types can be built from a float,
// so no floating-point value can reach a decision through them.
// ============================================================================

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace ob::m6 {

struct UnitError {
    std::string field;
    std::string text;
    std::string reason;
};

template <class T>
struct Parsed {
    std::optional<T> value;
    std::optional<UnitError> error;

    bool ok() const { return value.has_value(); }
    static Parsed success(T result) { return Parsed{std::move(result), std::nullopt}; }
    static Parsed failure(std::string field, std::string text, std::string reason) {
        return Parsed{std::nullopt, UnitError{std::move(field), std::move(text), std::move(reason)}};
    }
};

// 0.01 in or 0.01 lb.
class Hundredths {
public:
    constexpr explicit Hundredths(std::int64_t count) : count_(count) {}
    // A template, so an int argument still picks the int64 constructor instead of being ambiguous.
    template <class Floating, std::enable_if_t<std::is_floating_point_v<Floating>, int> = 0>
    Hundredths(Floating) = delete;

    constexpr std::int64_t count() const { return count_; }

    friend constexpr bool operator==(Hundredths left, Hundredths right) { return left.count_ == right.count_; }
    friend constexpr bool operator!=(Hundredths left, Hundredths right) { return left.count_ != right.count_; }
    friend constexpr bool operator<(Hundredths left, Hundredths right) { return left.count_ < right.count_; }
    friend constexpr bool operator<=(Hundredths left, Hundredths right) { return left.count_ <= right.count_; }
    friend constexpr bool operator>(Hundredths left, Hundredths right) { return left.count_ > right.count_; }
    friend constexpr bool operator>=(Hundredths left, Hundredths right) { return left.count_ >= right.count_; }

private:
    std::int64_t count_;
};

// How a value finer than 0.01 becomes hundredths. A capacity rounds toward the smaller limit, a use
// rounds up, a display rounds to nearest (halves away from zero) (K1, K4).
enum class RoundingRule { Nearest, TowardCapacity, TowardUse, RejectExtraPrecision };

struct MetricConversion {
    std::int64_t millimetres;
    RoundingRule rule;
    Hundredths inches;
};

// Plain decimal inches, digits with at most one '.', e.g. "47.24" -> 4724. Refuses a sign, an
// exponent, a comma, blanks and anything out of int64 range.
Parsed<Hundredths> parseInches(std::string_view text, RoundingRule extraPrecision);

// millimetres / 25.4 as an exact rational, rounded once by `rule`.
Parsed<MetricConversion> fromMillimetres(std::int64_t millimetres, RoundingRule rule);

// Checked int64 arithmetic: empty instead of wrapping.
std::optional<std::int64_t> checkedAdd(std::int64_t left, std::int64_t right);
std::optional<std::int64_t> checkedMultiply(std::int64_t left, std::int64_t right);

// An exact decimal: value = digits / 10^scale, scale 0..18.
class ExactQty {
public:
    static constexpr int maxScale = 18;

    static Parsed<ExactQty> parse(std::string_view text);  // refuses "1e3", "12,5", "", "nan"
    template <class Floating, std::enable_if_t<std::is_floating_point_v<Floating>, int> = 0>
    ExactQty(Floating) = delete;

    std::optional<ExactQty> plus(const ExactQty& other) const;   // empty on overflow
    std::optional<ExactQty> minus(const ExactQty& other) const;  // empty on overflow
    int compare(const ExactQty& other) const;                    // -1, 0, 1
    bool isNegative() const { return digits_ < 0; }
    bool isZero() const { return digits_ == 0; }

    // PROPOSED rule (UT-02-05, needs agreement): trailing fractional zeros and a bare '.' are
    // dropped, so "2.50" -> "2.5", "3.00" -> "3", "-0.0" -> "0".
    std::string canonicalText() const;

    std::int64_t digits() const { return digits_; }
    int scale() const { return scale_; }

    friend bool operator==(const ExactQty& left, const ExactQty& right) { return left.compare(right) == 0; }
    friend bool operator!=(const ExactQty& left, const ExactQty& right) { return left.compare(right) != 0; }
    friend bool operator<(const ExactQty& left, const ExactQty& right) { return left.compare(right) < 0; }

private:
    ExactQty(std::int64_t digits, int scale) : digits_(digits), scale_(scale) {}
    std::int64_t digits_;
    int scale_;
};

// The non-negative quantity divided by a positive divisor, in hundredths, rounded up.
// Refuses an invalid operand or a result outside int64.
std::optional<std::int64_t> ceilHundredthsOfRatio(const ExactQty& quantity, std::int64_t divisor);

struct CalendarDate {
    int year;
    int month;
    int day;

    friend bool operator==(const CalendarDate& left, const CalendarDate& right) {
        return left.year == right.year && left.month == right.month && left.day == right.day;
    }
    friend bool operator!=(const CalendarDate& left, const CalendarDate& right) { return !(left == right); }
    friend bool operator<(const CalendarDate& left, const CalendarDate& right) {
        if (left.year != right.year) return left.year < right.year;
        if (left.month != right.month) return left.month < right.month;
        return left.day < right.day;
    }
};

// Strict YYYY-MM-DD, year 0001..9999, a day that exists in that month.
Parsed<CalendarDate> parseIsoDate(std::string_view text);
CalendarDate addDays(CalendarDate date, int days);
long long daysBetween(CalendarDate from, CalendarDate to);
int weekdayIndex(CalendarDate date);  // 0 is Monday, 6 is Sunday, as isoDate.hpp
const char* weekdayName(CalendarDate date);  // "Monday" .. "Sunday"
std::string isoText(CalendarDate date);

}  // namespace ob::m6
