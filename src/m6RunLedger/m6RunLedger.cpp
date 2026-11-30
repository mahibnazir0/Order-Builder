#include "m6RunLedger.hpp"

#include <algorithm>
#include <set>
#include <utility>

using namespace std;

namespace ob::m6 {

namespace {

const ExactQty zero = *ExactQty::parse("0").value;

bool entryBalances(const LedgerEntry& entry) {
    optional<ExactQty> held = zero;
    for (const Hold& hold : entry.holds) {
        if (!hold.quantity.isNegative() && held) held = held->plus(hold.quantity);
        else held = nullopt;
    }
    if (!held || *held != entry.heldTotal) return false;
    if (entry.opening.isNegative() || entry.heldTotal.isNegative() || entry.published.isNegative() || entry.unheld.isNegative()) {
        return false;
    }
    const optional<ExactQty> withPublished = entry.heldTotal.plus(entry.published);
    const optional<ExactQty> total = withPublished ? withPublished->plus(entry.unheld) : nullopt;
    return total && *total == entry.opening;
}

}  // namespace

RunLedger::RunLedger(string runId, string snapshotId) : runId_(std::move(runId)), snapshotId_(std::move(snapshotId)) {}

optional<UnitError> RunLedger::open(const SourceKey& source, const ExactQty& opening) {
    if (opening.isNegative()) return UnitError{"opening", opening.canonicalText(), "negative opening quantity"};
    if (entries_.count(source) > 0) return UnitError{"source", source.sourceRowId, "source opened twice"};
    entries_.emplace(source, LedgerEntry{opening, {}, zero, zero, false, opening, version_});
    return nullopt;
}

CommitResult RunLedger::refused(LedgerRefusal refusal, string detail) const {
    return CommitResult{false, version_, refusal, std::move(detail)};
}

optional<CommitResult> RunLedger::refuseIfBroken() const {
    const InvariantReport report = checkInvariant();
    if (report.holds) return nullopt;
    return refused(LedgerRefusal::InvariantBroken, "invariant broken at " + report.brokenKeys.front().sourceRowId);
}

// Each commit first checks the invariant over every key, so a corruption from any cause is caught
// at the next commit. A validated hold or a release keeps every key balanced by construction: a
// line never exceeds unheld, and held + unheld stays equal to the opening.
CommitResult RunLedger::hold(const HoldOwner& owner, CalendarDate departure, const vector<HoldLine>& lines,
                             uint64_t readVersion) {
    if (optional<CommitResult> broken = refuseIfBroken()) return *broken;
    if (owners_.count(owner) > 0) return refused(LedgerRefusal::DuplicateOwner, owner.candidateId);
    if (lines.empty()) return refused(LedgerRefusal::NotPositive, "no lines");

    // Validate every line against the state as it would be after the earlier lines, so two lines
    // on one key are checked together; nothing is written until all pass.
    map<SourceKey, ExactQty> claimed;
    for (const HoldLine& line : lines) {
        const auto found = entries_.find(line.source);
        if (found == entries_.end()) return refused(LedgerRefusal::UnknownSource, line.source.sourceRowId);
        if (line.quantity.isNegative() || line.quantity.isZero()) return refused(LedgerRefusal::NotPositive, line.source.sourceRowId);
        if (found->second.changedAtVersion > readVersion || readVersion > version_) {
            return refused(LedgerRefusal::StaleVersion, line.source.sourceRowId);
        }
        const auto [slot, inserted] = claimed.emplace(line.source, zero);
        const optional<ExactQty> total = slot->second.plus(line.quantity);
        if (!total) return refused(LedgerRefusal::Overflow, line.source.sourceRowId);
        slot->second = *total;
        if (found->second.unheld < slot->second) return refused(LedgerRefusal::OverHold, line.source.sourceRowId);
    }

    const uint64_t next = version_ + 1;
    vector<SourceKey> keys;
    for (const HoldLine& line : lines) {
        LedgerEntry& entry = entries_.at(line.source);
        entry.holds.push_back(Hold{owner, departure, line.quantity});
        entry.heldTotal = *entry.heldTotal.plus(line.quantity);
        entry.unheld = *entry.unheld.minus(line.quantity);
        entry.changedAtVersion = next;
        if (find(keys.begin(), keys.end(), line.source) == keys.end()) keys.push_back(line.source);
    }
    owners_.emplace(owner, std::move(keys));
    version_ = next;
    return CommitResult{true, version_, LedgerRefusal::None, ""};
}

CommitResult RunLedger::release(const HoldOwner& owner) {
    if (optional<CommitResult> broken = refuseIfBroken()) return *broken;
    const auto found = owners_.find(owner);
    if (found == owners_.end()) return refused(LedgerRefusal::UnknownOwner, owner.candidateId);
    const uint64_t next = version_ + 1;
    for (const SourceKey& key : found->second) {
        LedgerEntry& entry = entries_.at(key);
        vector<Hold> kept;
        for (Hold& hold : entry.holds) {
            if (hold.owner == owner) {
                entry.heldTotal = *entry.heldTotal.minus(hold.quantity);
                entry.unheld = *entry.unheld.plus(hold.quantity);
            } else {
                kept.push_back(std::move(hold));
            }
        }
        entry.holds = std::move(kept);
        entry.changedAtVersion = next;
    }
    owners_.erase(found);
    version_ = next;
    return CommitResult{true, version_, LedgerRefusal::None, ""};
}

const LedgerEntry* RunLedger::entry(const SourceKey& source) const {
    const auto found = entries_.find(source);
    return found == entries_.end() ? nullptr : &found->second;
}

vector<SourceKey> RunLedger::keysHeldBy(const HoldOwner& owner) const {
    const auto found = owners_.find(owner);
    if (found == owners_.end()) return {};
    vector<SourceKey> keys = found->second;
    sort(keys.begin(), keys.end());
    return keys;
}

InvariantReport RunLedger::checkInvariant() const {
    InvariantReport report{true, {}};
    for (const auto& [key, entry] : entries_) {
        if (!entryBalances(entry)) {
            report.holds = false;
            report.brokenKeys.push_back(key);
        }
    }
    return report;
}

}  // namespace ob::m6
