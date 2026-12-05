#include "m6T3Projection.hpp"

#include "json.hpp"
#include "m6Canonical.hpp"

#include <map>
#include <vector>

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

CanonicalValue integerOf(Hundredths value) { return CanonicalValue::integer(value.count()); }

enum class Kind { Text, Integer, Boolean, Object, Array, IntegerOrNull };

struct FieldRule {
    const char* name;
    Kind kind;
};

const vector<FieldRule> topRules = {{"schema_version", Kind::Text}, {"candidate_key", Kind::Object}, {"slot", Kind::Object},
                                    {"handling_units", Kind::Array}};
const vector<FieldRule> keyRules = {{"run_id", Kind::Text}, {"snapshot_fingerprint", Kind::Text}, {"candidate_id", Kind::Text},
                                    {"candidate_revision", Kind::Integer}};
const vector<FieldRule> slotRules = {{"slot_id", Kind::Text}, {"slot_position", Kind::Integer}, {"equipment_type", Kind::Text},
                                     {"sequence_ordinal", Kind::IntegerOrNull}, {"capability_fingerprint", Kind::Text}};
const vector<FieldRule> unitRules = {{"hu_id", Kind::Text},
                                     {"cargo_form", Kind::Text},
                                     {"constituents", Kind::Array},
                                     {"effective_footprint_hundredths_in", Kind::Array},
                                     {"height_hundredths_in", Kind::Integer},
                                     {"gross_hundredths_lb", Kind::Integer},
                                     {"tare_hundredths_lb", Kind::Integer},
                                     {"deck_count", Kind::Integer},
                                     {"cri", Kind::Integer},
                                     {"pallet_id", Kind::Text},
                                     {"allowed_orientations", Kind::Array},
                                     {"advisory_position", Kind::Object},
                                     {"stack_level", Kind::Integer}};
const vector<FieldRule> constituentRules = {{"source_row_id", Kind::Text}, {"native_uom", Kind::Text}, {"qty_native", Kind::Text}};
const vector<FieldRule> positionRules = {{"x_hundredths_in", Kind::Integer}, {"y_hundredths_in", Kind::Integer},
                                         {"x_extent_hundredths_in", Kind::Integer}, {"y_extent_hundredths_in", Kind::Integer},
                                         {"rotated", Kind::Boolean}};

bool hasKind(const nlohmann::json& value, Kind kind) {
    switch (kind) {
        case Kind::Text: return value.is_string() && !value.get<string>().empty();
        case Kind::Integer: return value.is_number_integer();
        case Kind::Boolean: return value.is_boolean();
        case Kind::Object: return value.is_object();
        case Kind::Array: return value.is_array();
        case Kind::IntegerOrNull: return value.is_null() || value.is_number_integer();
    }
    return false;
}

optional<UnitError> checkFields(const nlohmann::json& object, const vector<FieldRule>& rules, const string& path) {
    for (const FieldRule& rule : rules) {
        const string field = path + "." + rule.name;
        if (!object.contains(rule.name)) return UnitError{field, "", "required field missing"};
        if (!hasKind(object.at(rule.name), rule.kind)) return UnitError{field, object.at(rule.name).dump(), "wrong type"};
    }
    return nullopt;
}

bool containsFloat(const nlohmann::json& value) {
    if (value.is_number_float()) return true;
    if (value.is_structured()) {
        for (const auto& item : value) {
            if (containsFloat(item)) return true;
        }
    }
    return false;
}

}  // namespace

T3Projection projectForT3(const CandidateStore& store, const CandidateKey& key) {
    if (!store.isLive(key)) return {nullopt, MessageCode::E_VERDICT_KEY_MISMATCH};
    const CandidateContent& content = store.find(key)->content();
    map<string, const Placement*> positions;
    for (const Placement& placement : content.witness) positions[placement.unitId] = &placement;
    map<string, const StackedUnit*> stackedOf;
    for (const StackedUnit& stacked : content.stacked) stackedOf[stacked.unitId] = &stacked;

    CanonicalValue units = CanonicalValue::sortedArray();
    for (const HandlingUnitRecord& unit : content.handlingUnits) {
        if (unit.cargoForm == CargoForm::NeedsMapping) return {nullopt, MessageCode::E_CARGO_FORM_UNMAPPED};
        CanonicalValue constituents = CanonicalValue::sortedArray();
        for (const Constituent& part : unit.constituents) {
            constituents.push(CanonicalValue::object()
                                  .set("source_row_id", CanonicalValue::string(part.sourceRowId))
                                  .set("native_uom", CanonicalValue::string(part.nativeUom))
                                  .set("qty_native", CanonicalValue::quantity(part.quantity)));
        }
        CanonicalValue orientations = CanonicalValue::orderedArray({CanonicalValue::string("AS_GIVEN")});
        if (unit.rotationAllowed) orientations.push(CanonicalValue::string("QUARTER_TURN"));
        // A stacked unit takes its floor unit's corner and turn, with its own footprint.
        const auto onTop = stackedOf.find(unit.huId);
        const string floorUnit = onTop == stackedOf.end() ? unit.huId : onTop->second->baseUnitId;
        const int64_t level = onTop == stackedOf.end() ? 1 : onTop->second->level;
        const auto found = positions.find(floorUnit);
        CanonicalValue position = CanonicalValue::null();
        if (found != positions.end()) {
            const bool turned = found->second->rotated;
            const Hundredths xExtent = onTop == stackedOf.end() ? found->second->xExtent : (turned ? unit.footprintWidth : unit.footprintLength);
            const Hundredths yExtent = onTop == stackedOf.end() ? found->second->yExtent : (turned ? unit.footprintLength : unit.footprintWidth);
            position = CanonicalValue::object()
                           .set("x_hundredths_in", integerOf(found->second->x))
                           .set("y_hundredths_in", integerOf(found->second->y))
                           .set("x_extent_hundredths_in", integerOf(xExtent))
                           .set("y_extent_hundredths_in", integerOf(yExtent))
                           .set("rotated", CanonicalValue::boolean(turned));
        }
        units.push(CanonicalValue::object()
                       .set("hu_id", CanonicalValue::string(unit.huId))
                       .set("cargo_form", CanonicalValue::string(cargoFormName(unit.cargoForm)))
                       .set("constituents", std::move(constituents))
                       .set("effective_footprint_hundredths_in",
                            CanonicalValue::orderedArray({integerOf(unit.footprintLength), integerOf(unit.footprintWidth)}))
                       .set("height_hundredths_in", integerOf(unit.height))
                       .set("gross_hundredths_lb", integerOf(unit.gross))
                       .set("tare_hundredths_lb", integerOf(unit.tare))
                       .set("deck_count", CanonicalValue::integer(unit.deckCount))
                       .set("cri", CanonicalValue::integer(unit.cri))
                       .set("pallet_id", CanonicalValue::string(unit.palletId))
                       .set("allowed_orientations", std::move(orientations))
                       .set("advisory_position", std::move(position))
                       .set("stack_level", CanonicalValue::integer(level))
                       .set("stacked_on", onTop == stackedOf.end() ? CanonicalValue::null() : CanonicalValue::string(floorUnit)));
    }
    const CanonicalValue projection =
        CanonicalValue::object()
            .set("schema_version", CanonicalValue::string(t3ProjectionSchemaVersion))
            .set("candidate_key", CanonicalValue::object()
                                      .set("run_id", CanonicalValue::string(key.runId))
                                      .set("snapshot_fingerprint", CanonicalValue::string(key.snapshotFingerprint))
                                      .set("candidate_id", CanonicalValue::string(key.candidateId))
                                      .set("candidate_revision", CanonicalValue::integer(key.revision)))
            .set("slot", CanonicalValue::object()
                             .set("slot_id", CanonicalValue::string(content.slot.slotId))
                             .set("slot_position", CanonicalValue::integer(content.slot.slotPosition))
                             .set("equipment_type", CanonicalValue::string(content.slot.equipmentType))
                             .set("sequence_ordinal", content.slot.sequenceOrdinal ? CanonicalValue::integer(*content.slot.sequenceOrdinal)
                                                                                   : CanonicalValue::null())
                             .set("capability_fingerprint", CanonicalValue::string(content.slot.capabilityFingerprint)))
            .set("handling_units", std::move(units));
    const Parsed<string> text = canonicalJson(projection);
    if (!text.ok()) return {nullopt, MessageCode::E_INPUT_SCHEMA};
    return {*text.value, nullopt};
}

optional<UnitError> validateT3Projection(const string& json) {
    const nlohmann::json root = nlohmann::json::parse(json, nullptr, false);
    if (root.is_discarded() || !root.is_object()) return UnitError{"$", "", "not a JSON object"};
    if (containsFloat(root)) return UnitError{"$", "", "floating-point number refused"};
    if (optional<UnitError> error = checkFields(root, topRules, "$")) return error;
    if (root.at("schema_version") != t3ProjectionSchemaVersion) return UnitError{"$.schema_version", root.at("schema_version").dump(), "unknown version"};
    if (optional<UnitError> error = checkFields(root.at("candidate_key"), keyRules, "$.candidate_key")) return error;
    if (optional<UnitError> error = checkFields(root.at("slot"), slotRules, "$.slot")) return error;
    if (root.at("handling_units").empty()) return UnitError{"$.handling_units", "[]", "no handling unit"};
    size_t index = 0;
    for (const nlohmann::json& unit : root.at("handling_units")) {
        const string path = "$.handling_units[" + to_string(index++) + "]";
        if (!unit.is_object()) return UnitError{path, unit.dump(), "wrong type"};
        if (optional<UnitError> error = checkFields(unit, unitRules, path)) return error;
        if (unit.at("constituents").empty()) return UnitError{path + ".constituents", "[]", "no constituent"};
        size_t part = 0;
        for (const nlohmann::json& constituent : unit.at("constituents")) {
            const string partPath = path + ".constituents[" + to_string(part++) + "]";
            if (!constituent.is_object()) return UnitError{partPath, constituent.dump(), "wrong type"};
            if (optional<UnitError> error = checkFields(constituent, constituentRules, partPath)) return error;
        }
        if (optional<UnitError> error = checkFields(unit.at("advisory_position"), positionRules, path + ".advisory_position")) return error;
    }
    return nullopt;
}

}  // namespace ob::m6
