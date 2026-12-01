#include "m6RowEnumerator.hpp"

#include "m6Boundary.hpp"

#include <algorithm>
#include <limits>
#include <tuple>
#include <utility>

using namespace std;

namespace ob::m6 {

Parsed<RowGenerator> RowGenerator::create(vector<OrientedItem> items, Hundredths usableWidth,
                                          const RowConvention& convention, const RowBudget& budget) {
    if (convention.name != "CONV-A") return Parsed<RowGenerator>::failure("convention", convention.name, "unknown row convention");
    if (usableWidth.count() <= 0) {
        return Parsed<RowGenerator>::failure("usableWidth", to_string(usableWidth.count()), "not positive");
    }
    if (budget.maxRows < 0) return Parsed<RowGenerator>::failure("maxRows", to_string(budget.maxRows), "negative");
    if (convention.maxItemsPerRow && *convention.maxItemsPerRow < 1) {
        return Parsed<RowGenerator>::failure("maxItemsPerRow", to_string(*convention.maxItemsPerRow), "below one");
    }
    for (const OrientedItem& item : items) {
        if (item.across.count() <= 0) return Parsed<RowGenerator>::failure("across", item.itemId, "dimension not positive");
        if (item.along.count() <= 0) return Parsed<RowGenerator>::failure("along", item.itemId, "dimension not positive");
    }
    sort(items.begin(), items.end(), [](const OrientedItem& left, const OrientedItem& right) {
        return forward_as_tuple(left.across, left.along, left.itemId, left.orientation) <
               forward_as_tuple(right.across, right.along, right.itemId, right.orientation);
    });
    const size_t maxItemsPerRow =
        convention.maxItemsPerRow ? static_cast<size_t>(*convention.maxItemsPerRow) : numeric_limits<size_t>::max();
    return Parsed<RowGenerator>::success(RowGenerator(std::move(items), usableWidth, maxItemsPerRow, budget.maxRows));
}

RowGenerator::RowGenerator(vector<OrientedItem> items, Hundredths usableWidth, size_t maxItemsPerRow, long long maxRows)
    : items_(std::move(items)), usableWidth_(usableWidth), maxItemsPerRow_(maxItemsPerRow), maxRows_(maxRows) {}

optional<Hundredths> RowGenerator::widthIfFits(Hundredths base, size_t itemIndex) const {
    // An overflowing sum is above int64 max, so above any width: refusing it is exact.
    const optional<Hundredths> width = checkedSum(base, items_[itemIndex].across);
    if (!width || !fitsWithin(*width, usableWidth_)) return nullopt;
    return width;
}

bool RowGenerator::push(Hundredths base, size_t itemIndex) {
    const optional<Hundredths> width = widthIfFits(base, itemIndex);
    if (!width) return false;
    path_.push_back(itemIndex);
    widthAfter_.push_back(*width);
    return true;
}

// Steps to the next row in pre-order. Items are sorted by `across` ascending, so when one item does
// not fit after a prefix, no later item does: stopping there skips no legal row.
bool RowGenerator::advance() {
    if (!started_) {
        started_ = true;
        return !items_.empty() && push(Hundredths(0), 0);
    }
    if (path_.size() < maxItemsPerRow_ && push(widthAfter_.back(), path_.back())) return true;
    while (!path_.empty()) {
        const size_t last = path_.back();
        path_.pop_back();
        widthAfter_.pop_back();
        const Hundredths base = widthAfter_.empty() ? Hundredths(0) : widthAfter_.back();
        if (last + 1 < items_.size() && push(base, last + 1)) return true;
    }
    return false;
}

Row RowGenerator::currentRow() const {
    Hundredths depth(0);
    for (const size_t index : path_) depth = max(depth, items_[index].along);
    return Row{path_, widthAfter_.back(), depth};
}

optional<Row> RowGenerator::next() {
    if (exhausted_ || stop_ != RowStop::None) return nullopt;
    if (!advance()) {
        exhausted_ = true;
        return nullopt;
    }
    // A further legal row exists, so stopping here leaves the list incomplete.
    if (produced_ == maxRows_) {
        stop_ = RowStop::RowBudget;
        return nullopt;
    }
    ++produced_;
    return currentRow();
}

Parsed<RowList> enumerateAllLegalRows(vector<OrientedItem> items, Hundredths usableWidth,
                                      const RowConvention& convention, const RowBudget& budget) {
    Parsed<RowGenerator> generator = RowGenerator::create(std::move(items), usableWidth, convention, budget);
    if (!generator.ok()) return Parsed<RowList>{nullopt, generator.error};
    vector<Row> rows;
    while (optional<Row> row = generator.value->next()) rows.push_back(std::move(*row));
    return Parsed<RowList>::success(RowList{generator.value->items(), std::move(rows), generator.value->complete(),
                                            generator.value->stop(), CatalogueKind::Full});
}

}  // namespace ob::m6
