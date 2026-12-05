#pragma once
// ============================================================================
// m6M7Interface.hpp - MOD-81: what M7 calls, by full candidate key (CAND-02, CAND-03, spec 10.3).
//
// getCandidate, projectForT3, invalidate and replan, plus the intake of T3 verdicts and rejection
// notices. A key that is not a live revision of this run (another run, snapshot, candidate ID or an
// older revision) is refused with E_VERDICT_KEY_MISMATCH, logged, and changes nothing. A verdict
// never carries over to another run. M7 may not substitute a rearranged layout under a revision.
// ============================================================================

#include "m6Candidate.hpp"
#include "m6Diagnostics.hpp"
#include "m6Invalidation.hpp"
#include "m6RunLedger.hpp"
#include "m6T3Projection.hpp"

#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct IntakeResult {
    bool applied;
    std::vector<Message> messages;  // W_T3_REJECTED, or E_VERDICT_KEY_MISMATCH
    InvalidationResult invalidation;
};

class M7Interface {
public:
    M7Interface(CandidateStore& store, RunLedger& ledger) : store_(store), ledger_(ledger) {}

    // The exact live record, witness included; empty with the mismatch logged otherwise.
    const CandidateRecord* getCandidate(const CandidateKey& key);
    T3Projection projectForT3(const CandidateKey& key);
    InvalidationResult invalidate(const CandidateKey& key, const std::string& reason);
    Parsed<std::vector<LaneDate>> replan(const std::optional<RebuildScope>& scope, const CandidateKey& rejected,
                                         const std::vector<LaneDate>& runLaneDates);

    // A rejection invalidates the candidate, releases its holds and reports the cargo left unresolved.
    IntakeResult reportRejection(const CandidateKey& key);
    // An acceptance must carry the witness M6 handed over, unchanged; a different layout is refused.
    IntakeResult reportAcceptance(const CandidateKey& key, const std::vector<Placement>& layout);

    const std::vector<Message>& log() const { return log_; }

private:
    IntakeResult mismatch(const CandidateKey& key, const std::string& why);

    CandidateStore& store_;
    RunLedger& ledger_;
    std::vector<Message> log_;
};

}  // namespace ob::m6
