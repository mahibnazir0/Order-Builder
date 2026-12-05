#include "m6Invalidation.hpp"

#include <algorithm>
#include <set>

using namespace std;

namespace ob::m6 {

namespace {

bool keyLess(const CandidateStore& store, const CandidateKey& left, const CandidateKey& right) {
    const CandidateContent& a = store.find(left)->content();
    const CandidateContent& b = store.find(right)->content();
    if (a.laneId != b.laneId) return a.laneId < b.laneId;
    if (a.departureDate != b.departureDate) return a.departureDate < b.departureDate;
    return left.candidateId < right.candidateId;
}

}  // namespace

InvalidationResult invalidate(CandidateStore& store, RunLedger& ledger, const CandidateKey& key, const string&) {
    InvalidationResult result;
    const CandidateRecord* record = store.find(key);
    if (record == nullptr) {
        result.notice = MessageCode::E_VERDICT_KEY_MISMATCH;
        return result;
    }
    if (!store.isLive(key)) {
        result.notice = MessageCode::X_INVALIDATION_REPEATED;
        return result;
    }
    const HoldOwner owner{key.candidateId, key.revision};
    result.released = ledger.keysHeldBy(owner);
    if (!result.released.empty()) ledger.release(owner);
    store.markStale(key);

    const string lane = record->content().laneId;
    const CalendarDate date = record->content().departureDate;
    const set<SourceKey> released(result.released.begin(), result.released.end());
    for (const CandidateKey& other : store.liveKeys()) {
        const CandidateContent& content = store.find(other)->content();
        bool affected = content.laneId == lane && date < content.departureDate;
        for (const SourceKey& source : ledger.keysHeldBy({other.candidateId, other.revision})) {
            affected = affected || released.count(source) > 0;
        }
        if (affected) result.affected.push_back(other);
    }
    sort(result.affected.begin(), result.affected.end(),
         [&](const CandidateKey& left, const CandidateKey& right) { return keyLess(store, left, right); });
    return result;
}

vector<Message> invalidateForChangedSources(CandidateStore& store, RunLedger& ledger, const vector<SourceKey>& changed) {
    vector<Message> messages;
    const set<SourceKey> changedSet(changed.begin(), changed.end());
    for (const CandidateKey& key : store.liveKeys()) {
        vector<string> touched;
        for (const SourceKey& source : ledger.keysHeldBy({key.candidateId, key.revision})) {
            if (changedSet.count(source) > 0) touched.push_back(source.sourceRowId);
        }
        if (touched.empty()) continue;
        const CandidateContent content = store.find(key)->content();
        invalidate(store, ledger, key, "E_STALE_REVISION");
        messages.push_back(Message{MessageCode::E_STALE_REVISION, content.laneId, content.departureDate, touched,
                                   {{"candidate_id", key.candidateId}, {"revision", to_string(key.revision)}}});
    }
    return messages;
}

vector<Message> invalidateForChangedSlots(CandidateStore& store, RunLedger& ledger, const vector<string>& slotIds,
                                          const vector<string>& capabilityFingerprints) {
    vector<Message> messages;
    for (const CandidateKey& key : store.liveKeys()) {
        const CandidateContent content = store.find(key)->content();
        const bool slotChanged = find(slotIds.begin(), slotIds.end(), content.slot.slotId) != slotIds.end();
        const bool capabilityChanged =
            find(capabilityFingerprints.begin(), capabilityFingerprints.end(), content.slot.capabilityFingerprint) != capabilityFingerprints.end();
        if (!slotChanged && !capabilityChanged) continue;
        invalidate(store, ledger, key, "E_STALE_REVISION");
        messages.push_back(Message{MessageCode::E_STALE_REVISION, content.laneId, content.departureDate, {},
                                   {{"candidate_id", key.candidateId}, {"cause", slotChanged ? "slot" : "capability"}}});
    }
    return messages;
}

Parsed<vector<LaneDate>> replanScope(const optional<RebuildScope>& scope, const LaneDate& rejected, const vector<LaneDate>& runLaneDates) {
    if (!scope) return Parsed<vector<LaneDate>>::failure("rebuild_scope", "", "X_CONFIGURATION_REFUSED: rebuild scope is not set (B1 open)");
    vector<LaneDate> covered;
    for (const LaneDate& laneDate : runLaneDates) {
        const bool sameDate = laneDate.second == rejected.second;
        if ((*scope == RebuildScope::LaneDate && sameDate && laneDate.first == rejected.first) ||
            (*scope == RebuildScope::AllLanesOnDate && sameDate)) {
            covered.push_back(laneDate);
        }
    }
    sort(covered.begin(), covered.end(), LaneDateLess());
    covered.erase(unique(covered.begin(), covered.end()), covered.end());
    return Parsed<vector<LaneDate>>::success(std::move(covered));
}

}  // namespace ob::m6
