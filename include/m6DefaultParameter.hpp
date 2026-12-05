#pragma once
// ============================================================================
// m6DefaultParameter.hpp - MOD-13: the UI default parameter as a run records it (IN-06).
//
// Recorded with its name, value, source and any override. Until the parameter is known the
// record says DEFAULT_PARAMETER_UNKNOWN. Precedence (decided 5 Dec 2026): code default < params
// file < run override, so a known parameter's effective value is its override when one is given,
// an explicit "0" included, else its value.
// ============================================================================

#include "m6Canonical.hpp"

#include <optional>
#include <string>

namespace ob::m6 {

struct DefaultParameterInput {
    std::string name;
    std::string value;
    std::string source;
    std::optional<std::string> overrideValue;
};

struct DefaultParameterRecord {
    bool known;
    std::string name;  // DEFAULT_PARAMETER_UNKNOWN when not known
    std::string value;
    std::string source;
    std::optional<std::string> overrideValue;
};

DefaultParameterRecord recordDefaultParameter(const std::optional<DefaultParameterInput>& input);
// The value a run uses and where it came from: the override ("run-override") when given, else the
// recorded value and source. Empty for an unknown parameter.
std::string effectiveDefaultParameterValue(const DefaultParameterRecord& record);
std::string effectiveDefaultParameterSource(const DefaultParameterRecord& record);
CanonicalValue defaultParameterValue(const DefaultParameterRecord& record);

}  // namespace ob::m6
