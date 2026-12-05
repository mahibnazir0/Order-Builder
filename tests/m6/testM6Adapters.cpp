// MOD-10, MOD-12 (legacy), MOD-20, MOD-22, MOD-30: the M6 adapters over the unchanged M5 readers.
// Each M5-pin case calls M5 directly on the same input and checks the adapter reproduces it.
#include "doctest.h"
#include "m6LegacyDay.hpp"
#include "m6Authorization.hpp"
#include "m6Canonical.hpp"
#include "m6Conversion.hpp"
#include "m6HandlingUnits.hpp"
#include "m6Ctl.hpp"
#include "m6Fixtures.hpp"
#include "m6GoldenReference.hpp"
#include "m6Joins.hpp"
#include "m6LegacyRun.hpp"
#include "m6RunOrchestrator.hpp"
#include "m6Slots.hpp"
#include "m6Snapshot.hpp"
#include "m6T3Projection.hpp"
#include "shipCalendar.hpp"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <fstream>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

using namespace m6LegacyDay;

bool hasMessage(const vector<Message>& messages, MessageCode code) {
    return any_of(messages.begin(), messages.end(), [&](const Message& message) { return message.code == code; });
}

const CalendarDate wednesday{2026, 11, 25};
const CalendarDate friday{2026, 11, 27};

ExactQty qty(const char* text) { return *ExactQty::parse(text).value; }

// Lines R1 (planner S1) and R2 (the planner given), 100 CS each, on one lane and date: one whole
// unit load each, light and small enough to share one trailer.
Day twoPlannerDay(const string& secondPlanner, const string& slots) {
    Day day;
    day.demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "100"),
                      strRow("R2", "UFX-PROD", "2026-11-27", "100", "CS", "2027", "2528", secondPlanner)};
    day.bookings = {booking("2026-11-27", slots)};
    return day;
}

LegacyRunSettings fittingSettings() {
    LegacyRunSettings settings;
    settings.equipment.catalogue["53F"] =
        CapabilityInput{Hundredths(24000), Hundredths(10000), Hundredths(11000), Hundredths(210000), int64_t{1000}, false, false};
    settings.equipment.defaultCode = "53F";
    settings.measures.insert({{"UFX-PROD", "TLD"},
                              UnitLoadMeasures{Hundredths(200), Hundredths(1000), Hundredths(4800), Hundredths(4000), Hundredths(5000), 0, false}});
    return settings;
}

LegacyRun legacyRunOf(const string& name, const Day& day, const LegacyRunSettings& settings) {
    RunConfig config;
    config.runId = "run-1";
    Parsed<LegacyRun> parsed = runLegacy(write(name, day), settings, config);
    REQUIRE_MESSAGE(parsed.ok(), (parsed.error ? parsed.error->reason : ""));
    return std::move(*parsed.value);
}

vector<set<string>> sourceRowsPerTruck(const LegacyRun& legacy) {
    vector<set<string>> trucks;
    for (const LaneDateOutcome& outcome : legacy.run.laneDates) {
        for (const CandidateKey& key : outcome.candidates) {
            set<string>& rows = trucks.emplace_back();
            for (const HandlingUnitRecord& unit : legacy.run.store.find(key)->content().handlingUnits) {
                for (const auto& part : unit.constituents) rows.insert(part.sourceRowId);
            }
        }
    }
    return trucks;
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-10-01: legacy parsing matches the frozen M5 reference 29dce40, field for field") {
    // parsed.txt is M5's own readers at 29dce40 on the synthetic golden inputs, dumped by m6GoldenReference.hpp.
    const string folder = m6Golden::directory;
    const Parsed<LegacySnapshot> snapshot =
        freezeLegacy({folder + "/demand.json", folder + "/product.csv", folder + "/bookings.json"}, {});
    REQUIRE_MESSAGE(snapshot.ok(), (snapshot.error ? snapshot.error->reason : ""));
    const string golden = m6Golden::fileText("parsed.txt");
    REQUIRE(golden.rfind("request_id #STR_PA4400_20261125154458#\n", 0) == 0);
    CHECK(m6Golden::dumpParsed(snapshot.value->demand, snapshot.value->products, snapshot.value->placeholders) == golden);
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

TEST_CASE("UT-10-12 PROPOSED: the legacy snapshot fingerprint of a fixed synthetic day is the same literal on every compiler") {
    // Synthetic day, written byte for byte (binary mode, LF only), and a fully stated
    // configuration. The pallet values include 0.1, which has no short exact decimal form.
    LegacyConfig config;
    config.validation.pallet_warn_threshold = 300.0;
    config.validation.allowed_uom = {"CS"};
    config.validation.allowed_ship_cond = {"TL"};
    config.validation.allowedEquipSizes = {"53F"};
    config.validation.pallets = {{"PX2", 0.5, 1.0, 10.0, 0.1}, {"PX1", 48.0, 5.5, 48.0, 40.0}};
    config.reservations = {"53F", {"53F"}};
    config.palletPreference = {"PX1", "PX2"};
    config.pullForwardDays = 10;
    config.defaultParameter = nullopt;

    // Oracle, written by hand from the canonical form (spec 6.4: keys sorted, sorted arrays by
    // their text): every binary64 setting as its odd integer mantissa and power of two, so
    // 300 = 75 x 2^2, 0.1 = 3602879701896397 x 2^-55. The hashes are SHA-256 of these exact bytes,
    // computed outside the code under test.
    const string expectedConfigText =
        R"({"allowed_equip_sizes":["53F"],"allowed_ship_cond":["TL"],"allowed_uom":["CS"],"default_equipment":"53F",)"
        R"("default_parameter":{"known":false,"name":"DEFAULT_PARAMETER_UNKNOWN","override":null,"precedence_applied":false,)"
        R"("source":"","value":""},"known_equipment":["53F"],"pallet_preference":["PX1","PX2"],"pallet_warn_threshold":"75p2",)"
        R"("pallets":[["PX1","3p4","11p-1","3p4","5p3"],["PX2","1p-1","1p0","5p1","3602879701896397p-55"]],"pull_forward_days":10})";
    const string expectedConfig = "6cf05947252c55e699c8f29a7c45f81fcfdb5817020b6fdc1c54d322b37cf766";
    CHECK(sha256Hex(expectedConfigText) == expectedConfig);
    CHECK(legacyConfigFingerprint(config) == expectedConfig);

    const string demand =
        R"({"REQUEST_ID":"#STR_PA4400_20261125154458#","STR":[{"IDPR":"R1","BNFPO":10,"LOCFRNO":"2027","LOCTONO":"2528",)"
        R"("MATNR":"UFX-PROD","DATFR_TA":"2026-11-27","DATTO_TA":"2026-11-27","SHIP_COND":"TL","PLANNER_SNP":"S1",)"
        R"("CONFIRMED_DATE":"2026-11-27","AVAIL_DATE":"2026-11-27","TPRIO":1,"TRANS":250,"AVAIL_QTY":0,"UNITOFMEAS":"CS",)"
        R"("CTL_DATE":"2026-11-27"}],"CTL":[{"ZDATE":"","ZDAY":"WEDNESDAY","LEVEL_LOAD_START":2,"LEVEL_LOAD_END":6,"AUTO_O2":2}],"DNM":[]})";
    const string product =
        "ID,Description,Length,Width,Height,Strength,UoM,Weight,Cases_Layer,Layers_Unit_Load,Cases_Unit_Load,Pallet_ID\n"
        "UFX-PROD,Synthetic,40,48,50,5,CS,2,10,10,100,TLD\n";
    const string placeholder =
        R"({"PHOLDER":[{"LOCFRNO":"2027","LOCTONO":"2528","SHIP_COND":"TL","DATFR_TA":"2026-11-27","DATTO_TA":"2026-11-27",)"
        R"("ZZNA_EQUIP_SIZE":"53F","NO_OF_LOADS":1,"EBELN":""}]})";
    const filesystem::path folder = testTemp::runTempFolder() / "m6_pinnedFingerprint";
    filesystem::create_directories(folder);
    const LegacyInputPaths paths{(folder / "demand.json").string(), (folder / "products.csv").string(),
                                 (folder / "placeholder.json").string()};
    ofstream(paths.demand, ios::binary) << demand;
    ofstream(paths.product, ios::binary) << product;
    ofstream(paths.placeholder, ios::binary) << placeholder;

    const Parsed<LegacySnapshot> snapshot = freezeLegacy(paths, config);
    REQUIRE_MESSAGE(snapshot.ok(), (snapshot.error ? snapshot.error->reason : ""));
    CHECK(snapshot.value->files[0].sha256 == "fe47302183569e8e5ddf0beee41231a8cab7df346422f4a24daf233eb0ff8a6f");
    CHECK(snapshot.value->files[1].sha256 == "14a39c99607a9bd729bf40958f7795454557c7fd90a742e4f332b6c578f3c7ae");
    CHECK(snapshot.value->files[2].sha256 == "0a1a6add52e3dc01c05372aa594794c063a8bb7fb791f8f964fcb5bf67fd5e61");
    CHECK(snapshot.value->configFingerprint == expectedConfig);
    CHECK(snapshot.value->fingerprint == "fc06223e9a1a8dd67c132a6a67ecb1ba610c640ae592ad35fedd410ddf1e57dd");
}

TEST_CASE("UT-10-05: each LegacyConfig field changed on its own changes the configuration and snapshot fingerprints") {
    using Change = function<void(LegacyConfig&)>;
    const auto pallet = [](function<void(ob::PalletSpec&)> change) {
        return Change([change](LegacyConfig& config) { change(config.validation.pallets.front()); });
    };
    const DefaultParameterInput parameter{"PARAM", "1", "UI", nullopt};
    const auto withParameter = [parameter](function<void(DefaultParameterInput&)> change) {
        return Change([parameter, change](LegacyConfig& config) {
            DefaultParameterInput changed = parameter;
            change(changed);
            config.defaultParameter = changed;
        });
    };
    const vector<pair<string, Change>> changes = {
        {"validation.pallet_warn_threshold", [](LegacyConfig& c) { c.validation.pallet_warn_threshold = 300.5; }},
        {"validation.allowed_uom", [](LegacyConfig& c) { c.validation.allowed_uom.push_back("EA"); }},
        {"validation.allowed_ship_cond", [](LegacyConfig& c) { c.validation.allowed_ship_cond.push_back("TX"); }},
        {"validation.allowedEquipSizes", [](LegacyConfig& c) { c.validation.allowedEquipSizes.push_back("48F"); }},
        {"validation.pallets one more", [](LegacyConfig& c) { c.validation.pallets.push_back({"PX9", 1.0, 1.0, 1.0, 1.0}); }},
        {"validation.pallets[0].palletId", pallet([](ob::PalletSpec& p) { p.palletId += "X"; })},
        {"validation.pallets[0].addedWeightLb", pallet([](ob::PalletSpec& p) { p.addedWeightLb += 0.5; })},
        {"validation.pallets[0].addedHeightIn", pallet([](ob::PalletSpec& p) { p.addedHeightIn += 0.5; })},
        {"validation.pallets[0].footprintLengthIn", pallet([](ob::PalletSpec& p) { p.footprintLengthIn += 0.5; })},
        {"validation.pallets[0].footprintWidthIn", pallet([](ob::PalletSpec& p) { p.footprintWidthIn += 0.5; })},
        {"reservations.defaultEquipment", [](LegacyConfig& c) { c.reservations.defaultEquipment = "48F"; }},
        {"reservations.knownEquipment", [](LegacyConfig& c) { c.reservations.knownEquipment.push_back("48F"); }},
        {"palletPreference", [](LegacyConfig& c) { reverse(c.palletPreference.begin(), c.palletPreference.end()); }},
        {"pullForwardDays", [](LegacyConfig& c) { c.pullForwardDays = 11; }},
        {"defaultParameter set", [parameter](LegacyConfig& c) { c.defaultParameter = parameter; }},
    };
    const vector<pair<string, Change>> parameterChanges = {
        {"defaultParameter.name", withParameter([](DefaultParameterInput& p) { p.name = "PARAM2"; })},
        {"defaultParameter.value", withParameter([](DefaultParameterInput& p) { p.value = "2"; })},
        {"defaultParameter.source", withParameter([](DefaultParameterInput& p) { p.source = "FILE"; })},
        {"defaultParameter.overrideValue", withParameter([](DefaultParameterInput& p) { p.overrideValue = "3"; })},
    };
    const LegacyConfig base;
    REQUIRE(base.validation.pallets.size() >= 1);
    REQUIRE(base.palletPreference.size() >= 2);
    const string baseConfig = legacyConfigFingerprint(base);
    for (const auto& [field, change] : changes) {
        // A structured binding cannot be captured by doctest's lambda in C++17 (Clang -Wc++20-extensions).
        const string& fieldName = field;
        CAPTURE(fieldName);
        LegacyConfig changed = base;
        change(changed);
        CHECK(legacyConfigFingerprint(changed) != baseConfig);
    }
    LegacyConfig withBaseParameter = base;
    withBaseParameter.defaultParameter = parameter;
    const string baseParameter = legacyConfigFingerprint(withBaseParameter);
    for (const auto& [field, change] : parameterChanges) {
        // A structured binding cannot be captured by doctest's lambda in C++17 (Clang -Wc++20-extensions).
        const string& fieldName = field;
        CAPTURE(fieldName);
        LegacyConfig changed = base;
        change(changed);
        CHECK(legacyConfigFingerprint(changed) != baseParameter);
    }

    // Through the frozen snapshot as well, for the field the 3 Dec mutation run dropped (M12).
    LegacyConfig equipment;
    equipment.reservations = {"48F", {"53F", "48F"}};
    CHECK(freeze("configEquipment", Day{}, equipment).fingerprint != freeze("configBase", Day{}).fingerprint);

    // Read only to name the master in a message, so it is not part of the fingerprint.
    LegacyConfig masterPath;
    masterPath.validation.productMasterPath = "elsewhere.csv";
    CHECK(legacyConfigFingerprint(masterPath) == baseConfig);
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
    const ob::ReservationCoverage coverage = ob::matchDemand(*slots.m5Book, snapshot.demand.str);
    CHECK(coverage.reservationsWithoutDemand.size() == 1);

    // Nothing invented at the run seam: every slot is offered, the demand lane plans its one source,
    // and the booked-only lane gets no candidate and no hold.
    const string demandLane = laneIdOf("2027", "2528", "TL");
    const string bookedOnlyLane = laneIdOf("3000", "2528", "TL");
    RunInputs inputs{{PlanSource{"R1/10", demandLane, "CS", qty("250"), friday, friday, m6Fixtures::model7D(), {"G1", "B1", "SITE-1"}, false, {}}},
                     {},
                     "UNMAPPED"};
    for (const Slot& slot : slots.slots) {
        inputs.slots.push_back(PlannedSlot{slot, m6Fixtures::profile7D(), capabilityFingerprint(m6Fixtures::profile7D())});
    }
    const RunResult run = std::move(*runPlan(inputs, m6Fixtures::config7D()).value);
    size_t bookedOnlyLaneDates = 0;
    for (const LaneDateOutcome& outcome : run.laneDates) {
        CAPTURE(outcome.laneDate.first);
        if (outcome.laneDate.first == bookedOnlyLane) {
            ++bookedOnlyLaneDates;
            CHECK(outcome.candidates.empty());
        } else {
            CHECK(outcome.candidates.size() == 1);
        }
    }
    CHECK(bookedOnlyLaneDates == 1);
    for (const auto& entry : run.ledger.entries()) CHECK(entry.first.sourceRowId == "R1/10");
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

TEST_CASE("UT-12-06: a product master with only the column list cannot make the join report success") {
    // Synthetic: the header row alone, as a column list copied from the preview would give.
    Day day;
    day.productRows = {};
    const LegacyJoin join = joinLegacy(freeze("columnsOnly", day), {});
    CHECK(join.rows.empty());
    CHECK(join.quarantined == vector<size_t>{0});
    CHECK_FALSE(join.exceptions.empty());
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
    const string lane = laneIdOf("2027", "2528", "TL");
    const SlotResult slots = *buildSlots(snapshot, {}, LaneDateSet{{lane, addDays(friday, 1)}}).value;
    for (const Slot& slot : slots.slots) CHECK(slot.date != addDays(friday, 1));
    REQUIRE(hasMessage(slots.messages, MessageCode::E_NO_AUTHORIZED_SLOT));
    for (const Message& message : slots.messages) {
        if (message.code == MessageCode::E_NO_AUTHORIZED_SLOT) CHECK(message.sourceRows == vector<string>{"R1/10"});
    }
}

TEST_CASE("UT-22-02: a duplicate booking group adds no slots and raises W_DUPLICATE_BOOKING, as M5 skips both") {
    Day day;
    day.bookings = {booking("2026-11-27", "1"), booking("2026-11-27", "1")};
    const SlotResult slots = *buildSlots(freeze("duplicate", day), {}).value;
    CHECK(slots.slots.empty());
    REQUIRE(hasMessage(slots.messages, MessageCode::W_DUPLICATE_BOOKING));
    CHECK(slots.messages.front().sourceRows == vector<string>{"PH-0", "PH-1"});
    REQUIRE(slots.m5Book);
    CHECK(slots.m5Book->skipped.size() == 2);
    for (const ob::SkippedPlaceholder& skipped : slots.m5Book->skipped) CHECK(skipped.reason == ob::PlaceholderSkipReason::DuplicateLaneDate);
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

TEST_CASE("UT-22-04: a CTL date nobody booked gets no slot; a valid booking always gets its slots") {
    const LegacySnapshot snapshot = freeze("notRequested", Day{});
    const SlotResult slots = *buildSlots(snapshot, {}).value;
    REQUIRE(slots.slots.size() == 1);
    const AuthorizationResult legacy = authorizeLegacy(*slots.ctlWindow, slots.slots);
    for (const LaneDateStatus& status : legacy.statuses) {
        size_t onDate = 0;
        for (const Slot& slot : slots.slots) onDate += slot.laneId == status.laneId && slot.date == status.date;
        CHECK((status.status == DateStatus::Authorized) == (onDate > 0));
    }
    CHECK(legacy.statuses.size() == 5);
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
    REQUIRE(slots.m5Book);
    const ob::ReservationBook& m5 = *slots.m5Book;
    REQUIRE(m5.skipped.size() == 3);
    CHECK(m5.skipped[0].reason == ob::PlaceholderSkipReason::ZeroLoads);
    CHECK(m5.skipped[1].reason == ob::PlaceholderSkipReason::InvalidLoadCount);
    for (size_t index = 0; index < 3; ++index) {
        CHECK_FALSE(slots.bookings[index].authorized);
        CHECK(slots.bookings[index].reason == bookingSkipText(m5.skipped[index].reason));
    }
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

TEST_CASE("UT-22-08: a lane-date booked on three rows of mixed contents gives no slot and skips all 8 trucks") {
    Day day;
    day.bookings = {bookingRow("2026-11-27", "2026-11-27", "3"), bookingRow("2026-11-27", "2026-11-27", "2", "TL", ""),
                    bookingRow("2026-11-27", "2026-11-27", "3")};
    const SlotResult slots = *buildSlots(freeze("mixedDuplicate", day), {}).value;
    CHECK(slots.slots.empty());
    long long skipped = 0;
    for (const BookingDisposition& booking : slots.bookings) {
        CHECK_FALSE(booking.authorized);
        CHECK(booking.reason == bookingSkipText(ob::PlaceholderSkipReason::DuplicateLaneDate));
        skipped += booking.trucks;
    }
    CHECK(skipped == 8);
    REQUIRE(hasMessage(slots.messages, MessageCode::W_DUPLICATE_BOOKING));
    CHECK(slots.messages.front().evidence.at("skipped_trucks") == "8");
    REQUIRE(slots.m5Book);
    CHECK(slots.m5Book->skipped.size() == 3);
    for (const ob::SkippedPlaceholder& entry : slots.m5Book->skipped) CHECK(entry.reason == ob::PlaceholderSkipReason::DuplicateLaneDate);
}

TEST_CASE("UT-22-08 R05: an invalid arrival is skipped before duplicate grouping, so its valid twin keeps its slot") {
    const auto dispositions = [](const vector<string>& bookings, const string& name) {
        Day day;
        day.bookings = bookings;
        return *buildSlots(freeze(name, day), {}).value;
    };
    const vector<string> rows = {bookingRow("2026-11-27", "2026-12-01", "1"), bookingRow("2026-11-27", "2026-11-26", "2"),
                                 bookingRow("2026-11-27", "2026-11-29", "1", "TF")};
    const SlotResult slots = dispositions(rows, "r05");
    long long authorized = 0;
    long long skipped = 0;
    for (const BookingDisposition& booking : slots.bookings) (booking.authorized ? authorized : skipped) += booking.trucks;
    CHECK(authorized == 2);
    CHECK(skipped == 2);
    REQUIRE(slots.slots.size() == 2);
    CHECK(slots.slots[0].laneId == laneIdOf("2027", "2528", "TF"));
    CHECK(slots.slots[1].laneId == laneIdOf("2027", "2528", "TL"));
    CHECK(slots.bookings[1].reason == bookingSkipText(ob::PlaceholderSkipReason::InvalidDeliveryDate));
    CHECK_FALSE(hasMessage(slots.messages, MessageCode::W_DUPLICATE_BOOKING));
    const SlotResult reversed = dispositions({rows[2], rows[1], rows[0]}, "r05reversed");
    REQUIRE(reversed.slots.size() == 2);
    for (size_t index = 0; index < 2; ++index) CHECK(reversed.slots[index].laneId == slots.slots[index].laneId);
}

TEST_CASE("UT-03-07: a booking whose arrival precedes its departure is reported with that reason, with or without an upstream message") {
    for (const string& extra : {string(""), string(R"(,"MESSAGE":"Entity_M6_TEST_ONLY")")}) {
        Day day;
        day.bookings = {bookingRow("2026-11-28", "2026-11-27", "2", "TL", "53F", extra)};
        const SlotResult slots = *buildSlots(freeze(extra.empty() ? "arrivalPlain" : "arrivalMasked", day), {}).value;
        CAPTURE(extra);
        CHECK(slots.slots.empty());
        REQUIRE(slots.messages.size() == 1);
        CHECK(slots.messages[0].code == MessageCode::X_BOOKING_SKIPPED);
        CHECK(slots.messages[0].sourceRows == vector<string>{"PH-0"});
        CHECK(slots.messages[0].evidence.at("reason") == "arrival precedes departure, or is not a real date");
        CHECK(slots.messages[0].evidence.at("arrival") == "2026-11-27");
    }
}

TEST_CASE("m6Slots: a booking outside the CTL window keeps its slots, and M5's skip is reported as a known difference") {
    Day day;
    day.bookings = {booking("2026-11-26", "1"), booking("2026-12-02", "1")};
    const SlotResult slots = *buildSlots(freeze("outsideWindow", day), {}).value;
    CHECK(slots.slots.size() == 2);
    REQUIRE(slots.m5Book);
    REQUIRE(slots.m5Book->skipped.size() == 2);
    CHECK(slots.m5Book->skipped[0].reason == ob::PlaceholderSkipReason::BeforeWindow);
    CHECK(slots.m5Book->skipped[1].reason == ob::PlaceholderSkipReason::AfterWindow);
    size_t differences = 0;
    for (const Message& message : slots.messages) differences += message.code == MessageCode::X_KNOWN_M5_DIFFERENCE;
    CHECK(differences == 2);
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
    CHECK_FALSE(deriveUnitLoads(qty("9223372036854775807"), 1).ok());
}

TEST_CASE("UT-30-10: the stored quantity stays 250 CS; 2.5 unit loads is derived") {
    const LegacySnapshot snapshot = freeze("derived", Day{});
    const ConvertedLine line = *convertLine(snapshot, 0, snapshot.products.products, {}).value;
    CHECK(line.nativeQuantity == qty("250"));
    CHECK(line.nativeUom == "CS");
    CHECK(line.unitLoads.unitLoadHundredths == 250);
    CHECK(line.unitLoads.remainder == qty("50"));
}

TEST_CASE("UT-30-12: an explicit order-item PalletID wins over divisibility and preference") {
    Day day;
    day.productRows = {"UFX-PROD-2V,Synthetic,40,48,50,5,CS,2,10,10,84,P84", "UFX-PROD-2V,Synthetic,40,48,50,5,CS,2,10,10,168,P168"};
    day.demandRows = {strRow("R1", "UFX-PROD-2V", "2026-11-27", "336"), strRow("R2", "UFX-PROD-2V", "2026-11-27", "252"),
                      strRow("R3", "UFX-PROD-2V", "2026-11-27", "252")};
    LegacyConfig config;
    config.palletPreference = {"P84", "P168"};
    const LegacySnapshot snapshot = freeze("explicitPallet", day, config);
    const vector<ob::ProductRecord> variants = snapshot.products.products;

    const ConvertedLine both = *convertLine(snapshot, 0, variants, config, string("P168")).value;
    CHECK(both.product.pallet_id == "P168");
    CHECK(both.explicitAssignment);
    CHECK(both.unitLoads.wholeUnitLoads == 2);
    CHECK(both.unitLoads.remainder.isZero());

    const ConvertedLine partial = *convertLine(snapshot, 1, variants, config, string("P168")).value;
    CHECK(partial.product.pallet_id == "P168");
    CHECK(partial.unitLoads.wholeUnitLoads == 1);
    CHECK(partial.unitLoads.remainder == qty("84"));
    CHECK(partial.unitLoads.unitLoadHundredths == 150);
    CHECK(convertLine(snapshot, 1, variants, config).value->product.pallet_id == "P84");

    const Parsed<ConvertedLine> unknown = convertLine(snapshot, 2, variants, config, string("P999"));
    REQUIRE_FALSE(unknown.ok());
    CHECK(unknown.error->field == "PalletID");
    CHECK(unknown.error->text == "R3/10");
    CHECK(unknown.error->reason.find("X_PALLET_ASSIGNMENT_UNKNOWN") == 0);

    const UnitLoadModel model{true, partial.product.cases_unit_load, Hundredths(200), Hundredths(1000), partial.product.pallet_id,
                              Hundredths(4800), Hundredths(4000), Hundredths(5000)};
    const HandlingUnitsResult units = *buildHandlingUnits({partial.sourceRowId, "CS", partial.nativeQuantity, friday, friday,
                                                           ServiceClass::MustGo, HoldReason::Due}, model).value;
    REQUIRE(units.units.size() == 2);
    for (const HandlingUnitRecord& unit : units.units) CHECK(unit.palletId == "P168");
}

TEST_CASE("UT-30-12 UT-31-13 UT-92-03: the legacy run entry keeps the explicit PalletID through the run, with the full deck tare and its own fingerprint") {
    // Synthetic UFX-PROD-2V day: one line of 252 CS assigned P168 although P84 is the configured
    // preference; one 53F booking on Friday; measures 2 lb per case, a 10 lb deck, 48 x 40 x 50 in.
    Day day;
    day.productRows = {"UFX-PROD-2V,Synthetic,40,48,50,5,CS,2,10,10,84,P84", "UFX-PROD-2V,Synthetic,40,48,50,5,CS,2,10,10,168,P168"};
    day.demandRows = {strRow("R1", "UFX-PROD-2V", "2026-11-27", "252")};
    LegacyRunSettings settings;
    settings.config.palletPreference = {"P84", "P168"};
    settings.equipment.catalogue["53F"] =
        CapabilityInput{Hundredths(24000), Hundredths(10000), Hundredths(11000), Hundredths(210000), int64_t{1000}, false, false};
    settings.equipment.defaultCode = "53F";
    const UnitLoadMeasures measures{Hundredths(200), Hundredths(1000), Hundredths(4800), Hundredths(4000), Hundredths(5000), 0, false};
    settings.measures.insert({{"UFX-PROD-2V", "P84"}, measures});
    settings.measures.insert({{"UFX-PROD-2V", "P168"}, measures});
    settings.assignedPalletIds["R1/10"] = "P168";
    RunConfig config;
    config.runId = "run-1";
    config.snapshotFingerprint = "caller-value-is-ignored";

    const Parsed<LegacyRun> parsed = runLegacy(write("legacyRun", day), settings, config);
    REQUIRE_MESSAGE(parsed.ok(), (parsed.error ? parsed.error->reason : ""));
    const LegacyRun& legacy = *parsed.value;
    REQUIRE(legacy.run.laneDates.size() == 1);
    REQUIRE(legacy.run.laneDates[0].candidates.size() == 1);
    const CandidateKey key = legacy.run.laneDates[0].candidates[0];
    const CandidateContent& candidate = legacy.run.store.find(key)->content();

    // UT-30-12: P168 in every handling unit, the candidate and the T3 projection; 168 + 84 CS.
    REQUIRE(candidate.handlingUnits.size() == 2);
    const HandlingUnitRecord& whole = candidate.handlingUnits[0];
    const HandlingUnitRecord& partial = candidate.handlingUnits[1];
    CHECK(whole.palletId == "P168");
    CHECK(partial.palletId == "P168");
    CHECK(whole.constituents.front().quantity == qty("168"));
    CHECK(partial.constituents.front().quantity == qty("84"));
    // UT-31-13: the partial unit carries its whole 10 lb deck: 84 x 2 + 10 = 178 lb; whole 168 x 2 + 10 = 346 lb.
    CHECK(whole.cargoForm == CargoForm::WholeUnitLoad);
    CHECK(partial.cargoForm == CargoForm::PartialUnitLoadOnDeck);
    CHECK(whole.gross == Hundredths(34600));
    CHECK(partial.gross == Hundredths(17800));
    CHECK(partial.tare == Hundredths(1000));
    CHECK(partial.deckCount == 1);
    const T3Projection projection = projectForT3(legacy.run.store, key);
    REQUIRE(projection.json);
    const auto occurrences = [&](const string& part) {
        size_t count = 0;
        for (size_t at = projection.json->find(part); at != string::npos; at = projection.json->find(part, at + 1)) ++count;
        return count;
    };
    CHECK(occurrences(R"("pallet_id":"P168")") == 2);
    CHECK(occurrences(R"("pallet_id":"P84")") == 0);
    CHECK(occurrences(R"("gross_hundredths_lb":17800)") == 1);
    CHECK(occurrences(R"("tare_hundredths_lb":1000)") == 2);
    // The hold names the same two units and the whole 252 CS.
    const LedgerEntry& entry = *legacy.run.ledger.entry({"R1/10", "CS"});
    CHECK(entry.heldTotal == qty("252"));
    CHECK(entry.unheld.isZero());
    REQUIRE(entry.holds.size() == 1);
    CHECK(legacy.run.ledger.isUnitHeld(whole.huId));
    CHECK(legacy.run.ledger.isUnitHeld(partial.huId));
    // The slot comes from the booking, with the catalogue's 53F profile.
    REQUIRE(legacy.inputs.slots.size() == 1);
    CHECK(candidate.slot.slotId == legacy.inputs.slots[0].slot.slotId);
    CHECK(legacy.inputs.slots[0].profile.payload == Hundredths(210000));

    // UT-92-03: the fingerprint is computed by the entry, never the caller's; it names the candidate;
    // the same content at another path gives the same one; one input change gives another.
    CHECK(legacy.config.snapshotFingerprint != "caller-value-is-ignored");
    CHECK(legacy.config.snapshotFingerprint != legacy.snapshot.fingerprint);
    CHECK(legacy.config.snapshotFingerprint.size() == 64);
    CHECK(key.candidateId == candidateId(legacy.config.snapshotFingerprint, candidate.laneId, candidate.departureDate,
                                         candidate.slot.slotId, candidate.slot.slotPosition));
    CHECK(runLegacy(write("legacyRunOtherPath", day), settings, config).value->config.snapshotFingerprint ==
          legacy.config.snapshotFingerprint);
    Day oneMore = day;
    oneMore.demandRows = {strRow("R1", "UFX-PROD-2V", "2026-11-27", "253")};
    CHECK(runLegacy(write("legacyRunQuantity", oneMore), settings, config).value->config.snapshotFingerprint !=
          legacy.config.snapshotFingerprint);
    // Same files, different measures: only the run inputs differ, and the fingerprint still moves.
    LegacyRunSettings heavier = settings;
    heavier.measures.at({"UFX-PROD-2V", "P168"}).caseWeight = Hundredths(201);
    CHECK(runLegacy(write("legacyRunMeasures", day), heavier, config).value->config.snapshotFingerprint !=
          legacy.config.snapshotFingerprint);

    // Without the assignment the configured preference decides (P84, three whole units).
    LegacyRunSettings unassigned = settings;
    unassigned.assignedPalletIds.clear();
    const LegacyRun preferred = std::move(*runLegacy(write("legacyRunPreferred", day), unassigned, config).value);
    REQUIRE(preferred.run.laneDates[0].candidates.size() == 1);
    for (const HandlingUnitRecord& unit : preferred.run.store.find(preferred.run.laneDates[0].candidates[0])->content().handlingUnits) {
        CHECK(unit.palletId == "P84");
    }
}

TEST_CASE("UT-30-12: the legacy run entry reports an assigned PalletID the product does not list and plans nothing for it") {
    Day day;
    day.productRows = {"UFX-PROD-2V,Synthetic,40,48,50,5,CS,2,10,10,84,P84", "UFX-PROD-2V,Synthetic,40,48,50,5,CS,2,10,10,168,P168"};
    day.demandRows = {strRow("R3", "UFX-PROD-2V", "2026-11-27", "252")};
    LegacyRunSettings settings;
    settings.equipment.catalogue["53F"] =
        CapabilityInput{Hundredths(24000), Hundredths(10000), Hundredths(11000), Hundredths(210000), int64_t{1000}, false, false};
    settings.assignedPalletIds["R3/10"] = "P999";
    RunConfig config;
    config.runId = "run-1";
    const LegacyRun legacy = std::move(*runLegacy(write("legacyRunUnknownPallet", day), settings, config).value);
    CHECK(legacy.inputs.sources.empty());
    CHECK(legacy.run.ledger.entries().empty());
    bool reported = false;
    for (const Message& message : legacy.messages) {
        reported = reported || (message.code == MessageCode::X_PALLET_ASSIGNMENT_UNKNOWN && message.sourceRows == vector<string>{"R3/10"} &&
                                message.evidence.at("field") == "PalletID");
    }
    CHECK(reported);
}

TEST_CASE("UT-30-13: two items of one product keep their own pallet assignments in either processing order") {
    Day day;
    day.productRows = {"UFX-PROD-2V,Synthetic,40,48,50,5,CS,2,10,10,84,P84", "UFX-PROD-2V,Synthetic,40,48,50,5,CS,2,10,10,168,P168"};
    day.demandRows = {strRow("I1", "UFX-PROD-2V", "2026-11-27", "336"), strRow("I2", "UFX-PROD-2V", "2026-11-27", "336")};
    const LegacySnapshot snapshot = freeze("perLinePallet", day);
    const vector<pair<size_t, string>> assignments = {{0, "P84"}, {1, "P168"}};
    for (const bool reversed : {false, true}) {
        map<string, pair<size_t, string>> bySource;
        for (size_t step = 0; step < assignments.size(); ++step) {
            const auto& [line, pallet] = assignments[reversed ? assignments.size() - 1 - step : step];
            const ConvertedLine converted = *convertLine(snapshot, line, snapshot.products.products, {}, pallet).value;
            const UnitLoadModel model{true, converted.product.cases_unit_load, Hundredths(200), Hundredths(1000), converted.product.pallet_id,
                                      Hundredths(4800), Hundredths(4000), Hundredths(5000)};
            const HandlingUnitsResult units = *buildHandlingUnits({converted.sourceRowId, "CS", converted.nativeQuantity, friday, friday,
                                                                   ServiceClass::MustGo, HoldReason::Due}, model).value;
            ExactQty total = qty("0");
            for (const HandlingUnitRecord& unit : units.units) {
                CHECK(unit.palletId == pallet);
                CHECK(unit.cargoForm == CargoForm::WholeUnitLoad);
                total = *total.plus(unit.constituents.front().quantity);
            }
            CHECK(total == qty("336"));
            bySource[converted.sourceRowId] = {units.units.size(), pallet};
        }
        CAPTURE(reversed);
        CHECK(bySource.at("I1/10") == make_pair(size_t{4}, string("P84")));
        CHECK(bySource.at("I2/10") == make_pair(size_t{2}, string("P168")));
    }
}

TEST_CASE("UT-10-11: TRANS tokens that alias at binary64 precision" * doctest::skip() *
          doctest::description("SKIP: blocked by engineering - legacy quantity precision and token path not pinned")) {
    FAIL("blocked by engineering - legacy quantity precision and token path not pinned");
}

TEST_CASE("UT-13-03: a changed default parameter changes the snapshot fingerprint, not necessarily the slots") {
    LegacyConfig tld;
    tld.defaultParameter = DefaultParameterInput{"PALLET_DEFAULT", "TLD", "synthetic", nullopt};
    LegacyConfig gma = tld;
    gma.defaultParameter = DefaultParameterInput{"PALLET_DEFAULT", "GMA", "synthetic", nullopt};
    const LegacySnapshot first = freeze("paramTld", Day{}, tld);
    const LegacySnapshot second = freeze("paramGma", Day{}, gma);
    CHECK(first.fingerprint != second.fingerprint);
    const vector<Slot> firstSlots = buildSlots(first, tld).value->slots;
    const vector<Slot> secondSlots = buildSlots(second, gma).value->slots;
    REQUIRE(firstSlots.size() == secondSlots.size());
    CHECK(firstSlots[0].slotId == secondSlots[0].slotId);
}

TEST_CASE("UT-13-05: different pallet-selection settings change the fingerprint but never stand in for the UI parameter") {
    LegacyConfig first;
    first.palletPreference = {"P84", "P168"};
    LegacyConfig second;
    second.palletPreference = {"P168", "P84"};
    const LegacySnapshot a = freeze("palletSelectA", Day{}, first);
    const LegacySnapshot b = freeze("palletSelectB", Day{}, second);
    CHECK(a.fingerprint != b.fingerprint);
    CHECK_FALSE(recordDefaultParameter(first.defaultParameter).known);
    CHECK(recordDefaultParameter(second.defaultParameter).name == "DEFAULT_PARAMETER_UNKNOWN");
    const vector<Slot> slotsA = buildSlots(a, first).value->slots;
    const vector<Slot> slotsB = buildSlots(b, second).value->slots;
    REQUIRE(slotsA.size() == slotsB.size());
    CHECK(slotsA[0].slotId == slotsB[0].slotId);
}

TEST_CASE("UT-30-11: a product shaped like 105553001 plans its November lines on their assigned TLD") {
    // Synthetic, not customer data: the shape of 105553001 in the November master (GMA 14 x 6 =
    // 84 CS, TLD 14 x 12 = 168 CS) and its November order items, 168 and 336 CS, each assigned TLD.
    Day day;
    day.productRows = {"UFX-PROD-GT,Synthetic,13,10,8,6,CS,10,14,6,84,GMA", "UFX-PROD-GT,Synthetic,13,10,8,6,CS,10,14,12,168,TLD"};
    day.demandRows = {strRow("R1", "UFX-PROD-GT", "2026-11-27", "168"), strRow("R2", "UFX-PROD-GT", "2026-11-27", "336")};
    const LegacyConfig config;
    const LegacySnapshot snapshot = freeze("shapeOf105553001", day, config);
    const vector<ob::ProductRecord> variants = snapshot.products.products;
    const ConvertedLine one = *convertLine(snapshot, 0, variants, config, string("TLD")).value;
    CHECK(one.product.pallet_id == "TLD");
    CHECK(one.explicitAssignment);
    CHECK(one.unitLoads.wholeUnitLoads == 1);
    CHECK(one.unitLoads.remainder.isZero());
    const ConvertedLine two = *convertLine(snapshot, 1, variants, config, string("TLD")).value;
    CHECK(two.product.pallet_id == "TLD");
    CHECK(two.unitLoads.wholeUnitLoads == 2);
    CHECK(two.unitLoads.remainder.isZero());
    // Without the assignment M5's divisibility rule takes the smaller GMA unit load: twice as many.
    for (size_t row = 0; row < 2; ++row) {
        const ConvertedLine unassigned = *convertLine(snapshot, row, variants, config).value;
        CHECK(unassigned.product.pallet_id == "GMA");
        CHECK(unassigned.unitLoads.wholeUnitLoads == (row + 1) * 2);
    }
}

TEST_CASE("UT-10-13 PROPOSED: directory and missing-file inputs return a typed refusal") {
    const auto paths = m6LegacyDay::write("unreadable_legacy_input", m6LegacyDay::Day{});
    const auto snapshot = freezeLegacy(paths, {});
    REQUIRE(snapshot.ok());
    auto changed = paths;
    changed.demand = filesystem::path(paths.demand).parent_path().string();
    const auto directory = freezeLegacy(changed, {});
    REQUIRE_FALSE(directory.ok());
    CHECK(directory.error->field == "demand");
    CHECK(changedSinceFreeze(*snapshot.value, changed) == vector<string>{"demand"});
    changed.demand = (filesystem::path(changed.demand) / "missing.json").string();
    const auto missing = runLegacy(changed, {}, m6Fixtures::config7D());
    REQUIRE_FALSE(missing.ok());
    CHECK(missing.error->field == "demand");
}

TEST_CASE("UT-10-14 PROPOSED: runLegacy keeps exact numeric TRANS and quarantines malformed rows") {
    auto day = m6LegacyDay::Day{};
    day.demandRows = {strRow("fraction", "UFX-PROD", "2026-11-27", "1.25"),
                      strRow("string", "UFX-PROD", "2026-11-27", R"("125")"),
                      strRow("null", "UFX-PROD", "2026-11-27", "null"),
                      strRow("zero", "UFX-PROD", "2026-11-27", "0"),
                      strRow("negative", "UFX-PROD", "2026-11-27", "-1"),
                      strRow("duplicate", "UFX-PROD", "2026-11-27", "1"),
                      strRow("duplicate", "UFX-PROD", "2026-11-27", "2"),
                      strRow("unknown", "MISSING", "2026-11-27", "1"),
                      strRow("limit", "UFX-PROD", "2026-11-27", "9223372036854775807")};
    LegacyRunSettings settings;
    settings.equipment.catalogue["53F"] =
        CapabilityInput{Hundredths(24000), Hundredths(10000), Hundredths(11000), Hundredths(210000), int64_t{1000}, false, false};
    const auto result = runLegacy(write("malformed_quantities", day), settings, m6Fixtures::config7D());
    REQUIRE(result.ok());
    const auto& run = *result.value;
    REQUIRE(run.snapshot.nativeQuantities.size() == day.demandRows.size());
    CHECK(run.snapshot.nativeQuantities[0] == *ExactQty::parse("1.25").value);
    CHECK_FALSE(run.snapshot.nativeQuantities[1]);
    CHECK_FALSE(run.snapshot.nativeQuantities[2]);
    CHECK(run.snapshot.nativeQuantities.back() == *ExactQty::parse("9223372036854775807").value);
    REQUIRE(run.inputs.sources.size() == 1);
    CHECK(run.inputs.sources.front().sourceRowId == "fraction/10");
    const auto* line = run.run.ledger.entry({"fraction/10", "CS"});
    REQUIRE(line);
    CHECK(line->heldTotal.isZero());
    CHECK(line->unheld == *ExactQty::parse("1.25").value);
    CHECK(count_if(run.messages.begin(), run.messages.end(), [](const Message& message) {
        return message.code == MessageCode::E_INPUT_DUPLICATE_ROW;
    }) == 2);

    day.demandRows.clear();
    const auto empty = runLegacy(write("empty_demand", day), settings, m6Fixtures::config7D());
    REQUIRE(empty.ok());
    CHECK(empty.value->inputs.slots.size() == 1);
    CHECK(empty.value->run.ledger.entries().empty());
    CHECK(empty.value->run.store.liveKeys().empty());
}

TEST_CASE("UT-22-07: reordering valid legacy bookings and demand preserves keyed cargo and slot IDs") {
    auto day = m6LegacyDay::Day{};
    day.demandRows = {strRow("A", "UFX-PROD", "2026-11-27", "100"),
                      strRow("B", "UFX-PROD", "2026-11-28", "50", "CS", "3000", "4000")};
    day.bookings = {booking("2026-11-27", "1"), booking("2026-11-28", "1", "3000", "4000")};
    LegacyRunSettings settings;
    settings.equipment.catalogue["53F"] =
        CapabilityInput{Hundredths(24000), Hundredths(10000), Hundredths(11000), Hundredths(210000), int64_t{1000}, false, false};
    settings.measures.emplace(make_pair("UFX-PROD", "TLD"),
                              UnitLoadMeasures{Hundredths(200), Hundredths(1000), Hundredths(4800), Hundredths(4000), Hundredths(5000)});
    const auto first = runLegacy(write("legacy_order_original", day), settings, m6Fixtures::config7D(1));
    REQUIRE(first.ok());
    reverse(day.demandRows.begin(), day.demandRows.end());
    reverse(day.bookings.begin(), day.bookings.end());
    const auto second = runLegacy(write("legacy_order_reversed", day), settings, m6Fixtures::config7D(8));
    REQUIRE(second.ok());
    CHECK(first.value->snapshot.fingerprint != second.value->snapshot.fingerprint);
    CHECK(runInputsFingerprint(first.value->inputs) == runInputsFingerprint(second.value->inputs));
    const auto selected = [](const LegacyRun& run) {
        map<string, vector<string>> selectedBySlot;
        for (const CandidateKey& key : run.run.store.liveKeys()) {
            const auto& candidate = run.run.store.find(key)->content();
            auto& units = selectedBySlot[candidate.slot.slotId];
            for (const HandlingUnitRecord& unit : candidate.handlingUnits) units.push_back(unit.huId);
        }
        return selectedBySlot;
    };
    const auto cargo = selected(*first.value);
    REQUIRE(cargo.size() == 2);
    CHECK(cargo == selected(*second.value));
}

TEST_CASE("UT-30-12: an unknown explicit pallet code at the legacy entry is X_PALLET_ASSIGNMENT_UNKNOWN (D5)") {
    const auto paths = m6LegacyDay::write("unknown_assigned_pallet_run", m6LegacyDay::Day{});
    LegacyRunSettings settings;
    settings.assignedPalletIds.emplace("R1/10", "UNKNOWN");
    const auto run = runLegacy(paths, settings, m6Fixtures::config7D());
    REQUIRE(run.ok());
    CHECK(run.value->inputs.sources.empty());
    CHECK(run.value->run.store.liveKeys().empty());
    CHECK(count_if(run.value->messages.begin(), run.value->messages.end(), [](const Message& message) {
        return message.code == MessageCode::X_PALLET_ASSIGNMENT_UNKNOWN && message.sourceRows == vector<string>{"R1/10"};
    }) == 1);
}

TEST_CASE("UT-62-09 PROPOSED: in a legacy run two planners with no do-not-mix flag share a truck, as in M5's lane group") {
    const LegacyRun legacy = legacyRunOf("segregationShared", twoPlannerDay("S2", "1"), fittingSettings());
    CHECK(sourceRowsPerTruck(legacy) == vector<set<string>>{{"R1/10", "R2/10"}});
    CHECK_FALSE(hasMessage(legacy.run.messages, MessageCode::W_SEGREGATION));
}

TEST_CASE("UT-62-02 (legacy run): a do-not-mix flagged planner never shares a truck, even inside one trusted building") {
    Day day = twoPlannerDay("S2", "2");
    day.doNotMixRows = {doNotMixRow("S2")};
    const LegacyRun legacy = legacyRunOf("segregationFlagged", day, fittingSettings());
    CHECK(sourceRowsPerTruck(legacy) == vector<set<string>>{{"R1/10"}, {"R2/10"}});
    CHECK(hasMessage(legacy.run.messages, MessageCode::W_SEGREGATION));

    LegacyRunSettings oneBuilding = fittingSettings();
    oneBuilding.groups["S1|2027"] = SegregationGroup{"S1|2027", "B1", "SITE-1"};
    oneBuilding.groups["S2|2027"] = SegregationGroup{"S2|2027", "B1", "SITE-1"};
    CHECK(sourceRowsPerTruck(legacyRunOf("segregationFlaggedOneBuilding", day, oneBuilding)) == vector<set<string>>{{"R1/10"}, {"R2/10"}});
}

TEST_CASE("UT-62-01 (legacy run): explicit trusted building IDs keep two unflagged planners apart") {
    LegacyRunSettings settings = fittingSettings();
    settings.groups["S1|2027"] = SegregationGroup{"S1|2027", "B1", "SITE-1"};
    settings.groups["S2|2027"] = SegregationGroup{"S2|2027", "B2", "SITE-2"};
    const LegacyRun legacy = legacyRunOf("segregationBuildings", twoPlannerDay("S2", "2"), settings);
    CHECK(sourceRowsPerTruck(legacy) == vector<set<string>>{{"R1/10"}, {"R2/10"}});
    bool named = false;
    for (const Message& message : legacy.run.messages) {
        if (message.code == MessageCode::W_SEGREGATION) named = named || message.evidence.at("buildings") == "B1,B2";
    }
    CHECK(named);
}

TEST_CASE("UT-62-10 PROPOSED: the do-not-mix reading is M5's: Strict keeps flagged planners apart, FlaggedVsNormal only from unflagged ones") {
    Day bothFlagged = twoPlannerDay("S2", "2");
    bothFlagged.doNotMixRows = {doNotMixRow("S1"), doNotMixRow("S2")};
    Day oneFlagged = twoPlannerDay("S2", "2");
    oneFlagged.doNotMixRows = {doNotMixRow("S2")};
    LegacyRunSettings settings = fittingSettings();
    CHECK(sourceRowsPerTruck(legacyRunOf("readingStrict", bothFlagged, settings)) == vector<set<string>>{{"R1/10"}, {"R2/10"}});
    settings.doNotMixReading = ob::SegregationReading::FlaggedVsNormal;
    CHECK(sourceRowsPerTruck(legacyRunOf("readingFlaggedVsNormal", bothFlagged, settings)) == vector<set<string>>{{"R1/10", "R2/10"}});
    CHECK(sourceRowsPerTruck(legacyRunOf("readingFlaggedVsNormalOne", oneFlagged, settings)) == vector<set<string>>{{"R1/10"}, {"R2/10"}});
}

namespace {

// One line due Friday 2026-11-27, with the AVAIL_DATE given, and one Friday booking.
Day availabilityDay(const string& availDate) {
    Day day;
    day.demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "100", "CS", "2027", "2528", "S1", availDate)};
    day.bookings = {booking("2026-11-27", "1")};
    return day;
}

LegacyRunSettings offsetSettings(int offset) {
    LegacyRunSettings settings = fittingSettings();
    settings.availabilityOffsetDays = offset;
    return settings;
}

size_t loadsOf(const LegacyRun& legacy) {
    size_t loads = 0;
    for (const LaneDateOutcome& outcome : legacy.run.laneDates) loads += outcome.candidates.size();
    return loads;
}

}  // namespace

TEST_CASE("UT-61-13 PROPOSED: the availability offset is 1 by default, the client's AvailableBy = AVAIL_DATE + 1 day") {
    CHECK(LegacyRunSettings{}.availabilityOffsetDays == 1);
    const LegacyRun legacy = legacyRunOf("availabilityDefault", availabilityDay("2026-11-26"), LegacyRunSettings(fittingSettings()));
    REQUIRE(legacy.inputs.sources.size() == 1);
    CHECK(legacy.inputs.sources[0].available == friday);
}

TEST_CASE("UT-61-14 PROPOSED: offset 0: a line available on the departure day departs that day (M5's legacy reading)") {
    const LegacyRun sameDay = legacyRunOf("availabilityOffset0Same", availabilityDay("2026-11-27"), offsetSettings(0));
    REQUIRE(sameDay.inputs.sources.size() == 1);
    CHECK(sameDay.inputs.sources[0].available == friday);
    CHECK(loadsOf(sameDay) == 1);
    CHECK(sameDay.run.ledger.entry({"R1/10", "CS"})->unheld.isZero());

    const LegacyRun dayAfter = legacyRunOf("availabilityOffset0After", availabilityDay("2026-11-28"), offsetSettings(0));
    CHECK(loadsOf(dayAfter) == 0);
    CHECK(dayAfter.run.ledger.entry({"R1/10", "CS"})->unheld == qty("100"));
}

TEST_CASE("UT-61-15 PROPOSED: offset 1: the AVAIL_DATE day itself is too early, the day after is the boundary") {
    const LegacyRun sameDay = legacyRunOf("availabilityOffset1Same", availabilityDay("2026-11-27"), offsetSettings(1));
    REQUIRE(sameDay.inputs.sources.size() == 1);
    CHECK(sameDay.inputs.sources[0].available == CalendarDate{2026, 11, 28});
    CHECK(loadsOf(sameDay) == 0);
    CHECK(sameDay.run.ledger.entry({"R1/10", "CS"})->unheld == qty("100"));
    bool notYetAvailable = false;
    for (const NotHeld& entry : sameDay.run.notHeld) notYetAvailable = notYetAvailable || (entry.sourceRowId == "R1/10" && entry.reason == "NOT_YET_AVAILABLE");
    CHECK(notYetAvailable);

    const LegacyRun boundary = legacyRunOf("availabilityOffset1Boundary", availabilityDay("2026-11-26"), offsetSettings(1));
    CHECK(boundary.inputs.sources[0].available == friday);
    CHECK(loadsOf(boundary) == 1);
    CHECK(boundary.run.ledger.entry({"R1/10", "CS"})->unheld.isZero());
}

TEST_CASE("UT-30-14 PROPOSED: representable unit loads survive overflowing conversion intermediates") {
    const auto max = *ExactQty::parse("9223372036854775807").value;
    const auto whole = deriveUnitLoads(max, max.digits());
    REQUIRE(whole.ok());
    CHECK(whole.value->wholeUnitLoads == 1);
    CHECK(whole.value->remainder.isZero());
    CHECK(whole.value->unitLoadHundredths == 100);
    const auto half = deriveUnitLoads(max, max.digits() / 2 + 1);
    REQUIRE(half.ok());
    CHECK(half.value->wholeUnitLoads == 1);
    CHECK(half.value->remainder == *ExactQty::parse("4611686018427387903").value);
    CHECK(half.value->unitLoadHundredths == 200);
    const auto tiny = deriveUnitLoads(*ExactQty::parse("0.000000000000000001").value, 100);
    REQUIRE(tiny.ok());
    CHECK(tiny.value->wholeUnitLoads == 0);
    CHECK(tiny.value->unitLoadHundredths == 1);
    const auto atLimit = deriveUnitLoads(max, 100);
    REQUIRE(atLimit.ok());
    CHECK(atLimit.value->unitLoadHundredths == max.digits());
}

}  // TEST_SUITE
