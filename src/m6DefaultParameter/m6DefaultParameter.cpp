#include "m6DefaultParameter.hpp"

using namespace std;

namespace ob::m6 {

DefaultParameterRecord recordDefaultParameter(const optional<DefaultParameterInput>& input) {
    if (!input || input->name.empty()) return DefaultParameterRecord{false, "DEFAULT_PARAMETER_UNKNOWN", "", "", nullopt};
    return DefaultParameterRecord{true, input->name, input->value, input->source, input->overrideValue};
}

string effectiveDefaultParameterValue(const DefaultParameterRecord& record) {
    if (!record.known) return "";
    return record.overrideValue ? *record.overrideValue : record.value;
}

string effectiveDefaultParameterSource(const DefaultParameterRecord& record) {
    if (!record.known) return "";
    return record.overrideValue ? "run-override" : record.source;
}

CanonicalValue defaultParameterValue(const DefaultParameterRecord& record) {
    CanonicalValue value = CanonicalValue::object()
                               .set("known", CanonicalValue::boolean(record.known))
                               .set("name", CanonicalValue::string(record.name))
                               .set("value", CanonicalValue::string(record.value))
                               .set("source", CanonicalValue::string(record.source))
                               .set("override", record.overrideValue ? CanonicalValue::string(*record.overrideValue) : CanonicalValue::null())
                               .set("precedence_applied", CanonicalValue::boolean(record.known));
    // An unknown parameter keeps the record it always had, so runs without one hash as before.
    if (record.known) {
        value.set("effective_value", CanonicalValue::string(effectiveDefaultParameterValue(record)))
            .set("effective_source", CanonicalValue::string(effectiveDefaultParameterSource(record)));
    }
    return value;
}

}  // namespace ob::m6
