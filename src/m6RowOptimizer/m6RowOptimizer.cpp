#include "m6RowOptimizer.hpp"

#include <algorithm>
#include <map>
#include <set>

using namespace std;

namespace ob::m6 {

namespace {

using ClassCounts = map<string, long long>;

ClassCounts countsOf(const RowList& list, const Row& row) {
    ClassCounts counts;
    for (const size_t index : row.itemIndices) ++counts[list.items[index].itemId];
    return counts;
}

long long countOf(const ClassCounts& counts, const string& itemId) {
    const auto found = counts.find(itemId);
    return found == counts.end() ? 0 : found->second;
}

// True when `better` dominates `worse` under D1.
bool dominates(const ClassCounts& better, Hundredths betterDepth, const ClassCounts& worse, Hundredths worseDepth) {
    if (betterDepth > worseDepth) return false;
    bool strictly = betterDepth < worseDepth;
    for (const auto& [itemId, count] : worse) {
        if (countOf(better, itemId) < count) return false;
    }
    for (const auto& [itemId, count] : better) {
        if (count > countOf(worse, itemId)) strictly = true;
    }
    return strictly;
}

vector<pair<string, int>> identityOf(const RowList& list, const vector<size_t>& indices) {
    vector<pair<string, int>> identity;
    for (const size_t index : indices) identity.emplace_back(list.items[index].itemId, list.items[index].orientation);
    sort(identity.begin(), identity.end());
    return identity;
}

}  // namespace

PruningRule ruleD1() { return PruningRule{"D1", {RowObjective::MinimumTotalDepth, RowObjective::ExactSetRowFeasibility}}; }

Parsed<OptimizedRowList> optimizeRows(const RowList& full, const PruningRule& rule, RowObjective objective) {
    if (rule.soundFor.empty()) return Parsed<OptimizedRowList>::failure("rule", rule.name, "no declared objective");
    if (find(rule.soundFor.begin(), rule.soundFor.end(), objective) == rule.soundFor.end()) {
        return Parsed<OptimizedRowList>::failure("objective", rule.name, "rule not declared sound for this objective");
    }
    if (rule.name != "D1") return Parsed<OptimizedRowList>::failure("rule", rule.name, "unknown pruning rule");
    if (full.kind != CatalogueKind::Full || !full.complete) {
        return Parsed<OptimizedRowList>::failure("rows", rule.name, "input is not a complete full list");
    }

    vector<ClassCounts> counts;
    counts.reserve(full.rows.size());
    for (const Row& row : full.rows) counts.push_back(countsOf(full, row));

    // D1 is a strict partial order (transitive, irreflexive), so every dominated row is dominated
    // by some undominated row: a certificate among the kept rows always exists.
    vector<bool> kept(full.rows.size(), true);
    for (size_t candidate = 0; candidate < full.rows.size(); ++candidate) {
        for (size_t other = 0; other < full.rows.size() && kept[candidate]; ++other) {
            if (other != candidate &&
                dominates(counts[other], full.rows[other].depth, counts[candidate], full.rows[candidate].depth)) {
                kept[candidate] = false;
            }
        }
    }

    OptimizedRowList result{RowList{full.items, {}, true, RowStop::None, CatalogueKind::Optimized}, {}, {}, rule.name, objective};
    for (size_t index = 0; index < full.rows.size(); ++index) {
        if (kept[index]) {
            result.templates.rows.push_back(full.rows[index]);
            result.keptFullIndices.push_back(index);
            continue;
        }
        for (size_t other = 0; other < full.rows.size(); ++other) {
            if (kept[other] && dominates(counts[other], full.rows[other].depth, counts[index], full.rows[index].depth)) {
                result.removed.push_back(RemovedRow{index, other, rule.name});
                break;
            }
        }
    }
    return Parsed<OptimizedRowList>::success(std::move(result));
}

Parsed<size_t> fullCatalogueCount(const RowList& rows) {
    if (rows.kind != CatalogueKind::Full) return Parsed<size_t>::failure("rows", "OPTIMIZED", "not the full catalogue");
    if (!rows.complete) return Parsed<size_t>::failure("rows", "incomplete", "enumeration stopped before the end");
    return Parsed<size_t>::success(rows.rows.size());
}

Parsed<LoadedRow> loadTemplate(const OptimizedRowList& optimized, size_t templateIndex,
                               const vector<SlotAssignment>& assignments, const RowList& full) {
    const auto refuse = [](const string& field, const string& text, const char* reason) {
        return Parsed<LoadedRow>::failure(field, text, reason);
    };
    if (templateIndex >= optimized.templates.rows.size()) return refuse("template", to_string(templateIndex), "no such template");
    if (assignments.empty()) return refuse("assignments", "", "no unit assigned");
    const Row& templateRow = optimized.templates.rows[templateIndex];

    vector<SlotAssignment> ordered = assignments;
    sort(ordered.begin(), ordered.end(), [](const SlotAssignment& left, const SlotAssignment& right) { return left.slot < right.slot; });
    set<string> usedUnits;
    vector<size_t> loadedIndices;
    LoadedRow loaded{{}, 0, Hundredths(0), Hundredths(0)};
    for (size_t position = 0; position < ordered.size(); ++position) {
        const SlotAssignment& assignment = ordered[position];
        if (assignment.slot >= templateRow.itemIndices.size()) return refuse("slot", to_string(assignment.slot), "outside the template");
        if (position > 0 && ordered[position - 1].slot == assignment.slot) return refuse("slot", to_string(assignment.slot), "slot used twice");
        if (!usedUnits.insert(assignment.unitId).second) return refuse("unitId", assignment.unitId, "unit used twice");
        const OrientedItem& slotItem = optimized.templates.items[templateRow.itemIndices[assignment.slot]];
        if (slotItem.itemId != assignment.itemId || slotItem.orientation != assignment.orientation) {
            return refuse("unitId", assignment.unitId, "item or orientation differs from the slot");
        }
        loaded.unitIds.push_back(assignment.unitId);
        loadedIndices.push_back(templateRow.itemIndices[assignment.slot]);
        // A sub-multiset of a legal template row, so the sum stays within the floor width.
        loaded.widthUsed = Hundredths(loaded.widthUsed.count() + slotItem.across.count());
        loaded.depth = max(loaded.depth, slotItem.along);
    }

    const vector<pair<string, int>> identity = identityOf(optimized.templates, loadedIndices);
    for (size_t index = 0; index < full.rows.size(); ++index) {
        if (identityOf(full, full.rows[index].itemIndices) == identity) {
            loaded.fullRowIndex = index;
            return Parsed<LoadedRow>::success(std::move(loaded));
        }
    }
    return refuse("assignments", "", "loaded row is not a full-list row");
}

}  // namespace ob::m6
