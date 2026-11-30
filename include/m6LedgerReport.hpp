#pragma once
// ============================================================================
// m6LedgerReport.hpp - MOD-91: the run-local ledger, source by source (OUT-02).
//
// Each source in its own native unit: opening, holds by date and candidate, published (0, not
// reported), not held with its reason, and unit loads only as a derived column. The invariant
// result is given per key and in total.
// ============================================================================

#include "m6RunOrchestrator.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct LedgerReportHold {
    CalendarDate departure;
    std::string candidateId;
    ExactQty quantity;
};

struct LedgerReportRow {
    std::string sourceRowId;
    std::string nativeUom;
    ExactQty opening;
    std::vector<LedgerReportHold> holds;
    ExactQty published;
    bool publicationReported;
    ExactQty unheld;
    std::string reason;  // empty when nothing is unheld
    std::string reasonDetail;
    std::optional<std::int64_t> openingUnitLoadHundredths;  // derived
    bool balances;
};

struct LedgerReport {
    std::vector<LedgerReportRow> rows;  // sorted by source, then unit
    bool allBalance;
};

LedgerReport buildLedgerReport(const RunResult& run, const RunInputs& inputs);
std::string renderLedgerReportText(const LedgerReport& report);

}  // namespace ob::m6
