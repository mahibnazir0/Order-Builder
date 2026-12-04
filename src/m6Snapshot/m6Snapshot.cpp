#include "m6Snapshot.hpp"

#include "importer.hpp"
#include "inputFile.hpp"
#include "json.hpp"
#include "m6Canonical.hpp"
#include "placeholder_importer.hpp"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <stdexcept>

using namespace std;

namespace ob::m6 {

namespace {

optional<string> fileBytes(const string& path) {
    if (!isRegularFile(path)) return nullopt;
    ifstream file(path, ios::binary);
    if (!file) return nullopt;
    try {
        return string(istreambuf_iterator<char>(file), istreambuf_iterator<char>());
    } catch (const ios_base::failure&) {
        return nullopt;
    }
}

// The exact binary64 value as its odd integer mantissa and power of two ("75p2" is 75 x 2^2 = 300),
// or "0", "-0", "inf", "-inf", "nan". Read from the bits, so no library's number formatting (which
// differs between MSVC and glibc for "%a") decides the fingerprint.
string exactText(double value) {
    static_assert(numeric_limits<double>::is_iec559 && sizeof(double) == sizeof(uint64_t), "binary64 expected");
    uint64_t bits = 0;
    memcpy(&bits, &value, sizeof bits);
    const string sign = (bits >> 63) != 0 ? "-" : "";
    const int biasedExponent = static_cast<int>((bits >> 52) & 0x7FF);
    uint64_t mantissa = bits & ((uint64_t{1} << 52) - 1);
    if (biasedExponent == 0x7FF) return mantissa != 0 ? "nan" : sign + "inf";
    if (biasedExponent == 0 && mantissa == 0) return sign + "0";
    int exponent = biasedExponent == 0 ? -1074 : biasedExponent - 1075;
    if (biasedExponent != 0) mantissa |= uint64_t{1} << 52;
    while ((mantissa & 1) == 0) {
        mantissa >>= 1;
        ++exponent;
    }
    return sign + to_string(mantissa) + "p" + to_string(exponent);
}

// Collects the source text of every STR[i].TRANS, in array order. A number keeps its exact text;
// anything else (absent, string, null) leaves the entry empty.
class TransTextReader : public nlohmann::json_sax<nlohmann::json> {
public:
    vector<optional<std::string>> texts;

    bool null() override { return scalar(nullopt); }
    bool boolean(bool) override { return scalar(nullopt); }
    bool number_integer(number_integer_t value) override { return scalar(to_string(value)); }
    bool number_unsigned(number_unsigned_t value) override { return scalar(to_string(value)); }
    bool number_float(number_float_t, const string_t& text) override { return scalar(text); }
    bool string(string_t&) override { return scalar(nullopt); }
    bool binary(binary_t&) override { return scalar(nullopt); }
    bool start_object(size_t) override {
        if (depth_ == 2 && inStr_) texts.emplace_back();
        ++depth_;
        return true;
    }
    bool end_object() override {
        --depth_;
        return true;
    }
    bool start_array(size_t) override {
        if (depth_ == 1) inStr_ = key_ == "STR";
        ++depth_;
        return true;
    }
    bool end_array() override {
        --depth_;
        if (depth_ == 1) inStr_ = false;
        return true;
    }
    bool key(string_t& name) override {
        if (depth_ == 1) key_ = name;
        if (depth_ == 3) elementKey_ = name;
        return true;
    }
    bool parse_error(size_t, const std::string&, const nlohmann::detail::exception&) override { return false; }

private:
    bool scalar(optional<std::string> text) {
        if (depth_ == 3 && inStr_ && elementKey_ == "TRANS" && !texts.empty()) texts.back() = std::move(text);
        return true;
    }
    int depth_ = 0;
    std::string key_;
    std::string elementKey_;
    bool inStr_ = false;
};

}  // namespace

string laneIdOf(const string& origin, const string& destination, const string& shipCondition) {
    return origin + "|" + destination + "|" + shipCondition;
}

string sourceRowIdOf(const ob::STRRecord& row, size_t lineIndex) {
    return row.idpr.empty() ? "line-" + to_string(lineIndex) : row.idpr + "/" + to_string(row.bnfpo);
}

string legacyConfigFingerprint(const LegacyConfig& config) {
    const auto texts = [](const vector<std::string>& values) {
        CanonicalValue array = CanonicalValue::orderedArray();
        for (const std::string& value : values) array.push(CanonicalValue::string(value));
        return array;
    };
    CanonicalValue pallets = CanonicalValue::sortedArray();
    for (const ob::PalletSpec& pallet : config.validation.pallets) {
        pallets.push(CanonicalValue::orderedArray({CanonicalValue::string(pallet.palletId),
                                                   CanonicalValue::string(exactText(pallet.addedWeightLb)),
                                                   CanonicalValue::string(exactText(pallet.addedHeightIn)),
                                                   CanonicalValue::string(exactText(pallet.footprintLengthIn)),
                                                   CanonicalValue::string(exactText(pallet.footprintWidthIn))}));
    }
    const CanonicalValue record =
        CanonicalValue::object()
            .set("pallet_warn_threshold", CanonicalValue::string(exactText(config.validation.pallet_warn_threshold)))
            .set("allowed_uom", texts(config.validation.allowed_uom))
            .set("allowed_ship_cond", texts(config.validation.allowed_ship_cond))
            .set("allowed_equip_sizes", texts(config.validation.allowedEquipSizes))
            .set("pallets", std::move(pallets))
            .set("default_equipment", CanonicalValue::string(config.reservations.defaultEquipment))
            .set("known_equipment", texts(config.reservations.knownEquipment))
            .set("pallet_preference", texts(config.palletPreference))
            .set("pull_forward_days", CanonicalValue::integer(config.pullForwardDays))
            .set("default_parameter", defaultParameterValue(recordDefaultParameter(config.defaultParameter)));
    const Parsed<std::string> text = canonicalJson(record);
    return text.ok() ? sha256Hex(*text.value) : contentId({"invalid-utf8-config", text.error->text});
}

Parsed<LegacySnapshot> freezeLegacy(const LegacyInputPaths& paths, const LegacyConfig& config) {
    const auto refuse = [](const std::string& field, const std::string& text, const std::string& reason) {
        return Parsed<LegacySnapshot>::failure(field, text, reason);
    };
    const vector<pair<std::string, std::string>> roles = {
        {"demand", paths.demand}, {"product", paths.product}, {"placeholder", paths.placeholder}};
    vector<std::string> bytes;
    LegacySnapshot snapshot;
    for (const auto& [role, path] : roles) {
        optional<std::string> content = fileBytes(path);
        if (!content) return refuse(role, path, "file cannot be read");
        snapshot.files.push_back(InputFileRecord{role, sha256Hex(*content), content->size()});
        bytes.push_back(std::move(*content));
    }
    snapshot.productMasterHash = snapshot.files[1].sha256;

    try {
        snapshot.demand = ob::Importer::load_demand(paths.demand);
        snapshot.products = ob::ProductImporter::load(paths.product);
        snapshot.placeholders = ob::PlaceholderImporter::load(paths.placeholder);
    } catch (const exception& error) {
        return refuse("input", "", error.what());
    }
    for (size_t index = 0; index < roles.size(); ++index) {
        const optional<std::string> again = fileBytes(roles[index].second);
        if (!again || *again != bytes[index]) return refuse(roles[index].first, roles[index].second, "file changed while being frozen");
    }

    snapshot.requestId = snapshot.demand.request_id;
    try {
        const Parsed<CalendarDate> runDate = parseIsoDate(ob::planDateFromRequestId(snapshot.requestId));
        if (!runDate.ok()) return refuse("REQUEST_ID", snapshot.requestId, runDate.error->reason);
        snapshot.runDate = *runDate.value;
    } catch (const invalid_argument& error) {
        return refuse("REQUEST_ID", snapshot.requestId, error.what());
    }

    TransTextReader reader;
    if (!nlohmann::json::sax_parse(bytes[0], &reader) || reader.texts.size() != snapshot.demand.str.size()) {
        return refuse("demand", paths.demand, "STR quantities could not be read from the source text");
    }
    for (const optional<std::string>& text : reader.texts) {
        optional<ExactQty> quantity;
        if (text) {
            const Parsed<ExactQty> parsed = ExactQty::parse(*text);
            if (parsed.ok()) quantity = *parsed.value;
        }
        snapshot.nativeQuantities.push_back(quantity);
    }

    snapshot.configFingerprint = legacyConfigFingerprint(config);
    CanonicalValue files = CanonicalValue::sortedArray();
    for (const InputFileRecord& file : snapshot.files) {
        files.push(CanonicalValue::orderedArray({CanonicalValue::string(file.role), CanonicalValue::string(file.sha256)}));
    }
    const Parsed<std::string> text =
        canonicalJson(CanonicalValue::object().set("files", std::move(files)).set("config", CanonicalValue::string(snapshot.configFingerprint)));
    snapshot.fingerprint = sha256Hex(*text.value);
    return Parsed<LegacySnapshot>::success(std::move(snapshot));
}

vector<std::string> changedSinceFreeze(const LegacySnapshot& snapshot, const LegacyInputPaths& paths) {
    const vector<pair<std::string, std::string>> roles = {
        {"demand", paths.demand}, {"product", paths.product}, {"placeholder", paths.placeholder}};
    vector<std::string> changed;
    for (const auto& [role, path] : roles) {
        const optional<std::string> content = fileBytes(path);
        for (const InputFileRecord& file : snapshot.files) {
            if (file.role == role && (!content || sha256Hex(*content) != file.sha256)) changed.push_back(role);
        }
    }
    return changed;
}

}  // namespace ob::m6
