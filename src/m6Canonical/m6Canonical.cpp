#include "m6Canonical.hpp"

#include "json.hpp"
#include "m6Diagnostics.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <set>

using namespace std;

namespace ob::m6 {

CanonicalValue CanonicalValue::null() { return CanonicalValue(); }

CanonicalValue CanonicalValue::boolean(bool value) {
    CanonicalValue result;
    result.kind_ = Kind::Bool;
    result.boolValue_ = value;
    return result;
}

CanonicalValue CanonicalValue::integer(int64_t value) {
    CanonicalValue result;
    result.kind_ = Kind::Integer;
    result.integerValue_ = value;
    return result;
}

CanonicalValue CanonicalValue::string(std::string value) {
    CanonicalValue result;
    result.kind_ = Kind::String;
    result.text_ = std::move(value);
    return result;
}

CanonicalValue CanonicalValue::quantity(const ExactQty& value) { return string(value.canonicalText()); }

CanonicalValue CanonicalValue::date(CalendarDate value) { return string(isoText(value)); }

CanonicalValue CanonicalValue::sortedArray(vector<CanonicalValue> items) {
    CanonicalValue result;
    result.kind_ = Kind::Array;
    result.sortItems_ = true;
    result.items_ = std::move(items);
    return result;
}

CanonicalValue CanonicalValue::orderedArray(vector<CanonicalValue> items) {
    CanonicalValue result = sortedArray(std::move(items));
    result.sortItems_ = false;
    return result;
}

CanonicalValue CanonicalValue::object() {
    CanonicalValue result;
    result.kind_ = Kind::Object;
    return result;
}

CanonicalValue& CanonicalValue::set(const std::string& key, CanonicalValue value) {
    for (auto& field : fields_) {
        if (field.first == key) {
            field.second = std::move(value);
            return *this;
        }
    }
    fields_.emplace_back(key, std::move(value));
    return *this;
}

CanonicalValue& CanonicalValue::push(CanonicalValue value) {
    items_.push_back(std::move(value));
    return *this;
}

namespace {

bool isValidUtf8(string_view text) {
    size_t position = 0;
    while (position < text.size()) {
        const unsigned char lead = static_cast<unsigned char>(text[position]);
        size_t length = 0;
        uint32_t codePoint = 0;
        if (lead < 0x80) {
            ++position;
            continue;
        } else if ((lead & 0xE0) == 0xC0) {
            length = 2;
            codePoint = lead & 0x1F;
        } else if ((lead & 0xF0) == 0xE0) {
            length = 3;
            codePoint = lead & 0x0F;
        } else if ((lead & 0xF8) == 0xF0) {
            length = 4;
            codePoint = lead & 0x07;
        } else {
            return false;
        }
        if (position + length > text.size()) return false;
        for (size_t offset = 1; offset < length; ++offset) {
            const unsigned char next = static_cast<unsigned char>(text[position + offset]);
            if ((next & 0xC0) != 0x80) return false;
            codePoint = (codePoint << 6) | (next & 0x3F);
        }
        static constexpr array<uint32_t, 5> smallestForLength = {0, 0, 0x80, 0x800, 0x10000};
        if (codePoint < smallestForLength[length] || codePoint > 0x10FFFF) return false;
        if (codePoint >= 0xD800 && codePoint <= 0xDFFF) return false;
        position += length;
    }
    return true;
}

void appendQuoted(std::string& out, const std::string& text) {
    static const char hexDigits[] = "0123456789abcdef";
    out.push_back('"');
    for (const char character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        switch (character) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (byte < 0x20) {
                    out += "\\u00";
                    out.push_back(hexDigits[byte >> 4]);
                    out.push_back(hexDigits[byte & 0x0F]);
                } else {
                    out.push_back(character);
                }
        }
    }
    out.push_back('"');
}

}  // namespace

struct CanonicalWriter {
    // Returns the offending text when a string is not valid UTF-8.
    static optional<std::string> write(const CanonicalValue& value, std::string& out) {
        switch (value.kind_) {
            case CanonicalValue::Kind::Null: out += "null"; return nullopt;
            case CanonicalValue::Kind::Bool: out += value.boolValue_ ? "true" : "false"; return nullopt;
            case CanonicalValue::Kind::Integer: out += to_string(value.integerValue_); return nullopt;
            case CanonicalValue::Kind::String:
                if (!isValidUtf8(value.text_)) return value.text_;
                appendQuoted(out, value.text_);
                return nullopt;
            case CanonicalValue::Kind::Array: {
                vector<std::string> texts;
                texts.reserve(value.items_.size());
                for (const CanonicalValue& item : value.items_) {
                    std::string text;
                    if (optional<std::string> bad = write(item, text)) return bad;
                    texts.push_back(std::move(text));
                }
                if (value.sortItems_) sort(texts.begin(), texts.end());
                out.push_back('[');
                for (size_t index = 0; index < texts.size(); ++index) {
                    if (index > 0) out.push_back(',');
                    out += texts[index];
                }
                out.push_back(']');
                return nullopt;
            }
            case CanonicalValue::Kind::Object: {
                vector<const pair<std::string, CanonicalValue>*> fields;
                fields.reserve(value.fields_.size());
                for (const auto& field : value.fields_) {
                    if (!isValidUtf8(field.first)) return field.first;
                    fields.push_back(&field);
                }
                sort(fields.begin(), fields.end(), [](const auto* left, const auto* right) { return left->first < right->first; });
                out.push_back('{');
                for (size_t index = 0; index < fields.size(); ++index) {
                    if (index > 0) out.push_back(',');
                    appendQuoted(out, fields[index]->first);
                    out.push_back(':');
                    if (optional<std::string> bad = write(fields[index]->second, out)) return bad;
                }
                out.push_back('}');
                return nullopt;
            }
        }
        return nullopt;
    }
};

Parsed<std::string> canonicalJson(const CanonicalValue& value) {
    std::string out;
    if (optional<std::string> bad = CanonicalWriter::write(value, out)) {
        return Parsed<std::string>::failure("text", *bad, "not valid UTF-8");
    }
    return Parsed<std::string>::success(std::move(out));
}

namespace {

Parsed<CanonicalValue> fromJson(const nlohmann::json& json, const std::string& path) {
    using Json = nlohmann::json;
    switch (json.type()) {
        case Json::value_t::null: return Parsed<CanonicalValue>::success(CanonicalValue::null());
        case Json::value_t::boolean: return Parsed<CanonicalValue>::success(CanonicalValue::boolean(json.get<bool>()));
        case Json::value_t::number_integer:
            return Parsed<CanonicalValue>::success(CanonicalValue::integer(json.get<int64_t>()));
        case Json::value_t::number_unsigned: {
            const uint64_t value = json.get<uint64_t>();
            if (value > static_cast<uint64_t>(numeric_limits<int64_t>::max())) {
                return Parsed<CanonicalValue>::failure(path, json.dump(), "integer above int64");
            }
            return Parsed<CanonicalValue>::success(CanonicalValue::integer(static_cast<int64_t>(value)));
        }
        case Json::value_t::number_float:
            return Parsed<CanonicalValue>::failure(path, json.dump(), "floating-point number refused");
        case Json::value_t::string:
            return Parsed<CanonicalValue>::success(CanonicalValue::string(json.get<std::string>()));
        case Json::value_t::array: {
            CanonicalValue array = CanonicalValue::orderedArray();
            size_t index = 0;
            for (const Json& item : json) {
                Parsed<CanonicalValue> parsed = fromJson(item, path + "[" + to_string(index++) + "]");
                if (!parsed.ok()) return parsed;
                array.push(std::move(*parsed.value));
            }
            return Parsed<CanonicalValue>::success(std::move(array));
        }
        case Json::value_t::object: {
            CanonicalValue object = CanonicalValue::object();
            for (auto field = json.begin(); field != json.end(); ++field) {
                Parsed<CanonicalValue> parsed = fromJson(field.value(), path + "." + field.key());
                if (!parsed.ok()) return parsed;
                object.set(field.key(), std::move(*parsed.value));
            }
            return Parsed<CanonicalValue>::success(std::move(object));
        }
        case Json::value_t::binary:
        case Json::value_t::discarded: break;
    }
    return Parsed<CanonicalValue>::failure(path, "", "unsupported JSON value");
}

}  // namespace

Parsed<CanonicalValue> parseJsonValue(string_view text) {
    using Json = nlohmann::json;
    // Nesting is counted on the text, outside strings, so a deep input is refused before any
    // recursion over it.
    size_t depth = 0;
    bool inString = false;
    bool escaped = false;
    for (const char character : text) {
        if (inString) {
            if (escaped) escaped = false;
            else if (character == '\\') escaped = true;
            else if (character == '"') inString = false;
        } else if (character == '"') {
            inString = true;
        } else if (character == '[' || character == '{') {
            if (++depth > maxJsonNestingDepth) {
                return Parsed<CanonicalValue>::failure("json_depth", to_string(depth),
                                                       std::string(codeSpec(MessageCode::E_INPUT_SCHEMA).name) +
                                                           ": JSON nesting deeper than " + to_string(maxJsonNestingDepth) + " levels");
            }
        } else if ((character == ']' || character == '}') && depth > 0) {
            --depth;
        }
    }
    vector<set<std::string>> objectKeys;
    optional<std::string> duplicate;
    const auto collectKeys = [&](int, Json::parse_event_t event, Json& value) {
        if (event == Json::parse_event_t::object_start) objectKeys.emplace_back();
        if (event == Json::parse_event_t::object_end) objectKeys.pop_back();
        if (event == Json::parse_event_t::key) {
            const auto& key = value.get_ref<const std::string&>();
            if (!objectKeys.back().insert(key).second && !duplicate) duplicate = key;
        }
        return true;
    };
    const Json json = Json::parse(text.begin(), text.end(), collectKeys, false);
    if (json.is_discarded()) return Parsed<CanonicalValue>::failure("json", std::string(text), "malformed JSON");
    if (duplicate) return Parsed<CanonicalValue>::failure("json", *duplicate, "duplicate object key");
    return fromJson(json, "$");
}

std::string sha256Hex(string_view bytes) {
    static constexpr array<uint32_t, 64> roundConstants = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    array<uint32_t, 8> state = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto rotateRight = [](uint32_t value, int bits) { return (value >> bits) | (value << (32 - bits)); };

    std::string padded(bytes);
    const uint64_t messageBits = static_cast<uint64_t>(bytes.size()) * 8;
    padded.push_back(static_cast<char>(0x80));
    while (padded.size() % 64 != 56) padded.push_back('\0');
    for (int shift = 56; shift >= 0; shift -= 8) padded.push_back(static_cast<char>((messageBits >> shift) & 0xFF));

    array<uint32_t, 64> schedule{};
    for (size_t block = 0; block < padded.size(); block += 64) {
        for (size_t word = 0; word < 16; ++word) {
            schedule[word] = 0;
            for (size_t byte = 0; byte < 4; ++byte) {
                schedule[word] = (schedule[word] << 8) | static_cast<unsigned char>(padded[block + word * 4 + byte]);
            }
        }
        for (size_t word = 16; word < 64; ++word) {
            const uint32_t sigma0 = rotateRight(schedule[word - 15], 7) ^ rotateRight(schedule[word - 15], 18) ^
                                    (schedule[word - 15] >> 3);
            const uint32_t sigma1 = rotateRight(schedule[word - 2], 17) ^ rotateRight(schedule[word - 2], 19) ^
                                    (schedule[word - 2] >> 10);
            schedule[word] = schedule[word - 16] + sigma0 + schedule[word - 7] + sigma1;
        }
        array<uint32_t, 8> working = state;
        for (size_t round = 0; round < 64; ++round) {
            const uint32_t sum1 = rotateRight(working[4], 6) ^ rotateRight(working[4], 11) ^ rotateRight(working[4], 25);
            const uint32_t choose = (working[4] & working[5]) ^ (~working[4] & working[6]);
            const uint32_t first = working[7] + sum1 + choose + roundConstants[round] + schedule[round];
            const uint32_t sum0 = rotateRight(working[0], 2) ^ rotateRight(working[0], 13) ^ rotateRight(working[0], 22);
            const uint32_t majority = (working[0] & working[1]) ^ (working[0] & working[2]) ^ (working[1] & working[2]);
            const uint32_t second = sum0 + majority;
            working = {first + second, working[0], working[1], working[2], working[3] + first,
                       working[4], working[5], working[6]};
        }
        for (size_t index = 0; index < 8; ++index) state[index] += working[index];
    }

    static const char hexDigits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(64);
    for (const uint32_t word : state) {
        for (int shift = 28; shift >= 0; shift -= 4) hex.push_back(hexDigits[(word >> shift) & 0x0F]);
    }
    return hex;
}

std::string contentId(const vector<std::string>& fields) {
    CanonicalValue array = CanonicalValue::orderedArray();
    for (const std::string& field : fields) array.push(CanonicalValue::string(field));
    const Parsed<std::string> text = canonicalJson(array);
    // A field that is not UTF-8 is hashed by its raw bytes, so distinct input still gives distinct IDs.
    if (!text.ok()) {
        std::string raw;
        for (const std::string& field : fields) raw += to_string(field.size()) + ":" + field;
        return sha256Hex(raw);
    }
    return sha256Hex(*text.value);
}

std::string candidateId(const std::string& snapshotFingerprint, const std::string& laneId, CalendarDate departureDate,
                        const std::string& slotId, int64_t slotPosition) {
    return contentId({snapshotFingerprint, laneId, isoText(departureDate), slotId, to_string(slotPosition)});
}

}  // namespace ob::m6
