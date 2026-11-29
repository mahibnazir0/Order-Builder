#pragma once
// M6 unit-test fixtures. Every fixture here is SYNTHETIC: built by hand for the tests, never taken
// from customer data.

#include "m6Footprint.hpp"
#include "m6Units.hpp"

#include <string>
#include <vector>

namespace m6Fixtures {

// UFX-PAPER (synthetic): a 48 x 39 in and a 53 x 38 in pallet, both turnable, on a 100.00 in floor.
inline const ob::m6::Hundredths paperUsableWidth{10000};

inline ob::m6::EffectiveFootprint paperFootprint(const std::string& itemId, std::int64_t lengthHundredths,
                                                 std::int64_t widthHundredths) {
    return ob::m6::EffectiveFootprint{
        itemId, {ob::m6::Hundredths(lengthHundredths), ob::m6::Hundredths(widthHundredths)}, true};
}

inline std::vector<ob::m6::OrientedItem> paperItems() {
    std::vector<ob::m6::OrientedItem> items;
    for (const auto& footprint : {paperFootprint("P48x39", 4800, 3900), paperFootprint("P53x38", 5300, 3800)}) {
        for (const ob::m6::OrientedItem& item : ob::m6::orientedItems(footprint)) items.push_back(item);
    }
    return items;
}

}  // namespace m6Fixtures
