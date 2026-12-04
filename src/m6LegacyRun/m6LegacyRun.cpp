#include "m6LegacyRun.hpp"

#include "m6Canonical.hpp"
#include "m6Conversion.hpp"
#include "m6Joins.hpp"
#include "m6Slots.hpp"

#include <optional>

using namespace std;

namespace ob::m6 {

namespace {

Message excluded(const string& sourceRowId, const string& field, const string& reason) {
    return Message{MessageCode::X_LEGACY_ROW_EXCLUDED, "", nullopt, {sourceRowId}, {{"field", field}, {"m6_rule", reason}}};
}

UnitLoadModel modelOf(const ConvertedLine& line, const LegacyRunSettings& settings) {
    UnitLoadModel model{false, line.unitLoads.casesPerUnitLoad, Hundredths(0), nullopt, line.product.pallet_id,
                        Hundredths(0), Hundredths(0), Hundredths(0)};
    const auto measures = settings.measures.find({line.product.id, line.product.pallet_id});
    if (measures == settings.measures.end()) return model;
    const UnitLoadMeasures& known = measures->second;
    model.formKnown = true;
    model.caseWeight = known.caseWeight;
    model.deckTare = known.deckTare;
    model.footprintLength = known.footprintLength;
    model.footprintWidth = known.footprintWidth;
    model.height = known.height;
    model.cri = known.cri;
    model.rotationAllowed = known.rotationAllowed;
    return model;
}

}  // namespace

string legacyRunFingerprint(const string& snapshotFingerprint, const RunInputs& inputs) {
    return contentId({"legacy-run", snapshotFingerprint, runInputsFingerprint(inputs)});
}

Parsed<LegacyRun> runLegacy(const LegacyInputPaths& paths, const LegacyRunSettings& settings, RunConfig config) {
    Parsed<LegacySnapshot> frozen = freezeLegacy(paths, settings.config);
    if (!frozen.ok()) return Parsed<LegacyRun>::failure(frozen.error->field, frozen.error->text, frozen.error->reason);
    LegacySnapshot snapshot = std::move(*frozen.value);
    RunInputs inputs{{}, {}, "LEGACY_BOOKINGS"};

    LegacyJoin join = joinLegacy(snapshot, settings.config);
    vector<Message> messages = std::move(join.exceptions);
    for (const JoinedRow& row : join.rows) {
        const auto assigned = settings.assignedPalletIds.find(row.sourceRowId);
        const Parsed<ConvertedLine> line =
            convertLine(snapshot, row.lineIndex, row.variants, settings.config,
                        assigned == settings.assignedPalletIds.end() ? nullopt : optional<string>(assigned->second));
        if (!line.ok()) {
            messages.push_back(excluded(row.sourceRowId, line.error->field, line.error->reason));
            continue;
        }
        const ob::STRRecord& demand = snapshot.demand.str[row.lineIndex];
        const Parsed<CalendarDate> due = parseIsoDate(demand.datfr_ta);
        if (!due.ok()) {
            messages.push_back(excluded(row.sourceRowId, "DATFR_TA", due.error->reason));
            continue;
        }
        const Parsed<CalendarDate> available = parseIsoDate(demand.avail_date);
        const string groupId = demand.planner_snp + "|" + demand.locfrno;
        const auto group = settings.groups.find(groupId);
        inputs.sources.push_back(PlanSource{row.sourceRowId, row.laneId, line.value->nativeUom, line.value->nativeQuantity,
                                                   available.ok() ? optional<CalendarDate>(*available.value) : nullopt, *due.value,
                                                   modelOf(*line.value, settings),
                                                   group != settings.groups.end() ? group->second : SegregationGroup{groupId, groupId, ""},
                                                   false, {}});
        inputs.sources.back().rotationAllowed = inputs.sources.back().model.rotationAllowed;
    }

    Parsed<SlotResult> slots = buildSlots(snapshot, settings.config);
    if (!slots.ok()) return Parsed<LegacyRun>::failure(slots.error->field, slots.error->text, slots.error->reason);
    for (Message& message : slots.value->messages) messages.push_back(std::move(message));
    map<LaneDate, vector<const Slot*>, LaneDateLess> slotsByLaneDate;
    for (const Slot& slot : slots.value->slots) slotsByLaneDate[{slot.laneId, slot.date}].push_back(&slot);
    for (const auto& [laneDate, laneDateSlots] : slotsByLaneDate) {
        vector<string> codes;
        for (const Slot* slot : laneDateSlots) codes.push_back(slot->equipmentDefaulted ? "" : slot->equipment);
        Parsed<EquipmentResult> equipment = resolveEquipment(laneDate.first, laneDate.second, codes, settings.equipment);
        if (!equipment.ok()) return Parsed<LegacyRun>::failure(equipment.error->field, equipment.error->text, equipment.error->reason);
        for (Message& message : equipment.value->messages) messages.push_back(std::move(message));
        if (!equipment.value->equipment) continue;
        const ResolvedEquipment& resolved = *equipment.value->equipment;
        for (const Slot* slot : laneDateSlots) inputs.slots.push_back(PlannedSlot{*slot, resolved.profile, resolved.capabilityFingerprint});
    }

    config.snapshotFingerprint = legacyRunFingerprint(snapshot.fingerprint, inputs);
    if (!settings.settingsFingerprints.empty()) {
        vector<string> identity{"legacy-run-settings", config.snapshotFingerprint};
        for (const auto& [role, fingerprint] : settings.settingsFingerprints) {
            identity.push_back(role);
            identity.push_back(fingerprint);
        }
        config.snapshotFingerprint = contentId(identity);
    }
    if (config.runId.empty()) config.runId = snapshot.requestId;
    config.pullForwardDays = settings.config.pullForwardDays;
    Parsed<RunResult> run = runPlan(inputs, config);
    if (!run.ok()) return Parsed<LegacyRun>::failure(run.error->field, run.error->text, run.error->reason);
    return Parsed<LegacyRun>::success(
        LegacyRun{std::move(snapshot), std::move(inputs), std::move(config), std::move(*run.value), std::move(messages)});
}

}  // namespace ob::m6
