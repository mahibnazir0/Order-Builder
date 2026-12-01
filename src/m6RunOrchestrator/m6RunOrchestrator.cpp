#include "m6RunOrchestrator.hpp"

#include "m6Canonical.hpp"
#include "m6Filler.hpp"
#include "m6ProofRecord.hpp"
#include "m6ServiceClass.hpp"

#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <thread>

using namespace std;

namespace ob::m6 {

namespace {

const ExactQty zeroQuantity = *ExactQty::parse("0").value;

class Orchestrator {
public:
    Orchestrator(const RunInputs& inputs, const RunConfig& config)
        : inputs_(inputs), config_(config), result_{RunLedger(config.runId, config.snapshotFingerprint),
                                                     CandidateStore(config.runId, config.snapshotFingerprint), {}, {}, {}, {}} {}

    Parsed<RunResult> run() {
        for (const PlanSource& source : inputs_.sources) {
            if (optional<UnitError> refused = result_.ledger.open({source.sourceRowId, source.nativeUom}, source.opening)) {
                return Parsed<RunResult>::failure(refused->field, refused->text, refused->reason);
            }
            if (!source.otherEligibleLanes.empty()) {
                result_.messages.push_back(Message{MessageCode::E_CROSS_LANE_SOURCE_UNAPPROVED,
                                                   source.laneId.empty() ? source.otherEligibleLanes.front() : source.laneId, nullopt,
                                                   {source.sourceRowId}, {{"eligible_lanes", to_string(source.otherEligibleLanes.size() + 1)}}});
            }
        }
        map<CalendarDate, vector<string>> lanesByDate;
        for (const PlannedSlot& slot : inputs_.slots) lanesByDate[slot.slot.date].push_back(slot.slot.laneId);
        for (auto& [date, lanes] : lanesByDate) {
            sort(lanes.begin(), lanes.end());
            lanes.erase(unique(lanes.begin(), lanes.end()), lanes.end());
            runWave(date, lanes);
        }
        recordNotHeld();
        return Parsed<RunResult>::success(std::move(result_));
    }

private:
    struct Planned {
        LaneDateRequest request;
        LaneDatePlan plan;
        uint64_t readVersion = 0;
        vector<Message> availability;  // W_FUTURE_UNAVAILABLE, kept per lane-date so threads never share it
    };

    void log(const string& event) {
        const lock_guard<mutex> lock(eventsMutex_);
        result_.events.push_back(event);
    }

    Planned plan(const LaneDate& laneDate) {
        log("plan " + laneDate.first + " " + isoText(laneDate.second));
        Planned planned;
        planned.readVersion = result_.ledger.version();
        planned.request = buildRequest(laneDate, planned.availability);
        planned.plan = chooseLaneDatePlan(planned.request);
        return planned;
    }

    LaneDateRequest buildRequest(const LaneDate& laneDate, vector<Message>& availability) const {
        const auto& [lane, departure] = laneDate;
        LaneDateRequest request{lane, departure, {}, config_.binding, {}, config_.segregation, config_.floor};
        for (const PlannedSlot& slot : inputs_.slots) {
            if (slot.slot.laneId == lane && slot.slot.date == departure) request.slots.push_back(slot);
        }
        sort(request.slots.begin(), request.slots.end(), [](const PlannedSlot& left, const PlannedSlot& right) { return left.slot.position < right.slot.position; });

        vector<PlanUnit> required;
        vector<PlanUnit> filler;
        for (const PlanSource& source : inputs_.sources) {
            if (source.laneId != lane) continue;
            const LedgerEntry* entry = result_.ledger.entry({source.sourceRowId, source.nativeUom});
            if (entry == nullptr || entry->unheld.isZero()) continue;
            const ServiceClass serviceClass = serviceClassFor(source.due, departure);
            const bool available = source.available && !(departure < *source.available);
            if (serviceClass == ServiceClass::CanGo) {
                const FillerVerdict verdict =
                    fillerVerdict({source.laneId, source.available, source.due, true, true}, lane, departure, config_.pullForwardDays);
                if (verdict == FillerVerdict::NotYetAvailable && daysBetween(departure, source.due) <= config_.pullForwardDays) {
                    availability.push_back(Message{MessageCode::W_FUTURE_UNAVAILABLE, lane, departure, {source.sourceRowId}, {}});
                }
                if (verdict != FillerVerdict::Eligible) continue;
            } else if (!available) {
                continue;
            }
            const HandlingUnitSource unitSource{source.sourceRowId, source.nativeUom, entry->unheld, source.available, source.due,
                                                serviceClass, serviceClass == ServiceClass::MustGo ? HoldReason::Due : HoldReason::EarlyFiller,
                                                lane + "@" + isoText(departure)};
            UnitLoadModel model = source.model;
            model.rotationAllowed = source.rotationAllowed;
            const Parsed<HandlingUnitsResult> units = buildHandlingUnits(unitSource, model);
            if (!units.ok()) continue;
            for (const HandlingUnitRecord& unit : units.value->units) {
                const optional<int64_t> unitLoads = unit.cargoForm == CargoForm::NeedsMapping
                                                        ? optional<int64_t>(0)
                                                        : unitLoadHundredthsOf(unit.constituents.front().quantity, source.model.casesPerUnitLoad);
                PlanUnit planUnit{unit, source.group, source.rotationAllowed, unitLoads.value_or(0)};
                (serviceClass == ServiceClass::MustGo ? required : filler).push_back(std::move(planUnit));
            }
        }
        // Canonical order: by due date, then source, then larger units first, so a whole unit load is
        // offered before a source's partial one; the unit ID breaks ties. This order is a greedy
        // heuristic for which units fill a truck, not a proof that the selection is the best one.
        const auto byDue = [](const PlanUnit& left, const PlanUnit& right) {
            const Constituent& a = left.unit.constituents.front();
            const Constituent& b = right.unit.constituents.front();
            if (a.originalDue != b.originalDue) return a.originalDue < b.originalDue;
            if (a.sourceRowId != b.sourceRowId) return a.sourceRowId < b.sourceRowId;
            if (a.quantity != b.quantity) return b.quantity < a.quantity;
            return left.unit.huId < right.unit.huId;
        };
        stable_sort(required.begin(), required.end(), byDue);
        stable_sort(filler.begin(), filler.end(), byDue);
        request.units = std::move(required);
        request.units.insert(request.units.end(), filler.begin(), filler.end());
        return request;
    }

    static optional<int64_t> unitLoadHundredthsOf(const ExactQty& quantity, int64_t casesPerUnitLoad) {
        int64_t scale = 1;
        for (int step = 0; step < quantity.scale(); ++step) {
            const optional<int64_t> next = checkedMultiply(scale, 10);
            if (!next) return nullopt;
            scale = *next;
        }
        const optional<int64_t> numerator = checkedMultiply(quantity.digits(), 100);
        const optional<int64_t> denominator = checkedMultiply(scale, casesPerUnitLoad);
        if (!numerator || !denominator || *denominator <= 0) return nullopt;
        return *numerator / *denominator + (*numerator % *denominator != 0 ? 1 : 0);
    }

    void runWave(CalendarDate date, const vector<string>& lanes) {
        vector<Planned> planned(lanes.size());
        const size_t workers = max<size_t>(1, min(config_.workers, lanes.size()));
        vector<thread> threads;
        for (size_t worker = 0; worker < workers; ++worker) {
            threads.emplace_back([&, worker] {
                for (size_t index = worker; index < lanes.size(); index += workers) planned[index] = plan({lanes[index], date});
            });
        }
        for (thread& each : threads) each.join();

        for (size_t index = 0; index < lanes.size(); ++index) {
            const LaneDate laneDate{lanes[index], date};
            if (config_.beforeCommitForTest) config_.beforeCommitForTest(laneDate, result_.ledger);
            commitWithReplans(laneDate, std::move(planned[index]));
        }
    }

    void commitWithReplans(const LaneDate& laneDate, Planned planned) {
        LaneDateOutcome outcome{laneDate, {}, {}, 0};
        while (true) {
            if (commit(laneDate, planned, outcome)) break;
            result_.messages.push_back(Message{MessageCode::W_CLAIM_CONFLICT_REPLANNED, laneDate.first, laneDate.second, {},
                                               {{"replan", to_string(outcome.replans + 1)}}});
            if (outcome.replans == config_.maxReplans) {
                result_.messages.push_back(Message{MessageCode::X_REPLAN_LIMIT_REACHED, laneDate.first, laneDate.second, {},
                                                   {{"replans", to_string(outcome.replans)}}});
                break;
            }
            ++outcome.replans;
            planned = plan(laneDate);
            if (config_.beforeCommitForTest) config_.beforeCommitForTest(laneDate, result_.ledger);
        }
        log("commit " + laneDate.first + " " + isoText(laneDate.second));
        for (Message& message : planned.availability) result_.messages.push_back(std::move(message));
        for (Message& message : planned.plan.messages) result_.messages.push_back(std::move(message));
        result_.laneDates.push_back(std::move(outcome));
    }

    // Holds every truck of the lane-date, or none: a stale truck releases the ones already held.
    bool commit(const LaneDate& laneDate, const Planned& planned, LaneDateOutcome& outcome) {
        vector<HoldOwner> held;
        for (const PlannedTruck& truck : planned.plan.trucks) {
            const string id = candidateId(config_.snapshotFingerprint, laneDate.first, laneDate.second, truck.slot.slot.slotId,
                                          truck.slot.slot.position);
            map<SourceKey, ExactQty> bySource;
            for (const size_t index : truck.unitIndices) {
                for (const Constituent& part : planned.request.units[index].unit.constituents) {
                    const auto [slot, inserted] = bySource.emplace(SourceKey{part.sourceRowId, part.nativeUom}, zeroQuantity);
                    slot->second = *slot->second.plus(part.quantity);
                }
            }
            vector<HoldLine> lines;
            for (const auto& [key, quantity] : bySource) lines.push_back({key, quantity});
            const HoldOwner owner{id, 1};
            const CommitResult result = result_.ledger.hold(owner, laneDate.second, lines, planned.readVersion);
            if (!result.committed) {
                for (const HoldOwner& undo : held) result_.ledger.release(undo);
                return false;
            }
            held.push_back(owner);
        }
        for (const PlannedTruck& truck : planned.plan.trucks) {
            CandidateContent content{laneDate.first,
                                     laneDate.second,
                                     {inputs_.requestedSource, "AUTHORIZED", DateStatus::Authorized},
                                     {truck.slot.slot.slotId, truck.slot.slot.position, truck.slot.slot.equipment, nullopt,
                                      truck.slot.capabilityFingerprint},
                                     config_.binding,
                                     {},
                                     {true, truck.floor.verdict, true, true},
                                     "",
                                     truck.floor.witness};
            vector<FloorItem> items;
            for (const size_t index : truck.unitIndices) {
                const PlanUnit& unit = planned.request.units[index];
                content.handlingUnits.push_back(unit.unit);
                items.push_back({unit.unit.huId, unit.unit.footprintLength, unit.unit.footprintWidth, unit.rotationAllowed, true});
            }
            content.geometryProofId = buildProofRecord(items, truck.slot.profile, config_.floor, truck.floor).proofId;
            const Parsed<CandidateKey> key = result_.store.create(std::move(content));
            if (key.ok()) {
                outcome.candidates.push_back(*key.value);
                outcome.fullness.push_back(truck.fullness);
            }
        }
        return true;
    }

    void recordNotHeld() {
        for (const PlanSource& source : inputs_.sources) {
            const LedgerEntry* entry = result_.ledger.entry({source.sourceRowId, source.nativeUom});
            if (entry == nullptr || entry->unheld.isZero()) continue;
            string reason = "NO_AUTHORIZED_SLOT";
            if (source.laneId.empty()) {
                reason = "QUARANTINED";
            } else {
                bool slotInReach = false;
                bool slotAfterAvailable = false;
                for (const PlannedSlot& slot : inputs_.slots) {
                    if (slot.slot.laneId != source.laneId) continue;
                    const CalendarDate date = slot.slot.date;
                    const bool inWindow = !(source.due < date) || daysBetween(date, source.due) <= config_.pullForwardDays;
                    if (!inWindow) continue;
                    slotInReach = true;
                    slotAfterAvailable = slotAfterAvailable || (source.available && !(date < *source.available));
                }
                if (slotInReach) reason = slotAfterAvailable ? "NO_ROOM_IN_SLOTS" : "NOT_YET_AVAILABLE";
            }
            result_.notHeld.push_back({source.sourceRowId, entry->unheld, reason});
        }
        sort(result_.notHeld.begin(), result_.notHeld.end(), [](const NotHeld& left, const NotHeld& right) { return left.sourceRowId < right.sourceRowId; });
    }

    const RunInputs& inputs_;
    const RunConfig& config_;
    RunResult result_;
    mutex eventsMutex_;
};

}  // namespace

Parsed<RunResult> runPlan(const RunInputs& inputs, const RunConfig& config) { return Orchestrator(inputs, config).run(); }

}  // namespace ob::m6
