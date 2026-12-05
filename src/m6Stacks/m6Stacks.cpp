#include "m6Stacks.hpp"

#include "m6Boundary.hpp"

#include <limits>

using namespace std;

namespace ob::m6 {

StackCheck checkStack(const vector<StackUnit>& bottomFirst, const StackRules& rules) {
    StackCheck check{true, StackRefusal::None, Hundredths(0), Hundredths(0), Hundredths(0), true};
    const auto refuse = [&](StackRefusal refusal) {
        check.admissible = false;
        check.refusal = refusal;
        return check;
    };
    for (const StackUnit& unit : bottomFirst) {
        check.height = checkedSum(check.height, unit.unit.height).value_or(Hundredths(numeric_limits<int64_t>::max()));
        check.gross = checkedSum(check.gross, unit.unit.gross).value_or(Hundredths(numeric_limits<int64_t>::max()));
        check.tare = checkedSum(check.tare, unit.unit.tare).value_or(Hundredths(numeric_limits<int64_t>::max()));
        if (unit.needsRotationInStack && !unit.rotationAllowed) return refuse(StackRefusal::OrientationNotAllowed);
    }
    for (size_t lower = 0; lower < bottomFirst.size(); ++lower) {
        for (size_t upper = lower + 1; upper < bottomFirst.size(); ++upper) {
            const auto pair = make_pair(bottomFirst[lower].segregationKey, bottomFirst[upper].segregationKey);
            if (rules.doNotMix.count(pair) > 0 || rules.doNotMix.count({pair.second, pair.first}) > 0) {
                return refuse(StackRefusal::DoNotMix);
            }
        }
    }
    check.m2WouldAccept = fitsWithin(check.height, rules.insideHeight);
    if (!check.m2WouldAccept) return refuse(StackRefusal::AboveHeight);
    if (bottomFirst.size() > 1 && !rules.allowExactInsideHeight && !strictlyBelow(check.height, rules.insideHeight)) {
        return refuse(StackRefusal::HeightAtLimit);
    }

    // Each unit carries its own upper layers plus every unit above it; the M2 rule per pair.
    for (size_t lower = 0; lower + 1 < bottomFirst.size(); ++lower) {
        const StackUnit& base = bottomFirst[lower];
        optional<Hundredths> above = base.ownWeightAbove;
        for (size_t upper = lower + 1; upper < bottomFirst.size() && above; ++upper) above = checkedSum(*above, bottomFirst[upper].unit.gross);
        // The unit load's own limit, when the master gives one, counts only the units above it.
        if (base.maxWeightAbove) {
            optional<Hundredths> load = Hundredths(0);
            for (size_t upper = lower + 1; upper < bottomFirst.size() && load; ++upper) load = checkedSum(*load, bottomFirst[upper].unit.gross);
            if (!load || !fitsWithin(*load, *base.maxWeightAbove)) return refuse(StackRefusal::UnitLimitExceeded);
        }
        if (base.cri == 0) {
            if (!rules.blankCriIsStackable) return refuse(StackRefusal::BlankCri);
            continue;
        }
        if (base.cri < 0 || static_cast<size_t>(base.cri) >= rules.criSafeLimit.size() || !above ||
            !fitsWithin(*above, rules.criSafeLimit[static_cast<size_t>(base.cri)])) {
            return refuse(StackRefusal::CriExceeded);
        }
    }
    return check;
}

RebuildResult rebuildStacks(const vector<vector<StackUnit>>& proposed, const StackRules& rules, size_t freePositions,
                            const string& laneId, CalendarDate date) {
    RebuildResult result;
    for (const vector<StackUnit>& stack : proposed) {
        const StackCheck check = checkStack(stack, rules);
        if (check.admissible) {
            result.positions.push_back(stack);
            continue;
        }
        vector<string> sourceRows;
        vector<string> unitIds;
        for (const StackUnit& unit : stack) {
            unitIds.push_back(unit.unit.huId);
            for (const Constituent& part : unit.unit.constituents) sourceRows.push_back(part.sourceRowId);
        }
        if (check.refusal == StackRefusal::HeightAtLimit) {
            result.m2Differences.push_back("stack of " + to_string(stack.size()) + " at " + to_string(check.height.count()) +
                                           " hundredths: M2 accepts equality with the inside height, M6 requires strictly below");
            // Room for one position per unit beyond the one the stack already used.
            if (freePositions + 1 >= stack.size()) {
                freePositions -= stack.size() - 1;
                for (const StackUnit& unit : stack) result.positions.push_back({unit});
                continue;
            }
            result.messages.push_back(Message{MessageCode::E_HEIGHT_AT_LIMIT_UNRESOLVED, laneId, date, sourceRows,
                                              {{"height_hundredths_in", to_string(check.height.count())},
                                               {"inside_height_hundredths_in", to_string(rules.insideHeight.count())}}});
        }
        result.notHeld.insert(result.notHeld.end(), unitIds.begin(), unitIds.end());
    }
    return result;
}

}  // namespace ob::m6
