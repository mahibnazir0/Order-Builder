#include "m6Candidate.hpp"

#include "m6Canonical.hpp"

#include <algorithm>
#include <utility>

using namespace std;

namespace ob::m6 {

CandidateStore::CandidateStore(string runId, string snapshotFingerprint)
    : runId_(std::move(runId)), snapshotFingerprint_(std::move(snapshotFingerprint)) {}

Parsed<CandidateKey> CandidateStore::create(CandidateContent content) {
    const string id = candidateId(snapshotFingerprint_, content.laneId, content.departureDate, content.slot.slotId,
                                  content.slot.slotPosition);
    if (revisionsById_.count(id) > 0) return Parsed<CandidateKey>::failure("candidateId", id, "candidate already exists");
    CandidateKey key{runId_, snapshotFingerprint_, id, 1};
    const FloorVerdict floor = content.legality.geometryResult;
    records_.push_back(CandidateRecord(key, std::move(content), floor));
    revisionsById_[id].push_back(records_.size() - 1);
    return Parsed<CandidateKey>::success(std::move(key));
}

Parsed<CandidateKey> CandidateStore::revise(const CandidateKey& current, CandidateContent content) {
    if (find(current) == nullptr || latest(current.candidateId) != find(current)) {
        return Parsed<CandidateKey>::failure("candidateKey", current.candidateId, "not the latest revision");
    }
    const string id = candidateId(snapshotFingerprint_, content.laneId, content.departureDate, content.slot.slotId,
                                  content.slot.slotPosition);
    if (id != current.candidateId) {
        return Parsed<CandidateKey>::failure("candidateId", id, "a revision keeps its lane, date, slot and position");
    }
    findMutable(current)->statuses_.stale = true;
    CandidateKey key{runId_, snapshotFingerprint_, id, current.revision + 1};
    const FloorVerdict floor = content.legality.geometryResult;
    records_.push_back(CandidateRecord(key, std::move(content), floor));
    revisionsById_[id].push_back(records_.size() - 1);
    return Parsed<CandidateKey>::success(std::move(key));
}

bool CandidateStore::markStale(const CandidateKey& key) {
    CandidateRecord* record = findMutable(key);
    if (record == nullptr) return false;
    record->statuses_.stale = true;
    return true;
}

const CandidateRecord* CandidateStore::find(const CandidateKey& key) const {
    if (key.runId != runId_ || key.snapshotFingerprint != snapshotFingerprint_) return nullptr;
    const auto found = revisionsById_.find(key.candidateId);
    if (found == revisionsById_.end()) return nullptr;
    for (const size_t index : found->second) {
        if (records_[index].key_.revision == key.revision) return &records_[index];
    }
    return nullptr;
}

CandidateRecord* CandidateStore::findMutable(const CandidateKey& key) {
    return const_cast<CandidateRecord*>(static_cast<const CandidateStore*>(this)->find(key));
}

const CandidateRecord* CandidateStore::latest(const string& id) const {
    const auto found = revisionsById_.find(id);
    return found == revisionsById_.end() ? nullptr : &records_[found->second.back()];
}

bool CandidateStore::isLive(const CandidateKey& key) const {
    const CandidateRecord* record = find(key);
    return record != nullptr && !record->statuses_.stale && latest(key.candidateId) == record;
}

vector<CandidateKey> CandidateStore::liveKeys() const {
    vector<CandidateKey> keys;
    for (const auto& [id, indices] : revisionsById_) {
        const CandidateRecord& record = records_[indices.back()];
        if (!record.statuses_.stale) keys.push_back(record.key_);
    }
    return keys;
}

optional<MessageCode> T3VerdictIntake::apply(CandidateStore& store, const CandidateKey& key, T3Verdict verdict) {
    if (!store.isLive(key)) return MessageCode::E_VERDICT_KEY_MISMATCH;
    CandidateRecord* record = store.findMutable(key);
    if (record->statuses_.t3 != T3Status::Pending) return MessageCode::E_VERDICT_KEY_MISMATCH;
    record->statuses_.t3 = verdict == T3Verdict::Accepted ? T3Status::Accepted : T3Status::Rejected;
    return nullopt;
}

optional<UnitError> PublicationReport::reportPublished(CandidateStore& store, const CandidateKey& key) {
    CandidateRecord* record = store.findMutable(key);
    if (record == nullptr) return UnitError{"candidateKey", key.candidateId, "unknown candidate"};
    if (record->statuses_.stale) return UnitError{"candidateKey", key.candidateId, "stale revision cannot be published"};
    if (record->statuses_.t3 == T3Status::Rejected) {
        return UnitError{"candidateKey", key.candidateId, "rejected candidate cannot be published"};
    }
    record->statuses_.publication = PublicationStatus::Published;
    return nullopt;
}

}  // namespace ob::m6
