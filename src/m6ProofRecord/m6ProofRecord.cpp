#include "m6ProofRecord.hpp"

#include <utility>

using namespace std;

namespace ob::m6 {

namespace {

const char* verdictName(FloorVerdict verdict) {
    switch (verdict) {
        case FloorVerdict::Fits: return "Fits";
        case FloorVerdict::DoesNotFit: return "DoesNotFit";
        case FloorVerdict::Undecided: return "Undecided";
    }
    return "Undecided";
}

string hashOf(const CanonicalValue& value) {
    const Parsed<string> text = canonicalJson(value);
    return text.ok() ? sha256Hex(*text.value) : contentId({"invalid-utf8", text.error->text});
}

}  // namespace

string floorInputFingerprint(const vector<FloorItem>& items, Hundredths floorLength, Hundredths floorWidth) {
    CanonicalValue units = CanonicalValue::sortedArray();
    for (const FloorItem& item : items) {
        units.push(CanonicalValue::object()
                       .set("unit_id", CanonicalValue::string(item.unitId))
                       .set("length_hundredths_in", CanonicalValue::integer(item.length.count()))
                       .set("width_hundredths_in", CanonicalValue::integer(item.width.count()))
                       .set("rotation_allowed", CanonicalValue::boolean(item.rotationAllowed))
                       .set("geometry_known", CanonicalValue::boolean(item.geometryKnown)));
    }
    return hashOf(CanonicalValue::object()
                      .set("units", std::move(units))
                      .set("floor_length_hundredths_in", CanonicalValue::integer(floorLength.count()))
                      .set("floor_width_hundredths_in", CanonicalValue::integer(floorWidth.count())));
}

CanonicalValue proofRecordValue(const ProofRecord& record) {
    CanonicalValue witness = CanonicalValue::sortedArray();
    for (const Placement& placement : record.witness) {
        witness.push(CanonicalValue::object()
                         .set("unit_id", CanonicalValue::string(placement.unitId))
                         .set("x", CanonicalValue::integer(placement.x.count()))
                         .set("y", CanonicalValue::integer(placement.y.count()))
                         .set("x_extent", CanonicalValue::integer(placement.xExtent.count()))
                         .set("y_extent", CanonicalValue::integer(placement.yExtent.count()))
                         .set("rotated", CanonicalValue::boolean(placement.rotated)));
    }
    CanonicalValue stages = CanonicalValue::orderedArray();
    for (const StageRecord& stage : record.stages) {
        stages.push(CanonicalValue::object()
                        .set("ran", CanonicalValue::boolean(stage.ran))
                        .set("completed", CanonicalValue::boolean(stage.completed))
                        .set("work_count", CanonicalValue::integer(stage.workCount))
                        .set("outcome", CanonicalValue::integer(static_cast<int64_t>(stage.outcome))));
    }
    return CanonicalValue::object()
        .set("model", CanonicalValue::string(record.model))
        .set("orientations", CanonicalValue::string(record.orientations))
        .set("profile", CanonicalValue::string(record.profileName))
        .set("capability_fingerprint", CanonicalValue::string(record.capabilityFingerprint))
        .set("input_fingerprint", CanonicalValue::string(record.inputFingerprint))
        .set("catalogue_kind", CanonicalValue::string(record.catalogueKind == CatalogueKind::Full ? "FULL" : "OPTIMIZED"))
        .set("catalogue_identity", CanonicalValue::string(record.catalogueIdentity))
        .set("verdict", CanonicalValue::string(verdictName(record.verdict)))
        .set("decided_at", record.decidedAt ? CanonicalValue::integer(static_cast<int64_t>(*record.decidedAt))
                                            : CanonicalValue::null())
        .set("evidence", CanonicalValue::string(record.evidence))
        .set("witness", std::move(witness))
        .set("budget", CanonicalValue::object()
                           .set("row_sequences", CanonicalValue::integer(record.budget.rowSequences))
                           .set("templates", CanonicalValue::integer(record.budget.templates))
                           .set("search_nodes", CanonicalValue::integer(record.budget.searchNodes)))
        .set("stages", std::move(stages))
        .set("stop_reason", CanonicalValue::string(record.stopReason))
        .set("complete", CanonicalValue::boolean(record.complete));
}

ProofRecord buildProofRecord(const vector<FloorItem>& items, const TrailerProfile& profile, const FloorConfig& config,
                             const FloorResult& result) {
    ProofRecord record;
    record.orientations = "AS_GIVEN_OR_QUARTER_TURN_WHERE_ALLOWED";
    record.profileName = profile.name;
    record.capabilityFingerprint = capabilityFingerprint(profile);
    record.inputFingerprint = floorInputFingerprint(items, profile.usableLength, profile.usableWidth);
    record.catalogueKind = config.stage1Catalogue;
    record.catalogueIdentity = contentId({"CONV-A", record.inputFingerprint});
    record.verdict = result.verdict;
    record.decidedAt = result.decidedAt;
    record.evidence = result.complete ? result.proof : result.stopReason;
    record.witness = result.witness;
    record.budget = config.budget;
    record.stages = result.stages;
    record.stopReason = result.stopReason;
    record.complete = result.complete;
    record.proofId = hashOf(proofRecordValue(record));
    return record;
}

Parsed<LabelledFixture> relabel(const LabelledFixture& fixture, FixtureProvenance requested) {
    if (requested != fixture.provenance) {
        return Parsed<LabelledFixture>::failure("provenance", fixture.name, "a fixture's provenance label never changes");
    }
    return Parsed<LabelledFixture>::success(fixture);
}

}  // namespace ob::m6
