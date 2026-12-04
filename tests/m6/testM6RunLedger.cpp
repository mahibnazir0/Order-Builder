// MOD-70 m6RunLedger: the invariant, atomic holds, versions and run independence.
#include "doctest.h"
#include "m6Fixtures.hpp"
#include "m6LedgerTestAccess.hpp"
#include "m6RunLedger.hpp"

#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;
using m6Fixtures::cases;

namespace {

SourceKey cs(const string& sourceRowId) { return SourceKey{sourceRowId, "CS"}; }

const CalendarDate friday = m6Fixtures::day7D;

RunLedger opened7D() {
    RunLedger ledger("run-1", "snapshot-F");
    for (const m6Fixtures::Source7D& source : m6Fixtures::sources7D()) REQUIRE_FALSE(ledger.open(cs(source.sourceRowId), cases(source.casesText)));
    return ledger;
}

void holdOrFail(RunLedger& ledger, const string& candidateId, CalendarDate departure, const vector<HoldLine>& lines) {
    const CommitResult result = ledger.hold({candidateId, 1}, departure, lines, ledger.version());
    REQUIRE_MESSAGE(result.committed, result.detail);
}

// UFX-7D holiday plan, built by hand for this slice: Fri L1 8 A + 2 F, Sat L2 2 B, Sun L3 3 C, Mon L1 4 F.
RunLedger planned7D() {
    RunLedger ledger = opened7D();
    holdOrFail(ledger, "fri-L1", friday, {{cs("A-001"), cases("80")}, {cs("F-002"), cases("20")}});
    holdOrFail(ledger, "sat-L2", addDays(friday, 1), {{cs("B-001"), cases("20")}});
    holdOrFail(ledger, "sun-L3", addDays(friday, 2), {{cs("C-003"), cases("30")}});
    holdOrFail(ledger, "mon-L1", addDays(friday, 3), {{cs("F-002"), cases("40")}});
    return ledger;
}

// Unit loads at 10 CS each, derived from the native totals.
long long unitLoads(const ExactQty& quantity) {
    REQUIRE(quantity.scale() == 0);
    REQUIRE(quantity.digits() % 10 == 0);
    return quantity.digits() / 10;
}

string fileText(const string& path) {
    ifstream file(path);
    stringstream text;
    text << file.rdbuf();
    return text.str();
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-70-01: the UFX-7D ledger is 27 UL opening = 19 held + 0 published + 8 not held") {
    const RunLedger ledger = planned7D();
    long long opening = 0;
    long long held = 0;
    long long published = 0;
    long long unheld = 0;
    for (const auto& [key, entry] : ledger.entries()) {
        opening += unitLoads(entry.opening);
        held += unitLoads(entry.heldTotal);
        published += unitLoads(entry.published);
        unheld += unitLoads(entry.unheld);
    }
    CHECK(opening == 27);
    CHECK(held == 19);
    CHECK(published == 0);
    CHECK(unheld == 8);
    CHECK(unitLoads(ledger.entry(cs("G-004"))->unheld) == 5);
    CHECK(unitLoads(ledger.entry(cs("H-005"))->unheld) == 3);
    CHECK(ledger.checkInvariant().holds);
}

TEST_CASE("UT-70-02: F-002 is held in two non-overlapping shares, Friday 20 CS and Monday 40 CS") {
    const RunLedger ledger = planned7D();
    const LedgerEntry& entry = *ledger.entry(cs("F-002"));
    REQUIRE(entry.holds.size() == 2);
    CHECK(entry.holds[0].departure == friday);
    CHECK(entry.holds[0].quantity == cases("20"));
    CHECK(entry.holds[1].departure == addDays(friday, 3));
    CHECK(entry.holds[1].quantity == cases("40"));
    CHECK(entry.heldTotal == cases("60"));
    CHECK(entry.unheld.isZero());
}

TEST_CASE("UT-70-03: holding more than is unheld is refused and changes nothing") {
    RunLedger ledger("run-1", "snapshot-F");
    REQUIRE_FALSE(ledger.open(cs("S"), cases("6")));
    const CommitResult result = ledger.hold({"c", 1}, friday, {{cs("S"), cases("7")}}, ledger.version());
    CHECK_FALSE(result.committed);
    CHECK(result.refusal == LedgerRefusal::OverHold);
    CHECK(ledger.version() == 0);
    CHECK(ledger.entry(cs("S"))->unheld == cases("6"));
    CHECK(ledger.checkInvariant().holds);
}

TEST_CASE("UT-70-04: a negative or zero hold is refused") {
    RunLedger ledger("run-1", "snapshot-F");
    REQUIRE_FALSE(ledger.open(cs("S"), cases("6")));
    CHECK(ledger.hold({"c", 1}, friday, {{cs("S"), cases("-1")}}, 0).refusal == LedgerRefusal::NotPositive);
    CHECK(ledger.hold({"c", 1}, friday, {{cs("S"), cases("0")}}, 0).refusal == LedgerRefusal::NotPositive);
    CHECK(ledger.hold({"c", 1}, friday, {}, 0).refusal == LedgerRefusal::NotPositive);
    CHECK(ledger.version() == 0);
}

TEST_CASE("UT-70-05: one source row in CS and in PAL is two separate keys") {
    RunLedger ledger("run-1", "snapshot-F");
    REQUIRE_FALSE(ledger.open({"S", "CS"}, cases("100")));
    REQUIRE_FALSE(ledger.open({"S", "PAL"}, cases("2")));
    CHECK(ledger.entries().size() == 2);
    CHECK(ledger.hold({"c", 1}, friday, {{{"S", "PAL"}, cases("3")}}, 0).refusal == LedgerRefusal::OverHold);
    CHECK(ledger.hold({"c", 1}, friday, {{{"S", "CS"}, cases("100")}}, 0).committed);
    CHECK(ledger.entry({"S", "PAL"})->unheld == cases("2"));
}

TEST_CASE("UT-70-06: holds of 0.1 and 0.2 against an opening of 0.3 leave exactly 0 unheld") {
    RunLedger ledger("run-1", "snapshot-F");
    REQUIRE_FALSE(ledger.open(cs("S"), cases("0.3")));
    REQUIRE(ledger.hold({"a", 1}, friday, {{cs("S"), cases("0.1")}}, ledger.version()).committed);
    REQUIRE(ledger.hold({"b", 1}, friday, {{cs("S"), cases("0.2")}}, ledger.version()).committed);
    CHECK(ledger.entry(cs("S"))->unheld.isZero());
    CHECK(ledger.checkInvariant().holds);
}

TEST_CASE("UT-70-07: published is 0 and not reported in every M6 run") {
    const RunLedger ledger = planned7D();
    for (const auto& [key, entry] : ledger.entries()) {
        CHECK(entry.published.isZero());
        CHECK_FALSE(entry.publicationReported);
    }
}

TEST_CASE("UT-70-08: a corrupted hold total is caught at the next commit") {
    RunLedger ledger = planned7D();
    RunLedgerTestAccess::setHeldTotal(ledger, cs("C-003"), cases("29"));
    const InvariantReport report = ledger.checkInvariant();
    CHECK_FALSE(report.holds);
    CHECK(report.brokenKeys == vector<SourceKey>{cs("C-003")});
    const CommitResult next = ledger.hold({"late", 1}, friday, {{cs("G-004"), cases("10")}}, ledger.version());
    CHECK_FALSE(next.committed);
    CHECK(next.refusal == LedgerRefusal::InvariantBroken);
    CHECK(ledger.release({"sat-L2", 1}).refusal == LedgerRefusal::InvariantBroken);
}

TEST_CASE("UT-70-08: a corrupted single hold is caught although the totals still balance") {
    RunLedger ledger = planned7D();
    RunLedgerTestAccess::setFirstHoldQuantity(ledger, cs("F-002"), cases("25"));
    CHECK(ledger.checkInvariant().brokenKeys == vector<SourceKey>{cs("F-002")});
    CHECK(ledger.hold({"late", 1}, friday, {{cs("G-004"), cases("10")}}, ledger.version()).refusal ==
          LedgerRefusal::InvariantBroken);
}

TEST_CASE("UT-70-09: a release changes the version of every key it frees") {
    RunLedger ledger = planned7D();
    const uint64_t readVersion = ledger.version();
    REQUIRE(ledger.release({"fri-L1", 1}).committed);
    CHECK(ledger.hold({"replan", 1}, friday, {{cs("F-002"), cases("10")}}, readVersion).refusal == LedgerRefusal::StaleVersion);
    CHECK(ledger.hold({"replan", 1}, friday, {{cs("G-004"), cases("10")}}, readVersion).committed);
}

TEST_CASE("UT-70-09: a commit whose claimed source changed after its read version is refused") {
    RunLedger ledger = opened7D();
    const uint64_t readVersion = ledger.version();
    REQUIRE(ledger.hold({"first", 1}, friday, {{cs("F-002"), cases("20")}}, readVersion).committed);
    const CommitResult stale = ledger.hold({"second", 1}, friday, {{cs("F-002"), cases("10")}}, readVersion);
    CHECK_FALSE(stale.committed);
    CHECK(stale.refusal == LedgerRefusal::StaleVersion);
    CHECK(ledger.hold({"third", 1}, friday, {{cs("A-001"), cases("10")}}, readVersion).committed);
    CHECK(ledger.hold({"future", 1}, friday, {{cs("B-001"), cases("10")}}, ledger.version() + 5).refusal ==
          LedgerRefusal::StaleVersion);
}

TEST_CASE("UT-70-10: a new run's ledger starts empty") {
    const RunLedger first = planned7D();
    const RunLedger second("run-2", "snapshot-F");
    CHECK_FALSE(first.entries().empty());
    CHECK(second.entries().empty());
    CHECK(second.version() == 0);
    CHECK(second.keysHeldBy({"fri-L1", 1}).empty());
}

TEST_CASE("UT-70-11: the test access class is defined only in the tests") {
    CHECK(fileText("include/m6RunLedger.hpp").find("class RunLedgerTestAccess {") == string::npos);
    CHECK(fileText("src/m6RunLedger/m6RunLedger.cpp").find("RunLedgerTestAccess") == string::npos);
    CHECK(fileText("tests/m6/support/m6LedgerTestAccess.hpp").find("class RunLedgerTestAccess {") != string::npos);
}

TEST_CASE("UT-70-12: releasing and re-holding a share keeps the invariant at every step") {
    RunLedger ledger = planned7D();
    REQUIRE(ledger.release({"fri-L1", 1}).committed);
    CHECK(ledger.checkInvariant().holds);
    CHECK(ledger.entry(cs("F-002"))->unheld == cases("20"));
    CHECK(ledger.entry(cs("A-001"))->unheld == cases("80"));
    CHECK(ledger.release({"fri-L1", 1}).refusal == LedgerRefusal::UnknownOwner);
    REQUIRE(ledger.hold({"fri-L1", 2}, friday, {{cs("F-002"), cases("20")}}, ledger.version()).committed);
    CHECK(ledger.checkInvariant().holds);
    CHECK(ledger.hold({"extra", 1}, friday, {{cs("F-002"), cases("1")}}, ledger.version()).refusal == LedgerRefusal::OverHold);
}

TEST_CASE("UT-70-13: a multi-source hold that fails on its last line changes nothing, in either order") {
    for (const bool reversed : {false, true}) {
        RunLedger ledger("run-1", "snapshot-F");
        REQUIRE_FALSE(ledger.open(cs("A"), cases("8")));
        REQUIRE_FALSE(ledger.open(cs("B"), cases("2")));
        vector<HoldLine> tooMuch = {{cs("A"), cases("8")}, {cs("B"), cases("3")}};
        vector<HoldLine> exact = {{cs("A"), cases("8")}, {cs("B"), cases("2")}};
        if (reversed) {
            swap(tooMuch[0], tooMuch[1]);
            swap(exact[0], exact[1]);
        }
        CAPTURE(reversed);
        CHECK_FALSE(ledger.hold({"c", 1}, friday, tooMuch, ledger.version()).committed);
        CHECK(ledger.version() == 0);
        CHECK(ledger.entry(cs("A"))->holds.empty());
        CHECK(ledger.entry(cs("A"))->unheld == cases("8"));
        CHECK(ledger.keysHeldBy({"c", 1}).empty());
        REQUIRE(ledger.hold({"c", 1}, friday, exact, ledger.version()).committed);
        CHECK(ledger.hold({"c", 1}, friday, exact, ledger.version()).refusal == LedgerRefusal::DuplicateOwner);
        CHECK(ledger.entry(cs("A"))->unheld.isZero());
        CHECK(ledger.entry(cs("B"))->unheld.isZero());
        CHECK(ledger.checkInvariant().holds);
    }
}

TEST_CASE("UT-70-13: two lines on one key are checked together") {
    RunLedger ledger("run-1", "snapshot-F");
    REQUIRE_FALSE(ledger.open(cs("A"), cases("8")));
    CHECK(ledger.hold({"c", 1}, friday, {{cs("A"), cases("5")}, {cs("A"), cases("4")}}, 0).refusal == LedgerRefusal::OverHold);
    CHECK(ledger.hold({"c", 1}, friday, {{cs("A"), cases("5")}, {cs("A"), cases("3")}}, 0).committed);
    CHECK(ledger.entry(cs("A"))->unheld.isZero());
}

TEST_CASE("UT-70-13 R07: a balanced claim that repeats a held physical unit is refused, and the retry commits once") {
    RunLedger ledger("run-1", "snapshot-F");
    REQUIRE_FALSE(ledger.open(cs("S"), cases("25")));
    REQUIRE(ledger.hold({"friday", 1}, friday, {{cs("S"), cases("10"), {"u1"}}}, ledger.version()).committed);
    const uint64_t version = ledger.version();
    const CommitResult repeated =
        ledger.hold({"monday", 1}, addDays(friday, 3), {{cs("S"), cases("15"), {"u1", "u3"}}}, ledger.version());
    CHECK_FALSE(repeated.committed);
    CHECK(repeated.refusal == LedgerRefusal::UnitAlreadyHeld);
    CHECK(repeated.detail == "u1");
    CHECK(ledger.version() == version);
    CHECK(ledger.entry(cs("S"))->holds.size() == 1);
    CHECK(ledger.keysHeldBy({"monday", 1}).empty());
    REQUIRE(ledger.hold({"monday", 1}, addDays(friday, 3), {{cs("S"), cases("15"), {"u2", "u3"}}}, ledger.version()).committed);
    CHECK(ledger.entry(cs("S"))->unheld.isZero());
    CHECK(ledger.isUnitHeld("u1"));
    CHECK(ledger.isUnitHeld("u2"));
    CHECK(ledger.checkInvariant().holds);
    REQUIRE(ledger.release({"friday", 1}).committed);
    CHECK_FALSE(ledger.isUnitHeld("u1"));
    CHECK(ledger.isUnitHeld("u3"));
}

TEST_CASE("UT-70-14: a lane-date batch whose second claim fails adds nothing and leaves the version alone") {
    RunLedger ledger("run-1", "snapshot-F");
    REQUIRE_FALSE(ledger.open(cs("A"), cases("10")));
    REQUIRE_FALSE(ledger.open(cs("B"), cases("10")));
    REQUIRE_FALSE(ledger.open(cs("OTHER"), cases("10")));
    REQUIRE(ledger.hold({"unrelated", 1}, friday, {{cs("OTHER"), cases("10"), {"o1"}}}, ledger.version()).committed);
    const uint64_t version = ledger.version();
    const vector<HoldClaim> failing = {{{"truck-1", 1}, friday, {{cs("A"), cases("10"), {"a1"}}}},
                                       {{"truck-2", 1}, friday, {{cs("B"), cases("11"), {"b1"}}}}};
    const CommitResult refused = ledger.holdAll(failing, version);
    CHECK_FALSE(refused.committed);
    CHECK(ledger.version() == version);
    CHECK(ledger.keysHeldBy({"truck-1", 1}).empty());
    CHECK(ledger.entry(cs("A"))->unheld == cases("10"));
    CHECK_FALSE(ledger.isUnitHeld("a1"));
    CHECK(ledger.entry(cs("OTHER"))->heldTotal == cases("10"));

    const vector<HoldClaim> retry = {{{"truck-1", 1}, friday, {{cs("A"), cases("10"), {"a1"}}}},
                                     {{"truck-2", 1}, friday, {{cs("B"), cases("10"), {"b1"}}}}};
    const CommitResult committed = ledger.holdAll(retry, ledger.version());
    REQUIRE(committed.committed);
    CHECK(committed.version == version + 1);
    CHECK(ledger.holdAll(retry, ledger.version()).refusal == LedgerRefusal::DuplicateOwner);
    CHECK(ledger.entry(cs("A"))->unheld.isZero());
    CHECK(ledger.entry(cs("B"))->unheld.isZero());
    CHECK(ledger.checkInvariant().holds);
}

TEST_CASE("m6RunLedger: one physical unit named in two claims of a batch is refused") {
    RunLedger ledger("run-1", "snapshot-F");
    REQUIRE_FALSE(ledger.open(cs("A"), cases("20")));
    const vector<HoldClaim> claims = {{{"t1", 1}, friday, {{cs("A"), cases("10"), {"u1"}}}},
                                      {{"t2", 1}, friday, {{cs("A"), cases("10"), {"u1"}}}}};
    CHECK(ledger.holdAll(claims, 0).refusal == LedgerRefusal::UnitAlreadyHeld);
    CHECK(ledger.version() == 0);
}

TEST_CASE("m6RunLedger: 10,000 seeded random holds and releases always reconcile exactly") {
    mt19937 random(20261130);
    RunLedger ledger("run-1", "snapshot-F");
    map<string, long long> opening;
    for (int source = 0; source < 6; ++source) {
        const string id = "S" + to_string(source);
        opening[id] = 50 + source * 7;
        REQUIRE_FALSE(ledger.open(cs(id), cases(to_string(opening[id]).c_str())));
    }
    map<string, map<string, long long>> activeHolds;  // owner -> source -> hundredths of a case
    int nextOwner = 0;
    for (int step = 0; step < 10000; ++step) {
        if (activeHolds.empty() || random() % 3 != 0) {
            const string owner = "o" + to_string(nextOwner++);
            vector<HoldLine> lines;
            map<string, long long> wanted;
            for (int line = 0; line < 1 + static_cast<int>(random() % 3); ++line) {
                const string source = "S" + to_string(random() % 6);
                const long long hundredths = 1 + static_cast<long long>(random() % 900);
                wanted[source] += hundredths;
                lines.push_back({cs(source), *ExactQty::parse(to_string(hundredths / 100) + "." +
                                                              (hundredths % 100 < 10 ? "0" : "") + to_string(hundredths % 100))
                                                     .value});
            }
            bool fits = true;
            for (const auto& [source, amount] : wanted) {
                long long held = 0;
                for (const auto& [other, sources] : activeHolds) held += sources.count(source) ? sources.at(source) : 0;
                fits = fits && held + amount <= opening[source] * 100;
            }
            const CommitResult result = ledger.hold({owner, 1}, friday, lines, ledger.version());
            REQUIRE(result.committed == fits);
            if (fits) activeHolds[owner] = wanted;
        } else {
            auto victim = activeHolds.begin();
            advance(victim, static_cast<long>(random() % activeHolds.size()));
            REQUIRE(ledger.release({victim->first, 1}).committed);
            activeHolds.erase(victim);
        }
        REQUIRE(ledger.checkInvariant().holds);
        if (step % 500 == 0) {
            for (const auto& [key, entry] : ledger.entries()) {
                long long held = 0;
                for (const auto& [owner, sources] : activeHolds) held += sources.count(key.sourceRowId) ? sources.at(key.sourceRowId) : 0;
                CHECK_FALSE(entry.unheld.isNegative());
                CHECK(entry.unheld == *cases(to_string(opening[key.sourceRowId]).c_str()).minus(
                                          *ExactQty::parse(to_string(held / 100) + "." + (held % 100 < 10 ? "0" : "") + to_string(held % 100)).value));
            }
        }
    }
}

TEST_CASE("m6RunLedger: a negative opening and a key opened twice are refused") {
    RunLedger ledger("run-1", "snapshot-F");
    CHECK(ledger.open(cs("S"), cases("-1")));
    CHECK_FALSE(ledger.open(cs("S"), cases("5")));
    CHECK(ledger.open(cs("S"), cases("5")));
    CHECK(ledger.hold({"c", 1}, friday, {{cs("unknown"), cases("1")}}, 0).refusal == LedgerRefusal::UnknownSource);
}

TEST_CASE("UT-70-15 PROPOSED: a claim that would create an unrepresentable remainder is atomic") {
    RunLedger ledger("run-1", "snapshot");
    const auto maximum = cases("9223372036854775807");
    REQUIRE_FALSE(ledger.open(cs("fits"), cases("10")));
    REQUIRE_FALSE(ledger.open(cs("edge"), maximum));
    const auto version = ledger.version();
    const HoldOwner owner{"candidate", 1};
    const auto claim = ledger.hold(owner, friday, {{cs("fits"), cases("1"), {"whole"}},
                                                  {cs("edge"), cases("0.1"), {"partial"}}}, version);
    CHECK_FALSE(claim.committed);
    CHECK(claim.refusal == LedgerRefusal::Overflow);
    CHECK(ledger.version() == version);
    CHECK(ledger.entry(cs("fits"))->unheld == cases("10"));
    CHECK(ledger.entry(cs("edge"))->unheld == maximum);
    CHECK(ledger.keysHeldBy(owner).empty());
    CHECK(ledger.checkInvariant().holds);
}

}  // TEST_SUITE
