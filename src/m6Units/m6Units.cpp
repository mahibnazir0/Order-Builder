#include "m6Units.hpp"

#include <array>
#include <cstdlib>
#include <limits>

using namespace std;

namespace ob::m6 {

namespace {

constexpr int64_t int64Max = numeric_limits<int64_t>::max();
constexpr int64_t int64Min = numeric_limits<int64_t>::min();

constexpr array<int64_t, ExactQty::maxScale + 1> powersOfTen = {
    1LL,
    10LL,
    100LL,
    1000LL,
    10000LL,
    100000LL,
    1000000LL,
    10000000LL,
    100000000LL,
    1000000000LL,
    10000000000LL,
    100000000000LL,
    1000000000000LL,
    10000000000000LL,
    100000000000000LL,
    1000000000000000LL,
    10000000000000000LL,
    100000000000000000LL,
    1000000000000000000LL,
};

bool isDigit(char character) { return character >= '0' && character <= '9'; }

optional<int64_t> appendDigit(int64_t value, char digit) {
    const optional<int64_t> shifted = checkedMultiply(value, 10);
    if (!shifted) return nullopt;
    return checkedAdd(*shifted, digit - '0');
}

// Days since 1970-01-01 by the proleptic Gregorian civil-day formula (eras of 400 years).
long long daysFromCivil(int year, int month, int day) {
    const long long shiftedYear = month <= 2 ? year - 1 : year;
    const long long era = (shiftedYear >= 0 ? shiftedYear : shiftedYear - 399) / 400;
    const long long yearOfEra = shiftedYear - era * 400;
    const long long dayOfYear = (153LL * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
    const long long dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return era * 146097 + dayOfEra - 719468;
}

CalendarDate civilFromDays(long long daysSinceEpoch) {
    const long long shifted = daysSinceEpoch + 719468;
    const long long era = (shifted >= 0 ? shifted : shifted - 146096) / 146097;
    const long long dayOfEra = shifted - era * 146097;
    const long long yearOfEra = (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
    const long long dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
    const long long monthIndex = (5 * dayOfYear + 2) / 153;
    const int day = static_cast<int>(dayOfYear - (153 * monthIndex + 2) / 5 + 1);
    const int month = static_cast<int>(monthIndex < 10 ? monthIndex + 3 : monthIndex - 9);
    const int year = static_cast<int>(yearOfEra + era * 400 + (month <= 2 ? 1 : 0));
    return CalendarDate{year, month, day};
}

int daysInMonth(int year, int month) {
    static constexpr array<int, 12> monthLengths = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leapYear = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month == 2 && leapYear ? 29 : monthLengths[static_cast<size_t>(month - 1)];
}

string zeroPadded(long long value, size_t width) {
    string text = to_string(value);
    if (text.size() < width) text.insert(0, width - text.size(), '0');
    return text;
}

// Rounds quotient + remainder/divisor (remainder > 0 means a part finer than one step was cut).
optional<int64_t> roundQuotient(int64_t quotient, int64_t remainder, int64_t divisor, RoundingRule rule) {
    if (remainder == 0) return quotient;
    switch (rule) {
        case RoundingRule::TowardCapacity: return quotient;
        case RoundingRule::TowardUse: return checkedAdd(quotient, 1);
        case RoundingRule::Nearest: return 2 * remainder >= divisor ? checkedAdd(quotient, 1) : quotient;
        case RoundingRule::RejectExtraPrecision: return nullopt;
    }
    return nullopt;
}

}  // namespace

optional<int64_t> checkedAdd(int64_t left, int64_t right) {
    if (right > 0 && left > int64Max - right) return nullopt;
    if (right < 0 && left < int64Min - right) return nullopt;
    return left + right;
}

optional<int64_t> checkedMultiply(int64_t left, int64_t right) {
    if (left == 0 || right == 0) return int64_t{0};
    if (left == -1) return right == int64Min ? nullopt : optional<int64_t>(-right);
    if (right == -1) return left == int64Min ? nullopt : optional<int64_t>(-left);
    const int64_t product = static_cast<int64_t>(static_cast<uint64_t>(left) * static_cast<uint64_t>(right));
    if (product / right != left) return nullopt;
    return product;
}

Parsed<Hundredths> parseInches(string_view text, RoundingRule extraPrecision) {
    const string original(text);
    const auto refuse = [&](const char* reason) { return Parsed<Hundredths>::failure("inches", original, reason); };
    if (text.empty()) return refuse("empty value");

    size_t position = 0;
    int64_t wholeInches = 0;
    while (position < text.size() && isDigit(text[position])) {
        const optional<int64_t> next = appendDigit(wholeInches, text[position]);
        if (!next) return refuse("out of range");
        wholeInches = *next;
        ++position;
    }
    if (position == 0) return refuse("not a plain non-negative decimal");

    int64_t fractionHundredths = 0;
    int fractionDigits = 0;
    bool cutNonZero = false;
    char firstCutDigit = '0';
    if (position < text.size()) {
        if (text[position] != '.') return refuse("not a plain non-negative decimal");
        ++position;
        if (position == text.size()) return refuse("no digits after the decimal point");
        for (; position < text.size(); ++position) {
            const char character = text[position];
            if (!isDigit(character)) return refuse("not a plain non-negative decimal");
            if (fractionDigits < 2) {
                fractionHundredths = fractionHundredths * 10 + (character - '0');
            } else {
                if (fractionDigits == 2) firstCutDigit = character;
                cutNonZero = cutNonZero || character != '0';
            }
            ++fractionDigits;
        }
    }
    for (int digit = fractionDigits; digit < 2; ++digit) fractionHundredths *= 10;

    const optional<int64_t> scaled = checkedMultiply(wholeInches, 100);
    if (!scaled) return refuse("out of range");
    const optional<int64_t> exact = checkedAdd(*scaled, fractionHundredths);
    if (!exact) return refuse("out of range");
    if (!cutNonZero) return Parsed<Hundredths>::success(Hundredths(*exact));

    // Only the first cut digit decides Nearest (>= 5 rounds up); for the others any non-zero cut does.
    optional<int64_t> rounded;
    switch (extraPrecision) {
        case RoundingRule::TowardCapacity: rounded = exact; break;
        case RoundingRule::TowardUse: rounded = checkedAdd(*exact, 1); break;
        case RoundingRule::Nearest: rounded = firstCutDigit >= '5' ? checkedAdd(*exact, 1) : exact; break;
        case RoundingRule::RejectExtraPrecision: return refuse("finer than 0.01 in");
    }
    if (!rounded) return refuse("out of range");
    return Parsed<Hundredths>::success(Hundredths(*rounded));
}

Parsed<MetricConversion> fromMillimetres(int64_t millimetres, RoundingRule rule) {
    const string original = to_string(millimetres);
    if (millimetres < 0) return Parsed<MetricConversion>::failure("millimetres", original, "negative");
    // 1 in = 25.4 mm exactly, so hundredths of an inch = mm * 500 / 127. Split mm = 127q + r so
    // that mm * 500 / 127 = 500q + 500r / 127: no intermediate exceeds the final result, and a
    // result that fits int64 is never refused because mm * 500 alone would not.
    const optional<int64_t> wholePart = checkedMultiply(millimetres / 127, 500);
    const int64_t remainderTimes500 = (millimetres % 127) * 500;
    const optional<int64_t> quotient = wholePart ? checkedAdd(*wholePart, remainderTimes500 / 127) : nullopt;
    if (!quotient) return Parsed<MetricConversion>::failure("millimetres", original, "out of range");
    const optional<int64_t> hundredths = roundQuotient(*quotient, remainderTimes500 % 127, 127, rule);
    if (!hundredths) {
        return Parsed<MetricConversion>::failure("millimetres", original,
                                                 rule == RoundingRule::RejectExtraPrecision ? "not a whole 0.01 in"
                                                                                            : "out of range");
    }
    return Parsed<MetricConversion>::success(MetricConversion{millimetres, rule, Hundredths(*hundredths)});
}

Parsed<ExactQty> ExactQty::parse(string_view text) {
    const string original(text);
    const auto refuse = [&](const char* reason) { return Parsed<ExactQty>::failure("quantity", original, reason); };
    if (text.empty()) return refuse("empty value");

    size_t position = 0;
    const bool negative = text[0] == '-';
    if (negative) ++position;
    const size_t integerStart = position;
    int64_t digits = 0;
    int scale = 0;
    while (position < text.size() && isDigit(text[position])) {
        const optional<int64_t> next = appendDigit(digits, text[position]);
        if (!next) return refuse("out of range");
        digits = *next;
        ++position;
    }
    if (position == integerStart) return refuse("not a plain decimal");
    if (position < text.size()) {
        if (text[position] != '.') return refuse("not a plain decimal");
        ++position;
        if (position == text.size()) return refuse("no digits after the decimal point");
        for (; position < text.size(); ++position) {
            if (!isDigit(text[position])) return refuse("not a plain decimal");
            if (scale == maxScale) return refuse("more than 18 decimal places");
            const optional<int64_t> next = appendDigit(digits, text[position]);
            if (!next) return refuse("out of range");
            digits = *next;
            ++scale;
        }
    }
    while (scale > 0 && digits % 10 == 0) {
        digits /= 10;
        --scale;
    }
    return Parsed<ExactQty>::success(ExactQty(negative ? -digits : digits, scale));
}

optional<ExactQty> ExactQty::plus(const ExactQty& other) const {
    const int scale = max(scale_, other.scale_);
    const optional<int64_t> left = checkedMultiply(digits_, powersOfTen[static_cast<size_t>(scale - scale_)]);
    const optional<int64_t> right = checkedMultiply(other.digits_, powersOfTen[static_cast<size_t>(scale - other.scale_)]);
    if (!left || !right) return nullopt;
    optional<int64_t> sum = checkedAdd(*left, *right);
    // int64 minimum has no positive counterpart, so it is kept out of the range ExactQty holds.
    if (!sum || *sum == int64Min) return nullopt;
    int resultScale = scale;
    while (resultScale > 0 && *sum % 10 == 0) {
        *sum /= 10;
        --resultScale;
    }
    return ExactQty(*sum, resultScale);
}

optional<ExactQty> ExactQty::minus(const ExactQty& other) const { return plus(ExactQty(-other.digits_, other.scale_)); }

int ExactQty::compare(const ExactQty& other) const {
    if ((digits_ < 0) != (other.digits_ < 0)) return digits_ < 0 ? -1 : 1;
    const int scale = max(scale_, other.scale_);
    const optional<int64_t> left = checkedMultiply(digits_, powersOfTen[static_cast<size_t>(scale - scale_)]);
    const optional<int64_t> right = checkedMultiply(other.digits_, powersOfTen[static_cast<size_t>(scale - other.scale_)]);
    // Same sign here. A side that overflows when scaled to the common scale has magnitude above
    // int64 max / 10^scale, while the other side's magnitude is its digits / 10^scale <= int64 max /
    // 10^scale, so the overflowing side is strictly larger in magnitude.
    const int sign = digits_ < 0 ? -1 : 1;
    if (!left) return sign;
    if (!right) return -sign;
    return *left < *right ? -1 : (*left > *right ? 1 : 0);
}

string ExactQty::canonicalText() const {
    string magnitude = to_string(digits_ < 0 ? -digits_ : digits_);
    if (scale_ > 0) {
        const size_t scale = static_cast<size_t>(scale_);
        if (magnitude.size() <= scale) magnitude.insert(0, scale + 1 - magnitude.size(), '0');
        magnitude.insert(magnitude.size() - scale, 1, '.');
    }
    return digits_ < 0 ? "-" + magnitude : magnitude;
}

optional<int64_t> ceilHundredthsOfRatio(const ExactQty& quantity, int64_t divisor) {
    if (quantity.isNegative() || divisor <= 0) return nullopt;
    const int64_t digits = quantity.digits();
    const int scale = quantity.scale();
    if (scale >= 2) {
        // Cancel the factor of 100 first. A denominator bigger than int64 exceeds the numerator.
        const auto denominator = checkedMultiply(divisor, powersOfTen[static_cast<size_t>(scale - 2)]);
        if (!denominator) return digits == 0 ? 0 : 1;
        return digits / *denominator + (digits % *denominator != 0 ? 1 : 0);
    }
    const int64_t factor = powersOfTen[static_cast<size_t>(2 - scale)];
    if (const auto numerator = checkedMultiply(digits, factor)) {
        return *numerator / divisor + (*numerator % divisor != 0 ? 1 : 0);
    }

    const auto whole = checkedMultiply(digits / divisor, factor);
    if (!whole) return nullopt;
    // Add the fractional numerator at most 100 times, keeping the residue below divisor.
    const int64_t step = digits % divisor;
    int64_t remainder = 0;
    int64_t fraction = 0;
    for (int64_t index = 0; index < factor; ++index) {
        if (remainder >= divisor - step) {
            remainder -= divisor - step;
            ++fraction;
        } else {
            remainder += step;
        }
    }
    return checkedAdd(*whole, fraction + (remainder != 0 ? 1 : 0));
}

Parsed<CalendarDate> parseIsoDate(string_view text) {
    const string original(text);
    const auto refuse = [&](const char* reason) { return Parsed<CalendarDate>::failure("date", original, reason); };
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') return refuse("not YYYY-MM-DD");
    const auto number = [&](size_t start, size_t length) -> optional<int> {
        int value = 0;
        for (size_t position = start; position < start + length; ++position) {
            if (!isDigit(text[position])) return nullopt;
            value = value * 10 + (text[position] - '0');
        }
        return value;
    };
    const optional<int> year = number(0, 4);
    const optional<int> month = number(5, 2);
    const optional<int> day = number(8, 2);
    if (!year || !month || !day) return refuse("not YYYY-MM-DD");
    if (*year < 1) return refuse("year out of range");
    if (*month < 1 || *month > 12) return refuse("month out of range");
    if (*day < 1 || *day > daysInMonth(*year, *month)) return refuse("day does not exist in that month");
    return Parsed<CalendarDate>::success(CalendarDate{*year, *month, *day});
}

CalendarDate addDays(CalendarDate date, int days) {
    return civilFromDays(daysFromCivil(date.year, date.month, date.day) + days);
}

long long daysBetween(CalendarDate from, CalendarDate to) {
    return daysFromCivil(to.year, to.month, to.day) - daysFromCivil(from.year, from.month, from.day);
}

int weekdayIndex(CalendarDate date) {
    // 1970-01-01 was a Thursday, index 3 when Monday is 0.
    const long long shifted = (daysFromCivil(date.year, date.month, date.day) + 3) % 7;
    return static_cast<int>(shifted < 0 ? shifted + 7 : shifted);
}

const char* weekdayName(CalendarDate date) {
    static const char* const names[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
    return names[weekdayIndex(date)];
}

string isoText(CalendarDate date) {
    return zeroPadded(date.year, 4) + "-" + zeroPadded(date.month, 2) + "-" + zeroPadded(date.day, 2);
}

}  // namespace ob::m6
