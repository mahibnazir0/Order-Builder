// MOD-80 m6Candidate: immutable revisions, the full key and four separate statuses.
#include "doctest.h"
#include "m6Candidate.hpp"
#include "m6Fixtures.hpp"

#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace std;
using namespace ob::m6;
using m6Fixtures::cases;

static_assert(!is_constructible_v<CandidateRecord, CandidateKey, CandidateContent, FloorVerdict>,
              "UT-80-05: only the store makes candidate records");
static_assert(is_const_v<remove_reference_t<decltype(declval<const CandidateRecord&>().statuses())>>,
              "UT-80-05: statuses are read-only outside the store, intake and publication report");
static_assert(is_const_v<remove_reference_t<decltype(declval<const CandidateRecord&>().content())>>,
              "UT-80-02: content is read-only");

namespace {

const CalendarDate friday = m6Fixtures::day7D;

HandlingUnitRecord unitLoad(const string& huId, const string& source, const char* casesText, CalendarDate due,
                            ServiceClass serviceClass, HoldReason reason) {
    return HandlingUnitRecord{huId, CargoForm::WholeUnitLoad,
                              {{source, "CS", cases(casesText), friday, due, serviceClass, reason}},
                              Hundredths(4800), Hundredths(4000), Hundredths(5000), Hundredths(22000), Hundredths(1000), 1};
}

// UFX-7D Friday L1: 8 unit loads of A-001 (due), 2 of F-002 (early filler).
CandidateContent fridayL1() {
    CandidateContent content{"L1",
                             friday,
                             {"UNMAPPED", "AUTHORIZED", DateStatus::Authorized},
                             {"SLOT-L1-1", 0, "53FT", nullopt, "capability-fp"},
                             BindingMeasure::Cube,
                             {},
                             {true, FloorVerdict::Fits, true, true},
                             "proof-1",
                             {}};
    for (int index = 1; index <= 8; ++index) {
        content.handlingUnits.push_back(unitLoad("A-001-" + to_string(index), "A-001", "10", friday, ServiceClass::MustGo, HoldReason::Due));
    }
    for (int index = 1; index <= 2; ++index) {
        content.handlingUnits.push_back(unitLoad("F-002-" + to_string(index), "F-002", "10", addDays(friday, 3),
                                                 ServiceClass::CanGo, HoldReason::EarlyFiller));
    }
    return content;
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-80-01: the Friday L1 candidate carries every preview 7 field") {
    CandidateStore store("run-1", "snapshot-F");
    const CandidateKey key = *store.create(fridayL1()).value;
    const CandidateRecord& record = *store.find(key);
    CHECK(key.runId == "run-1");
    CHECK(key.snapshotFingerprint == "snapshot-F");
    CHECK(key.candidateId == candidateId("snapshot-F", "L1", friday, "SLOT-L1-1", 0));
    CHECK(key.revision == 1);
    CHECK(record.content().laneId == "L1");
    CHECK(record.content().dateAuthority.status == DateStatus::Authorized);
    CHECK(record.content().slot.capabilityFingerprint == "capability-fp");
    REQUIRE(record.content().handlingUnits.size() == 10);
    const Constituent& filler = record.content().handlingUnits.back().constituents.front();
    CHECK(filler.sourceRowId == "F-002");
    CHECK(filler.nativeUom == "CS");
    CHECK(filler.quantity == cases("10"));
    CHECK(filler.originalDue == addDays(friday, 3));
    CHECK(filler.serviceClass == ServiceClass::CanGo);
    CHECK(filler.reason == HoldReason::EarlyFiller);
    CHECK(record.content().legality.geometryResult == FloorVerdict::Fits);
}

TEST_CASE("UT-80-02: a change creates revision 2 and leaves revision 1 as it was, now stale") {
    CandidateStore store("run-1", "snapshot-F");
    const CandidateKey first = *store.create(fridayL1()).value;
    CandidateContent changed = fridayL1();
    changed.handlingUnits.pop_back();
    const CandidateKey second = *store.revise(first, changed).value;
    CHECK(second.revision == 2);
    CHECK(second.candidateId == first.candidateId);
    CHECK(store.find(first)->content().handlingUnits.size() == 10);
    CHECK(store.find(first)->statuses().stale);
    CHECK(store.find(second)->content().handlingUnits.size() == 9);
    CHECK_FALSE(store.revise(first, changed).ok());
    CHECK_FALSE(store.create(fridayL1()).ok());
}

TEST_CASE("UT-80-03: three changes give revisions 1, 2 and 3, all kept") {
    CandidateStore store("run-1", "snapshot-F");
    CandidateKey key = *store.create(fridayL1()).value;
    vector<CandidateKey> keys = {key};
    for (int change = 0; change < 2; ++change) {
        key = *store.revise(key, fridayL1()).value;
        keys.push_back(key);
    }
    for (int64_t revision = 1; revision <= 3; ++revision) {
        REQUIRE(store.find(keys[static_cast<size_t>(revision - 1)]) != nullptr);
        CHECK(keys[static_cast<size_t>(revision - 1)].revision == revision);
    }
    CHECK(store.latest(key.candidateId)->key().revision == 3);
    CHECK(store.liveKeys() == vector<CandidateKey>{keys[2]});
}

TEST_CASE("UT-80-04: a new candidate starts with its floor result, PENDING, NOT_PUBLISHED, NOT_REPORTED") {
    CandidateStore store("run-1", "snapshot-F");
    const CandidateStatuses& statuses = store.find(*store.create(fridayL1()).value)->statuses();
    CHECK(statuses.m6Floor == FloorVerdict::Fits);
    CHECK(statuses.t3 == T3Status::Pending);
    CHECK(statuses.publication == PublicationStatus::NotPublished);
    CHECK(statuses.hostCommitment == HostCommitment::NotReported);
    CHECK_FALSE(statuses.stale);
}

TEST_CASE("UT-80-06: a rejected candidate cannot be published") {
    CandidateStore store("run-1", "snapshot-F");
    const CandidateKey key = *store.create(fridayL1()).value;
    REQUIRE_FALSE(T3VerdictIntake::apply(store, key, T3Verdict::Rejected));
    CHECK(store.find(key)->statuses().t3 == T3Status::Rejected);
    CHECK(PublicationReport::reportPublished(store, key));
    CHECK(store.find(key)->statuses().publication == PublicationStatus::NotPublished);
}

TEST_CASE("UT-80-07: a stale revision cannot be published") {
    CandidateStore store("run-1", "snapshot-F");
    const CandidateKey first = *store.create(fridayL1()).value;
    const CandidateKey second = *store.revise(first, fridayL1()).value;
    CHECK(PublicationReport::reportPublished(store, first));
    CHECK_FALSE(PublicationReport::reportPublished(store, second));
    CHECK(store.find(second)->statuses().publication == PublicationStatus::Published);
}

TEST_CASE("UT-80-08: identical input in two runs gives the same candidate ID and different full keys") {
    CandidateStore first("run-1", "snapshot-F");
    CandidateStore second("run-2", "snapshot-F");
    const CandidateKey one = *first.create(fridayL1()).value;
    const CandidateKey two = *second.create(fridayL1()).value;
    CHECK(one.candidateId == two.candidateId);
    CHECK(one != two);
    CHECK(first.find(two) == nullptr);
    CHECK(T3VerdictIntake::apply(first, two, T3Verdict::Accepted) == MessageCode::E_VERDICT_KEY_MISMATCH);
    CHECK(first.find(one)->statuses().t3 == T3Status::Pending);
}

TEST_CASE("m6Candidate: a copied store answers from its own records") {
    CandidateStore store("run-1", "snapshot-F");
    const CandidateKey key = *store.create(fridayL1()).value;
    const CandidateStore copy = store;
    REQUIRE(copy.find(key) != nullptr);
    CHECK(copy.find(key) != store.find(key));
    CHECK(copy.find(key)->content().handlingUnits.size() == 10);
    REQUIRE_FALSE(T3VerdictIntake::apply(store, key, T3Verdict::Rejected));
    CHECK(copy.find(key)->statuses().t3 == T3Status::Pending);
}

}  // TEST_SUITE
