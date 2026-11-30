// MOD-10, MOD-12 (legacy), MOD-20, MOD-22, MOD-30: the M6 adapters over the unchanged M5 readers.
// Each M5-pin case calls M5 directly on the same input and checks the adapter reproduces it.
#include "doctest.h"
#include "../runTempFolder.hpp"
#include "m6Canonical.hpp"
#include "m6Conversion.hpp"
#include "m6Ctl.hpp"
#include "m6Joins.hpp"
#include "m6Slots.hpp"
#include "m6Snapshot.hpp"
#include "shipCalendar.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

const string requestId = "#STR_PA4400_20261125154458#";  // run date Wednesday 2026-11-25
const string productHeader = "ID,Description,Length,Width,Height,Strength,UoM,Weight,Cases_Layer,Layers_Unit_Load,Cases_Unit_Load,Pallet_ID";
const string weekdayCtl = R"({"ZDATE":"","ZDAY":"WEDNESDAY","LEVEL_LOAD_START":2,"LEVEL_LOAD_END":6,"AUTO_O2":2})";

string strRow(const string& idpr, const string& matnr, const string& date, const string& trans, const string& uom = "CS",
              const string& origin = "2027", const string& destination = "2528") {
    return R"({"IDPR":")" + idpr + R"(","BNFPO":10,"LOCFRNO":")" + origin + R"(","LOCTONO":")" + destination + R"(","MATNR":")" +
           matnr + R"(","DATFR_TA":")" + date + R"(","DATTO_TA":")" + date + R"(","SHIP_COND":"TL","PLANNER_SNP":"S1","CONFIRMED_DATE":")" +
           date + R"(","AVAIL_DATE":")" + date + R"(","TPRIO":1,"TRANS":)" + trans + R"(,"AVAIL_QTY":0,"UNITOFMEAS":")" + uom +
           R"(","CTL_DATE":")" + date + R"("})";
}

string booking(const string& date, const string& loads, const string& origin = "2027", const string& destination = "2528") {
    return R"({"LOCFRNO":")" + origin + R"(","LOCTONO":")" + destination + R"(","SHIP_COND":"TL","DATFR_TA":")" + date +
           R"(","DATTO_TA":")" + date + R"(","ZZNA_EQUIP_SIZE":"53F","NO_OF_LOADS":)" + loads + R"(,"EBELN":""})";
}

string joined(const vector<string>& parts) {
    string text;
    for (size_t index = 0; index < parts.size(); ++index) text += (index ? "," : "") + parts[index];
    return text;
}

struct Day {
    vector<string> demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "250")};
    vector<string> ctlRows = {weekdayCtl};
    vector<string> bookings = {booking("2026-11-27", "1")};
    vector<string> productRows = {"UFX-PROD,Synthetic,40,48,50,5,CS,2,10,10,100,TLD"};
    string request = requestId;
};

LegacyInputPaths write(const string& name, const Day& day) {
    const filesystem::path folder = testTemp::runTempFolder() / ("m6_" + name);
    filesystem::create_directories(folder);
    LegacyInputPaths paths{(folder / "demand.json").string(), (folder / "products.csv").string(), (folder / "placeholder.json").string()};
    ofstream(paths.demand) << R"({"REQUEST_ID":")" << day.request << R"(","STR":[)" << joined(day.demandRows) << R"(],"CTL":[)"
                           << joined(day.ctlRows) << R"(],"DNM":[]})";
    ofstream products(paths.product);
    products << productHeader << "\n";
    for (const string& row : day.productRows) products << row << "\n";
    ofstream(paths.placeholder) << R"({"PHOLDER":[)" << joined(day.bookings) << "]}";
    return paths;
}

LegacySnapshot freeze(const string& name, const Day& day, const LegacyConfig& config = {}) {
    const Parsed<LegacySnapshot> snapshot = freezeLegacy(write(name, day), config);
    REQUIRE_MESSAGE(snapshot.ok(), (snapshot.error ? snapshot.error->reason : ""));
    return *snapshot.value;
}

bool hasMessage(const vector<Message>& messages, MessageCode code) {
    return any_of(messages.begin(), messages.end(), [&](const Message& message) { return message.code == code; });
}

const CalendarDate wednesday{2026, 11, 25};
const CalendarDate friday{2026, 11, 27};

ExactQty qty(const char* text) { return *ExactQty::parse(text).value; }

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-10-01: legacy parsing matches the frozen M5 reference" * doctest::skip() *
          doctest::description("SKIP: blocked by D3/E8 - golden reference 29dce40 comparison not yet run")) {
    FAIL("blocked by D3/E8 - golden reference 29dce40 comparison not yet run");
}

TEST_CASE("UT-10-02: the run date comes from REQUEST_ID as M5 derives it") {
    const LegacySnapshot snapshot = freeze("runDate", Day{});
    CHECK(snapshot.runDate == wednesday);
    CHECK(isoText(snapshot.runDate) == ob::planDateFromRequestId(requestId));
}

TEST_CASE("UT-10-03: a REQUEST_ID M5 cannot date refuses the run, as M5 does") {
    Day day;
    day.request = "#STR_PA4400_2026113X#";
    const Parsed<LegacySnapshot> snapshot = freezeLegacy(write("badRequest", day), {});
    REQUIRE_FALSE(snapshot.ok());
    CHECK(snapshot.error->field == "REQUEST_ID");
    CHECK_THROWS_AS(ob::planDateFromRequestId(day.request), invalid_argument);
}

TEST_CASE("UT-10-04: the same content at two paths gives the same fingerprint") {
    CHECK(freeze("pathA", Day{}).fingerprint == freeze("pathB", Day{}).fingerprint);
}

TEST_CASE("UT-10-05: one character changed in any input or the configuration changes the fingerprint") {
    const string base = freeze("base", Day{}).fingerprint;
    Day demand;
    demand.demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "251")};
    Day ctl;
    ctl.ctlRows = {R"({"ZDATE":"","ZDAY":"WEDNESDAY","LEVEL_LOAD_START":2,"LEVEL_LOAD_END":7,"AUTO_O2":2})"};
    Day bookings;
    bookings.bookings = {booking("2026-11-27", "2")};
    Day products;
    products.productRows = {"UFX-PROD,Synthetic,40,48,51,5,CS,2,10,10,100,TLD"};
    CHECK(freeze("demand", demand).fingerprint != base);
    CHECK(freeze("ctl", ctl).fingerprint != base);
    CHECK(freeze("bookings", bookings).fingerprint != base);
    CHECK(freeze("products", products).fingerprint != base);
    LegacyConfig config;
    config.pullForwardDays = 11;
    CHECK(freeze("config", Day{}, config).fingerprint != base);
    LegacyConfig threshold;
    threshold.validation.pallet_warn_threshold = 300.5;
    CHECK(freeze("threshold", Day{}, threshold).fingerprint != base);
}

TEST_CASE("UT-10-06: a file changed after freezing is detected, and the run keeps the frozen copy") {
    const LegacyInputPaths paths = write("frozen", Day{});
    const LegacySnapshot snapshot = *freezeLegacy(paths, {}).value;
    CHECK(changedSinceFreeze(snapshot, paths).empty());
    ofstream(paths.placeholder) << R"({"PHOLDER":[)" << booking("2026-11-27", "3") << "]}";
    CHECK(changedSinceFreeze(snapshot, paths) == vector<string>{"placeholder"});
    CHECK(snapshot.placeholders.placeholders.front().no_of_loads == 1);
}

TEST_CASE("UT-10-07: a demand row M5 rejects is quarantined with M5's reason") {
    Day day;
    day.demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "250"), strRow("R2", "UFX-PROD", "2026-11-27", "0")};
    const LegacySnapshot snapshot = freeze("rejected", day);
    const LegacyJoin join = joinLegacy(snapshot, {});
    CHECK(join.quarantined == vector<size_t>{1});
    REQUIRE(hasMessage(join.exceptions, MessageCode::X_LEGACY_ROW_EXCLUDED));
    CHECK(join.exceptions.front().sourceRows == vector<string>{"R2/10"});
    CHECK_FALSE(join.exceptions.front().evidence.at("m5_rule").empty());
    CHECK(join.rows.size() == 1);
}

TEST_CASE("UT-10-08: a product with a zero dimension keeps its line out, as M5 does") {
    Day day;
    day.productRows = {"UFX-PROD,Synthetic,0,48,50,5,CS,2,10,10,100,TLD"};
    const LegacyJoin join = joinLegacy(freeze("zeroDimension", day), {});
    CHECK(join.quarantined == vector<size_t>{0});
    CHECK(join.exceptions.front().evidence.at("m5_rule") == "zero_dimension");
}

TEST_CASE("UT-10-09: a blank or unsupported unit is refused as E_UOM_UNSUPPORTED, an Error") {
    Day day;
    day.demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "250", ""), strRow("R2", "UFX-PROD", "2026-11-27", "250", "XX")};
    const LegacyJoin join = joinLegacy(freeze("uom", day), {});
    CHECK(join.quarantined == vector<size_t>{0, 1});
    CHECK(hasMessage(join.exceptions, MessageCode::E_UOM_UNSUPPORTED));
    CHECK(codeSpec(MessageCode::E_UOM_UNSUPPORTED).severity == Severity::Error);
}

TEST_CASE("UT-10-10: the product-master file hash is recorded in the snapshot") {
    const LegacyInputPaths paths = write("masterHash", Day{});
    const LegacySnapshot snapshot = *freezeLegacy(paths, {}).value;
    ifstream file(paths.product, ios::binary);
    const string bytes((istreambuf_iterator<char>(file)), istreambuf_iterator<char>());
    CHECK(snapshot.productMasterHash == sha256Hex(bytes));
    CHECK(snapshot.files.size() == 3);
}

TEST_CASE("m6Snapshot: native quantities keep the exact source text, never the double") {
    Day day;
    day.demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "250.0"), strRow("R2", "UFX-PROD", "2026-11-27", "0.1"),
                      strRow("R3", "UFX-PROD", "2026-11-27", "\"12\""), strRow("R4", "UFX-PROD", "2026-11-27", "1e3")};
    const LegacySnapshot snapshot = freeze("native", day);
    REQUIRE(snapshot.nativeQuantities.size() == 4);
    CHECK(snapshot.nativeQuantities[0]->canonicalText() == "250");
    CHECK(snapshot.nativeQuantities[1]->canonicalText() == "0.1");
    CHECK_FALSE(snapshot.nativeQuantities[2]);
    CHECK_FALSE(snapshot.nativeQuantities[3]);
}

TEST_CASE("UT-12-01: an unknown product is E_JOIN_MISSING and quarantined") {
    Day day;
    day.demandRows = {strRow("R1", "NOPE", "2026-11-27", "250")};
    const LegacyJoin join = joinLegacy(freeze("unknownProduct", day), {});
    CHECK(join.quarantined == vector<size_t>{0});
    CHECK(hasMessage(join.exceptions, MessageCode::E_JOIN_MISSING));
}

TEST_CASE("UT-12-02: pallet variants are kept for conversion and are not ambiguous") {
    Day day;
    day.productRows = {"UFX-PROD,Synthetic,40,48,50,5,CS,2,10,10,84,P84", "UFX-PROD,Synthetic,40,48,50,5,CS,2,10,10,168,P168"};
    day.demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "252")};
    const LegacyJoin join = joinLegacy(freeze("variants", day), {});
    REQUIRE(join.rows.size() == 1);
    CHECK(join.rows.front().variants.size() == 2);
    CHECK_FALSE(hasMessage(join.exceptions, MessageCode::E_JOIN_AMBIGUOUS));
}

TEST_CASE("UT-12-03: two master rows with the same product and pallet type are E_JOIN_AMBIGUOUS") {
    Day day;
    day.productRows = {"UFX-PROD,Synthetic,40,48,50,5,CS,2,10,10,100,TLD", "UFX-PROD,Other,40,48,50,5,CS,3,10,10,100,TLD"};
    const LegacyJoin join = joinLegacy(freeze("ambiguous", day), {});
    CHECK(join.quarantined == vector<size_t>{0});
    CHECK(hasMessage(join.exceptions, MessageCode::E_JOIN_AMBIGUOUS));
}

TEST_CASE("UT-12-04: a booking on a lane with no demand reserves its slot and nothing else") {
    Day day;
    day.bookings = {booking("2026-11-27", "1"), booking("2026-11-27", "2", "3000", "2528")};
    const LegacySnapshot snapshot = freeze("bookingWithoutDemand", day);
    const SlotResult slots = *buildSlots(snapshot, {}).value;
    CHECK(slots.slots.size() == 3);
    const ob::ReservationCoverage coverage = ob::matchDemand(slots.book, snapshot.demand.str);
    CHECK(coverage.reservationsWithoutDemand.size() == 1);
}

TEST_CASE("UT-12-05: demand on a lane with no booking gets no slot, and an authorized date reports it") {
    Day day;
    day.bookings = {};
    const LegacySnapshot snapshot = freeze("demandWithoutBooking", day);
    CHECK(buildSlots(snapshot, {}).value->slots.empty());
    const SlotResult authorized = *buildSlots(snapshot, {}, LaneDateSet{{laneIdOf("2027", "2528", "TL"), friday}}).value;
    CHECK(authorized.slots.empty());
    REQUIRE(hasMessage(authorized.messages, MessageCode::E_NO_AUTHORIZED_SLOT));
    CHECK(authorized.messages.front().sourceRows == vector<string>{"R1/10"});
}

TEST_CASE("UT-12-07: real feed joins" * doctest::skip() * doctest::description("SKIP: blocked by A1, A2 - feed semantics not verified")) {
    FAIL("blocked by A1, A2 - feed semantics not verified");
}

TEST_CASE("UT-20-01 to UT-20-08: the CTL window matches M5's planningWindow in every case") {
    struct Case {
        const char* name;
        vector<string> rows;
        bool refused;
        const char* first;
        const char* last;
    };
    const vector<Case> cases = {
        {"UT-20-01 weekday row", {weekdayCtl}, false, "2026-11-27", "2026-12-01"},
        {"UT-20-02 dated row wins",
         {weekdayCtl, R"({"ZDATE":"2026-11-25","ZDAY":"","LEVEL_LOAD_START":1,"LEVEL_LOAD_END":3,"AUTO_O2":1})"},
         false, "2026-11-26", "2026-11-28"},
        {"UT-20-03 weekend counted", {R"({"ZDATE":"","ZDAY":"WEDNESDAY","LEVEL_LOAD_START":3,"LEVEL_LOAD_END":4,"AUTO_O2":0})"},
         false, "2026-11-28", "2026-11-29"},
        {"UT-20-04 missing row", {R"({"ZDATE":"","ZDAY":"MONDAY","LEVEL_LOAD_START":2,"LEVEL_LOAD_END":6,"AUTO_O2":2})"}, true, "", ""},
        {"UT-20-05 conflicting dated rows",
         {R"({"ZDATE":"2026-11-25","ZDAY":"","LEVEL_LOAD_START":1,"LEVEL_LOAD_END":3,"AUTO_O2":1})",
          R"({"ZDATE":"2026-11-25","ZDAY":"","LEVEL_LOAD_START":2,"LEVEL_LOAD_END":3,"AUTO_O2":1})"},
         true, "", ""},
        {"UT-20-06 start after end", {R"({"ZDATE":"","ZDAY":"WEDNESDAY","LEVEL_LOAD_START":5,"LEVEL_LOAD_END":3,"AUTO_O2":0})"}, true, "", ""},
        {"UT-20-07 month end", {R"({"ZDATE":"","ZDAY":"WEDNESDAY","LEVEL_LOAD_START":5,"LEVEL_LOAD_END":6,"AUTO_O2":0})"},
         false, "2026-11-30", "2026-12-01"},
        {"UT-20-08 equivalent dated rows",
         {R"({"ZDATE":"2026-11-25","ZDAY":"","LEVEL_LOAD_START":1,"LEVEL_LOAD_END":3,"AUTO_O2":1})",
          R"({"ZDATE":"2026-11-25","ZDAY":"","LEVEL_LOAD_START":1,"LEVEL_LOAD_END":3,"AUTO_O2":4})"},
         false, "2026-11-26", "2026-11-28"},
    };
    for (const Case& each : cases) {
        CAPTURE(each.name);
        Day day;
        day.ctlRows = each.rows;
        day.bookings = {};
        const LegacySnapshot snapshot = freeze(string("ctl") + to_string(&each - cases.data()), day);
        const Parsed<CtlWindow> window = ctlWindow(snapshot.demand.ctl, snapshot.runDate);
        bool m5Refused = false;
        ob::PlanningWindow m5Window;
        try {
            m5Window = ob::planningWindow(snapshot.demand.ctl, isoText(snapshot.runDate));
        } catch (const invalid_argument&) {
            m5Refused = true;
        }
        CHECK(m5Refused == each.refused);
        CHECK(window.ok() == !each.refused);
        if (!window.ok()) continue;
        CHECK(isoText(window.value->firstShipDate) == each.first);
        CHECK(isoText(window.value->lastShipDate) == each.last);
        CHECK(isoText(window.value->firstShipDate) == m5Window.firstShipDate);
        CHECK(isoText(window.value->lastShipDate) == m5Window.lastShipDate);
    }
}

TEST_CASE("UT-22-01: an authorized date with no booking gets 0 slots and E_NO_AUTHORIZED_SLOT") {
    Day day;
    day.demandRows = {strRow("R1", "UFX-PROD", "2026-11-28", "250")};
    const LegacySnapshot snapshot = freeze("zeroSlot", day);
    const SlotResult slots = *buildSlots(snapshot, {}, LaneDateSet{{laneIdOf("2027", "2528", "TL"), addDays(friday, 1)}}).value;
    CHECK(slots.slots.empty());
    CHECK(hasMessage(slots.messages, MessageCode::E_NO_AUTHORIZED_SLOT));
}

TEST_CASE("UT-22-02: a duplicate booking group adds no slots and raises W_DUPLICATE_BOOKING, as M5 skips both") {
    Day day;
    day.bookings = {booking("2026-11-27", "1"), booking("2026-11-27", "1")};
    const SlotResult slots = *buildSlots(freeze("duplicate", day), {}).value;
    CHECK(slots.slots.empty());
    REQUIRE(hasMessage(slots.messages, MessageCode::W_DUPLICATE_BOOKING));
    CHECK(slots.messages.front().sourceRows == vector<string>{"PH-0", "PH-1"});
    CHECK(slots.book.skipped.size() == 2);
    for (const ob::SkippedPlaceholder& skipped : slots.book.skipped) CHECK(skipped.reason == ob::PlaceholderSkipReason::DuplicateLaneDate);
}

TEST_CASE("UT-22-03: one booking row with count 2 gives 2 slots") {
    Day day;
    day.bookings = {booking("2026-11-27", "2")};
    const SlotResult slots = *buildSlots(freeze("countTwo", day), {}).value;
    REQUIRE(slots.slots.size() == 2);
    CHECK(slots.slots[0].position == 0);
    CHECK(slots.slots[1].position == 1);
    CHECK(slots.slots[0].slotId != slots.slots[1].slotId);
}

TEST_CASE("UT-22-04: a booking on a date that is not authorized gives no slot") {
    const LegacySnapshot snapshot = freeze("notAuthorized", Day{});
    const SlotResult slots = *buildSlots(snapshot, {}, LaneDateSet{{laneIdOf("2027", "2528", "TL"), addDays(friday, 1)}}).value;
    CHECK(slots.slots.empty());
}

TEST_CASE("UT-22-05: large demand on a lane-date with one booking still gets one slot") {
    Day day;
    day.demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "100000")};
    CHECK(buildSlots(freeze("largeDemand", day), {}).value->slots.size() == 1);
}

TEST_CASE("UT-22-06: counts of 0, -1 and 1.5 are skipped exactly as the M5 reservation book skips them") {
    Day day;
    day.bookings = {booking("2026-11-27", "0"), booking("2026-11-28", "-1"), booking("2026-11-29", "1.5")};
    const LegacySnapshot snapshot = freeze("badCounts", day);
    const SlotResult slots = *buildSlots(snapshot, {}).value;
    CHECK(slots.slots.empty());
    const ob::ReservationBook m5 = ob::buildReservationBook(snapshot.placeholders.placeholders, snapshot.demand.ctl,
                                                            isoText(snapshot.runDate), LegacyConfig{}.reservations);
    REQUIRE(slots.book.skipped.size() == m5.skipped.size());
    for (size_t index = 0; index < m5.skipped.size(); ++index) CHECK(slots.book.skipped[index].reason == m5.skipped[index].reason);
    CHECK(m5.skipped[0].reason == ob::PlaceholderSkipReason::ZeroLoads);
    CHECK(m5.skipped[1].reason == ob::PlaceholderSkipReason::InvalidLoadCount);
}

TEST_CASE("UT-22-07: the same bookings give the same slot IDs in two runs") {
    Day day;
    day.bookings = {booking("2026-11-27", "2")};
    const SlotResult first = *buildSlots(freeze("stableA", day), {}).value;
    const SlotResult second = *buildSlots(freeze("stableB", day), {}).value;
    REQUIRE(first.slots.size() == 2);
    CHECK(first.slots[0].slotId == second.slots[0].slotId);
    CHECK(first.slots[1].slotId == second.slots[1].slotId);
}

TEST_CASE("m6Slots: a booking outside the CTL window gives no slot, as M5 skips it") {
    Day day;
    day.bookings = {booking("2026-11-26", "1"), booking("2026-12-02", "1")};
    const SlotResult slots = *buildSlots(freeze("outsideWindow", day), {}).value;
    CHECK(slots.slots.empty());
    REQUIRE(slots.book.skipped.size() == 2);
    CHECK(slots.book.skipped[0].reason == ob::PlaceholderSkipReason::BeforeWindow);
    CHECK(slots.book.skipped[1].reason == ob::PlaceholderSkipReason::AfterWindow);
}

TEST_CASE("UT-30-01 to UT-30-03: 200, 250 and 50 CS at 100 CS per unit load") {
    struct Expected {
        const char* quantity;
        int64_t whole;
        const char* remainder;
        int64_t hundredths;
    };
    for (const Expected& expected : vector<Expected>{{"200", 2, "0", 200}, {"250", 2, "50", 250}, {"50", 0, "50", 50}}) {
        CAPTURE(expected.quantity);
        const DerivedUnitLoads unitLoads = *deriveUnitLoads(qty(expected.quantity), 100).value;
        CHECK(unitLoads.wholeUnitLoads == expected.whole);
        CHECK(unitLoads.remainder == qty(expected.remainder));
        CHECK(unitLoads.unitLoadHundredths == expected.hundredths);
    }
    CHECK(deriveUnitLoads(qty("0.5"), 3).value->unitLoadHundredths == 17);
}

TEST_CASE("UT-30-04 to UT-30-06: the variant is M5's choice by divisibility, then the configured preference") {
    Day day;
    day.productRows = {"UFX-PROD-2V,Synthetic,40,48,50,5,CS,2,10,10,84,P84", "UFX-PROD-2V,Synthetic,40,48,50,5,CS,2,10,10,168,P168"};
    day.demandRows = {strRow("R1", "UFX-PROD-2V", "2026-11-27", "252"), strRow("R2", "UFX-PROD-2V", "2026-11-27", "336"),
                      strRow("R3", "UFX-PROD-2V", "2026-11-27", "100")};
    LegacyConfig config;
    config.palletPreference = {"P84", "P168"};
    const LegacySnapshot snapshot = freeze("twoVariants", day, config);
    const LegacyJoin join = joinLegacy(snapshot, config);
    REQUIRE(join.rows.size() == 3);
    const auto convert = [&](size_t row) { return *convertLine(snapshot, join.rows[row].lineIndex, join.rows[row].variants, config).value; };
    const ConvertedLine one = convert(0);
    CHECK(one.product.pallet_id == "P84");
    CHECK(one.choice == ob::PalletTypeChoice::DividesEvenly);
    CHECK(one.unitLoads.wholeUnitLoads == 3);
    const ConvertedLine both = convert(1);
    CHECK(both.product.pallet_id == "P84");
    CHECK(both.choice == ob::PalletTypeChoice::SeveralDivide);
    const ConvertedLine none = convert(2);
    CHECK(none.product.pallet_id == "P84");
    CHECK(none.choice == ob::PalletTypeChoice::NoneDivides);
    for (size_t row = 0; row < 3; ++row) {
        const ob::Joiner::PalletTypePick m5 =
            ob::Joiner::choosePalletType(join.rows[row].variants, snapshot.demand.str[join.rows[row].lineIndex].trans, config.palletPreference);
        CHECK(convert(row).product.pallet_id == m5.product->pallet_id);
    }
}

TEST_CASE("UT-30-07: DIS and PAL lines are converted by quantity / Cases_Unit_Load") {
    Day day;
    day.demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "150", "DIS"), strRow("R2", "UFX-PROD", "2026-11-27", "2", "PAL")};
    const LegacySnapshot snapshot = freeze("disPal", day);
    const vector<ob::ProductRecord> variants = snapshot.products.products;
    CHECK(convertLine(snapshot, 0, variants, {}).value->unitLoads.unitLoadHundredths == 150);
    CHECK(convertLine(snapshot, 1, variants, {}).value->unitLoads.unitLoadHundredths == 2);
}

TEST_CASE("UT-30-08: an unsupported unit is refused") {
    Day day;
    day.demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "250", "XX")};
    const LegacySnapshot snapshot = freeze("unitXX", day);
    CHECK(convertLine(snapshot, 0, snapshot.products.products, {}).error->field == "UNITOFMEAS");
}

TEST_CASE("UT-30-09: a Cases_Unit_Load of 0, negative or blank is refused, never divided by") {
    for (const char* divisor : {"0", "-100", ""}) {
        CAPTURE(divisor);
        Day day;
        day.productRows = {string("UFX-PROD,Synthetic,40,48,50,5,CS,2,10,10,") + divisor + ",TLD"};
        const LegacySnapshot snapshot = freeze(string("divisor") + (divisor[0] ? divisor : "blank"), day);
        CHECK(convertLine(snapshot, 0, snapshot.products.products, {}).error->field == "Cases_Unit_Load");
    }
    CHECK_FALSE(deriveUnitLoads(qty("-5"), 100).ok());
    CHECK_FALSE(deriveUnitLoads(qty("0"), 100).ok());
    CHECK_FALSE(deriveUnitLoads(qty("9223372036854775807"), 100).ok());
}

TEST_CASE("UT-30-10: the stored quantity stays 250 CS; 2.5 unit loads is derived") {
    const LegacySnapshot snapshot = freeze("derived", Day{});
    const ConvertedLine line = *convertLine(snapshot, 0, snapshot.products.products, {}).value;
    CHECK(line.nativeQuantity == qty("250"));
    CHECK(line.nativeUom == "CS");
    CHECK(line.unitLoads.unitLoadHundredths == 250);
    CHECK(line.unitLoads.remainder == qty("50"));
}

TEST_CASE("UT-30-11: product 105553001 on an identified master revision" * doctest::skip() *
          doctest::description("SKIP: blocked by I1 - product-master revision not identified")) {
    FAIL("blocked by I1 - product-master revision not identified");
}

}  // TEST_SUITE
