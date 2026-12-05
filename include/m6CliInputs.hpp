#pragma once

#include "m6LegacyRun.hpp"

#include <string>
#include <vector>

namespace ob::m6 {

struct CliInput {
    std::string path;
    std::string bytes;
};

struct CliInputs {
    LegacyInputPaths paths;
    CliInput params;
    CliInput product;
    CliInput pallets;
    CliInput layerSizes;
    CliInput assignedPallets;
    CliInput overrides;
    std::string trailer;
};

// One M6 run setting as the run uses it. Precedence (decided 5 Dec 2026), key by key: the code
// default, then the params file, then the run override file; an explicit 0 or false is a value.
struct EffectiveSetting {
    std::string key;        // dotted params path, e.g. "selection.maxDaysPulledForward"
    std::string valueJson;  // the value used, as JSON; null when there is none
    std::string source;     // "code-default", "params-file" or "run-override"
};

// The keys a run override file may set, each as a whole value. m6.v3Parameter is recorded only:
// the client solver's V3Parameter values never change an M6 decision.
const std::vector<std::string>& overridableSettings();

CliInput readCliInput(const std::string& path);
// Refuses a malformed params or override file, an override of any key outside
// overridableSettings(), and a value of the wrong type or range. `effective`, when given, receives
// every overridable setting in overridableSettings() order.
LegacyRunSettings cliLegacySettings(const CliInputs& inputs, RunConfig& run, std::vector<EffectiveSetting>* effective = nullptr);

}  // namespace ob::m6
