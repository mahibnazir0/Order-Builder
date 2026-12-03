// MOD-42 m6RowOptimizer: D1 on UFX-PAPER, its certificates, soundness and templates.
#include "doctest.h"
#include "m6Fixtures.hpp"
#include "m6Oracles.hpp"
#include "m6RowOptimizer.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

RowList paperFull() {
    const Parsed<RowList> rows =
        enumerateAllLegalRows(m6Fixtures::paperItems(), m6Fixtures::paperUsableWidth, RowConvention{}, RowBudget{1000});
    REQUIRE(rows.ok());
    return *rows.value;
}

OptimizedRowList paperD1() {
    const Parsed<OptimizedRowList> optimized = optimizeRows(paperFull(), ruleD1(), RowObjective::MinimumTotalDepth);
    REQUIRE(optimized.ok());
    return *optimized.value;
}

vector<int64_t> acrossInches(const RowList& list, const Row& row) {
    vector<int64_t> widths;
    for (const size_t index : row.itemIndices) widths.push_back(list.items[index].across.count() / 100);
    return widths;
}

// Counts per paper footprint (P48x39, P53x38), recounted from the oriented items' ids.
m6Oracles::PlainRow plainRow(const RowList& list, const Row& row) {
    m6Oracles::PlainRow plain{{0, 0}, row.depth.count()};
    for (const size_t index : row.itemIndices) ++plain.counts[list.items[index].itemId == "P48x39" ? 0 : 1];
    return plain;
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-42-01: D1 keeps 5 paper rows and removes 7") {
    const OptimizedRowList optimized = paperD1();
    vector<vector<int64_t>> kept;
    for (const Row& row : optimized.templates.rows) kept.push_back(acrossInches(optimized.templates, row));
    CHECK(kept == vector<vector<int64_t>>{{38, 38}, {38, 53}, {39, 53}, {48, 48}, {53}});
    CHECK(optimized.removed.size() == 7);
}

TEST_CASE("UT-42-02: every removed row names a kept row that dominates it") {
    const OptimizedRowList optimized = paperD1();
    for (const RemovedRow& removed : optimized.removed) {
        CHECK(removed.rule == "D1");
        CHECK(find(optimized.keptFullIndices.begin(), optimized.keptFullIndices.end(), removed.dominatingFullRowIndex) !=
              optimized.keptFullIndices.end());
    }
}

TEST_CASE("UT-42-03: every certificate is true when checked independently") {
    const RowList full = paperFull();
    for (const RemovedRow& removed : paperD1().removed) {
        const m6Oracles::PlainRow worse = plainRow(full, full.rows[removed.fullRowIndex]);
        const m6Oracles::PlainRow better = plainRow(full, full.rows[removed.dominatingFullRowIndex]);
        CAPTURE(removed.fullRowIndex);
        CHECK(better.counts[0] >= worse.counts[0]);
        CHECK(better.counts[1] >= worse.counts[1]);
        CHECK(better.depth <= worse.depth);
        CHECK((better.counts != worse.counts || better.depth < worse.depth));
    }
}

TEST_CASE("UT-42-04: the optimized list is labelled optimized and never counted as the full list") {
    const OptimizedRowList optimized = paperD1();
    CHECK(optimized.templates.kind == CatalogueKind::Optimized);
    CHECK(optimized.rule == "D1");
    CHECK_FALSE(fullCatalogueCount(optimized.templates).ok());
    CHECK(*fullCatalogueCount(paperFull()).value == 12);
}

TEST_CASE("UT-42-05: the full 12-row list is unchanged after optimizing") {
    const RowList full = paperFull();
    const RowList before = full;
    REQUIRE(optimizeRows(full, ruleD1(), RowObjective::MinimumTotalDepth).ok());
    REQUIRE(full.rows.size() == 12);
    for (size_t index = 0; index < full.rows.size(); ++index) CHECK(full.rows[index].itemIndices == before.rows[index].itemIndices);
}

TEST_CASE("UT-42-06: for every demand of 0-6 of each footprint, 5 templates reach the full list's minimum depth") {
    const vector<m6Oracles::PlainItem> items = [] {
        vector<m6Oracles::PlainItem> plain;
        for (const OrientedItem& item : m6Fixtures::paperItems()) {
            plain.push_back({item.itemId, item.orientation, item.across.count(), item.along.count()});
        }
        return plain;
    }();
    vector<m6Oracles::PlainRow> fullRows;
    for (const m6Oracles::RowIdentity& identity : m6Oracles::bruteForceRows(items, 10000, 1000)) {
        m6Oracles::PlainRow row{{0, 0}, 0};
        for (const auto& [itemId, orientation] : identity) {
            ++row.counts[itemId == "P48x39" ? 0 : 1];
            for (const m6Oracles::PlainItem& item : items) {
                if (item.itemId == itemId && item.orientation == orientation) row.depth = max(row.depth, item.along);
            }
        }
        fullRows.push_back(row);
    }
    REQUIRE(fullRows.size() == 12);
    const OptimizedRowList optimized = paperD1();
    vector<m6Oracles::PlainRow> templates;
    for (const Row& row : optimized.templates.rows) templates.push_back(plainRow(optimized.templates, row));
    // Templates may leave slots empty, so a template covers any demand up to its counts.
    vector<m6Oracles::PlainRow> templatesWithEmptySlots;
    for (const m6Oracles::PlainRow& row : templates) {
        for (long long first = 0; first <= row.counts[0]; ++first) {
            for (long long second = 0; second <= row.counts[1]; ++second) {
                if (first + second > 0) templatesWithEmptySlots.push_back({{first, second}, row.depth});
            }
        }
    }
    for (long long first = 0; first <= 6; ++first) {
        for (long long second = 0; second <= 6; ++second) {
            CAPTURE(first);
            CAPTURE(second);
            CHECK(m6Oracles::minimumRowDepth(templatesWithEmptySlots, {first, second}) ==
                  m6Oracles::minimumRowDepth(fullRows, {first, second}));
        }
    }
}

TEST_CASE("UT-42-07: one 48 x 39 unit on template {48, 48} loads as the full-list row {48}, depth 39") {
    const OptimizedRowList optimized = paperD1();
    const RowList full = paperFull();
    const Parsed<LoadedRow> loaded = loadTemplate(optimized, 3, {{0, "U1", "P48x39", 1}}, full);
    REQUIRE(loaded.ok());
    CHECK(loaded.value->depth.count() == 3900);
    CHECK(loaded.value->widthUsed.count() == 4800);
    CHECK(acrossInches(full, full.rows[loaded.value->fullRowIndex]) == vector<int64_t>{48});
}

TEST_CASE("UT-42-08: an empty slot is not part of the loaded row") {
    const Parsed<LoadedRow> loaded = loadTemplate(paperD1(), 3, {{1, "U1", "P48x39", 1}}, paperFull());
    REQUIRE(loaded.ok());
    CHECK(loaded.value->unitIds == vector<string>{"U1"});
}

TEST_CASE("UT-42-09: each unit is assigned once and each slot holds one unit") {
    const OptimizedRowList optimized = paperD1();
    const RowList full = paperFull();
    CHECK(loadTemplate(optimized, 3, {{0, "U1", "P48x39", 1}, {1, "U1", "P48x39", 1}}, full).error->reason ==
          string("unit used twice"));
    CHECK(loadTemplate(optimized, 3, {{0, "U1", "P48x39", 1}, {0, "U2", "P48x39", 1}}, full).error->reason ==
          string("slot used twice"));
    const Parsed<LoadedRow> both = loadTemplate(optimized, 3, {{0, "U1", "P48x39", 1}, {1, "U2", "P48x39", 1}}, full);
    REQUIRE(both.ok());
    CHECK(both.value->unitIds == vector<string>{"U1", "U2"});
}

TEST_CASE("UT-42-14: no M6 test asserts the observed 10-row list as a required row count") {
    // Scans the M6 test sources next to this file. The pattern is assembled so this guard does not
    // match itself.
    const filesystem::path folder = filesystem::path(__FILE__).parent_path();
    REQUIRE(filesystem::exists(folder / "testM6RowEnumerator.cpp"));
    const regex tenRows(string("rows") + R"(\.size\(\)\s*==\s*10u?\b)");
    size_t scanned = 0;
    for (const filesystem::directory_entry& entry : filesystem::directory_iterator(folder)) {
        if (entry.path().extension() != ".cpp") continue;
        ++scanned;
        ifstream file(entry.path());
        const string text((istreambuf_iterator<char>(file)), istreambuf_iterator<char>());
        CAPTURE(entry.path().filename().string());
        CHECK_FALSE(regex_search(text, tenRows));
    }
    CHECK(scanned >= 20);
}

TEST_CASE("UT-42-10: a unit whose footprint or orientation differs from the slot is refused") {
    const OptimizedRowList optimized = paperD1();
    const RowList full = paperFull();
    CHECK_FALSE(loadTemplate(optimized, 3, {{0, "U1", "P53x38", 1}}, full).ok());
    CHECK_FALSE(loadTemplate(optimized, 3, {{0, "U1", "P48x39", 0}}, full).ok());
    CHECK_FALSE(loadTemplate(optimized, 3, {{2, "U1", "P48x39", 1}}, full).ok());
    CHECK_FALSE(loadTemplate(optimized, 9, {{0, "U1", "P48x39", 1}}, full).ok());
    CHECK_FALSE(loadTemplate(optimized, 3, {}, full).ok());
}

TEST_CASE("UT-42-11: two rows with equal counts and equal depth are both kept") {
    const OptimizedRowList optimized = paperD1();
    CHECK(acrossInches(optimized.templates, optimized.templates.rows[0]) == vector<int64_t>{38, 38});
    CHECK(acrossInches(optimized.templates, optimized.templates.rows[1]) == vector<int64_t>{38, 53});
}

TEST_CASE("UT-42-12: a pruning rule with no declared objective is refused") {
    CHECK(optimizeRows(paperFull(), PruningRule{"D1", {}}, RowObjective::MinimumTotalDepth).error->reason ==
          string("no declared objective"));
}

TEST_CASE("UT-42-13: D1 is refused for an objective it is not declared sound for") {
    CHECK_FALSE(optimizeRows(paperFull(), ruleD1(), RowObjective::LateralBalance).ok());
    CHECK(optimizeRows(paperFull(), ruleD1(), RowObjective::ExactSetRowFeasibility).ok());
}

TEST_CASE("m6RowOptimizer: an incomplete or already-optimized list is refused") {
    const Parsed<RowList> partial =
        enumerateAllLegalRows(m6Fixtures::paperItems(), m6Fixtures::paperUsableWidth, RowConvention{}, RowBudget{5});
    CHECK_FALSE(optimizeRows(*partial.value, ruleD1(), RowObjective::MinimumTotalDepth).ok());
    CHECK_FALSE(fullCatalogueCount(*partial.value).ok());
    CHECK_FALSE(optimizeRows(paperD1().templates, ruleD1(), RowObjective::MinimumTotalDepth).ok());
    CHECK_FALSE(optimizeRows(paperFull(), PruningRule{"D9", {RowObjective::MinimumTotalDepth}}, RowObjective::MinimumTotalDepth).ok());
}

}  // TEST_SUITE
