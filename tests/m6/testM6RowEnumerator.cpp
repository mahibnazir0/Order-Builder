// MOD-41 m6RowEnumerator: the full CONV-A legal row list on UFX-PAPER and its edges.
#include "doctest.h"
#include "../customerData.hpp"
#include "json.hpp"
#include "m6Canonical.hpp"
#include "m6Fixtures.hpp"
#include "m6Oracles.hpp"
#include "m6RowEnumerator.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

constexpr long long unlimitedRows = 1000000;

RowList enumerate(vector<OrientedItem> items, Hundredths width = m6Fixtures::paperUsableWidth,
                  RowConvention convention = {}, long long maxRows = unlimitedRows) {
    const Parsed<RowList> rows = enumerateAllLegalRows(std::move(items), width, convention, RowBudget{maxRows});
    REQUIRE(rows.ok());
    return *rows.value;
}

vector<int64_t> acrossInches(const RowList& list, const Row& row) {
    vector<int64_t> widths;
    for (const size_t index : row.itemIndices) widths.push_back(list.items[index].across.count() / 100);
    return widths;
}

vector<m6Oracles::PlainItem> plain(const vector<OrientedItem>& items) {
    vector<m6Oracles::PlainItem> result;
    for (const OrientedItem& item : items) {
        result.push_back({item.itemId, item.orientation, item.across.count(), item.along.count()});
    }
    return result;
}

vector<m6Oracles::RowIdentity> identities(const RowList& list) {
    const vector<m6Oracles::PlainItem> items = plain(list.items);
    vector<m6Oracles::RowIdentity> result;
    for (const Row& row : list.rows) result.push_back(m6Oracles::identityOf(items, row.itemIndices));
    return result;
}

OrientedItem oriented(const string& itemId, int orientation, int64_t across, int64_t along) {
    return OrientedItem{itemId, orientation, Hundredths(across), Hundredths(along)};
}

// Decimal inches to hundredths, rounded up as M6 rounds a footprint (toward use).
int64_t ceilHundredths(const string& inches) {
    const size_t point = inches.find('.');
    const string whole = inches.substr(0, point);
    const string fraction = point == string::npos ? "" : inches.substr(point + 1);
    int64_t hundredths = stoll(whole) * 100;
    for (size_t digit = 0; digit < 2; ++digit) {
        hundredths += (digit < fraction.size() ? fraction[digit] - '0' : 0) * (digit == 0 ? 10 : 1);
    }
    if (fraction.size() > 2 && fraction.find_first_not_of('0', 2) != string::npos) ++hundredths;
    return hundredths;
}

// UFX-AUG11 (CONSTRUCTED): the pallet footprints (uom PAL rows of the product master) of every
// product the 6 Aug demand names, rebuilt from the gitignored August extract and never committed.
optional<set<pair<string, string>>> augustFootprints() {
    const filesystem::path root = "tests/importer/august/inputs";
    ifstream demandFile(root / "Aug6" / "Demand-Aug6.json");
    ifstream productFile(root / "shared" / "Product-Data.csv");
    if (!demandFile || !productFile) return nullopt;
    const nlohmann::json demand = nlohmann::json::parse(demandFile);
    set<string> demanded;
    for (const char* block : {"STR", "CTL", "DNM"}) {
        for (const nlohmann::json& row : demand.at(block)) {
            if (row.contains("MATNR")) demanded.insert(row.at("MATNR").get<string>());
        }
    }
    const auto split = [](const string& line) {
        vector<string> cells;
        stringstream stream(line);
        for (string cell; getline(stream, cell, ',');) cells.push_back(cell);
        return cells;
    };
    string line;
    getline(productFile, line);
    const vector<string> header = split(line);
    const auto column = [&](const string& name) { return static_cast<size_t>(find(header.begin(), header.end(), name) - header.begin()); };
    const size_t id = column("id"), length = column("length"), width = column("width"), uom = column("uom");
    set<pair<string, string>> footprints;
    while (getline(productFile, line)) {
        REQUIRE(line.find('"') == string::npos);
        const vector<string> cells = split(line);
        if (cells.size() <= max({id, length, width, uom})) continue;
        if (cells[uom] == "PAL" && demanded.count(cells[id]) == 1) footprints.emplace(cells[length], cells[width]);
    }
    return footprints;
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-41-01: the paper fixture gives exactly 12 legal rows") {
    const RowList list = enumerate(m6Fixtures::paperItems());
    CHECK(list.complete);
    CHECK(list.stop == RowStop::None);
    CHECK(list.kind == CatalogueKind::Full);
    const vector<pair<vector<int64_t>, pair<int64_t, int64_t>>> expected = {
        {{38}, {38, 53}},     {{38, 38}, {76, 53}}, {{38, 39}, {77, 53}}, {{38, 48}, {86, 53}},
        {{38, 53}, {91, 53}}, {{39}, {39, 48}},     {{39, 39}, {78, 48}}, {{39, 48}, {87, 48}},
        {{39, 53}, {92, 48}}, {{48}, {48, 39}},     {{48, 48}, {96, 39}}, {{53}, {53, 38}},
    };
    REQUIRE(list.rows.size() == expected.size());
    for (size_t index = 0; index < expected.size(); ++index) {
        CAPTURE(index);
        CHECK(acrossInches(list, list.rows[index]) == expected[index].first);
        CHECK(list.rows[index].widthUsed.count() == expected[index].second.first * 100);
        CHECK(list.rows[index].depth.count() == expected[index].second.second * 100);
    }
}

TEST_CASE("UT-41-02: 48 + 53 and 53 + 53 are not legal rows") {
    const RowList list = enumerate(m6Fixtures::paperItems());
    for (const Row& row : list.rows) {
        const vector<int64_t> widths = acrossInches(list, row);
        CHECK(widths != vector<int64_t>{48, 53});
        CHECK(widths != vector<int64_t>{53, 53});
    }
}

TEST_CASE("UT-41-03: no row holds three items") {
    for (const Row& row : enumerate(m6Fixtures::paperItems()).rows) CHECK(row.itemIndices.size() <= 2);
}

TEST_CASE("UT-41-04: no paper row is exactly 100.00 in, so the count does not rest on limit equality") {
    for (const Row& row : enumerate(m6Fixtures::paperItems()).rows) CHECK(row.widthUsed.count() != 10000);
}

TEST_CASE("UT-41-05: the 12 rows have 12 distinct identities") {
    const vector<m6Oracles::RowIdentity> rows = identities(enumerate(m6Fixtures::paperItems()));
    CHECK(set<m6Oracles::RowIdentity>(rows.begin(), rows.end()).size() == 12);
}

TEST_CASE("UT-41-06: the paper fixture in reverse gives the same rows in the same order") {
    vector<OrientedItem> reversed = m6Fixtures::paperItems();
    reverse(reversed.begin(), reversed.end());
    CHECK(identities(enumerate(reversed)) == identities(enumerate(m6Fixtures::paperItems())));
}

TEST_CASE("UT-41-07: every paper row is within 100.00 in, and a brute force finds the same 12") {
    const RowList list = enumerate(m6Fixtures::paperItems());
    const vector<m6Oracles::PlainItem> items = plain(list.items);
    for (const Row& row : list.rows) {
        CHECK(m6Oracles::widthOf(items, row.itemIndices) <= 10000);
        CHECK(m6Oracles::widthOf(items, row.itemIndices) == row.widthUsed.count());
    }
    vector<m6Oracles::RowIdentity> produced = identities(list);
    sort(produced.begin(), produced.end());
    CHECK(produced == m6Oracles::bruteForceRows(plain(m6Fixtures::paperItems()), 10000, 1000));
}

TEST_CASE("UT-41-08: an item wider than the floor is in no row") {
    vector<OrientedItem> items = m6Fixtures::paperItems();
    items.push_back(oriented("WIDE", 0, 10100, 4000));
    const RowList list = enumerate(items);
    CHECK(list.rows.size() == 12);
    for (const Row& row : list.rows) {
        for (const size_t index : row.itemIndices) CHECK(list.items[index].itemId != "WIDE");
    }
}

TEST_CASE("UT-41-09: when every item is too wide there are no rows, and the list is complete") {
    const RowList list = enumerate({oriented("WIDE", 0, 10100, 4000), oriented("WIDER", 0, 20000, 4000)});
    CHECK(list.rows.empty());
    CHECK(list.complete);
}

TEST_CASE("UT-41-10: one item per row gives one row per oriented item") {
    const RowList list = enumerate(m6Fixtures::paperItems(), m6Fixtures::paperUsableWidth, RowConvention{"CONV-A", 1});
    CHECK(list.rows.size() == 4);
    CHECK(list.complete);
}

TEST_CASE("UT-41-11: a budget of 5 rows gives 5 rows and says the list is not complete") {
    const RowList list = enumerate(m6Fixtures::paperItems(), m6Fixtures::paperUsableWidth, {}, 5);
    CHECK(list.rows.size() == 5);
    CHECK_FALSE(list.complete);
    CHECK(list.stop == RowStop::RowBudget);
}

TEST_CASE("UT-41-11: the mixed-orientation fixture gives deterministic prefixes at budgets 5 and 15 and completes at 17") {
    // R01 (synthetic): width 75.00; A fixed 20 across x 35 along; B, a distinct key, 20 x 35 either way.
    const vector<OrientedItem> items = {oriented("A", 0, 2000, 3500), oriented("B", 0, 2000, 3500), oriented("B", 1, 3500, 2000)};
    vector<OrientedItem> reversed = items;
    reverse(reversed.begin(), reversed.end());
    const RowList full = enumerate(items, Hundredths(7500), {}, 17);
    CHECK(full.complete);
    REQUIRE(full.rows.size() == 16);
    vector<m6Oracles::RowIdentity> produced = identities(full);
    sort(produced.begin(), produced.end());
    CHECK(produced == m6Oracles::bruteForceRows(plain(items), 7500, 1000));
    size_t byB35[3] = {0, 0, 0};
    for (const m6Oracles::RowIdentity& row : produced) byB35[count(row.begin(), row.end(), make_pair(string("B"), 1))]++;
    CHECK(byB35[0] == 9);
    CHECK(byB35[1] == 6);
    CHECK(byB35[2] == 1);
    CHECK(identities(enumerate(reversed, Hundredths(7500), {}, 17)) == identities(full));
    const vector<m6Oracles::RowIdentity> fullOrder = identities(full);
    for (const long long budget : {5LL, 15LL}) {
        CAPTURE(budget);
        const RowList prefix = enumerate(items, Hundredths(7500), {}, budget);
        CHECK_FALSE(prefix.complete);
        CHECK(prefix.stop == RowStop::RowBudget);
        const vector<m6Oracles::RowIdentity> expected(fullOrder.begin(), fullOrder.begin() + budget);
        CHECK(identities(prefix) == expected);
    }
}

TEST_CASE("UT-41-22: completion at a budget equal to the row count" * doctest::skip() *
          doctest::description("SKIP: blocked by engineering - budget completion semantics not agreed")) {
    FAIL("blocked by engineering - budget completion semantics not agreed");
}

TEST_CASE("UT-41-22 PROPOSED rule: one row of lookahead decides completion at the exact budget" * doctest::skip() *
          doctest::description("SKIP: blocked by engineering - budget completion semantics not agreed; kept to run once the rule is agreed")) {
    const RowList exact = enumerate(m6Fixtures::paperItems(), m6Fixtures::paperUsableWidth, {}, 12);
    CHECK(exact.rows.size() == 12);
    CHECK(exact.complete);
    CHECK(exact.stop == RowStop::None);
    const RowList short1 = enumerate(m6Fixtures::paperItems(), m6Fixtures::paperUsableWidth, {}, 11);
    CHECK(short1.rows.size() == 11);
    CHECK_FALSE(short1.complete);
    const RowList starved = enumerate(m6Fixtures::paperItems(), m6Fixtures::paperUsableWidth, {}, 1);
    CHECK(starved.rows.size() == 1);
    CHECK_FALSE(starved.complete);
    CHECK(starved.stop == RowStop::RowBudget);
    const RowList none = enumerate(m6Fixtures::paperItems(), m6Fixtures::paperUsableWidth, {}, 0);
    CHECK(none.rows.empty());
    CHECK_FALSE(none.complete);
}

TEST_CASE("UT-41-12: two keys of the same 48 x 39 size count 14 rows; one merged key counts 5") {
    const RowList twoKeys = enumerate({oriented("A", 0, 3900, 4800), oriented("A", 1, 4800, 3900), oriented("B", 0, 3900, 4800),
                                       oriented("B", 1, 4800, 3900)});
    CHECK(twoKeys.rows.size() == 14);
    const RowList merged = enumerate({oriented("A", 0, 3900, 4800), oriented("A", 1, 4800, 3900)});
    CHECK(merged.rows.size() == 5);
}

TEST_CASE("UT-41-13: the row {39, 53} is 48 in deep") {
    const RowList list = enumerate(m6Fixtures::paperItems());
    const auto row = find_if(list.rows.begin(), list.rows.end(),
                             [&](const Row& candidate) { return acrossInches(list, candidate) == vector<int64_t>{39, 53}; });
    REQUIRE(row != list.rows.end());
    CHECK(row->depth.count() == 4800);
}

TEST_CASE("UT-41-14: the generator produces rows on demand from 200 footprints within its budget") {
    vector<OrientedItem> items;
    for (int index = 0; index < 200; ++index) {
        items.push_back(oriented("S" + to_string(index), 0, 1000 + 37 * index, 4000 + index));
    }
    Parsed<RowGenerator> generator =
        RowGenerator::create(items, m6Fixtures::paperUsableWidth, RowConvention{}, RowBudget{1000});
    REQUIRE(generator.ok());
    long long produced = 0;
    while (const optional<Row> row = generator.value->next()) {
        CHECK(row->widthUsed.count() <= 10000);
        ++produced;
    }
    CHECK(produced == 1000);
    CHECK_FALSE(generator.value->complete());
    CHECK(generator.value->stop() == RowStop::RowBudget);
}

TEST_CASE("UT-41-17: 50.00 in fits twice on exactly 100.00 in and not on 99.99 in, nor 50.01 in on 100.00 in") {
    const vector<OrientedItem> fifty = {oriented("F", 0, 4000, 5000), oriented("F", 1, 5000, 4000)};
    const RowList exact = enumerate(fifty, Hundredths(10000));
    CHECK(exact.rows.size() == 5);
    CHECK(any_of(exact.rows.begin(), exact.rows.end(), [](const Row& row) { return row.widthUsed.count() == 10000; }));
    CHECK(enumerate(fifty, Hundredths(9999)).rows.size() == 4);
    const RowList wider = enumerate({oriented("G", 0, 4000, 5001), oriented("G", 1, 5001, 4000)}, Hundredths(10000));
    CHECK(wider.rows.size() == 4);
    CHECK(any_of(wider.rows.begin(), wider.rows.end(), [](const Row& row) { return row.widthUsed.count() == 9001; }));
}

TEST_CASE("UT-41-18: a 40 x 40 square gives 2 rows, a 40 x 40.01 near square 5 (proposal, needs agreement)") {
    const vector<OrientedItem> square = orientedItems(EffectiveFootprint{"SQ", {Hundredths(4000), Hundredths(4000)}, true});
    CHECK(enumerate(square, Hundredths(10000)).rows.size() == 2);
    const vector<OrientedItem> near = orientedItems(EffectiveFootprint{"NS", {Hundredths(4001), Hundredths(4000)}, true});
    CHECK(enumerate(near, Hundredths(10000)).rows.size() == 5);
}

TEST_CASE("UT-41-19: a fixed 40 across x 48 along type gives {40} and {40,40}, never 48 across") {
    const RowList list = enumerate({oriented("FX", 0, 4000, 4800)}, Hundredths(10000));
    REQUIRE(list.rows.size() == 2);
    for (const Row& row : list.rows) {
        CHECK(row.depth.count() == 4800);
        for (const size_t index : row.itemIndices) CHECK(list.items[index].across.count() == 4000);
    }
}

TEST_CASE("UT-41-20: fixed widths 20 and 30 on 100 give 13 rows, repetition making no permutations") {
    const vector<OrientedItem> items = {oriented("T20", 0, 2000, 1000), oriented("T30", 0, 3000, 1000)};
    const RowList list = enumerate(items, Hundredths(10000));
    CHECK(list.rows.size() == 13);
    vector<m6Oracles::RowIdentity> produced = identities(list);
    sort(produced.begin(), produced.end());
    CHECK(produced == m6Oracles::bruteForceRows(plain(items), 10000, 1000));
    const auto hasRow = [&](size_t twenties, size_t thirties) {
        return any_of(produced.begin(), produced.end(), [&](const m6Oracles::RowIdentity& row) {
            return static_cast<size_t>(count(row.begin(), row.end(), make_pair(string("T20"), 0))) == twenties &&
                   static_cast<size_t>(count(row.begin(), row.end(), make_pair(string("T30"), 0))) == thirties;
        });
    };
    CHECK(hasRow(5, 0));
    CHECK(hasRow(2, 2));
    CHECK(hasRow(0, 3));
}

TEST_CASE("UT-41-21: an item 2^62 wide on an INT64_MAX floor makes one row and no overflow") {
    const RowList list = enumerate({oriented("HUGE", 0, int64_t{1} << 62, 100)}, Hundredths(numeric_limits<int64_t>::max()), {}, 10);
    REQUIRE(list.rows.size() == 1);
    CHECK(list.rows[0].itemIndices.size() == 1);
    CHECK(list.complete);
    CHECK(parseInches("92233720368547758.07", RoundingRule::RejectExtraPrecision).ok());
    CHECK_FALSE(parseInches("92233720368547758.08", RoundingRule::RejectExtraPrecision).ok());
}

TEST_CASE("UT-41-23: a malformed dimension is refused, naming the item and field, wherever it sits") {
    const OrientedItem valid = oriented("OK", 0, 4000, 4800);
    struct Malformed {
        OrientedItem item;
        const char* field;
    };
    for (const Malformed& bad : {Malformed{oriented("Z", 0, 0, 4800), "across"}, Malformed{oriented("N", 0, -1, 4800), "across"},
                                 Malformed{oriented("D", 0, 4000, 0), "along"}}) {
        for (const bool first : {true, false}) {
            vector<OrientedItem> items = first ? vector<OrientedItem>{bad.item, valid} : vector<OrientedItem>{valid, bad.item};
            const Parsed<RowList> rows = enumerateAllLegalRows(items, Hundredths(10000), RowConvention{}, RowBudget{100});
            CAPTURE(bad.item.itemId);
            REQUIRE_FALSE(rows.ok());
            CHECK(rows.error->field == bad.field);
            CHECK(rows.error->text == bad.item.itemId);
        }
    }
    const RowList control = enumerate({valid}, Hundredths(10000), {}, 100);
    REQUIRE(control.rows.size() == 2);
    CHECK(control.rows[1].widthUsed.count() == 8000);
}

TEST_CASE("UT-41-24: a 0.01 in item on an INT64_MAX floor yields the 4- and 5-row prefixes lazily") {
    for (const long long budget : {4LL, 5LL}) {
        const RowList list = enumerate({oriented("TINY", 0, 1, 100)}, Hundredths(numeric_limits<int64_t>::max()), {}, budget);
        CAPTURE(budget);
        REQUIRE(list.rows.size() == static_cast<size_t>(budget));
        for (size_t index = 0; index < list.rows.size(); ++index) CHECK(list.rows[index].itemIndices.size() == index + 1);
        CHECK_FALSE(list.complete);
        CHECK(list.stop == RowStop::RowBudget);
    }
}

TEST_CASE("UT-41-15: the 11 August footprints (CONSTRUCTED) give 328 rows on 100.00 in and 244 on 92.52 in") {
    // Not the historical 331: that input was never recovered. This list is rebuilt from the
    // August demand and counted by an independent knapsack as well as the enumerator.
    const optional<set<pair<string, string>>> footprints = augustFootprints();
    if (!footprints) {
        customerData::reportMissing("UT-41-15 needs tests/importer/august/inputs (Aug6 demand, shared product master)");
        return;
    }
    REQUIRE(footprints->size() == 11);
    string canonical;
    for (const auto& [length, width] : *footprints) canonical += (canonical.empty() ? "" : ";") + length + "x" + width;
    CHECK(sha256Hex(canonical) == "3875febdd94b56baba42bfb46067daf5e4381cbc48836a29f4627b1c83118782");
    vector<OrientedItem> items;
    vector<long long> acrossWidths;
    for (const auto& [lengthText, widthText] : *footprints) {
        const string itemId = "AUG-" + to_string(items.size());
        const int64_t length = ceilHundredths(lengthText), width = ceilHundredths(widthText);
        items.push_back(oriented(itemId, 0, width, length));
        acrossWidths.push_back(width);
        if (length == width) continue;
        items.push_back(oriented(itemId, 1, length, width));
        acrossWidths.push_back(length);
    }
    REQUIRE(items.size() == 22);
    for (const pair<int64_t, size_t>& widthAndCount : {pair<int64_t, size_t>{10000, 328}, pair<int64_t, size_t>{9252, 244}}) {
        const int64_t floorWidth = widthAndCount.first;
        const size_t expected = widthAndCount.second;
        CAPTURE(floorWidth);
        const RowList list = enumerate(items, Hundredths(floorWidth));
        CHECK(list.complete);
        CHECK(list.rows.size() == expected);
        CHECK(m6Oracles::countRowsWithin(acrossWidths, floorWidth) == static_cast<long long>(expected));
    }
}

TEST_CASE("UT-41-16: the TLD footprint of a product shaped like 105553001 gives 5 rows on 100.00 in, 4 on 92.52 in") {
    // 48 x 40 in, the TLD Pallet_Footprint in the November master; synthetic, as in UT-30-11.
    const vector<OrientedItem> tld = {oriented("TLD", 0, 4000, 4800), oriented("TLD", 1, 4800, 4000)};
    const RowList wide = enumerate(tld, Hundredths(10000));
    CHECK(wide.rows.size() == 5);
    CHECK(m6Oracles::countRowsWithin({4000, 4800}, 10000) == 5);
    vector<m6Oracles::RowIdentity> produced = identities(wide);
    sort(produced.begin(), produced.end());
    CHECK(produced == m6Oracles::bruteForceRows(plain(tld), 10000, 1000));
    CHECK(enumerate(tld, m6Fixtures::con21Width).rows.size() == 4);
    CHECK(m6Oracles::countRowsWithin({4000, 4800}, 9252) == 4);
}

TEST_CASE("m6RowEnumerator: random item sets match the brute force, and complete is exact") {
    mt19937 random(20261129);
    for (int trial = 0; trial < 300; ++trial) {
        vector<OrientedItem> items;
        const int itemCount = 1 + static_cast<int>(random() % 5);
        for (int index = 0; index < itemCount; ++index) {
            items.push_back(oriented("R" + to_string(index), static_cast<int>(random() % 2),
                                     1500 + static_cast<int64_t>(random() % 6000), 3000 + static_cast<int64_t>(random() % 3000)));
        }
        const int64_t width = 6000 + static_cast<int64_t>(random() % 6000);
        const int maxItems = 1 + static_cast<int>(random() % 4);
        const RowList list = enumerate(items, Hundredths(width), RowConvention{"CONV-A", maxItems});
        vector<m6Oracles::RowIdentity> produced = identities(list);
        sort(produced.begin(), produced.end());
        const vector<m6Oracles::RowIdentity> expected = m6Oracles::bruteForceRows(plain(items), width, maxItems);
        CAPTURE(trial);
        REQUIRE(produced == expected);
        CHECK(list.complete);
        if (expected.empty()) continue;
        const long long count = static_cast<long long>(expected.size());
        CHECK(enumerate(items, Hundredths(width), RowConvention{"CONV-A", maxItems}, count).complete);
        CHECK_FALSE(enumerate(items, Hundredths(width), RowConvention{"CONV-A", maxItems}, count - 1).complete);
    }
}

TEST_CASE("m6RowEnumerator: a row that sums exactly to the width is legal") {
    const RowList list = enumerate({oriented("HALF", 0, 5000, 4000)});
    REQUIRE(list.rows.size() == 2);
    CHECK(list.rows[1].widthUsed.count() == 10000);
}

TEST_CASE("m6RowEnumerator: widths that would overflow int64 are refused as not fitting") {
    const int64_t huge = numeric_limits<int64_t>::max() - 10;
    const RowList list = enumerate({oriented("HUGE", 0, huge, 4000)}, Hundredths(numeric_limits<int64_t>::max()));
    CHECK(list.rows.size() == 1);
    CHECK(list.complete);
}

TEST_CASE("m6RowEnumerator: invalid inputs are refused, naming the field") {
    const auto refusedField = [](vector<OrientedItem> items, Hundredths width, RowConvention convention, long long maxRows) {
        const Parsed<RowList> rows = enumerateAllLegalRows(std::move(items), width, convention, RowBudget{maxRows});
        REQUIRE_FALSE(rows.ok());
        return rows.error->field;
    };
    CHECK(refusedField(m6Fixtures::paperItems(), Hundredths(0), {}, 10) == "usableWidth");
    CHECK(refusedField(m6Fixtures::paperItems(), Hundredths(-100), {}, 10) == "usableWidth");
    CHECK(refusedField({oriented("ZERO", 0, 0, 4000)}, Hundredths(10000), {}, 10) == "across");
    CHECK(refusedField({oriented("NEG", 0, 4000, -1)}, Hundredths(10000), {}, 10) == "along");
    CHECK(refusedField(m6Fixtures::paperItems(), Hundredths(10000), {}, -1) == "maxRows");
    CHECK(refusedField(m6Fixtures::paperItems(), Hundredths(10000), RowConvention{"CONV-A", 0}, 10) == "maxItemsPerRow");
    CHECK(refusedField(m6Fixtures::paperItems(), Hundredths(10000), RowConvention{"CONV-B", nullopt}, 10) == "convention");
}

}  // TEST_SUITE
