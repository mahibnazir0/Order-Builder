#include "m6M7Interface.hpp"

using namespace std;

namespace ob::m6 {

namespace {

bool sameLayout(const vector<Placement>& left, const vector<Placement>& right) {
    if (left.size() != right.size()) return false;
    for (size_t index = 0; index < left.size(); ++index) {
        const Placement& a = left[index];
        const Placement& b = right[index];
        if (a.unitId != b.unitId || a.x != b.x || a.y != b.y || a.xExtent != b.xExtent || a.yExtent != b.yExtent || a.rotated != b.rotated) {
            return false;
        }
    }
    return true;
}

}  // namespace

IntakeResult M7Interface::mismatch(const CandidateKey& key, const string& why) {
    Message message{MessageCode::E_VERDICT_KEY_MISMATCH, "", nullopt, {},
                    {{"run_id", key.runId}, {"candidate_id", key.candidateId}, {"revision", to_string(key.revision)}, {"why", why}}};
    log_.push_back(message);
    return IntakeResult{false, {std::move(message)}, {}};
}

const CandidateRecord* M7Interface::getCandidate(const CandidateKey& key) {
    if (!store_.isLive(key)) {
        mismatch(key, "not a live revision of this run");
        return nullptr;
    }
    return store_.find(key);
}

T3Projection M7Interface::projectForT3(const CandidateKey& key) {
    const T3Projection projection = ob::m6::projectForT3(store_, key);
    if (projection.refusal == MessageCode::E_VERDICT_KEY_MISMATCH) mismatch(key, "projection of a key that is not live");
    return projection;
}

InvalidationResult M7Interface::invalidate(const CandidateKey& key, const string& reason) {
    InvalidationResult result = ob::m6::invalidate(store_, ledger_, key, reason);
    if (result.notice == MessageCode::E_VERDICT_KEY_MISMATCH) mismatch(key, "invalidation of an unknown key");
    return result;
}

Parsed<vector<LaneDate>> M7Interface::replan(const optional<RebuildScope>& scope, const CandidateKey& rejected,
                                             const vector<LaneDate>& runLaneDates) {
    const CandidateRecord* record = store_.find(rejected);
    if (record == nullptr) {
        mismatch(rejected, "replan for an unknown key");
        return Parsed<vector<LaneDate>>::failure("candidateKey", rejected.candidateId, "E_VERDICT_KEY_MISMATCH");
    }
    return replanScope(scope, {record->content().laneId, record->content().departureDate}, runLaneDates);
}

IntakeResult M7Interface::reportRejection(const CandidateKey& key) {
    if (!store_.isLive(key)) return mismatch(key, "rejection for a key that is not live");
    const CandidateContent content = store_.find(key)->content();
    T3VerdictIntake::apply(store_, key, T3Verdict::Rejected);
    IntakeResult result{true, {}, ob::m6::invalidate(store_, ledger_, key, "W_T3_REJECTED")};
    vector<string> unresolved;
    for (const SourceKey& source : result.invalidation.released) unresolved.push_back(source.sourceRowId);
    result.messages.push_back(Message{MessageCode::W_T3_REJECTED, content.laneId, content.departureDate, unresolved,
                                      {{"candidate_id", key.candidateId}, {"revision", to_string(key.revision)}}});
    log_.push_back(result.messages.back());
    return result;
}

IntakeResult M7Interface::reportAcceptance(const CandidateKey& key, const vector<Placement>& layout) {
    if (!store_.isLive(key)) return mismatch(key, "acceptance for a key that is not live");
    if (!sameLayout(layout, store_.find(key)->content().witness)) return mismatch(key, "layout differs from the revision's witness");
    T3VerdictIntake::apply(store_, key, T3Verdict::Accepted);
    return IntakeResult{true, {}, {}};
}

}  // namespace ob::m6
