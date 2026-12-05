#include "doctest.h"
#include "json.hpp"
#include "m6Canonical.hpp"
#include "m6FloorChecker.hpp"
#include "m6LegacyDay.hpp"
#include "../customerData.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>
#endif

using namespace std;
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

string contents(const fs::path& file) {
    ifstream stream(file, ios::binary);
    REQUIRE(stream.good());
    return string((istreambuf_iterator<char>(stream)), istreambuf_iterator<char>());
}

string shellPath(const fs::path& path) {
#ifdef _WIN32
    return '"' + path.string() + '"';
#else
    string result = "'";
    for (const char ch : path.string()) result += ch == '\'' ? "'\\''" : string(1, ch);
    return result + "'";
#endif
}

int cli(const string& args, const fs::path& log) {
    const string command = shellPath(OB_M6_CLI_PATH) + ' ' + args + " > " + shellPath(log) + " 2>&1";
#ifdef _WIN32
    return system(('"' + command + '"').c_str());
#else
    const int result = system(command.c_str());
    return result >= 0 && WIFEXITED(result) ? WEXITSTATUS(result) : -1;
#endif
}

// doctest builds a _MESSAGE text lazily, while it reports the assertion (always under --success,
// as m6RealData runs). contents() asserts too, and an assertion inside that report crashes doctest
// 2.4.11, so the log is read before the assertion that shows it.
void requireCliSuccess(int status, const fs::path& log) {
    const string cliOutput = contents(log);
    REQUIRE_MESSAGE(status == 0, cliOutput);
}

const auto& temp = testTemp::runTempFolder();

string cliPaths(const ob::m6::LegacyInputPaths& paths, const fs::path& params) {
    return "--demand " + shellPath(paths.demand) + " --product " + shellPath(paths.product) +
           " --placeholder " + shellPath(paths.placeholder) + " --params " + shellPath(params);
}

struct TestRun {
    ob::m6::LegacyInputPaths paths;
    fs::path folder;
    fs::path params;
    fs::path log;
    string args;

    explicit TestRun(const string& name, const m6LegacyDay::Day& day = {})
        : paths(m6LegacyDay::write(name, day)), folder(fs::path(paths.demand).parent_path()),
          params(folder / "params.json"), log(folder / "cli.log") {
        ofstream product(paths.product);
        product << "ID,Description,Length,Width,Height,Strength,UoM,Weight,Cases_Layer,Layers_Unit_Load,Cases_Unit_Load,Pallet_ID,"
                   "Pallet_Weight,Pallet_Height,Pallet_Footprint_Length,Pallet_Footprint_Width\n"
                << "UFX-PROD,\"Example, synthetic\",40,48,5,5,CS,2,10,10,100,TLD,10,0.1,48,40\n";
        ofstream config(params);
        config << R"({"trailers":[{"trailerCode":"CLI","interiorLengthIn":200.25,"interiorWidthIn":100,"stackHeightCeilingIn":108,"weightLimitLb":530}]})";
        args = cliPaths(paths, params);
    }

    fs::path run(const string& name, size_t workers = 1) const {
        const fs::path output = folder / name;
        requireCliSuccess(cli(args + " --output " + shellPath(output) + " --workers " + to_string(workers), log), log);
        return output;
    }

    // A params file: the fixture's trailer with `extra` members added at the top level.
    fs::path paramsWith(const string& name, const string& extra) const {
        string text = contents(params);
        text.insert(1, extra + ",");
        const fs::path file = folder / (name + ".json");
        ofstream(file, ios::binary) << text;
        return file;
    }

    fs::path file(const string& name, const string& text) const {
        const fs::path path = folder / name;
        ofstream(path, ios::binary) << text;
        return path;
    }

    // Runs with another params file and any further switches; the exit status and output folder.
    pair<int, fs::path> runWith(const string& name, const fs::path& otherParams, const string& extraArgs = "") const {
        const fs::path output = folder / name;
        return {cli(cliPaths(paths, otherParams) + extraArgs + " --output " + shellPath(output), log), output};
    }
};

json manifestOf(const fs::path& output) { return json::parse(contents(output / "evidence-manifest.json")); }

string unheldOf(const fs::path& output) {
    const json machine = json::parse(contents(output / "machine.json"));
    REQUIRE(machine.at("ledger").at("rows").size() == 1);
    return machine.at("ledger").at("rows").at(0).at("unheld_qty").get<string>();
}

fs::path findFile(const fs::path& folder, const string& needle) {
    fs::path path;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        if (!entry.is_regular_file()) continue;
        const string name = entry.path().filename().string();
        if (name.find(needle) == string::npos || name.rfind("._", 0) == 0) continue;
        REQUIRE(path.empty());
        path = entry.path();
    }
    REQUIRE_FALSE(path.empty());
    return path;
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-94-01 PROPOSED: bad M6 switches and worker counts refuse with a message code") {
    const fs::path log = temp / "m6-bad-arguments.log";
    for (const char* flags : {"", "--bogus value", "--workers", "--workers 0", "--workers -4", "--workers 2x", "--workers 1 --workers 4"}) {
        CHECK(cli(flags, log) == 2);
        CHECK(contents(log).find("E_INPUT_SCHEMA:") != string::npos);
    }
    CHECK(cli("--help", log) == 0);
}

TEST_CASE("UT-94-02 PROPOSED: missing M6 input refuses and leaves no output directory") {
    const TestRun fixture("cli-missing");
    const fs::path output = fixture.folder / "refused";
    const auto args = cliPaths(fixture.paths, fixture.folder / "absent.json");
    CHECK(cli(args + " --output " + shellPath(output), fixture.log) == 3);
    CHECK(contents(fixture.log).find("E_INPUT_SCHEMA:") != string::npos);
    CHECK_FALSE(fs::exists(output));
}

TEST_CASE("UT-94-03 PROPOSED: one synthetic day reaches the board, ledger, machine JSON and T3 projection") {
    const TestRun fixture("cli-day");
    const auto output = fixture.run("accepted");
    const json machine = json::parse(contents(output / "machine.json"));
    const json t3 = json::parse(contents(output / "t3-projection.json"));
    CHECK(machine.at("run_id") == m6LegacyDay::requestId);
    CHECK(machine.at("board").at("authorized_slots") == 1);
    REQUIRE(machine.at("ledger").at("rows").size() == 1);
    CHECK(machine.at("ledger").at("rows").at(0).at("unheld_qty") == "0");
    REQUIRE(t3.at("projections").size() == 1);
    const auto& units = t3.at("projections").at(0).at("handling_units");
    REQUIRE(units.size() == 3);
    int gross = 0;
    for (const auto& unit : units) {
        CHECK(unit.at("tare_hundredths_lb") == 1000);
        CHECK(unit.at("pallet_id") == "TLD");
        gross += unit.at("gross_hundredths_lb").get<int>();
    }
    CHECK(gross == 53000);
    CHECK(contents(output / "board.txt").find("authorized slots 1") != string::npos);
    CHECK(contents(output / "ledger.txt").find("invariant over all keys: OK") != string::npos);
    CHECK(cli(fixture.args + " --output " + shellPath(output), fixture.log) == 6);
}

TEST_CASE("UT-93-01: the M6 executable writes the input and output hashes and run evidence") {
    const TestRun fixture("cli-manifest");
    const auto output = fixture.run("accepted", 4);
    const json manifest = json::parse(contents(output / "evidence-manifest.json"));
    CHECK(manifest.at("commit").get<string>().size() == 40);
    CHECK(manifest.at("clean").is_boolean());
    CHECK(manifest.at("acceptance_eligible") == manifest.at("clean"));
    CHECK_FALSE(manifest.at("compiler").get<string>().empty());
    CHECK_FALSE(manifest.at("platform").get<string>().empty());
    CHECK_FALSE(manifest.at("configuration").get<string>().empty());
    CHECK(manifest.at("default_parameter").is_object());
    CHECK(manifest.at("product_master_sha256") == ob::m6::sha256Hex(contents(fixture.paths.product)));
    CHECK_FALSE(manifest.at("commands").empty());
    CHECK_FALSE(manifest.at("start_time").get<string>().empty());
    CHECK_FALSE(manifest.at("end_time").get<string>().empty());
    CHECK(manifest.at("timing_judged") == false);
    REQUIRE(manifest.at("inputs").size() == 4);
    for (const auto& entry : manifest.at("inputs")) {
        CHECK(entry.at("sha256") == ob::m6::sha256Hex(contents(entry.at("path").get<string>())));
    }
    REQUIRE(manifest.at("outputs").size() == 5);
    for (const auto& entry : manifest.at("outputs")) {
        CHECK(entry.at("sha256") == ob::m6::sha256Hex(contents(output / entry.at("path").get<string>())));
    }
    map<string, string> results;
    for (const auto& entry : manifest.at("results")) {
        results.emplace(entry.at("test_id").get<string>(), entry.at("status").get<string>());
    }
    CHECK(results["layout_validator"] == "PASS");
    CHECK(results["test_runner"] == "NOT_RUN");
    CHECK(results["FX-HIST-331"] == "BLOCKED");
    CHECK(manifest.at("timings").at(0).at("workers") == 4);
}

TEST_CASE("UT-94-04 PROPOSED: M6 planning output bytes survive replay and worker changes") {
    const TestRun fixture("cli-replay");
    const auto first = fixture.run("first");
    const auto repeat = fixture.run("repeat");
    const auto parallel = fixture.run("parallel", 4);
    for (const char* file : {"board.txt", "ledger.txt", "machine.json", "t3-projection.json"}) {
        const string expected = contents(first / file);
        CHECK(contents(repeat / file) == expected);
        CHECK(contents(parallel / file) == expected);
    }
    const json raw = json::parse(contents(parallel / "machine-raw.json"));
    CHECK(raw.at("workers") == 4);
    CHECK(raw.at("semantic_hash") == json::parse(contents(first / "machine.json")).at("semantic_hash"));
}

TEST_CASE("UT-94-07 PROPOSED: the M6 command accepts M5's two do-not-mix readings and refuses any other") {
    const TestRun fixture("cli-do-not-mix-reading");
    const auto paramsWithReading = [&](const string& reading) {
        string text = contents(fixture.params);
        text.insert(1, R"("doNotMixReading":")" + reading + R"(",)");
        const fs::path params = fixture.folder / (reading + ".json");
        ofstream(params, ios::binary) << text;
        return params;
    };
    for (const char* reading : {"Strict", "FlaggedVsNormal"}) {
        const fs::path output = fixture.folder / (string("accepted-") + reading);
        requireCliSuccess(cli(cliPaths(fixture.paths, paramsWithReading(reading)) + " --output " + shellPath(output), fixture.log), fixture.log);
    }
    const fs::path refused = fixture.folder / "refused";
    CHECK(cli(cliPaths(fixture.paths, paramsWithReading("Loose")) + " --output " + shellPath(refused), fixture.log) == 4);
    CHECK(contents(fixture.log).find("X_CONFIGURATION_REFUSED") != string::npos);
    CHECK(contents(fixture.log).find("doNotMixReading must be Strict or FlaggedVsNormal") != string::npos);
    CHECK_FALSE(fs::exists(refused));
}

TEST_CASE("UT-94-06 PROPOSED: the shipped params file runs the M6 command with general search off and the stage 1 and 2 budgets at their defaults") {
    const TestRun fixture("cli-shipped-params");
    const fs::path shippedParams = "config/orderBuilderParams.json";
    const fs::path output = fixture.folder / "shipped";
    requireCliSuccess(cli(cliPaths(fixture.paths, shippedParams) + " --output " + shellPath(output), fixture.log), fixture.log);
    const json manifest = json::parse(contents(output / "evidence-manifest.json"));
    const json& values = manifest.at("configuration_values");
    CHECK(values.at("params_sha256") == ob::m6::sha256Hex(contents(shippedParams)));
    CHECK(values.at("floor_general_search_enabled") == false);
    CHECK(values.at("floor_row_sequences") == ob::m6::FloorBudget{}.rowSequences);
    CHECK(values.at("floor_templates") == ob::m6::FloorBudget{}.templates);
    CHECK(values.at("stacking_enabled") == true);
    CHECK(values.at("availability_offset_days") == 1);
    CHECK(values.at("stacking_allow_exact_inside_height") == false);
    CHECK(values.at("v3_parameter_applied") == false);
    CHECK(values.at("overrides_sha256").is_null());
    const json& effective = manifest.at("effective_settings");
    CHECK(effective.at("selection.maxDaysPulledForward") == json({{"value", 10}, {"source", "params-file"}}));
    CHECK(effective.at("m6.stacking.allowExactInsideHeight") == json({{"value", false}, {"source", "code-default"}}));
    CHECK(effective.at("m6.eligibleStatuses") == json({{"value", {"0", ""}}, {"source", "code-default"}}));
    CHECK(effective.at("m6.v3Parameter") == json({{"value", nullptr}, {"source", "code-default"}}));
    CHECK(effective.size() == 11);
}

TEST_CASE("UT-11-11: a line is available on AVAIL_DATE + m6.availabilityOffsetDays (default 1), the boundary day included") {
    // One 250 CS line departing Friday 27 Nov on the one booked truck.
    const auto dayAvailable = [](const string& availDate) {
        m6LegacyDay::Day day;
        day.demandRows = {m6LegacyDay::strRow("R1", "UFX-PROD", "2026-11-27", "250", "CS", "2027", "2528", "S1", availDate)};
        return day;
    };
    const TestRun dayBefore("cli-avail-day-before", dayAvailable("2026-11-26"));
    CHECK(unheldOf(dayBefore.run("default")) == "0");
    const TestRun sameDay("cli-avail-same-day", dayAvailable("2026-11-27"));
    const fs::path notYet = sameDay.run("default");
    CHECK(unheldOf(notYet) == "250");
    CHECK(manifestOf(notYet).at("effective_settings").at("m6.availabilityOffsetDays") == json({{"value", 1}, {"source", "code-default"}}));
    const auto [status, offsetZero] = sameDay.runWith("offset-0", sameDay.paramsWith("offset0", R"("m6":{"availabilityOffsetDays":0})"));
    requireCliSuccess(status, sameDay.log);
    CHECK(unheldOf(offsetZero) == "0");
}

TEST_CASE("UT-11-19: m6.eligibleStatuses is read, checked and recorded; the STR feed has no Status, so it plans the same") {
    const TestRun fixture("cli-eligible-statuses");
    const fs::path standard = fixture.run("default");
    CHECK(manifestOf(standard).at("effective_settings").at("m6.eligibleStatuses") == json({{"value", {"0", ""}}, {"source", "code-default"}}));
    const auto [status, zeroOnly] = fixture.runWith("zero-only", fixture.paramsWith("zeroOnly", R"("m6":{"eligibleStatuses":["0"]})"));
    requireCliSuccess(status, fixture.log);
    CHECK(manifestOf(zeroOnly).at("effective_settings").at("m6.eligibleStatuses") == json({{"value", {"0"}}, {"source", "params-file"}}));
    CHECK(contents(zeroOnly / "board.txt") == contents(standard / "board.txt"));
    CHECK(unheldOf(zeroOnly) == unheldOf(standard));
    int refusal = 0;
    for (const char* bad : {R"([])", R"("0")", R"([0])", R"(["0","0"])", R"({"0":true})"}) {
        CAPTURE(bad);
        const auto [code, output] = fixture.runWith("refused-" + to_string(refusal), fixture.paramsWith("bad" + to_string(refusal), string(R"("m6":{"eligibleStatuses":)") + bad + "}"));
        ++refusal;
        CHECK(code == 4);
        CHECK(contents(fixture.log).find("m6.eligibleStatuses") != string::npos);
        CHECK_FALSE(fs::exists(output));
    }
}

TEST_CASE("UT-13-04: code default < params file < run override, field by field, an explicit 0 counting, each source recorded") {
    const TestRun fixture("cli-overrides");
    const fs::path params = fixture.paramsWith(
        "layered", R"("selection":{"maxDaysPulledForward":7},"m6":{"availabilityOffsetDays":1,"defaultParameter":{"name":"DP","value":"A"}})");
    const fs::path overrides = fixture.file("overrides.json", R"({"selection":{"maxDaysPulledForward":0},"m6":{"defaultParameter":{"value":"B"}}})");
    const auto [status, output] = fixture.runWith("layered", params, " --overrides " + shellPath(overrides));
    requireCliSuccess(status, fixture.log);
    const json manifest = manifestOf(output);
    const json& effective = manifest.at("effective_settings");
    CHECK(effective.at("selection.maxDaysPulledForward") == json({{"value", 0}, {"source", "run-override"}}));
    CHECK(effective.at("m6.availabilityOffsetDays") == json({{"value", 1}, {"source", "params-file"}}));
    CHECK(effective.at("m6.stacking.enabled") == json({{"value", false}, {"source", "code-default"}}));
    CHECK(effective.at("m6.defaultParameter.value") == json({{"value", "B"}, {"source", "run-override"}}));
    CHECK(manifest.at("configuration_values").at("pull_forward_days") == 0);
    CHECK(manifest.at("configuration_values").at("overrides_sha256") == ob::m6::sha256Hex(contents(overrides)));
    CHECK(manifest.at("default_parameter").at("effective_value") == "B");
    CHECK(manifest.at("default_parameter").at("effective_source") == "run-override");
    bool overridesHashed = false;
    for (const auto& entry : manifest.at("inputs")) overridesHashed = overridesHashed || entry.at("sha256") == ob::m6::sha256Hex(contents(overrides));
    CHECK(overridesHashed);

    const auto [fileOnly, fileOutput] = fixture.runWith("file-only", params);
    requireCliSuccess(fileOnly, fixture.log);
    const json fileManifest = manifestOf(fileOutput);
    CHECK(fileManifest.at("effective_settings").at("selection.maxDaysPulledForward") == json({{"value", 7}, {"source", "params-file"}}));
    CHECK(fileManifest.at("default_parameter").at("effective_value") == "A");
    CHECK(fileManifest.at("default_parameter").at("effective_source") == "params-file");

    int refusal = 0;
    for (const char* bad : {R"({"trailers":[]})", R"({"m6":{"stacking":5}})", R"([])", R"({"selection":{"maxDaysPulledForward":-1}})",
                            R"({"m6":{"defaultParameter":{"value":3}}})"}) {
        CAPTURE(bad);
        const fs::path badOverrides = fixture.file("bad" + to_string(refusal) + ".json", bad);
        const auto [code, refused] = fixture.runWith("refused-" + to_string(refusal++), params, " --overrides " + shellPath(badOverrides));
        CHECK(code == 4);
        CHECK(contents(fixture.log).find("X_CONFIGURATION_REFUSED") != string::npos);
        CHECK_FALSE(fs::exists(refused));
    }
    const fs::path nameless = fixture.file("nameless.json", R"({"m6":{"defaultParameter":{"value":"B"}}})");
    CHECK(fixture.runWith("nameless", fixture.params, " --overrides " + shellPath(nameless)).first == 4);
}

TEST_CASE("UT-61-12: the lookahead stays maxDaysPulledForward 10; a V3Parameter is recorded in the manifest only") {
    const TestRun fixture("cli-v3-parameter");
    const fs::path shippedParams = "config/orderBuilderParams.json";
    const auto [plainStatus, plain] = fixture.runWith("shipped", shippedParams);
    requireCliSuccess(plainStatus, fixture.log);
    const fs::path v3 = fixture.file("v3.json", R"({"m6":{"v3Parameter":14}})");
    const auto [status, output] = fixture.runWith("v3", shippedParams, " --overrides " + shellPath(v3));
    requireCliSuccess(status, fixture.log);
    const json manifest = manifestOf(output);
    CHECK(manifest.at("effective_settings").at("m6.v3Parameter") == json({{"value", 14}, {"source", "run-override"}}));
    CHECK(manifest.at("effective_settings").at("selection.maxDaysPulledForward") == json({{"value", 10}, {"source", "params-file"}}));
    CHECK(manifest.at("configuration_values").at("v3_parameter_applied") == false);
    CHECK(manifest.at("configuration_values").at("pull_forward_days") == 10);
    CHECK(json::parse(contents(output / "machine.json")).at("configuration").at("pull_forward_days") == 10);
    CHECK(contents(output / "board.txt") == contents(plain / "board.txt"));
}

TEST_CASE("UT-63-32: m6.stacking.allowExactInsideHeight is read as a boolean and recorded") {
    const TestRun fixture("cli-exact-height");
    const auto [status, output] = fixture.runWith("allowed", fixture.paramsWith("allowed", R"("m6":{"stacking":{"allowExactInsideHeight":true}})"));
    requireCliSuccess(status, fixture.log);
    const json manifest = manifestOf(output);
    CHECK(manifest.at("configuration_values").at("stacking_allow_exact_inside_height") == true);
    CHECK(manifest.at("effective_settings").at("m6.stacking.allowExactInsideHeight") == json({{"value", true}, {"source", "params-file"}}));
    const auto [refused, refusedOutput] = fixture.runWith("refused", fixture.paramsWith("refused", R"("m6":{"stacking":{"allowExactInsideHeight":"yes"}})"));
    CHECK(refused == 4);
    CHECK(contents(fixture.log).find("allowExactInsideHeight must be a boolean") != string::npos);
    CHECK_FALSE(fs::exists(refusedOutput));
}

}  // TEST_SUITE

TEST_SUITE("m6RealData") {

TEST_CASE("UT-94-05 PROPOSED: run the November extracts through the M6 executable" * doctest::skip()) {
    const auto setting = customerData::setting();
    if (!setting || *setting == "optional" || *setting == "required" || !fs::is_directory(*setting)) {
        MESSAGE("SKIP: November customer data directory is absent");
        return;
    }
    const fs::path root(*setting);
    for (const string day : {"20261124", "20261125"}) {
        const fs::path archive = root / ("AutoO2-Testing-Data-" + day + ".7z");
        if (!fs::is_directory(archive)) {
            MESSAGE("SKIP: November customer data directory is absent");
            return;
        }
    }
    for (const string day : {"20261124", "20261125"}) {
        const fs::path archive = root / ("AutoO2-Testing-Data-" + day + ".7z");
        const ob::m6::LegacyInputPaths paths{findFile(archive, "-STR-").string(), findFile(archive, "Customer2-Product-Data.csv").string(),
                                             findFile(archive, "-PLACEHOLDER-").string()};
        const fs::path output = temp / day;
        const fs::path log = temp / (day + ".log");
        const auto runParams = archive / "m6-params.json";
        string args = cliPaths(paths, fs::is_regular_file(runParams) ? runParams : fs::path("config/orderBuilderParams.json")) +
                      " --pallets " + shellPath(findFile(archive, "Customer2-Pallet-Data.csv")) + " --output " + shellPath(output) + " --workers 4";
        const auto assignment = archive / "assigned-pallets.json";
        if (fs::is_regular_file(assignment)) args += " --assigned-pallets " + shellPath(assignment);
        requireCliSuccess(cli(args, log), log);
        const json machine = json::parse(contents(output / "machine.json"));
        CHECK(machine.at("ledger").at("invariant_ok") == true);
        CHECK(machine.at("board").at("authorized_slots").get<int>() > 0);
        CHECK_FALSE(machine.at("candidates").empty());
    }
}

}  // TEST_SUITE
