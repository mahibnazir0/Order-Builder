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
    std::string trailer;
};

CliInput readCliInput(const std::string& path);
LegacyRunSettings cliLegacySettings(const CliInputs& inputs, RunConfig& run);

}  // namespace ob::m6
