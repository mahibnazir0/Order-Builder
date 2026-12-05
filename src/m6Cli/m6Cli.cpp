#include "m6CliInputs.hpp"

#include "m6Authorization.hpp"
#include "m6Board.hpp"
#include "m6BuildIdentity.hpp"
#include "m6EvidenceManifest.hpp"
#include "m6LedgerReport.hpp"
#include "m6MachineJson.hpp"
#include "m6T3Projection.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>

using namespace std;
using namespace ob::m6;
namespace fs = std::filesystem;

namespace {

enum class Exit { Success, Arguments = 2, Input = 3, Configuration = 4, Run = 5, Output = 6 };

const char* usage =
    "Usage: order_builder_m6 --product <csv> --demand <json> --placeholder <json>\n"
    "       --params <json> --output <new directory> [--workers N]\n"
    "       [--pallets <csv>] [--layer-sizes <csv>] [--trailer <code>]\n"
    "       [--assigned-pallets <json>] [--overrides <json>]\n"
    "\n"
    "The run date comes from REQUEST_ID. Bookings authorize departures.\n"
    "--assigned-pallets supplies an optional JSON object mapping source-row IDs\n"
    "(IDPR/BNFPO) to explicit pallet IDs. --overrides supplies a JSON object\n"
    "with the params file's shape that sets M6 run settings for this run only;\n"
    "it wins over the params file, which wins over the code default.\n"
    "Workers default to 1.\n"
    "Exit codes: 0 success, 2 arguments, 3 input, 4 configuration, 5 run, 6 output.\n";

struct Refusal : runtime_error {
    Exit status;
    MessageCode code;
    Refusal(Exit statusValue, MessageCode messageCode, const string& reason)
        : runtime_error(reason), status(statusValue), code(messageCode) {}
};

struct Options {
    LegacyInputPaths paths;
    string params;
    string pallets;
    string layerSizes;
    string assigned;
    string overrides;
    string trailer;
    string output;
    size_t workers = 1;
};

Options arguments(int argc, char** argv) {
    Options options;
    map<string, string*> paths{{"--product", &options.paths.product}, {"--demand", &options.paths.demand},
                               {"--placeholder", &options.paths.placeholder}, {"--params", &options.params},
                               {"--pallets", &options.pallets}, {"--layer-sizes", &options.layerSizes},
                               {"--assigned-pallets", &options.assigned}, {"--overrides", &options.overrides},
                               {"--trailer", &options.trailer},
                               {"--output", &options.output}};
    set<string> seen;
    for (int i = 1; i < argc; ++i) {
        const string flag = argv[i];
        const auto path = paths.find(flag);
        if (path == paths.end() && flag != "--workers") throw invalid_argument("unknown option " + flag);
        if (!seen.insert(flag).second) throw invalid_argument("repeated option " + flag);
        if (i + 1 >= argc || string_view(argv[i + 1]).substr(0, 2) == "--" || argv[i + 1][0] == '\0') {
            throw invalid_argument(flag + " needs a value");
        }
        const string value = argv[++i];
        if (path != paths.end()) {
            *path->second = value;
        } else {
            const auto parsed = from_chars(value.data(), value.data() + value.size(), options.workers);
            if (parsed.ec != errc{} || parsed.ptr != value.data() + value.size() || options.workers == 0 ||
                options.workers > static_cast<size_t>(INT64_MAX)) {
                throw invalid_argument("--workers must be a positive whole number");
            }
        }
    }
    for (const char* required : {"--product", "--demand", "--placeholder", "--params", "--output"}) {
        if (seen.count(required) == 0) throw invalid_argument(string(required) + " is required");
    }
    return options;
}

string utcNow() {
    const time_t now = chrono::system_clock::to_time_t(chrono::system_clock::now());
    tm utc{};
#ifdef _WIN32
    if (gmtime_s(&utc, &now) != 0) throw runtime_error("cannot read UTC time");
#else
    if (gmtime_r(&now, &utc) == nullptr) throw runtime_error("cannot read UTC time");
#endif
    char iso[32]{};
    if (strftime(iso, sizeof(iso), "%Y-%m-%dT%H:%M:%SZ", &utc) == 0) throw runtime_error("cannot format UTC time");
    return iso;
}

string jsonText(const CanonicalValue& value) {
    auto result = canonicalJson(value);
    if (!result.ok()) throw runtime_error("cannot serialize output: " + result.error->reason);
    return std::move(*result.value);
}

string commandLine(int argc, char** argv) {
    CanonicalValue args = CanonicalValue::orderedArray();
    for (int index = 0; index < argc; ++index) args.push(CanonicalValue::string(argv[index]));
    return jsonText(args);
}

class OutputBundle {
public:
    explicit OutputBundle(const string& folder) : target_(fs::absolute(folder).lexically_normal()) {
        if (target_.filename().empty() && target_.has_relative_path()) target_ = target_.parent_path();
        if (fs::exists(fs::symlink_status(target_))) throw runtime_error("output directory already exists");
        fs::create_directories(target_.parent_path());
        random_device random;
        do {
            stage_ = target_.parent_path() / (".m6-output-" + to_string(random()) + "-" + to_string(random()));
        } while (!fs::create_directory(stage_));
    }

    ~OutputBundle() {
        if (stage_.empty()) return;
        error_code ignored;
        fs::remove_all(stage_, ignored);
    }

    void write(const string& name, const string& bytes) const {
        ofstream file;
        file.exceptions(ios::badbit | ios::failbit);
        file.open(stage_ / name, ios::binary | ios::trunc);
        file.write(bytes.data(), static_cast<streamsize>(bytes.size()));
        file.close();
    }

    void publish() {
        if (fs::exists(fs::symlink_status(target_))) throw runtime_error("output directory already exists");
        fs::rename(stage_, target_);
        stage_.clear();
    }

    OutputBundle(const OutputBundle&) = delete;
    OutputBundle& operator=(const OutputBundle&) = delete;

private:
    fs::path target_;
    fs::path stage_;
};

// Checks the stacks of a candidate from its records alone: each stacked unit names a floor unit
// of the witness, levels run 2, 3, ... per position without a gap, each unit's footprint lies
// within the one below it, and each position's total height is strictly below the inside height
// (at most equal to it when the run allows a stack exactly at the inside height).
// Returns the floor items the witness must cover: one per position, turning only when every unit
// of the position may.
optional<vector<ValidatorItem>> checkedPositions(const CandidateContent& content, Hundredths insideHeight, bool allowExactInsideHeight) {
    map<string, const HandlingUnitRecord*> units;
    for (const auto& unit : content.handlingUnits) {
        if (!units.emplace(unit.huId, &unit).second) return nullopt;
    }
    map<string, vector<const HandlingUnitRecord*>> positions;  // floor unit -> units bottom first
    set<string> onTop;
    for (const StackedUnit& stacked : content.stacked) {
        if (!onTop.insert(stacked.unitId).second || units.count(stacked.unitId) == 0) return nullopt;
    }
    for (const auto& [id, unit] : units) {
        if (onTop.count(id) == 0) positions[id].push_back(unit);
    }
    vector<StackedUnit> byLevel = content.stacked;
    sort(byLevel.begin(), byLevel.end(), [](const StackedUnit& a, const StackedUnit& b) {
        return a.baseUnitId != b.baseUnitId ? a.baseUnitId < b.baseUnitId : a.level < b.level;
    });
    for (const StackedUnit& stacked : byLevel) {
        const auto position = positions.find(stacked.baseUnitId);
        if (position == positions.end() || stacked.level != static_cast<int64_t>(position->second.size()) + 1) return nullopt;
        position->second.push_back(units.at(stacked.unitId));
    }
    vector<ValidatorItem> items;
    for (const auto& [id, stack] : positions) {
        int64_t height = 0;
        bool turns = true;
        for (size_t level = 0; level < stack.size(); ++level) {
            const HandlingUnitRecord& unit = *stack[level];
            if (level > 0 && (stack[level - 1]->footprintLength < unit.footprintLength || stack[level - 1]->footprintWidth < unit.footprintWidth)) {
                return nullopt;
            }
            height += unit.height.count();
            turns = turns && unit.rotationAllowed;
        }
        if (stack.size() > 1 && (allowExactInsideHeight ? height > insideHeight.count() : height >= insideHeight.count())) return nullopt;
        items.push_back({id, stack.front()->footprintLength, stack.front()->footprintWidth, turns});
    }
    return items;
}

CanonicalValue t3File(const LegacyRun& run) {
    map<string, const TrailerProfile*> profiles;
    for (const PlannedSlot& slot : run.inputs.slots) profiles.emplace(slot.slot.slotId, &slot.profile);
    CanonicalValue items = CanonicalValue::orderedArray();
    CanonicalValue capabilities = CanonicalValue::object();
    set<string> seen;
    for (const CandidateKey& key : run.run.store.liveKeys()) {
        const auto& content = run.run.store.find(key)->content();
        const TrailerProfile& profile = *profiles.at(content.slot.slotId);
        const optional<vector<ValidatorItem>> positions =
            checkedPositions(content, profile.insideHeight, run.config.stacking.allowExactInsideHeight);
        if (!positions) throw Refusal(Exit::Run, MessageCode::E_INPUT_CONFLICT, "stack check rejected candidate " + key.candidateId);
        const ValidatorRequest request{*positions, profile.usableLength, profile.usableWidth};
        if (!validateWitness(request, content.witness).accepted) {
            throw Refusal(Exit::Run, MessageCode::E_INPUT_CONFLICT, "layout validator rejected candidate " + key.candidateId);
        }
        const auto projected = projectForT3(run.run.store, key);
        if (!projected.json) throw Refusal(Exit::Run, *projected.refusal, "cannot project candidate " + key.candidateId);
        if (const auto fault = validateT3Projection(*projected.json)) {
            throw Refusal(Exit::Run, MessageCode::E_INPUT_CONFLICT, "invalid projected candidate field " + fault->field);
        }
        auto parsed = parseJsonValue(*projected.json);
        if (!parsed.ok()) throw runtime_error("cannot serialize T3 projection");
        items.push(std::move(*parsed.value));
        if (seen.insert(content.slot.capabilityFingerprint).second) {
            capabilities.set(content.slot.capabilityFingerprint, capabilityRecord(profile));
        }
    }
    return CanonicalValue::object()
        .set("schema_version", CanonicalValue::string(t3ProjectionSchemaVersion))
        .set("capabilities", std::move(capabilities))
        .set("projections", std::move(items));
}

void runCommand(const Options& options, const string& command) {
    const string startUtc = utcNow();
    const auto start = chrono::steady_clock::now();
    CliInputs files;
    try {
        files = {options.paths, readCliInput(options.params), readCliInput(options.paths.product), readCliInput(options.pallets),
                 readCliInput(options.layerSizes), readCliInput(options.assigned), readCliInput(options.overrides), options.trailer};
        if (fs::equivalent(options.paths.demand, options.paths.placeholder)) throw runtime_error("demand and placeholder name the same file");
        if (!fs::is_regular_file(options.paths.demand) || !fs::is_regular_file(options.paths.placeholder)) {
            throw runtime_error("demand or placeholder file missing or unreadable");
        }
    } catch (const exception& error) {
        throw Refusal(Exit::Input, MessageCode::E_INPUT_SCHEMA, error.what());
    }
    RunConfig config;
    config.workers = options.workers;
    LegacyRunSettings settings;
    vector<EffectiveSetting> effective;
    try {
        settings = cliLegacySettings(files, config, &effective);
    } catch (const exception& error) {
        throw Refusal(Exit::Configuration, MessageCode::X_CONFIGURATION_REFUSED, error.what());
    }
    const auto planStart = chrono::steady_clock::now();
    auto result = runLegacy(options.paths, settings, config);
    const auto planEnd = chrono::steady_clock::now();
    if (!result.ok()) {
        const UnitError& error = *result.error;
        const bool input = error.field == "demand" || error.field == "product" || error.field == "placeholder" ||
                           error.field == "REQUEST_ID" || error.field == "input";
        throw Refusal(input ? Exit::Input : Exit::Run, input ? MessageCode::E_INPUT_SCHEMA : MessageCode::E_INPUT_CONFLICT,
                      error.field + ": " + error.reason);
    }
    LegacyRun& run = *result.value;
    if (sha256Hex(files.product.bytes) != run.snapshot.productMasterHash) {
        throw Refusal(Exit::Input, MessageCode::E_INPUT_CONFLICT, "product master changed while preparing the run");
    }

    const auto slotResult = buildSlots(run.snapshot, settings.config);
    if (!slotResult.ok()) throw Refusal(Exit::Run, MessageCode::X_CONFIGURATION_REFUSED, slotResult.error->reason);
    const auto& bookings = *slotResult.value;
    vector<Slot> slots;
    for (const auto& slot : run.inputs.slots) slots.push_back(slot.slot);
    AuthorizationResult authority;
    if (bookings.ctlWindow) {
        authority = authorizeLegacy(*bookings.ctlWindow, bookings.slots);
    } else {
        for (const Slot& slot : bookings.slots) {
            if (authority.authorized.emplace(slot.laneId, slot.date).second) {
                authority.statuses.push_back({slot.laneId, slot.date, DateStatus::Authorized, false});
            }
        }
    }
    run.run.messages.insert(run.run.messages.end(), run.messages.begin(), run.messages.end());
    run.run.messages.insert(run.run.messages.end(), authority.messages.begin(), authority.messages.end());

    const Board board = buildBoard(run.run, run.inputs, authority, sevenDayView(run.snapshot.runDate, authority.authorized, slots), "REQUEST_ID");
    const LedgerReport ledger = buildLedgerReport(run.run, run.inputs);
    if (!ledger.allBalance) throw Refusal(Exit::Run, MessageCode::E_INPUT_CONFLICT, "ledger invariant failed");
    const auto defaultParameter = recordDefaultParameter(settings.config.defaultParameter);
    const RunOutputs outputs{run.run, run.config, board, ledger, defaultParameter};
    auto machine = semanticOutput(outputs);
    const string machineHash = sha256Hex(jsonText(machine));
    machine.set("run_id", CanonicalValue::string(run.config.runId))
        .set("semantic_hash", CanonicalValue::string(machineHash));
    const string t3 = jsonText(t3File(run));

    const BuildIdentity build{OB_M6_COMMIT, OB_M6_CLEAN, OB_M6_PLATFORM, OB_M6_COMPILER,
                              contentId({OB_M6_COMMIT, OB_M6_PLATFORM, OB_M6_COMPILER, OB_M6_BUILD_CONFIG})};
    EvidenceManifest evidence(build);
    evidence.setProductMasterHash(run.snapshot.productMasterHash);
    evidence.setConfiguration(run.snapshot.configFingerprint);
    evidence.setDefaultParameter(defaultParameter);
    evidence.addCommand(command);
    evidence.expect("layout_validator", run.config.snapshotFingerprint);
    if (!run.run.store.liveKeys().empty()) evidence.record({"layout_validator", build.commit, build.buildId, run.config.snapshotFingerprint, true});
    evidence.expect("test_runner", run.config.snapshotFingerprint);
    evidence.expect("FX-HIST-331", run.config.snapshotFingerprint);
    evidence.blockMissingFixture("FX-HIST-331", "historical 331-pattern fixture is not supplied by the CLI");
    for (const auto& file : run.snapshot.files) {
        const string& path = file.role == "product" ? options.paths.product :
                             file.role == "demand" ? options.paths.demand : options.paths.placeholder;
        evidence.addInput({path, file.sha256});
    }
    for (const auto* file : {&files.params, &files.pallets, &files.layerSizes, &files.assignedPallets, &files.overrides}) {
        if (!file->path.empty()) evidence.addInput({file->path, sha256Hex(file->bytes)});
    }
    const auto elapsed = [](auto first, auto last) { return chrono::duration_cast<chrono::milliseconds>(last - first).count(); };
    const string workload = to_string(run.snapshot.demand.str.size()) + " source rows, " + to_string(slots.size()) + " slots";
    try {
        OutputBundle bundle(options.output);
        const auto save = [&](const string& name, const string& bytes) {
            bundle.write(name, bytes);
            evidence.addOutput({name, sha256Hex(bytes)});
        };
        save("board.txt", renderBoardText(board));
        save("ledger.txt", renderLedgerReportText(ledger));
        save("machine.json", jsonText(machine));
        save("t3-projection.json", t3);

        const string raw = rawOutputJson(outputs, {startUtc, elapsed(planStart, planEnd), options.workers, "", OB_M6_PLATFORM});
        if (raw.empty()) throw runtime_error("cannot serialize raw machine output");
        save("machine-raw.json", raw);
        evidence.setTimes(startUtc, utcNow());
        evidence.addTiming({"legacy run entry through planning return", workload, options.workers, elapsed(planStart, planEnd), OB_M6_PLATFORM});
        evidence.addTiming({"command start through output staging", workload, options.workers,
                            elapsed(start, chrono::steady_clock::now()), OB_M6_PLATFORM});
        const auto& budget = config.floor.budget;
        CanonicalValue effectiveSettings = CanonicalValue::object();
        for (const EffectiveSetting& setting : effective) {
            auto value = parseJsonValue(setting.valueJson);
            if (!value.ok()) throw runtime_error("cannot record setting " + setting.key + ": " + value.error->reason);
            effectiveSettings.set(setting.key, CanonicalValue::object()
                                                   .set("value", std::move(*value.value))
                                                   .set("source", CanonicalValue::string(setting.source)));
        }
        auto manifest = evidence.value();
        manifest.set("configuration_values", CanonicalValue::object()
                         .set("calendar_policy", CanonicalValue::string(followRequestedDepartures))
                         .set("ctl_defect", CanonicalValue::string(bookings.ctlDefect))
                         .set("pull_forward_days", CanonicalValue::integer(run.config.pullForwardDays))
                         .set("floor_search_nodes", CanonicalValue::integer(budget.searchNodes))
                         .set("floor_row_sequences", CanonicalValue::integer(budget.rowSequences))
                         .set("floor_templates", CanonicalValue::integer(budget.templates))
                         .set("floor_general_search_enabled", CanonicalValue::boolean(config.floor.stagesEnabled[3]))
                         .set("stacking_enabled", CanonicalValue::boolean(config.stacking.enabled))
                         .set("stacking_allow_exact_inside_height", CanonicalValue::boolean(config.stacking.allowExactInsideHeight))
                         .set("v3_parameter_applied", CanonicalValue::boolean(false))
                         .set("availability_offset_days", CanonicalValue::integer(settings.availabilityOffsetDays))
                         .set("params_sha256", CanonicalValue::string(sha256Hex(files.params.bytes)))
                         .set("trailer_override", CanonicalValue::string(options.trailer))
                         .set("overrides_sha256", files.overrides.path.empty() ? CanonicalValue::null()
                                                                               : CanonicalValue::string(sha256Hex(files.overrides.bytes))));
        manifest.set("effective_settings", std::move(effectiveSettings));
        bundle.write("evidence-manifest.json", jsonText(manifest));
        bundle.publish();
    } catch (const exception& error) {
        throw Refusal(Exit::Output, MessageCode::E_INPUT_CONFLICT, error.what());
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 2 && (string_view(argv[1]) == "--help" || string_view(argv[1]) == "-h")) {
        cout << usage;
        return static_cast<int>(Exit::Success);
    }
    Options options;
    try {
        options = arguments(argc, argv);
    } catch (const exception& error) {
        cerr << "E_INPUT_SCHEMA: " << error.what() << '\n' << usage;
        return static_cast<int>(Exit::Arguments);
    }

    try {
        runCommand(options, commandLine(argc, argv));
        return static_cast<int>(Exit::Success);
    } catch (const Refusal& error) {
        cerr << codeSpec(error.code).name << ": " << error.what() << '\n';
        return static_cast<int>(error.status);
    } catch (const exception& error) {
        cerr << "E_INPUT_CONFLICT: " << error.what() << '\n';
        return static_cast<int>(Exit::Run);
    }
}
