#pragma once
// ============================================================================
// m6Candidate.hpp - MOD-80: immutable candidate records with the full key (CAND-01, CAND-02).
//
// A revision's content never changes; any change is a new revision and the old one goes stale but
// stays kept for replay. The four statuses are separate fields and never merge. M6 has no way to
// set t3 = ACCEPTED or publication = PUBLISHED: only the T3 verdict intake (M7's side, MOD-81)
// and the publication report can, through the friend classes below.
// ============================================================================

#include "m6Diagnostics.hpp"
#include "m6FloorChecker.hpp"
#include "m6LayoutValidator.hpp"
#include "m6Units.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

struct CandidateKey {
    std::string runId;
    std::string snapshotFingerprint;
    std::string candidateId;
    std::int64_t revision;

    friend bool operator==(const CandidateKey& left, const CandidateKey& right) {
        return left.runId == right.runId && left.snapshotFingerprint == right.snapshotFingerprint &&
               left.candidateId == right.candidateId && left.revision == right.revision;
    }
    friend bool operator!=(const CandidateKey& left, const CandidateKey& right) { return !(left == right); }
};

enum class ServiceClass { MustGo, CanGo };
enum class HoldReason { Due, EarlyFiller };
enum class CargoForm { WholeUnitLoad, PartialUnitLoadOnDeck, NeedsMapping };
enum class BindingMeasure { Cube, Weight };
enum class DateStatus { Authorized, NotRequested };

struct Constituent {
    std::string sourceRowId;
    std::string nativeUom;
    ExactQty quantity;
    std::optional<CalendarDate> available;
    CalendarDate originalDue;
    ServiceClass serviceClass;  // for this candidate's departure
    HoldReason reason;
};

struct HandlingUnitRecord {
    std::string huId;
    CargoForm cargoForm;
    std::vector<Constituent> constituents;
    Hundredths footprintLength;
    Hundredths footprintWidth;
    Hundredths height;
    Hundredths gross;  // 0.01 lb
    Hundredths tare;   // 0.01 lb
    std::int64_t deckCount;
    int cri = 0;                   // 0: blank in the product master
    bool rotationAllowed = false;  // the quarter turn is an allowed orientation
    std::string palletId = "";     // the assigned pallet variant, kept through to the handoff
};

struct DateAuthority {
    std::string requestedSource;  // "UNMAPPED" in legacy mode
    std::string ctlResult;
    DateStatus status;
};

struct SlotRecord {
    std::string slotId;
    std::int64_t slotPosition;
    std::string equipmentType;
    std::optional<std::int64_t> sequenceOrdinal;
    std::string capabilityFingerprint;
};

struct Legality {
    bool payloadOk;
    FloorVerdict geometryResult;
    bool unitLoadCapOk;
    bool segregationOk;
};

// A unit standing on another unit instead of on the floor. The floor witness names only the unit
// at the bottom of each position (level 1); a stacked unit takes that position, in the same
// orientation, at `level` (2 directly on the floor unit, 3 above that).
struct StackedUnit {
    std::string unitId;
    std::string baseUnitId;  // the floor unit of the position
    std::int64_t level;
};

struct CandidateContent {
    std::string laneId;
    CalendarDate departureDate;
    DateAuthority dateAuthority;
    SlotRecord slot;
    BindingMeasure bindingMeasure;
    std::vector<HandlingUnitRecord> handlingUnits;
    Legality legality;
    std::string geometryProofId;
    std::vector<Placement> witness;  // floor units only
    std::vector<StackedUnit> stacked{};  // every other unit, by position and level
};

enum class T3Status { Pending, Accepted, Rejected };
enum class PublicationStatus { NotPublished, Published };
enum class HostCommitment { NotReported, Reported };

struct CandidateStatuses {
    FloorVerdict m6Floor;
    T3Status t3 = T3Status::Pending;
    PublicationStatus publication = PublicationStatus::NotPublished;
    HostCommitment hostCommitment = HostCommitment::NotReported;
    bool stale = false;
};

class CandidateRecord {
public:
    const CandidateKey& key() const { return key_; }
    const CandidateContent& content() const { return content_; }
    const CandidateStatuses& statuses() const { return statuses_; }

private:
    friend class CandidateStore;
    friend class T3VerdictIntake;
    friend class PublicationReport;
    CandidateRecord(CandidateKey key, CandidateContent content, FloorVerdict floor)
        : key_(std::move(key)), content_(std::move(content)), statuses_{floor} {}
    CandidateKey key_;
    CandidateContent content_;
    CandidateStatuses statuses_;
};

// Every candidate revision of one run. Records live in a deque, so a pointer from find() stays
// valid while the store lives; the store holds no pointers of its own, so copying it is safe.
class CandidateStore {
public:
    CandidateStore(std::string runId, std::string snapshotFingerprint);

    // Revision 1, with candidate_id from (snapshot, lane, date, slot, position). Refused when that
    // candidate already exists.
    Parsed<CandidateKey> create(CandidateContent content);
    // Revision N + 1 of the latest revision, stale or not (a replan after invalidation); the old
    // revision is marked stale and kept. Refused for an older revision or an unknown key.
    Parsed<CandidateKey> revise(const CandidateKey& current, CandidateContent content);
    // Marks a revision stale (invalidated). False for an unknown key; idempotent otherwise.
    bool markStale(const CandidateKey& key);

    const CandidateRecord* find(const CandidateKey& key) const;
    const CandidateRecord* latest(const std::string& candidateId) const;
    // A live revision of this run: known, not stale, the latest of its candidate.
    bool isLive(const CandidateKey& key) const;
    std::vector<CandidateKey> liveKeys() const;  // sorted by candidate ID
    const std::string& runId() const { return runId_; }
    const std::string& snapshotFingerprint() const { return snapshotFingerprint_; }

private:
    friend class T3VerdictIntake;
    friend class PublicationReport;
    CandidateRecord* findMutable(const CandidateKey& key);

    std::string runId_;
    std::string snapshotFingerprint_;
    std::deque<CandidateRecord> records_;
    std::map<std::string, std::vector<std::size_t>> revisionsById_;  // candidate ID -> record indices
};

enum class T3Verdict { Accepted, Rejected };

// Applies a real T3 verdict reported by M7. Only a key matching a live revision of this store's
// run is applied; anything else returns E_VERDICT_KEY_MISMATCH and changes nothing. A verdict
// never carries over to another run, even with the same candidate ID.
class T3VerdictIntake {
public:
    static std::optional<MessageCode> apply(CandidateStore& store, const CandidateKey& key, T3Verdict verdict);
};

// The publication report from the responsible interface (N-02). Refuses a stale, rejected or
// unknown candidate, so neither can advance to PUBLISHED.
class PublicationReport {
public:
    static std::optional<UnitError> reportPublished(CandidateStore& store, const CandidateKey& key);
};

}  // namespace ob::m6
