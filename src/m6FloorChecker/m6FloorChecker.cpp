#include "m6FloorChecker.hpp"

#include "m6Boundary.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <tuple>

using namespace std;

namespace ob::m6 {

namespace {

constexpr int64_t largestSearchAxis = 2000000;  // 20,000 in; beyond this stage 3 does not run

struct FootprintClass {
    Hundredths length;
    Hundredths width;
    bool rotationAllowed;
    vector<size_t> units;  // indices into the request, by unit ID
};

// Units with identical size and rotation permission are interchangeable for packing, so the row
// model and the templates treat them as one class. This is an internal search choice only: every
// unit keeps its own ID and footprint in the witness.
vector<FootprintClass> classesOf(const vector<FloorItem>& items) {
    map<tuple<int64_t, int64_t, bool>, size_t> classIndex;
    vector<FootprintClass> classes;
    vector<size_t> order(items.size());
    for (size_t index = 0; index < items.size(); ++index) order[index] = index;
    sort(order.begin(), order.end(), [&](size_t left, size_t right) { return items[left].unitId < items[right].unitId; });
    for (const size_t index : order) {
        const FloorItem& item = items[index];
        const auto key = make_tuple(item.length.count(), item.width.count(), item.rotationAllowed);
        auto [found, inserted] = classIndex.emplace(key, classes.size());
        if (inserted) classes.push_back(FootprintClass{item.length, item.width, item.rotationAllowed, {}});
        classes[found->second].units.push_back(index);
    }
    return classes;
}

Placement placementFor(const FloorItem& item, int64_t x, int64_t y, bool rotated) {
    return Placement{item.unitId, Hundredths(x), Hundredths(y), rotated ? item.width : item.length,
                     rotated ? item.length : item.width, rotated};
}

ValidatorRequest requestOf(const vector<FloorItem>& items, Hundredths floorLength, Hundredths floorWidth) {
    ValidatorRequest request{{}, floorLength, floorWidth};
    for (const FloorItem& item : items) request.items.push_back({item.unitId, item.length, item.width, item.rotationAllowed});
    return request;
}

bool safetyFired(const FloorConfig& config) { return config.safetyStop && config.safetyStop(); }

class Checker {
public:
    Checker(const vector<FloorItem>& items, Hundredths floorLength, Hundredths floorWidth, const FloorConfig& config)
        : items_(items), floorLength_(floorLength), floorWidth_(floorWidth), config_(config) {}

    FloorResult run() {
        if (config_.incumbent) result_.incumbent = config_.incumbent;
        for (const FloorItem& item : items_) {
            if (!item.geometryKnown) {
                result_.stopReason = "unit without geometry: " + item.unitId;
                return result_;
            }
        }
        if (!stage(FloorStage::NecessaryConditions, [&] { necessaryConditions(); }) &&
            !stage(FloorStage::RowModel, [&] { rowModel(); }) && !stage(FloorStage::BlockTemplates, [&] { blockTemplates(); })) {
            stage(FloorStage::GeneralSearch, [&] { generalSearch(); });
        }
        if (result_.verdict == FloorVerdict::Undecided && !result_.internalError) finishUndecided();
        return result_;
    }

private:
    // Runs one stage when enabled; true once the result is decided or must stop.
    template <class Body>
    bool stage(FloorStage which, Body body) {
        StageRecord& record = result_.stages[static_cast<size_t>(which)];
        if (!config_.stagesEnabled[static_cast<size_t>(which)]) {
            record.outcome = StageOutcome::Skipped;
            return false;
        }
        record.ran = true;
        current_ = &record;
        polledThisStage_ = false;
        body();
        return result_.verdict != FloorVerdict::Undecided || result_.internalError || safetyStopped_;
    }

    void decideNoFit(FloorStage which, string proof) {
        current_->completed = true;
        current_->outcome = StageOutcome::NoFitProven;
        result_.verdict = FloorVerdict::DoesNotFit;
        result_.decidedAt = which;
        result_.proof = std::move(proof);
        result_.complete = true;
    }

    // Fits only when the validator accepts the witness; a rejected witness is an internal error.
    void decideFits(FloorStage which, vector<Placement> witness, string proof) {
        if (config_.corruptWitnessForTest) config_.corruptWitnessForTest(witness);
        const WitnessVerdict verdict = validateWitness(requestOf(items_, floorLength_, floorWidth_), witness);
        current_->completed = true;
        if (!verdict.accepted) {
            current_->outcome = StageOutcome::NoResult;
            result_.internalError = true;
            result_.stopReason = "witness rejected by the layout validator";
            return;
        }
        current_->outcome = StageOutcome::FitsFound;
        result_.verdict = FloorVerdict::Fits;
        result_.decidedAt = which;
        result_.proof = std::move(proof);
        result_.witness = std::move(witness);
        result_.complete = true;
    }

    // Polled per work unit; true when the stage must stop.
    bool overBudget(long long budget) {
        if (++current_->workCount > budget) {
            current_->outcome = StageOutcome::BudgetStop;
            budgetStopped_ = true;
            return true;
        }
        // Polled on each stage's first budgeted unit and every 1,024 after, so even a small check
        // sees the stop.
        const bool poll = !polledThisStage_ || (current_->workCount & 1023) == 0;
        polledThisStage_ = true;
        if (poll && safetyFired(config_)) {
            current_->outcome = StageOutcome::SafetyStop;
            safetyStopped_ = true;
            return true;
        }
        return false;
    }

    void necessaryConditions() {
        for (const FloorItem& item : items_) {
            ++current_->workCount;
            const bool asGiven = fitsWithin(item.length, floorLength_) && fitsWithin(item.width, floorWidth_);
            const bool turned = item.rotationAllowed && fitsWithin(item.width, floorLength_) && fitsWithin(item.length, floorWidth_);
            if (!asGiven && !turned) {
                decideNoFit(FloorStage::NecessaryConditions, "fits in no allowed orientation: " + item.unitId);
                return;
            }
        }
        const optional<int64_t> floorArea = checkedMultiply(floorLength_.count(), floorWidth_.count());
        optional<int64_t> itemArea = int64_t{0};
        for (const FloorItem& item : items_) {
            const optional<int64_t> area = checkedMultiply(item.length.count(), item.width.count());
            itemArea = area && itemArea ? checkedAdd(*itemArea, *area) : nullopt;
        }
        // An item-area sum that overflows int64 exceeds any floor area that does not.
        if (floorArea && (!itemArea || *itemArea > *floorArea)) {
            decideNoFit(FloorStage::NecessaryConditions,
                        "area " + (itemArea ? to_string(*itemArea) : string("above int64")) + " > " + to_string(*floorArea));
            return;
        }
        current_->completed = true;
        current_->outcome = StageOutcome::NoResult;
    }

    // Exact minimum total depth to cover the remaining class counts with full-list rows.
    void rowModel() {
        if (config_.stage1Catalogue != CatalogueKind::Full) return;
        classes_ = classesOf(items_);
        vector<OrientedItem> oriented;
        for (size_t index = 0; index < classes_.size(); ++index) {
            const FootprintClass& itemClass = classes_[index];
            const string classId = to_string(index);
            oriented.push_back({classId, 0, itemClass.width, itemClass.length});
            if (itemClass.rotationAllowed && itemClass.length != itemClass.width) {
                oriented.push_back({classId, 1, itemClass.length, itemClass.width});
            }
        }
        const Parsed<RowList> rows = enumerateAllLegalRows(oriented, floorWidth_, RowConvention{},
                                                           RowBudget{config_.budget.rowSequences});
        if (!rows.ok()) return;
        catalogue_ = *rows.value;
        rowCounts_.clear();
        for (const Row& row : catalogue_.rows) {
            vector<long long> counts(classes_.size(), 0);
            for (const size_t index : row.itemIndices) ++counts[static_cast<size_t>(stoi(catalogue_.items[index].itemId))];
            rowCounts_.push_back(std::move(counts));
        }
        current_->workCount = static_cast<long long>(catalogue_.rows.size());

        vector<long long> demand;
        for (const FootprintClass& itemClass : classes_) demand.push_back(static_cast<long long>(itemClass.units.size()));
        const optional<int64_t> depth = minimumDepth(demand);
        if (stopped()) return;
        if (depth && *depth <= floorLength_.count()) {
            decideFits(FloorStage::RowModel, rowWitness(demand), "row model: total depth " + to_string(*depth));
            return;
        }
        current_->completed = catalogue_.complete;
        current_->outcome = catalogue_.complete ? StageOutcome::RowModelNoFit : StageOutcome::BudgetStop;
        if (!catalogue_.complete) budgetStopped_ = true;
        result_.rowModelNoFit = catalogue_.complete;
    }

    bool stopped() const {
        return current_->outcome == StageOutcome::BudgetStop || current_->outcome == StageOutcome::SafetyStop;
    }

    // Empty when no cover exists; memoised on the remaining counts.
    optional<int64_t> minimumDepth(const vector<long long>& remaining) {
        if (all_of(remaining.begin(), remaining.end(), [](long long count) { return count == 0; })) return int64_t{0};
        const auto memo = depthMemo_.find(remaining);
        if (memo != depthMemo_.end()) return memo->second.first;
        optional<int64_t> best;
        size_t bestRow = 0;
        for (size_t row = 0; row < catalogue_.rows.size(); ++row) {
            if (overBudget(config_.budget.rowSequences)) return nullopt;
            vector<long long> next = remaining;
            bool usable = true;
            for (size_t index = 0; index < next.size() && usable; ++index) {
                next[index] -= rowCounts_[row][index];
                usable = next[index] >= 0;
            }
            if (!usable) continue;
            const optional<int64_t> rest = minimumDepth(next);
            if (stopped()) return nullopt;
            if (!rest) continue;
            const int64_t total = *rest + catalogue_.rows[row].depth.count();
            if (!best || total < *best) {
                best = total;
                bestRow = row;
            }
        }
        depthMemo_[remaining] = {best, bestRow};
        return best;
    }

    // Rows stacked along x from 0; within a row, items side by side across y from 0.
    vector<Placement> rowWitness(vector<long long> remaining) {
        vector<size_t> nextUnit(classes_.size(), 0);
        vector<Placement> witness;
        int64_t x = 0;
        while (any_of(remaining.begin(), remaining.end(), [](long long count) { return count > 0; })) {
            const size_t row = depthMemo_.at(remaining).second;
            int64_t y = 0;
            for (const size_t index : catalogue_.rows[row].itemIndices) {
                const OrientedItem& slot = catalogue_.items[index];
                const size_t classIndex = static_cast<size_t>(stoi(slot.itemId));
                const FloorItem& item = items_[classes_[classIndex].units[nextUnit[classIndex]++]];
                witness.push_back(placementFor(item, x, y, slot.orientation == 1));
                y += slot.across.count();
            }
            for (size_t index = 0; index < remaining.size(); ++index) remaining[index] -= rowCounts_[row][index];
            x += catalogue_.rows[row].depth.count();
        }
        return witness;
    }

    // Templates apply when every unit has the same rectangular footprint and may turn.
    void blockTemplates() {
        if (classes_.empty()) classes_ = classesOf(items_);
        const bool oneTurnableClass = classes_.size() == 1 && classes_[0].rotationAllowed &&
                                      classes_[0].length != classes_[0].width;
        if (!oneTurnableClass) {
            current_->completed = true;
            current_->outcome = StageOutcome::NoResult;
            return;
        }
        const FootprintClass& itemClass = classes_[0];
        const int64_t shortSide = min(itemClass.length, itemClass.width).count();
        const int64_t longSide = max(itemClass.length, itemClass.width).count();
        if (tryPinwheel(itemClass, shortSide, longSide) || stopped() || result_.internalError) return;
        if (tryInterlock(itemClass, shortSide, longSide) || stopped() || result_.internalError) return;
        current_->completed = true;
        current_->outcome = StageOutcome::NoResult;
    }

    Placement placed(const FloorItem& item, int64_t x, int64_t y, int64_t xExtent) const {
        return placementFor(item, x, y, xExtent != item.length.count());
    }

    // Four units round a central hole, in a square of side long + short.
    bool tryPinwheel(const FootprintClass& itemClass, int64_t shortSide, int64_t longSide) {
        if (itemClass.units.size() != 4) return false;
        if (overBudget(config_.budget.templates)) return false;
        const auto side = checkedAdd(longSide, shortSide);
        if (!side || *side > floorLength_.count() || *side > floorWidth_.count()) return false;
        const array<array<int64_t, 3>, 4> layout = {{{0, 0, longSide},
                                                    {longSide, 0, shortSide},
                                                    {shortSide, longSide, longSide},
                                                    {0, shortSide, shortSide}}};
        vector<Placement> witness;
        for (size_t index = 0; index < 4; ++index) {
            witness.push_back(placed(items_[itemClass.units[index]], layout[index][0], layout[index][1], layout[index][2]));
        }
        decideFits(FloorStage::BlockTemplates, std::move(witness), "block template: pinwheel");
        return true;
    }

    // Lane A along y = 0: t thin units (short side along x), then fat units. Lane B against the far
    // wall: fat units until it has passed A's thin run, then thin units. Thin never faces thin
    // across, so the lanes need only short + long <= width.
    bool tryInterlock(const FootprintClass& itemClass, int64_t shortSide, int64_t longSide) {
        const int64_t length = floorLength_.count();
        const int64_t width = floorWidth_.count();
        if (shortSide > width - longSide) return false;
        const size_t wanted = itemClass.units.size();
        for (int64_t thinA = 0; thinA * shortSide <= length; ++thinA) {
            if (overBudget(config_.budget.templates)) return false;
            vector<array<int64_t, 3>> positions;  // x, y, x extent
            for (int64_t index = 0; index < thinA; ++index) positions.push_back({index * shortSide, 0, shortSide});
            for (int64_t x = thinA * shortSide; x + longSide <= length; x += longSide) positions.push_back({x, 0, longSide});
            int64_t x = 0;
            while (x < thinA * shortSide && x + longSide <= length) {
                positions.push_back({x, width - shortSide, longSide});
                x += longSide;
            }
            if (x >= thinA * shortSide) {
                for (; x + shortSide <= length; x += shortSide) positions.push_back({x, width - longSide, shortSide});
            }
            if (positions.size() < wanted) continue;
            vector<Placement> witness;
            for (size_t index = 0; index < wanted; ++index) {
                witness.push_back(placed(items_[itemClass.units[index]], positions[index][0], positions[index][1],
                                         positions[index][2]));
            }
            decideFits(FloorStage::BlockTemplates, std::move(witness),
                       "block template: two-lane interlock, " + to_string(thinA) + " thin in lane A");
            return true;
        }
        return false;
    }

    // Every achievable sum of extents along one axis, up to `limit`. Herz: any ORTHO_2D packing can
    // be shifted down and left until each unit's coordinate is a sum of other units' extents along
    // that axis. Sums over all units in either allowed orientation are a superset of those, so
    // searching only these coordinates loses no packing and an exhausted search proves no-fit.
    vector<int64_t> normalCoordinates(int64_t limit, bool alongLength) const {
        vector<char> reachable(static_cast<size_t>(limit) + 1, 0);
        reachable[0] = 1;
        for (const FloorItem& item : items_) {
            const int64_t primary = alongLength ? item.length.count() : item.width.count();
            const int64_t secondary = alongLength ? item.width.count() : item.length.count();
            for (int64_t value = limit; value >= 0; --value) {
                if (!reachable[static_cast<size_t>(value)]) continue;
                if (value + primary <= limit) reachable[static_cast<size_t>(value + primary)] = 1;
                if (item.rotationAllowed && value + secondary <= limit) reachable[static_cast<size_t>(value + secondary)] = 1;
            }
        }
        vector<int64_t> coordinates;
        for (int64_t value = 0; value <= limit; ++value) {
            if (reachable[static_cast<size_t>(value)]) coordinates.push_back(value);
        }
        return coordinates;
    }

    void generalSearch() {
        if (floorLength_.count() > largestSearchAxis || floorWidth_.count() > largestSearchAxis) {
            current_->outcome = StageOutcome::NoResult;
            result_.stopReason = "floor too large for the general search";
            return;
        }
        xs_ = normalCoordinates(floorLength_.count(), true);
        ys_ = normalCoordinates(floorWidth_.count(), false);
        order_.resize(items_.size());
        for (size_t index = 0; index < items_.size(); ++index) order_[index] = index;
        sort(order_.begin(), order_.end(), [&](size_t left, size_t right) {
            const FloorItem& a = items_[left];
            const FloorItem& b = items_[right];
            return make_tuple(-a.length.count() * a.width.count(), a.length.count(), a.width.count(), a.rotationAllowed, a.unitId) <
                   make_tuple(-b.length.count() * b.width.count(), b.length.count(), b.width.count(), b.rotationAllowed, b.unitId);
        });
        placedSearch_.clear();
        if (place(0)) {
            vector<Placement> witness;
            for (const auto& [index, rectangle] : placedSearch_) {
                witness.push_back(placementFor(items_[index], rectangle[0], rectangle[1], rectangle[4] == 1));
            }
            decideFits(FloorStage::GeneralSearch, std::move(witness), "general search over normal patterns");
            return;
        }
        if (stopped()) return;
        decideNoFit(FloorStage::GeneralSearch, "general search exhausted every normal-pattern position");
    }

    static bool sameFootprint(const FloorItem& a, const FloorItem& b) {
        return a.length == b.length && a.width == b.width && a.rotationAllowed == b.rotationAllowed;
    }

    // x, y, x end, y end, rotated
    using Rectangle = array<int64_t, 5>;

    bool place(size_t depth) {
        if (depth == order_.size()) return true;
        const FloorItem& item = items_[order_[depth]];
        // Identical units are interchangeable: any packing can be relabelled so their placements
        // come in non-decreasing (x, y, rotated) order, so requiring it loses no packing.
        optional<tuple<int64_t, int64_t, int64_t>> floorKey;
        if (depth > 0 && sameFootprint(item, items_[order_[depth - 1]])) {
            const Rectangle& previous = placedSearch_.back().second;
            floorKey = make_tuple(previous[0], previous[1], previous[4]);
        }
        for (int64_t rotated = 0; rotated <= (item.rotationAllowed && item.length != item.width ? 1 : 0); ++rotated) {
            const int64_t xExtent = rotated ? item.width.count() : item.length.count();
            const int64_t yExtent = rotated ? item.length.count() : item.width.count();
            for (const int64_t x : xs_) {
                if (x + xExtent > floorLength_.count()) break;
                for (const int64_t y : ys_) {
                    if (y + yExtent > floorWidth_.count()) break;
                    if (floorKey && make_tuple(x, y, rotated) < *floorKey) continue;
                    if (overBudget(config_.budget.searchNodes)) return false;
                    const Rectangle rectangle{x, y, x + xExtent, y + yExtent, rotated};
                    if (overlapsPlaced(rectangle)) continue;
                    placedSearch_.emplace_back(order_[depth], rectangle);
                    if (place(depth + 1)) return true;
                    placedSearch_.pop_back();
                    if (stopped()) return false;
                }
            }
        }
        return false;
    }

    bool overlapsPlaced(const Rectangle& rectangle) const {
        for (const auto& [index, other] : placedSearch_) {
            if (rectangle[0] < other[2] && other[0] < rectangle[2] && rectangle[1] < other[3] && other[1] < rectangle[3]) {
                return true;
            }
        }
        return false;
    }

    void finishUndecided() {
        if (safetyStopped_) {
            result_.raised.push_back(MessageCode::W_TIME_LIMIT_HIT);
            result_.replayComparable = false;
            result_.stopReason = "wall-clock safety stop";
            return;
        }
        if (budgetStopped_) {
            result_.raised.push_back(MessageCode::W_GEOMETRY_UNDECIDED);
            if (result_.stopReason.empty()) result_.stopReason = "work budget exhausted";
            return;
        }
        if (result_.stopReason.empty()) {
            result_.stopReason = result_.rowModelNoFit ? "row model only: no row layout, other stages not conclusive"
                                                       : "no stage was conclusive";
        }
        result_.raised.push_back(MessageCode::W_GEOMETRY_UNDECIDED);
    }

    const vector<FloorItem>& items_;
    Hundredths floorLength_;
    Hundredths floorWidth_;
    const FloorConfig& config_;
    FloorResult result_;
    StageRecord* current_ = nullptr;
    bool budgetStopped_ = false;
    bool safetyStopped_ = false;
    bool polledThisStage_ = false;

    vector<FootprintClass> classes_;
    RowList catalogue_{{}, {}, false, RowStop::None, CatalogueKind::Full};
    vector<vector<long long>> rowCounts_;
    map<vector<long long>, pair<optional<int64_t>, size_t>> depthMemo_;

    vector<int64_t> xs_;
    vector<int64_t> ys_;
    vector<size_t> order_;
    vector<pair<size_t, Rectangle>> placedSearch_;
};

}  // namespace

Parsed<FloorResult> checkFloor(const vector<FloorItem>& items, Hundredths floorLength, Hundredths floorWidth,
                               const FloorConfig& config) {
    const auto refuse = [](const string& field, const string& text, const char* reason) {
        return Parsed<FloorResult>::failure(field, text, reason);
    };
    if (items.empty()) return refuse("items", "", "empty item set: no candidate, no floor check");
    if (floorLength.count() <= 0 || floorWidth.count() <= 0) return refuse("floor", "", "floor size not positive");
    if (config.budget.rowSequences < 0 || config.budget.templates < 0 || config.budget.searchNodes < 0) {
        return refuse("budget", "", "negative budget");
    }
    if (config.stage1Catalogue != CatalogueKind::Full) {
        return refuse("stage1Catalogue", "OPTIMIZED", "stage 1 searches the full catalogue only");
    }
    set<string> unitIds;
    for (const FloorItem& item : items) {
        if (!unitIds.insert(item.unitId).second) return refuse("unitId", item.unitId, "duplicate unit");
        if (item.geometryKnown && (item.length.count() <= 0 || item.width.count() <= 0)) {
            return refuse("unitId", item.unitId, "dimension not positive");
        }
    }
    if (config.incumbent) {
        vector<FloorItem> subset;
        for (const string& unitId : config.incumbent->unitIds) {
            const auto found = find_if(items.begin(), items.end(), [&](const FloorItem& item) { return item.unitId == unitId; });
            if (found == items.end()) return refuse("incumbent", unitId, "unit not in the request");
            subset.push_back(*found);
        }
        if (!validateWitness(requestOf(subset, floorLength, floorWidth), config.incumbent->witness).accepted) {
            return refuse("incumbent", "", "incumbent witness rejected by the layout validator");
        }
    }
    return Parsed<FloorResult>::success(Checker(items, floorLength, floorWidth, config).run());
}

}  // namespace ob::m6
