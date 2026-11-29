#pragma once
// Independent test-side checks for M6. They use plain integers and their own algorithms and include
// nothing from src/ or include/m6*, so a defect in M6 cannot pass its own test.

#include <algorithm>
#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace m6Oracles {

struct PlainItem {
    std::string itemId;
    int orientation;
    long long across;
    long long along;
};

// A row as the sorted list of (itemId, orientation) it holds, with repeats.
using RowIdentity = std::vector<std::pair<std::string, int>>;

inline long long widthOf(const std::vector<PlainItem>& items, const std::vector<std::size_t>& indices) {
    long long width = 0;
    for (const std::size_t index : indices) width += items[index].across;
    return width;
}

inline RowIdentity identityOf(const std::vector<PlainItem>& items, const std::vector<std::size_t>& indices) {
    RowIdentity identity;
    for (const std::size_t index : indices) identity.emplace_back(items[index].itemId, items[index].orientation);
    std::sort(identity.begin(), identity.end());
    return identity;
}

// Every legal row by choosing a count for each item independently (a product over counts, not a
// depth-first walk), keeping each non-empty choice whose width is within `width`.
inline std::vector<RowIdentity> bruteForceRows(const std::vector<PlainItem>& items, long long width,
                                               long long maxItemsPerRow) {
    std::vector<RowIdentity> rows;
    std::vector<long long> counts(items.size(), 0);
    std::function<void(std::size_t, long long, long long)> choose = [&](std::size_t item, long long used,
                                                                        long long placed) {
        if (item == items.size()) {
            if (placed == 0) return;
            RowIdentity identity;
            for (std::size_t index = 0; index < items.size(); ++index) {
                for (long long copy = 0; copy < counts[index]; ++copy) {
                    identity.emplace_back(items[index].itemId, items[index].orientation);
                }
            }
            std::sort(identity.begin(), identity.end());
            rows.push_back(identity);
            return;
        }
        for (long long count = 0; used + count * items[item].across <= width && placed + count <= maxItemsPerRow;
             ++count) {
            counts[item] = count;
            choose(item + 1, used + count * items[item].across, placed + count);
        }
        counts[item] = 0;
    };
    choose(0, 0, 0);
    std::sort(rows.begin(), rows.end());
    return rows;
}

// Calendar by walking one day at a time from 2000-01-01 (a Saturday): no closed formula shared with
// the code under test.
struct PlainDate {
    int year;
    int month;
    int day;
};

inline int monthLength(int year, int month) {
    if (month == 2) return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0 ? 29 : 28;
    return month == 4 || month == 6 || month == 9 || month == 11 ? 30 : 31;
}

inline PlainDate stepOneDay(PlainDate date) {
    if (++date.day > monthLength(date.year, date.month)) {
        date.day = 1;
        if (++date.month > 12) {
            date.month = 1;
            ++date.year;
        }
    }
    return date;
}

inline bool sameDate(PlainDate left, PlainDate right) {
    return left.year == right.year && left.month == right.month && left.day == right.day;
}

// Monday 0 .. Sunday 6, for a date on or after 2000-01-01.
inline int walkedWeekday(PlainDate target) {
    PlainDate date{2000, 1, 1};
    int weekday = 5;
    while (!sameDate(date, target)) {
        date = stepOneDay(date);
        weekday = (weekday + 1) % 7;
    }
    return weekday;
}

inline PlainDate walkedAddDays(PlainDate date, int days) {
    for (int step = 0; step < days; ++step) date = stepOneDay(date);
    return date;
}

}  // namespace m6Oracles
