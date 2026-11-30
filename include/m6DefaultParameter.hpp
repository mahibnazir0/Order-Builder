#pragma once
// ============================================================================
// m6DefaultParameter.hpp - MOD-13: the UI default parameter as a run records it (IN-06).
//
// Recorded with its name, value, source and any override. Until the parameter is known the
// record says DEFAULT_PARAMETER_UNKNOWN. Precedence between default and override is not applied:
// it is open (A1), so an override is recorded and never used.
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
CanonicalValue defaultParameterValue(const DefaultParameterRecord& record);

}  // namespace ob::m6
