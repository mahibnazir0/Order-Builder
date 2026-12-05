#pragma once
// ============================================================================
// m6MachineJson.hpp - MOD-92: canonical JSON outputs and the semantic hash (OUT-03, LEDG-05, EXC-01).
//
// The semantic output is the canonical JSON of the board, the ledger, every candidate revision
// (units, constituents, legality, statuses), the proof IDs and the exceptions, plus the snapshot
// fingerprint, the configuration and the default-parameter record. Volatile fields (run ID,
// timestamps, durations, worker count, host, platform, paths) are left out of it and kept in the
// raw output. A run that hit the wall-clock safety stop is not replay-comparable.
// ============================================================================

#include "m6Board.hpp"
#include "m6Canonical.hpp"
#include "m6DefaultParameter.hpp"
#include "m6LedgerReport.hpp"
#include "m6RunOrchestrator.hpp"

#include <cstdint>
#include <string>

namespace ob::m6 {

inline constexpr const char* m6OutputSchemaVersion = "M6-OUT-0.1-PROPOSED";

struct RunVolatile {
    std::string runTimestamp;
    std::int64_t durationMilliseconds = 0;
    std::size_t workers = 1;
    std::string host;
    std::string platform;
};

struct RunOutputs {
    const RunResult& run;
    const RunConfig& config;
    const Board& board;
    const LedgerReport& ledger;
    const DefaultParameterRecord& defaultParameter;
};

CanonicalValue semanticOutput(const RunOutputs& outputs);
std::string semanticHash(const RunOutputs& outputs);
// The semantic output plus run_id and the volatile fields.
std::string rawOutputJson(const RunOutputs& outputs, const RunVolatile& volatileFields);
bool replayComparable(const RunResult& run);

}  // namespace ob::m6
