#pragma once
// ============================================================================
// m6Canonical.hpp - MOD-02: canonical JSON, SHA-256 and content-only IDs (LEDG-05, OUT-03).
//
// Canonical form (spec 6.4): UTF-8, no whitespace, object keys sorted, sorted arrays ordered by
// their elements' canonical text, integers only, native quantities as exact decimal strings.
// The value type has no floating-point member, so a float can enter only through parseJsonValue,
// which refuses it.
// ============================================================================

#include "m6Units.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ob::m6 {

class CanonicalValue {
public:
    enum class Kind { Null, Bool, Integer, String, Array, Object };

    CanonicalValue() = default;
    static CanonicalValue null();
    static CanonicalValue boolean(bool value);
    static CanonicalValue integer(std::int64_t value);
    static CanonicalValue string(std::string value);
    static CanonicalValue quantity(const ExactQty& value);  // its canonicalText, as a string
    static CanonicalValue date(CalendarDate value);         // YYYY-MM-DD
    // A set: written in the order of its elements' canonical text, whatever order they came in.
    static CanonicalValue sortedArray(std::vector<CanonicalValue> items = {});
    // A sequence whose order is meaning (a row's slots, a key's fields): written as given.
    static CanonicalValue orderedArray(std::vector<CanonicalValue> items = {});
    static CanonicalValue object();

    // Objects only: sets `key`, replacing an earlier value of that key.
    CanonicalValue& set(const std::string& key, CanonicalValue value);
    // Arrays only.
    CanonicalValue& push(CanonicalValue value);

    Kind kind() const { return kind_; }

private:
    friend struct CanonicalWriter;
    Kind kind_ = Kind::Null;
    bool boolValue_ = false;
    std::int64_t integerValue_ = 0;
    std::string text_;
    bool sortItems_ = false;
    std::vector<CanonicalValue> items_;
    std::vector<std::pair<std::string, CanonicalValue>> fields_;
};

// Refuses text that is not valid UTF-8.
Parsed<std::string> canonicalJson(const CanonicalValue& value);

// The deepest nesting of arrays and objects parseJsonValue accepts (decided 5 Dec 2026): 64 levels,
// so "[0]" is one level and 64 nested arrays are accepted, 65 are not.
inline constexpr std::size_t maxJsonNestingDepth = 64;

// Reads JSON text into a canonical value. Refuses any number with a fraction or exponent (a float),
// integers outside int64, and malformed JSON. JSON arrays are read as ordered arrays. Text nested
// deeper than maxJsonNestingDepth is refused before it is parsed, with field "json_depth", the
// first level over the limit as text and a reason starting "E_INPUT_SCHEMA:".
Parsed<CanonicalValue> parseJsonValue(std::string_view text);

std::string sha256Hex(std::string_view bytes);

// SHA-256 of the canonical ordered array of `fields`: an ID that depends on content only.
std::string contentId(const std::vector<std::string>& fields);

// K5: sha256 of (snapshot fingerprint, lane, departure date, slot, slot position). Carries no run
// ID and no time, so the same input in two runs gives the same ID.
std::string candidateId(const std::string& snapshotFingerprint, const std::string& laneId, CalendarDate departureDate,
                        const std::string& slotId, std::int64_t slotPosition);

}  // namespace ob::m6
