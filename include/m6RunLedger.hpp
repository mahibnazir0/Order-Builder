#pragma once
// ============================================================================
// m6RunLedger.hpp - MOD-70: the run-local quantity ledger (LEDG-01, LEDG-02, LEDG-04, spec 6.1).
//
// Keyed by (run, snapshot, source row, native unit). Per key, after every commit:
//   opening = sum of active holds + published + unheld, every term >= 0.
// Quantities are exact native decimals; unit-load fractions are derived elsewhere, never stored.
// Publication is reported by another interface, so published stays 0 and NOT_REPORTED in M6.
// A new ledger starts empty: nothing is inherited from another run (N-01).
// ============================================================================

#include "m6Units.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct SourceKey {
    std::string sourceRowId;
    std::string nativeUom;

    friend bool operator<(const SourceKey& left, const SourceKey& right) {
        return left.sourceRowId != right.sourceRowId ? left.sourceRowId < right.sourceRowId : left.nativeUom < right.nativeUom;
    }
    friend bool operator==(const SourceKey& left, const SourceKey& right) {
        return left.sourceRowId == right.sourceRowId && left.nativeUom == right.nativeUom;
    }
};

struct HoldOwner {
    std::string candidateId;
    std::int64_t revision;

    friend bool operator<(const HoldOwner& left, const HoldOwner& right) {
        return left.candidateId != right.candidateId ? left.candidateId < right.candidateId : left.revision < right.revision;
    }
    friend bool operator==(const HoldOwner& left, const HoldOwner& right) {
        return left.candidateId == right.candidateId && left.revision == right.revision;
    }
};

struct Hold {
    HoldOwner owner;
    CalendarDate departure;
    ExactQty quantity;
    std::vector<std::string> unitIds;  // the physical handling units the quantity comes from
};

struct LedgerEntry {
    ExactQty opening;
    std::vector<Hold> holds;  // active holds, in commit order
    ExactQty heldTotal;
    ExactQty published;        // 0: publication is not reported in M6
    bool publicationReported;  // false: NOT_REPORTED
    ExactQty unheld;
    std::uint64_t changedAtVersion;
};

struct HoldLine {
    SourceKey source;
    ExactQty quantity;
    std::vector<std::string> unitIds = {};  // physical handling units; each may be held once at a time
};

struct HoldClaim {
    HoldOwner owner;
    CalendarDate departure;
    std::vector<HoldLine> lines;
};

enum class LedgerRefusal {
    None,
    UnknownSource,
    NotPositive,
    OverHold,
    StaleVersion,
    DuplicateOwner,
    UnknownOwner,
    UnitAlreadyHeld,
    InvariantBroken,
    Overflow,
};

struct CommitResult {
    bool committed;
    std::uint64_t version;  // after the commit, or unchanged when refused
    LedgerRefusal refusal;
    std::string detail;
};

struct InvariantReport {
    bool holds;                          // true when every key balances
    std::vector<SourceKey> brokenKeys;   // sorted
};

class RunLedgerTestAccess;

class RunLedger {
public:
    RunLedger(std::string runId, std::string snapshotId);

    // Refuses a negative opening and a key opened twice.
    std::optional<UnitError> open(const SourceKey& source, const ExactQty& opening);

    std::uint64_t version() const { return version_; }
    const std::string& runId() const { return runId_; }
    const std::string& snapshotId() const { return snapshotId_; }

    // Atomic: every line is held or none is. Refused when any line is not positive or exceeds the
    // key's unheld quantity, when a claimed key changed after `readVersion`, when the owner already
    // holds, or when the invariant is broken anywhere before the commit.
    CommitResult hold(const HoldOwner& owner, CalendarDate departure, const std::vector<HoldLine>& lines,
                      std::uint64_t readVersion);
    // Several claims (a lane-date's trucks) as one commit: all are held and the version moves by
    // one, or none is and nothing changes. A physical unit already held, or named twice across the
    // claims, refuses the whole batch even when the amounts would balance.
    CommitResult holdAll(const std::vector<HoldClaim>& claims, std::uint64_t readVersion);
    bool isUnitHeld(const std::string& unitId) const { return heldUnits_.count(unitId) > 0; }
    // Releases every hold of `owner`; refused when it holds nothing.
    CommitResult release(const HoldOwner& owner);

    const LedgerEntry* entry(const SourceKey& source) const;
    const std::map<SourceKey, LedgerEntry>& entries() const { return entries_; }
    std::vector<SourceKey> keysHeldBy(const HoldOwner& owner) const;
    InvariantReport checkInvariant() const;

private:
    friend class RunLedgerTestAccess;  // defined only in the tests
    std::optional<CommitResult> refuseIfBroken() const;
    CommitResult refused(LedgerRefusal refusal, std::string detail) const;

    std::string runId_;
    std::string snapshotId_;
    std::uint64_t version_ = 0;
    std::map<SourceKey, LedgerEntry> entries_;
    std::map<HoldOwner, std::vector<SourceKey>> owners_;
    std::map<std::string, HoldOwner> heldUnits_;  // physical unit -> the owner holding it
};

}  // namespace ob::m6
