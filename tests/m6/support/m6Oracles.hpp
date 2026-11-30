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

// A row as counts per footprint class, with its depth.
struct PlainRow {
    std::vector<long long> counts;
    long long depth;
};

// Fewest total depth to cover exactly `demand` with rows (repeats allowed), by plain memoised
// recursion; -1 when no cover exists.
inline long long minimumRowDepth(const std::vector<PlainRow>& rows, const std::vector<long long>& demand) {
    std::vector<std::vector<long long>> keys;
    std::vector<long long> values;
    std::function<long long(const std::vector<long long>&)> best = [&](const std::vector<long long>& remaining) -> long long {
        if (std::all_of(remaining.begin(), remaining.end(), [](long long count) { return count == 0; })) return 0;
        for (std::size_t index = 0; index < keys.size(); ++index) {
            if (keys[index] == remaining) return values[index];
        }
        long long result = -1;
        for (const PlainRow& row : rows) {
            std::vector<long long> next = remaining;
            bool usable = true;
            for (std::size_t index = 0; index < next.size(); ++index) {
                next[index] -= row.counts[index];
                if (next[index] < 0) usable = false;
            }
            if (!usable) continue;
            const long long rest = best(next);
            if (rest >= 0 && (result < 0 || rest + row.depth < result)) result = rest + row.depth;
        }
        keys.push_back(remaining);
        values.push_back(result);
        return result;
    };
    return best(demand);
}

struct PlainRectangle {
    long long length;
    long long width;
    bool rotationAllowed;
};

// True when the rectangles pack into the floor, by trying every integer position for every unit.
// For tiny integer sizes only.
inline bool gridPacks(const std::vector<PlainRectangle>& rectangles, long long floorLength, long long floorWidth) {
    std::vector<std::vector<bool>> used(static_cast<std::size_t>(floorLength), std::vector<bool>(static_cast<std::size_t>(floorWidth), false));
    std::function<bool(std::size_t)> place = [&](std::size_t index) -> bool {
        if (index == rectangles.size()) return true;
        for (int turn = 0; turn < (rectangles[index].rotationAllowed ? 2 : 1); ++turn) {
            const long long along = turn ? rectangles[index].width : rectangles[index].length;
            const long long across = turn ? rectangles[index].length : rectangles[index].width;
            for (long long x = 0; x + along <= floorLength; ++x) {
                for (long long y = 0; y + across <= floorWidth; ++y) {
                    bool free = true;
                    for (long long cx = x; cx < x + along && free; ++cx) {
                        for (long long cy = y; cy < y + across && free; ++cy) free = !used[static_cast<std::size_t>(cx)][static_cast<std::size_t>(cy)];
                    }
                    if (!free) continue;
                    for (long long cx = x; cx < x + along; ++cx) {
                        for (long long cy = y; cy < y + across; ++cy) used[static_cast<std::size_t>(cx)][static_cast<std::size_t>(cy)] = true;
                    }
                    if (place(index + 1)) return true;
                    for (long long cx = x; cx < x + along; ++cx) {
                        for (long long cy = y; cy < y + across; ++cy) used[static_cast<std::size_t>(cx)][static_cast<std::size_t>(cy)] = false;
                    }
                }
            }
        }
        return false;
    };
    return place(0);
}

}  // namespace m6Oracles
