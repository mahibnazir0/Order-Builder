#pragma once
// ============================================================================
// m6RowOptimizer.hpp - MOD-42: the optimized row list and its certificates (GEO-03, spec 7.3).
//
// A pruning rule may be used only for an objective it is declared sound for. Every removed row
// names the kept row that dominates it. The optimized list is never the full catalogue: its rows
// are templates, and only assigned slots become a loaded row.
// ============================================================================

#include "m6RowEnumerator.hpp"
#include "m6Units.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace ob::m6 {

enum class RowObjective { MinimumTotalDepth, ExactSetRowFeasibility, LateralBalance };

struct PruningRule {
    std::string name;
    std::vector<RowObjective> soundFor;
};

// D1 (row-model dominance): r is removed when a row r' has a class-count vector >= r's in every
// class (class = itemId), depth <= r's, and is strictly better in one of them. Sound for minimum
// total depth and exact-set row-model feasibility: swapping r for r' never lengthens a plan and
// covers the same units with surplus slots left empty. Declared sound for nothing else.
PruningRule ruleD1();

struct RemovedRow {
    std::size_t fullRowIndex;
    std::size_t dominatingFullRowIndex;  // a kept row
    std::string rule;
};

struct OptimizedRowList {
    RowList templates;                        // kind Optimized
    std::vector<std::size_t> keptFullIndices;  // templates.rows[k] is full.rows[keptFullIndices[k]]
    std::vector<RemovedRow> removed;
    std::string rule;
    RowObjective objective;
};

// Refuses a rule with no declared objective, an objective the rule is not sound for, an input that
// is not a complete Full list, and an unknown rule name.
Parsed<OptimizedRowList> optimizeRows(const RowList& full, const PruningRule& rule, RowObjective objective);

// The row count of the full catalogue. Refuses an optimized or incomplete list, so neither can be
// reported as the full count.
Parsed<std::size_t> fullCatalogueCount(const RowList& rows);

struct SlotAssignment {
    std::size_t slot;  // position in the template row
    std::string unitId;
    std::string itemId;
    int orientation;
};

struct LoadedRow {
    std::vector<std::string> unitIds;  // in slot order, assigned slots only
    std::size_t fullRowIndex;          // the full-list row it equals
    Hundredths widthUsed;
    Hundredths depth;
};

// Refuses a slot outside the template, a slot or unit used twice, a unit whose item or
// orientation differs from its slot, and an empty assignment.
Parsed<LoadedRow> loadTemplate(const OptimizedRowList& optimized, std::size_t templateIndex,
                               const std::vector<SlotAssignment>& assignments, const RowList& full);

}  // namespace ob::m6
