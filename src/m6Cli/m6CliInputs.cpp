#include "m6CliInputs.hpp"

#include "json.hpp"
#include "paramsFields.hpp"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>

using namespace std;
using nlohmann::json;

namespace ob::m6 {
namespace {

template <typename Integer>
optional<Integer> integer(string_view text) {
    Integer result = 0;
    if (text.empty()) return nullopt;
    const auto parsed = from_chars(text.data(), text.data() + text.size(), result);
    if (parsed.ec != errc{} || parsed.ptr != text.data() + text.size()) return nullopt;
    return result;
}

optional<Hundredths> measure(string_view text, RoundingRule rounding = RoundingRule::TowardUse) {
    return parseInches(text, rounding).value;
}

// Preserve the original decimal tokens in configuration instead of routing them through a
// binary floating-point value. The JSON reader still owns structure and string escaping.
using SettingsAdapter = decltype(nlohmann::detail::input_adapter(declval<const string&>()));
using SettingsDom = nlohmann::detail::json_sax_dom_parser<json, SettingsAdapter>;

class ExactSettingsParser : public SettingsDom {
public:
    explicit ExactSettingsParser(json& result) : SettingsDom(result, true) {}
    bool number_float(json::number_float_t, const std::string& token) {
        std::string exact = token;
        return SettingsDom::string(exact);
    }
};

json readSettings(const string& bytes) {
    json result;
    ExactSettingsParser parser(result);
    if (!json::sax_parse(bytes, &parser) || !result.is_object()) {
        throw invalid_argument("params must be a JSON object");
    }
    return result;
}

string trim(string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == string_view::npos) return {};
    return string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
}

// Match the legacy importer's handling of quoted commas, escaped quotes and multiline cells.
bool csvRow(istream& stream, vector<string>& fields) {
    fields.clear();
    string cell;
    bool quoted = false;
    char ch;
    while (stream.get(ch)) {
        if (quoted) {
            if (ch == '"' && stream.peek() == '"') {
                stream.get(ch);
                cell += ch;
            } else if (ch == '"') {
                quoted = false;
            } else {
                cell += ch;
            }
        } else if (ch == '"' && trim(cell).empty()) {
            quoted = true;
            cell.clear();
        } else if (ch == ',' || ch == '\n') {
            fields.push_back(trim(cell));
            if (ch == '\n') return true;
            cell.clear();
        } else {
            cell += ch;
        }
    }
    if (quoted) throw invalid_argument("CSV contains an unterminated quoted field");
    if (cell.empty() && fields.empty()) return false;
    fields.push_back(trim(cell));
    return true;
}

string columnName(string text) {
    for (char& ch : text) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return text;
}

class Csv {
public:
    explicit Csv(const CliInput& input) : stream_(input.bytes) {
        if (!csvRow(stream_, cells_)) throw invalid_argument("CSV is empty");
        for (size_t index = 0; index < cells_.size(); ++index) columns_.emplace(columnName(cells_[index]), index);
    }

    bool next() { return csvRow(stream_, cells_); }
    string at(const char* name) const {
        const auto found = columns_.find(name);
        return found != columns_.end() && found->second < cells_.size() ? cells_[found->second] : "";
    }

private:
    istringstream stream_;
    vector<string> cells_;
    map<string, size_t> columns_;
};

using VariantKey = pair<string, string>;

struct Deck {
    string length;
    string width;
    string height;
    string weight;
};

Deck deckOf(const Csv& csv, const map<string, Deck>& decks) {
    Deck deck{csv.at("pallet_footprint_length"), csv.at("pallet_footprint_width"),
              csv.at("pallet_height"), csv.at("pallet_weight")};
    const auto fallback = decks.find(csv.at("pallet_id"));
    if (fallback != decks.end()) {
        if (deck.length.empty()) deck.length = fallback->second.length;
        if (deck.width.empty()) deck.width = fallback->second.width;
        if (deck.height.empty()) deck.height = fallback->second.height;
        if (deck.weight.empty()) deck.weight = fallback->second.weight;
    }
    return deck;
}

optional<Footprint> footprint(const pair<string, string>& sides) {
    const auto a = measure(sides.first);
    const auto b = measure(sides.second);
    if (!a || !b || a->count() <= 0 || b->count() <= 0) return nullopt;
    return Footprint{max(*a, *b), min(*a, *b)};
}

optional<Hundredths> deckHeight(const string& text) {
    // M5's confirmed 0.1-inch placeholder represents no measured height. Compare the exact
    // decimal through the same upper endpoint (0.100001 in); this does not affect deck tare.
    const auto value = measure(text);
    if (!value || value->count() > 11) return value;
    const auto height = ExactQty::parse(text);
    const auto placeholder = ExactQty::parse("0.100001");
    return height.ok() && !(*placeholder.value < *height.value) ? Hundredths(0) : *value;
}

void readMeasures(const CliInputs& input, bool rotation, bool includeDeckHeight, LegacyRunSettings& settings) {
    map<string, Deck> decks;
    if (!input.pallets.path.empty()) {
        Csv table(input.pallets);
        while (table.next()) {
            decks.emplace(table.at("id"), Deck{table.at("footprint_length"), table.at("footprint_width"),
                                               table.at("height"), table.at("weight")});
        }
    }
    map<VariantKey, pair<string, string>> layers;
    if (!input.layerSizes.path.empty()) {
        Csv table(input.layerSizes);
        while (table.next()) {
            layers.emplace(VariantKey{table.at("id"), table.at("pallet_id")},
                           make_pair(table.at("layer_length"), table.at("layer_width")));
        }
    }

    Csv products(input.product);
    while (products.next()) {
        const VariantKey key{products.at("id"), products.at("pallet_id")};
        const Deck deck = deckOf(products, decks);
        const auto pallet = footprint({deck.length, deck.width});
        const auto tare = measure(deck.weight);
        const auto baseHeight = deckHeight(deck.height);
        const auto caseWeight = measure(products.at("weight"));
        const auto caseHeight = measure(products.at("height"));
        const auto layerCount = integer<int64_t>(products.at("layers_unit_load"));
        if (!pallet || !tare || !baseHeight || !caseWeight || !caseHeight || !layerCount || *layerCount <= 0) continue;
        const auto stacked = checkedMultiply(caseHeight->count(), *layerCount);
        const auto height = stacked ? checkedAdd(*stacked, includeDeckHeight ? baseHeight->count() : 0) : nullopt;
        if (!height || *height <= 0) continue;

        pair<string, string> layerSides{products.at("layer_length"), products.at("layer_width")};
        const auto override = layers.find(key);
        if (layerSides.first.empty() && layerSides.second.empty() && override != layers.end()) layerSides = override->second;
        const auto layer = layerSides.first.empty() && layerSides.second.empty() ? pallet : footprint(layerSides);
        if (!layer) continue;
        const auto effective = effectiveFootprint({key.first, *layer, pallet, rotation});
        if (!effective.ok()) continue;
        const int cri = integer<int>(products.at("strength")).value_or(0);
        // M2's weight on a unit load's own bottom layer: (layers - 1) x cases per layer x case
        // weight. Without cases per layer the unit cannot be shown to carry anything.
        const auto casesLayer = integer<int64_t>(products.at("cases_layer"));
        const auto upperCases = casesLayer && *casesLayer > 0 ? checkedMultiply(*layerCount - 1, *casesLayer) : nullopt;
        const auto ownAbove = upperCases ? checkedMultiply(*upperCases, caseWeight->count()) : nullopt;
        const optional<Hundredths> maxAbove = measure(products.at("ul_max_weight_above"), RoundingRule::TowardCapacity);
        settings.measures.emplace(key, UnitLoadMeasures{*caseWeight, tare, effective.value->footprint.length,
                                                        effective.value->footprint.width, Hundredths(*height), cri, rotation,
                                                        Hundredths(ownAbove.value_or(numeric_limits<int64_t>::max() / 4)), maxAbove});
    }
}

string numericText(const json& value) {
    if (value.is_string()) return value.get<string>();
    if (value.is_number_integer()) return value.dump();
    throw invalid_argument("trailer size and load limit must be decimal values");
}

Hundredths capability(const json& value) {
    const auto amount = measure(numericText(value), RoundingRule::TowardCapacity);
    if (!amount || amount->count() <= 0) throw invalid_argument("trailer capability must be positive and representable");
    return *amount;
}

Hundredths dimension(const json& entry, const char* inchKey, const char* millimetreKey) {
    if (entry.contains(inchKey)) return capability(entry.at(inchKey));
    const auto mm = integer<int64_t>(numericText(entry.at(millimetreKey)));
    const auto converted = mm ? fromMillimetres(*mm, RoundingRule::TowardCapacity).value : nullopt;
    if (!converted || converted->inches.count() <= 0) throw invalid_argument("metric trailer dimension must be positive whole millimetres");
    return converted->inches;
}

void addCapabilities(const json& params, const string& trailer, LegacyRunSettings& settings) {
    const json selection = params.value("selection", json::object());
    const json m5 = params.value("m5", json::object());
    const string defaultCode = selection.value("defaultEquipment", string("53F"));
    auto& equipment = settings.equipment;
    equipment.defaultCode = defaultCode;

    if (m5.contains("trailerTypes") && trailer.empty()) {
        for (const auto& entry : m5.at("trailerTypes")) {
            const string code = entry.at("equipment").get<string>();
            const auto& cap = entry.at("maxUnitLoads");
            const CapabilityInput profile{dimension(entry, "lengthIn", "lengthMm"), dimension(entry, "widthIn", "widthMm"),
                                          dimension(entry, "heightIn", "heightMm"), capability(entry.at("payloadLb")),
                                          cap.is_null() ? nullopt : optional<int64_t>(capability(cap).count()), cap.is_null(), cap.is_null()};
            if (code.empty() || !equipment.catalogue.emplace(code, profile).second) throw invalid_argument("empty or duplicate trailer equipment");
        }
    } else {
        const json* chosen = nullptr;
        for (const auto& entry : params.at("trailers")) {
            if (!trailer.empty() && entry.at("trailerCode") != trailer) continue;
            const auto length = capability(entry.at("interiorLengthIn"));
            if (!chosen || length > capability(chosen->at("interiorLengthIn"))) chosen = &entry;
        }
        if (!chosen) throw invalid_argument("requested trailer does not appear in params");
        const auto cap = selection.find("maxUnitLoadsPerTruck");
        const bool unlimited = cap == selection.end() || cap->is_null();
        const CapabilityInput profile{capability(chosen->at("interiorLengthIn")), capability(chosen->at("interiorWidthIn")),
                                      capability(chosen->at("stackHeightCeilingIn")), capability(chosen->at("weightLimitLb")),
                                      unlimited ? nullopt : optional<int64_t>(capability(*cap).count()), unlimited, unlimited};
        equipment.catalogue.emplace(defaultCode, profile);
    }
    if (equipment.catalogue.count(defaultCode) == 0) throw invalid_argument("default equipment has no trailer capability");
    auto& reservations = settings.config.reservations;
    reservations.defaultEquipment = defaultCode;
    reservations.knownEquipment.clear();
    for (const auto& [code, profile] : equipment.catalogue) {
        (void)profile;
        reservations.knownEquipment.push_back(code);
    }
}

}  // namespace

CliInput readCliInput(const string& path) {
    if (path.empty()) return {};
    if (!filesystem::is_regular_file(path)) throw runtime_error("input file missing or unreadable: " + path);
    ifstream file(path, ios::binary);
    file.exceptions(ios::badbit);
    if (!file) throw runtime_error("cannot open input: " + path);
    string bytes((istreambuf_iterator<char>(file)), istreambuf_iterator<char>());
    return {path, std::move(bytes)};
}

LegacyRunSettings cliLegacySettings(const CliInputs& inputs, RunConfig& run) {
    const json params = readSettings(inputs.params.bytes);
    LegacyRunSettings settings;
    addCapabilities(params, inputs.trailer, settings);
    const json selection = params.value("selection", json::object());
    settings.config.pullForwardDays = selection.value("maxDaysPulledForward", settings.config.pullForwardDays);
    if (settings.config.pullForwardDays < 0) throw invalid_argument("maxDaysPulledForward must be nonnegative");
    const json floor = selection.value("floor", json::object());
    const auto budgetValue = [](const json& values, const char* key, long long fallback) {
        if (!values.contains(key)) return fallback;
        const auto& entry = values.at(key);
        if (!entry.is_number_integer() || entry.get<long long>() < 0) {
            throw invalid_argument(string(key) + " must be a nonnegative integer");
        }
        return entry.get<long long>();
    };
    const json m6Floor = params.value("m6", json::object()).value("floor", json::object());
    run.floor.budget.rowSequences = budgetValue(m6Floor, "rowSequences", run.floor.budget.rowSequences);
    run.floor.budget.templates = budgetValue(m6Floor, "templates", run.floor.budget.templates);
    run.floor.budget.searchNodes = budgetValue(m6Floor, "searchNodes",
                                             budgetValue(floor, "searchStateLimit", run.floor.budget.searchNodes));
    run.floor.stagesEnabled[3] = m6Floor.value("generalSearch", true);
    // Days added to AVAIL_DATE before a line may depart (default 1, the client's solver feed).
    const json m6Params = params.value("m6", json::object());
    if (m6Params.contains("availabilityOffsetDays")) {
        const auto& offset = m6Params.at("availabilityOffsetDays");
        if (!offset.is_number_integer() || offset.get<long long>() < 0 || offset.get<long long>() > 31) {
            throw invalid_argument("m6.availabilityOffsetDays must be an integer from 0 to 31");
        }
        settings.availabilityOffsetDays = static_cast<int>(offset.get<long long>());
    }
    // Stacking (MOD-32) is off unless m6.stacking.enabled is true; it then reads M2's own keys
    // from the same params file: the CRI safe limits, the blank-CRI ruling and the trailer's
    // maxStackDepth.
    const json m6Stacking = params.value("m6", json::object()).value("stacking", json::object());
    run.stacking = {};
    if (m6Stacking.contains("enabled")) {
        if (!m6Stacking.at("enabled").is_boolean()) throw invalid_argument("m6.stacking.enabled must be a boolean");
        run.stacking.enabled = m6Stacking.at("enabled").get<bool>();
    }
    if (run.stacking.enabled) {
        if (!params.contains("criSafeLimitLb") || !params.at("criSafeLimitLb").is_array() || params.at("criSafeLimitLb").size() != 10) {
            throw invalid_argument("stacking needs criSafeLimitLb, an array of 10 values");
        }
        for (const auto& limit : params.at("criSafeLimitLb")) {
            const auto amount = measure(numericText(limit), RoundingRule::TowardCapacity);
            if (!amount || amount->count() < 0) throw invalid_argument("criSafeLimitLb values must be nonnegative decimals");
            run.stacking.criSafeLimit.push_back(*amount);
        }
        if (params.contains("blankCriIsStackable")) {
            if (!params.at("blankCriIsStackable").is_boolean()) throw invalid_argument("blankCriIsStackable must be a boolean");
            run.stacking.blankCriIsStackable = params.at("blankCriIsStackable").get<bool>();
        }
        // M2's stack depth: the maxStackDepth of the params trailer M2 would use (the requested
        // one, else the longest), as stackBuilder reads it; null leaves only the height to limit.
        const json* chosen = nullptr;
        for (const auto& entry : params.value("trailers", json::array())) {
            if (!inputs.trailer.empty() && entry.value("trailerCode", string()) != inputs.trailer) continue;
            if (!chosen || capability(entry.at("interiorLengthIn")) > capability(chosen->at("interiorLengthIn"))) chosen = &entry;
        }
        if (chosen && chosen->contains("maxStackDepth") && !chosen->at("maxStackDepth").is_null()) {
            const auto& depth = chosen->at("maxStackDepth");
            if (!depth.is_number_integer() || depth.get<long long>() < 1) throw invalid_argument("maxStackDepth must be a positive integer or null");
            run.stacking.maxDepth = static_cast<size_t>(depth.get<long long>());
        }
    }
    // The same key, values and default as M2's params loader, which M5 reads it through.
    if (params.contains("doNotMixReading")) {
        const string reading = ob::readString(params.at("doNotMixReading"), "doNotMixReading");
        if (reading == "FlaggedVsNormal") {
            settings.doNotMixReading = ob::SegregationReading::FlaggedVsNormal;
        } else if (reading != "Strict") {
            throw invalid_argument("params: doNotMixReading must be Strict or FlaggedVsNormal");
        }
    }
    const string heightRule = params.value("floorDeckHeight", string("Included"));
    if (heightRule != "Included" && heightRule != "Excluded") throw invalid_argument("unknown floorDeckHeight");
    readMeasures(inputs, floor.value("allowRotation", false), heightRule == "Included", settings);

    if (!inputs.assignedPallets.path.empty()) {
        const json assigned = json::parse(inputs.assignedPallets.bytes);
        if (!assigned.is_object()) throw invalid_argument("assigned pallets must map source row IDs to pallet IDs");
        for (const auto& [row, pallet] : assigned.items()) {
            if (row.empty() || !pallet.is_string() || pallet.get_ref<const string&>().empty()) {
                throw invalid_argument("assigned pallet requires a nonempty source row ID and pallet ID");
            }
            settings.assignedPalletIds.emplace(row, pallet.get<string>());
        }
    }
    for (const auto& [role, file] : map<string, const CliInput*>{{"params", &inputs.params}, {"pallets", &inputs.pallets},
                                                                 {"layer-sizes", &inputs.layerSizes}, {"assigned-pallets", &inputs.assignedPallets}}) {
        if (!file->path.empty()) settings.settingsFingerprints.emplace(role, sha256Hex(file->bytes));
    }
    if (!inputs.trailer.empty()) settings.settingsFingerprints.emplace("trailer-override", sha256Hex(inputs.trailer));
    return settings;
}

}  // namespace ob::m6
