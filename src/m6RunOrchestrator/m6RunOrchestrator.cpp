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
            UnitLoadModel model = source.model;
            model.rotationAllowed = source.rotationAllowed;
            const Parsed<HandlingUnitsResult> units = buildHandlingUnits(
                {source.sourceRowId, source.nativeUom, source.opening, source.available, source.due, ServiceClass::MustGo, HoldReason::Due}, model);
            if (units.ok()) sourceUnits_[{source.sourceRowId, source.nativeUom}] = units.value->units;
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
            // A source's physical units were built once from its opening; those already held are gone.
            const auto units = sourceUnits_.find({source.sourceRowId, source.nativeUom});
            if (units == sourceUnits_.end()) continue;
            // Offer free units only up to the unheld quantity, so a hold that names no units (a
            // competing claim) still bounds what the plan can take.
            ExactQty offered = zeroQuantity;
            for (HandlingUnitRecord unit : units->second) {
                if (result_.ledger.isUnitHeld(unit.huId)) continue;
                const optional<ExactQty> withUnit = offered.plus(unit.constituents.front().quantity);
                if (!withUnit || entry->unheld < *withUnit) continue;
                offered = *withUnit;
                for (Constituent& part : unit.constituents) {
                    part.serviceClass = serviceClass;
                    part.reason = serviceClass == ServiceClass::MustGo ? HoldReason::Due : HoldReason::EarlyFiller;
                }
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
            if (commit(laneDate, planned, outcome, outcome.replans)) break;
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

    // Holds every truck of the lane-date as one ledger commit, or none: a refused commit changes no
    // hold, no version and no candidate, so nothing from the failed attempt is visible.
    bool commit(const LaneDate& laneDate, const Planned& planned, LaneDateOutcome& outcome, size_t attempt) {
        vector<HoldClaim> claims;
        for (const PlannedTruck& truck : planned.plan.trucks) {
            const string id = candidateId(config_.snapshotFingerprint, laneDate.first, laneDate.second, truck.slot.slot.slotId,
                                          truck.slot.slot.position);
            map<SourceKey, HoldLine> bySource;
            for (const size_t index : truck.unitIndices) {
                const HandlingUnitRecord& unit = planned.request.units[index].unit;
                for (const Constituent& part : unit.constituents) {
                    const SourceKey key{part.sourceRowId, part.nativeUom};
                    auto [line, inserted] = bySource.emplace(key, HoldLine{key, zeroQuantity, {}});
                    line->second.quantity = *line->second.quantity.plus(part.quantity);
                    line->second.unitIds.push_back(unit.huId);
                }
            }
            HoldClaim claim{HoldOwner{id, 1}, laneDate.second, {}};
            for (auto& [key, line] : bySource) claim.lines.push_back(std::move(line));
            claims.push_back(std::move(claim));
        }
        if (config_.failCommitForTest && config_.failCommitForTest(laneDate, attempt)) return false;
        if (!claims.empty() && !result_.ledger.holdAll(claims, planned.readVersion).committed) return false;
        for (const PlannedTruck& truck : planned.plan.trucks) {
            CandidateContent content{laneDate.first,
                                     laneDate.second,
                                     {inputs_.requestedSource, "AUTHORIZED", DateStatus::Authorized},
                                     {truck.slot.slot.slotId, truck.slot.slot.position, truck.slot.slot.equipment, nullopt,
                                      capabilityFingerprint(truck.slot.profile)},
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
    map<SourceKey, vector<HandlingUnitRecord>> sourceUnits_;  // per source and unit, built once from the opening
    mutex eventsMutex_;
};

}  // namespace

Parsed<RunResult> runPlan(const RunInputs& inputs, const RunConfig& config) { return Orchestrator(inputs, config).run(); }

string runInputsFingerprint(const RunInputs& inputs) {
    const auto integer = [](int64_t value) { return CanonicalValue::integer(value); };
    CanonicalValue sources = CanonicalValue::sortedArray();
    for (const PlanSource& source : inputs.sources) {
        CanonicalValue lanes = CanonicalValue::sortedArray();
        for (const string& lane : source.otherEligibleLanes) lanes.push(CanonicalValue::string(lane));
        const UnitLoadModel& model = source.model;
        sources.push(CanonicalValue::object()
                         .set("source_row_id", CanonicalValue::string(source.sourceRowId))
                         .set("lane_id", CanonicalValue::string(source.laneId))
                         .set("native_uom", CanonicalValue::string(source.nativeUom))
                         .set("opening", CanonicalValue::quantity(source.opening))
                         .set("available", source.available ? CanonicalValue::date(*source.available) : CanonicalValue::null())
                         .set("due", CanonicalValue::date(source.due))
                         .set("model", CanonicalValue::orderedArray({CanonicalValue::boolean(model.formKnown), integer(model.casesPerUnitLoad),
                                                                     integer(model.caseWeight.count()),
                                                                     model.deckTare ? integer(model.deckTare->count()) : CanonicalValue::null(),
                                                                     CanonicalValue::string(model.palletCode), integer(model.footprintLength.count()),
                                                                     integer(model.footprintWidth.count()), integer(model.height.count()),
                                                                     CanonicalValue::string(model.requestedForm), integer(model.cri)}))
                         .set("group", CanonicalValue::orderedArray({CanonicalValue::string(source.group.groupId),
                                                                     CanonicalValue::string(source.group.building),
                                                                     CanonicalValue::string(source.group.site)}))
                         .set("rotation_allowed", CanonicalValue::boolean(source.rotationAllowed))
                         .set("other_lanes", std::move(lanes)));
    }
    // The capability is fingerprinted from the profile the planner reads, never from the caller's
    // string, so a changed profile always changes the run fingerprint. The slot's placeholder index
    // is provenance only and is not read by the run.
    CanonicalValue slots = CanonicalValue::sortedArray();
    for (const PlannedSlot& slot : inputs.slots) {
        slots.push(CanonicalValue::orderedArray({CanonicalValue::string(slot.slot.slotId), CanonicalValue::string(slot.slot.laneId),
                                                 CanonicalValue::date(slot.slot.date), integer(slot.slot.position),
                                                 CanonicalValue::string(slot.slot.equipment), CanonicalValue::boolean(slot.slot.equipmentDefaulted),
                                                 CanonicalValue::string(capabilityFingerprint(slot.profile))}));
    }
    const Parsed<string> text = canonicalJson(CanonicalValue::object()
                                                  .set("sources", std::move(sources))
                                                  .set("slots", std::move(slots))
                                                  .set("requested_source", CanonicalValue::string(inputs.requestedSource)));
    return text.ok() ? sha256Hex(*text.value) : contentId({"invalid-utf8-run-inputs", text.error->text});
}

}  // namespace ob::m6
