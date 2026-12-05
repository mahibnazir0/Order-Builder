#include "m6MachineJson.hpp"

using namespace std;

namespace ob::m6 {

namespace {

const char* cargoFormName(CargoForm form) {
    switch (form) {
        case CargoForm::WholeUnitLoad: return "WHOLE_UNIT_LOAD";
        case CargoForm::PartialUnitLoadOnDeck: return "PARTIAL_UNIT_LOAD_ON_DECK";
        case CargoForm::NeedsMapping: return "NEEDS_MAPPING";
    }
    return "NEEDS_MAPPING";
}

const char* verdictName(FloorVerdict verdict) {
    switch (verdict) {
        case FloorVerdict::Fits: return "Fits";
        case FloorVerdict::DoesNotFit: return "DoesNotFit";
        case FloorVerdict::Undecided: return "Undecided";
    }
    return "Undecided";
}

CanonicalValue boardValue(const Board& board) {
    CanonicalValue rows = CanonicalValue::sortedArray();
    for (const BoardRow& row : board.rows) {
        rows.push(CanonicalValue::object()
                      .set("lane_id", CanonicalValue::string(row.laneId))
                      .set("date", CanonicalValue::date(row.date))
                      .set("status", CanonicalValue::string(row.status))
                      .set("outside_level_load_window", CanonicalValue::boolean(row.outsideLevelLoadWindow))
                      .set("slots", CanonicalValue::integer(static_cast<int64_t>(row.slots)))
                      .set("due_held_ul_hundredths", CanonicalValue::integer(row.dueHeldHundredths))
                      .set("early_held_ul_hundredths", CanonicalValue::integer(row.earlyHeldHundredths))
                      .set("result", CanonicalValue::string(row.result))
                      .set("t3", CanonicalValue::string(row.t3)));
    }
    CanonicalValue dates = CanonicalValue::orderedArray();
    for (const CalendarDate date : board.dates) dates.push(CanonicalValue::date(date));
    return CanonicalValue::object()
        .set("run_date", CanonicalValue::date(board.header.runDate))
        .set("date_source", CanonicalValue::string(board.header.dateSource))
        .set("requested_outside_level_load_window", CanonicalValue::integer(static_cast<int64_t>(board.header.requestedOutsideLevelLoadWindow)))
        .set("authorized_slots", CanonicalValue::integer(static_cast<int64_t>(board.header.authorizedSlots)))
        .set("used_slots", CanonicalValue::integer(static_cast<int64_t>(board.header.usedSlots)))
        .set("held_ul_hundredths", CanonicalValue::integer(board.header.heldUnitLoadHundredths))
        .set("not_held_ul_hundredths", CanonicalValue::integer(board.header.notHeldUnitLoadHundredths))
        .set("dates", std::move(dates))
        .set("rows", std::move(rows));
}

CanonicalValue ledgerValue(const LedgerReport& report) {
    CanonicalValue rows = CanonicalValue::sortedArray();
    for (const LedgerReportRow& row : report.rows) {
        CanonicalValue holds = CanonicalValue::sortedArray();
        for (const LedgerReportHold& hold : row.holds) {
            holds.push(CanonicalValue::object()
                           .set("departure_date", CanonicalValue::date(hold.departure))
                           .set("candidate_id", CanonicalValue::string(hold.candidateId))
                           .set("qty_native", CanonicalValue::quantity(hold.quantity)));
        }
        rows.push(CanonicalValue::object()
                      .set("source_row_id", CanonicalValue::string(row.sourceRowId))
                      .set("native_uom", CanonicalValue::string(row.nativeUom))
                      .set("opening_qty", CanonicalValue::quantity(row.opening))
                      .set("holds", std::move(holds))
                      .set("published_qty", CanonicalValue::quantity(row.published))
                      .set("publication", CanonicalValue::string(row.publicationReported ? "REPORTED" : "NOT_REPORTED"))
                      .set("unheld_qty", CanonicalValue::quantity(row.unheld))
                      .set("reason", CanonicalValue::string(row.reason))
                      .set("invariant_ok", CanonicalValue::boolean(row.balances)));
    }
    return CanonicalValue::object().set("rows", std::move(rows)).set("invariant_ok", CanonicalValue::boolean(report.allBalance));
}

CanonicalValue candidatesValue(const RunResult& run) {
    CanonicalValue candidates = CanonicalValue::sortedArray();
    for (const LaneDateOutcome& outcome : run.laneDates) {
        for (const CandidateKey& key : outcome.candidates) {
            const CandidateRecord& record = *run.store.find(key);
            const CandidateContent& content = record.content();
            CanonicalValue units = CanonicalValue::sortedArray();
            for (const HandlingUnitRecord& unit : content.handlingUnits) {
                CanonicalValue constituents = CanonicalValue::sortedArray();
                for (const Constituent& part : unit.constituents) {
                    constituents.push(CanonicalValue::object()
                                          .set("source_row_id", CanonicalValue::string(part.sourceRowId))
                                          .set("native_uom", CanonicalValue::string(part.nativeUom))
                                          .set("qty_native", CanonicalValue::quantity(part.quantity))
                                          .set("original_due_date", CanonicalValue::date(part.originalDue))
                                          .set("service_class", CanonicalValue::string(part.serviceClass == ServiceClass::MustGo ? "MUST_GO" : "CAN_GO"))
                                          .set("reason", CanonicalValue::string(part.reason == HoldReason::Due ? "DUE" : "EARLY_FILLER")));
                }
                units.push(CanonicalValue::object()
                               .set("hu_id", CanonicalValue::string(unit.huId))
                               .set("cargo_form", CanonicalValue::string(cargoFormName(unit.cargoForm)))
                               .set("constituents", std::move(constituents))
                               .set("gross_hundredths_lb", CanonicalValue::integer(unit.gross.count()))
                               .set("tare_hundredths_lb", CanonicalValue::integer(unit.tare.count())));
            }
            CanonicalValue witness = CanonicalValue::sortedArray();
            for (const Placement& placement : content.witness) {
                witness.push(CanonicalValue::orderedArray({CanonicalValue::string(placement.unitId), CanonicalValue::integer(placement.x.count()),
                                                           CanonicalValue::integer(placement.y.count()), CanonicalValue::boolean(placement.rotated)}));
            }
            CanonicalValue stacked = CanonicalValue::sortedArray();
            for (const StackedUnit& unit : content.stacked) {
                stacked.push(CanonicalValue::orderedArray({CanonicalValue::string(unit.unitId), CanonicalValue::string(unit.baseUnitId),
                                                           CanonicalValue::integer(unit.level)}));
            }
            const CandidateStatuses& statuses = record.statuses();
            CanonicalValue candidate = CanonicalValue::object()
                                .set("candidate_id", CanonicalValue::string(key.candidateId))
                                .set("candidate_revision", CanonicalValue::integer(key.revision))
                                .set("lane_id", CanonicalValue::string(content.laneId))
                                .set("departure_date", CanonicalValue::date(content.departureDate))
                                .set("slot_id", CanonicalValue::string(content.slot.slotId))
                                .set("capability_fingerprint", CanonicalValue::string(content.slot.capabilityFingerprint))
                                .set("handling_units", std::move(units))
                                .set("geometry_proof_id", CanonicalValue::string(content.geometryProofId))
                                .set("witness", std::move(witness))
                                .set("status", CanonicalValue::object()
                                                   .set("m6_floor", CanonicalValue::string(verdictName(statuses.m6Floor)))
                                                   .set("t3", CanonicalValue::string(statuses.t3 == T3Status::Pending ? "PENDING"
                                                                                     : statuses.t3 == T3Status::Accepted ? "ACCEPTED"
                                                                                                                         : "REJECTED"))
                                                   .set("publication", CanonicalValue::string(statuses.publication == PublicationStatus::Published
                                                                                                  ? "PUBLISHED" : "NOT_PUBLISHED"))
                                                   .set("host_commitment", CanonicalValue::string("NOT_REPORTED"))
                                                   .set("stale", CanonicalValue::boolean(statuses.stale)));
            // Present only on a candidate with stacks, so a run without them writes what it did before.
            if (!content.stacked.empty()) candidate.set("stacked", std::move(stacked));
            candidates.push(std::move(candidate));
        }
    }
    return candidates;
}

CanonicalValue exceptionsValue(const RunResult& run) {
    CanonicalValue exceptions = CanonicalValue::sortedArray();
    for (const Message& message : run.messages) {
        CanonicalValue sources = CanonicalValue::sortedArray();
        for (const string& source : message.sourceRows) sources.push(CanonicalValue::string(source));
        CanonicalValue evidence = CanonicalValue::object();
        for (const auto& [name, value] : message.evidence) evidence.set(name, CanonicalValue::string(value));
        exceptions.push(CanonicalValue::object()
                            .set("code", CanonicalValue::string(codeSpec(message.code).name))
                            .set("lane_id", CanonicalValue::string(message.lane))
                            .set("date", message.date ? CanonicalValue::date(*message.date) : CanonicalValue::null())
                            .set("source_rows", std::move(sources))
                            .set("evidence", std::move(evidence)));
    }
    return exceptions;
}

string hashText(const CanonicalValue& value) {
    const Parsed<string> text = canonicalJson(value);
    return text.ok() ? *text.value : "";
}

}  // namespace

CanonicalValue semanticOutput(const RunOutputs& outputs) {
    return CanonicalValue::object()
        .set("schema_version", CanonicalValue::string(m6OutputSchemaVersion))
        .set("snapshot_fingerprint", CanonicalValue::string(outputs.config.snapshotFingerprint))
        .set("configuration", CanonicalValue::object()
                                  .set("pull_forward_days", CanonicalValue::integer(outputs.config.pullForwardDays))
                                  .set("max_replans", CanonicalValue::integer(static_cast<int64_t>(outputs.config.maxReplans)))
                                  .set("binding_measure", CanonicalValue::string(outputs.config.binding == BindingMeasure::Weight ? "WEIGHT" : "CUBE")))
        .set("default_parameter", defaultParameterValue(outputs.defaultParameter))
        .set("board", boardValue(outputs.board))
        .set("ledger", ledgerValue(outputs.ledger))
        .set("candidates", candidatesValue(outputs.run))
        .set("exceptions", exceptionsValue(outputs.run))
        .set("replay_comparable", CanonicalValue::boolean(replayComparable(outputs.run)));
}

string semanticHash(const RunOutputs& outputs) { return sha256Hex(hashText(semanticOutput(outputs))); }

string rawOutputJson(const RunOutputs& outputs, const RunVolatile& volatileFields) {
    CanonicalValue raw = semanticOutput(outputs);
    raw.set("run_id", CanonicalValue::string(outputs.config.runId))
        .set("run_timestamp", CanonicalValue::string(volatileFields.runTimestamp))
        .set("duration_ms", CanonicalValue::integer(volatileFields.durationMilliseconds))
        .set("workers", CanonicalValue::integer(static_cast<int64_t>(volatileFields.workers)))
        .set("host", CanonicalValue::string(volatileFields.host))
        .set("platform", CanonicalValue::string(volatileFields.platform))
        .set("semantic_hash", CanonicalValue::string(semanticHash(outputs)));
    return hashText(raw);
}

bool replayComparable(const RunResult& run) {
    for (const Message& message : run.messages) {
        if (message.code == MessageCode::W_TIME_LIMIT_HIT) return false;
    }
    return true;
}

}  // namespace ob::m6
