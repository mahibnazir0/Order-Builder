#include "m6LedgerReport.hpp"

#include "m6Board.hpp"

#include <sstream>

using namespace std;

namespace ob::m6 {

namespace {

string reasonText(const string& reason) {
    if (reason == "NOT_YET_AVAILABLE") return "not yet available";
    if (reason == "NO_AUTHORIZED_SLOT") return "no authorized slot on its lane";
    if (reason == "NO_ROOM_IN_SLOTS") return "no room in the authorized slots";
    if (reason == "QUARANTINED") return "quarantined: no single lane key";
    return reason;
}

}  // namespace

LedgerReport buildLedgerReport(const RunResult& run, const RunInputs& inputs) {
    LedgerReport report{{}, run.ledger.checkInvariant().holds};
    const InvariantReport invariant = run.ledger.checkInvariant();
    for (const auto& [key, entry] : run.ledger.entries()) {
        LedgerReportRow row{key.sourceRowId, key.nativeUom, entry.opening, {}, entry.published, entry.publicationReported, entry.unheld,
                            "", "", nullopt, true};
        for (const SourceKey& broken : invariant.brokenKeys) row.balances = row.balances && !(broken == key);
        for (const Hold& hold : entry.holds) row.holds.push_back({hold.departure, hold.owner.candidateId, hold.quantity});
        for (const NotHeld& notHeld : run.notHeld) {
            if (notHeld.sourceRowId == key.sourceRowId) row.reason = reasonText(notHeld.reason);
        }
        for (const PlanSource& source : inputs.sources) {
            if (source.sourceRowId != key.sourceRowId || source.nativeUom != key.nativeUom) continue;
            if (source.model.casesPerUnitLoad > 0 && entry.opening.scale() == 0) {
                row.openingUnitLoadHundredths = entry.opening.digits() * 100 / source.model.casesPerUnitLoad;
            }
            if (!row.reason.empty() && source.available) {
                row.reasonDetail = "available " + isoText(*source.available) + ", due " + isoText(source.due);
            }
        }
        report.rows.push_back(std::move(row));
    }
    return report;
}

string renderLedgerReportText(const LedgerReport& report) {
    ostringstream text;
    text << "RUN-LOCAL QUANTITY LEDGER - opening = held + published + not held\n";
    for (const LedgerReportRow& row : report.rows) {
        text << row.sourceRowId << " [" << row.nativeUom << "] opening " << row.opening.canonicalText();
        if (row.openingUnitLoadHundredths) text << " (" << hundredthsText(*row.openingUnitLoadHundredths) << " UL derived)";
        for (const LedgerReportHold& hold : row.holds) {
            text << " | held " << hold.quantity.canonicalText() << " on " << isoText(hold.departure) << " by " << hold.candidateId.substr(0, 12);
        }
        text << " | published " << row.published.canonicalText() << (row.publicationReported ? "" : " (NOT_REPORTED)") << " | not held "
             << row.unheld.canonicalText();
        if (!row.reason.empty()) text << " (" << row.reason << (row.reasonDetail.empty() ? "" : ": " + row.reasonDetail) << ")";
        text << " | invariant " << (row.balances ? "OK" : "BROKEN") << "\n";
    }
    text << "invariant over all keys: " << (report.allBalance ? "OK" : "BROKEN") << "\n";
    return text.str();
}

}  // namespace ob::m6
