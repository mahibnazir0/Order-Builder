#pragma once
// ============================================================================
// m6Diagnostics.hpp - MOD-03: closed message registry and the run's message log (EXC-01).
//
// Every refusal or warning is a registered code with its lane, date, source rows and evidence.
// The enum is closed, so an unregistered code does not compile. The severity comes from the
// registry, never from the prefix letter: several E_ codes are Warnings and several W_ codes are
// Info (spec 12).
// ============================================================================

#include "m6Units.hpp"

#include <cstddef>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace ob::m6 {

enum class MessageCode {
    // The 28 codes of spec 12.
    E_INPUT_SCHEMA,
    E_UOM_UNSUPPORTED,
    E_INPUT_DUPLICATE_ROW,
    E_INPUT_CONFLICT,
    E_JOIN_MISSING,
    E_JOIN_AMBIGUOUS,
    E_STALE_REVISION,
    E_CALENDAR_CONFLICT,
    E_NO_AUTHORIZED_SLOT,
    E_CARGO_FORM_UNMAPPED,
    E_CROSS_LANE_SOURCE_UNAPPROVED,
    E_HEIGHT_AT_LIMIT_UNRESOLVED,
    E_SPLIT_NOT_SUPPORTED,
    E_UNKNOWN_EQUIPMENT,
    E_CAPABILITY_MISSING,
    E_MIXED_EQUIPMENT,
    E_VERDICT_KEY_MISMATCH,
    W_DUPLICATE_BOOKING,
    W_FUTURE_UNAVAILABLE,
    W_SEGREGATION,
    W_SAME_SITE_MAPPING_ABSENT,
    W_DEFAULT_EQUIPMENT,
    W_CLAIM_CONFLICT_REPLANNED,
    W_NOT_FULL_NO_GOODS_LEFT,
    W_GEOMETRY_UNDECIDED,
    W_TIME_LIMIT_HIT,
    W_T3_REJECTED,
    I_CTL_ELIGIBLE_NOT_REQUESTED,
    // Internal engineering codes (D5), PROPOSED names, needing agreement.
    X_INVALIDATION_REPEATED,
    X_MESSAGE_LOG_OVERFLOW,
    X_CONFIGURATION_REFUSED,
    X_LEGACY_ROW_EXCLUDED,
    X_REPLAN_LIMIT_REACHED,
    X_BOOKING_SKIPPED,
    X_KNOWN_M5_DIFFERENCE,
    X_OUTSIDE_LEVEL_LOAD_WINDOW,
    X_PALLET_ASSIGNMENT_UNKNOWN,
    X_STATUS_NOT_ELIGIBLE,
};

enum class Severity { Error, Warning, Info };

struct CodeSpec {
    MessageCode code;
    const char* name;
    Severity severity;
    bool needsLane;
    bool needsDate;
    bool needsSourceRows;
    const char* effect;
    bool internal;
};

// In MessageCode order, one entry per code.
const std::vector<CodeSpec>& messageRegistry();
const CodeSpec& codeSpec(MessageCode code);

struct Message {
    MessageCode code;
    std::string lane;
    std::optional<CalendarDate> date;
    std::vector<std::string> sourceRows;
    std::map<std::string, std::string> evidence;
};

// Total order: code, lane, date (absent first), source rows, evidence.
bool messageLess(const Message& left, const Message& right);

// Thread-safe. When more than `capacity` messages arrive, it keeps the `capacity` smallest in
// messageLess order and counts the rest, so what is kept never depends on arrival order or thread
// count. sorted() then also holds one X_MESSAGE_LOG_OVERFLOW carrying the dropped count.
class MessageLog {
public:
    explicit MessageLog(std::size_t capacity);

    // Refuses a message missing a field its code requires. When the log is full and this message
    // is not kept, returns an error with field "capacity"; every message not kept is counted.
    std::optional<UnitError> add(Message message);
    std::vector<Message> sorted() const;
    std::size_t droppedCount() const;

private:
    std::size_t capacity_;
    std::vector<Message> kept_;  // a max-heap by messageLess once full
    std::size_t dropped_ = 0;
    mutable std::mutex mutex_;
};

}  // namespace ob::m6
