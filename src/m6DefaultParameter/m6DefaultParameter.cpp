#include "m6DefaultParameter.hpp"

using namespace std;

namespace ob::m6 {

DefaultParameterRecord recordDefaultParameter(const optional<DefaultParameterInput>& input) {
    if (!input || input->name.empty()) return DefaultParameterRecord{false, "DEFAULT_PARAMETER_UNKNOWN", "", "", nullopt};
    return DefaultParameterRecord{true, input->name, input->value, input->source, input->overrideValue};
}

CanonicalValue defaultParameterValue(const DefaultParameterRecord& record) {
    return CanonicalValue::object()
        .set("known", CanonicalValue::boolean(record.known))
        .set("name", CanonicalValue::string(record.name))
        .set("value", CanonicalValue::string(record.value))
        .set("source", CanonicalValue::string(record.source))
        .set("override", record.overrideValue ? CanonicalValue::string(*record.overrideValue) : CanonicalValue::null())
        .set("precedence_applied", CanonicalValue::boolean(false));
}

}  // namespace ob::m6
