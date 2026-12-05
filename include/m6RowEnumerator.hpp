#pragma once
// ============================================================================
// m6RowEnumerator.hpp - MOD-41: the full CONV-A legal row list (GEO-02, GEO-04, spec 7.2).
//
// A row is a multiset of oriented items side by side across the trailer whose widths sum within
// the usable width. Every legal row comes out exactly once, in depth-first order over the items
// sorted by (across, along, itemId, orientation). `complete` is true only when every legal row
// was produced; a budget stop says so and never passes for the full count.
// ============================================================================

#include "m6Footprint.hpp"
#include "m6Units.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct RowConvention {
    std::string name = "CONV-A";
    std::optional<int> maxItemsPerRow;
};

struct RowBudget {
    long long maxRows;
};

enum class RowStop { None, RowBudget };
enum class CatalogueKind { Full, Optimized };

struct Row {
    std::vector<std::size_t> itemIndices;  // into RowList::items, non-decreasing
    Hundredths widthUsed;
    Hundredths depth;  // the deepest item's `along`
};

struct RowList {
    std::vector<OrientedItem> items;  // sorted as the enumeration used them
    std::vector<Row> rows;
    bool complete;
    RowStop stop;
    CatalogueKind kind = CatalogueKind::Full;
};

// Produces rows one at a time, so the full list never has to be held (UT-41-14).
class RowGenerator {
public:
    // Refuses a width or an item `across` that is not positive, a negative budget, and a
    // maxItemsPerRow below one, naming the field.
    static Parsed<RowGenerator> create(std::vector<OrientedItem> items, Hundredths usableWidth,
                                       const RowConvention& convention, const RowBudget& budget);

    std::optional<Row> next();
    // True once every legal row has been produced.
    bool complete() const { return exhausted_; }
    RowStop stop() const { return stop_; }
    const std::vector<OrientedItem>& items() const { return items_; }

private:
    RowGenerator(std::vector<OrientedItem> items, Hundredths usableWidth, std::size_t maxItemsPerRow,
                 long long maxRows);
    bool advance();
    std::optional<Hundredths> widthIfFits(Hundredths base, std::size_t itemIndex) const;
    bool push(Hundredths base, std::size_t itemIndex);
    Row currentRow() const;

    std::vector<OrientedItem> items_;
    Hundredths usableWidth_;
    std::size_t maxItemsPerRow_;
    long long maxRows_;
    long long produced_ = 0;
    std::vector<std::size_t> path_;
    std::vector<Hundredths> widthAfter_;  // widthAfter_[k]: width of path_[0..k]
    bool started_ = false;
    bool exhausted_ = false;
    RowStop stop_ = RowStop::None;
};

Parsed<RowList> enumerateAllLegalRows(std::vector<OrientedItem> items, Hundredths usableWidth,
                                      const RowConvention& convention, const RowBudget& budget);

}  // namespace ob::m6
