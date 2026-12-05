#include "m6Diagnostics.hpp"

#include <algorithm>
#include <tuple>
#include <utility>

using namespace std;

namespace ob::m6 {

namespace {

constexpr Severity error = Severity::Error;
constexpr Severity warning = Severity::Warning;
constexpr Severity info = Severity::Info;

// Severities and effects follow the spec 12 table. Which fields each code requires is PROPOSED:
// spec 12 says every exception carries lane, date and source rows, but not which may be empty.
const vector<CodeSpec> registry = {
    {MessageCode::E_INPUT_SCHEMA, "E_INPUT_SCHEMA", error, false, false, false, "run refused", false},
    {MessageCode::E_UOM_UNSUPPORTED, "E_UOM_UNSUPPORTED", error, false, false, true, "row quarantined, reported", false},
    {MessageCode::E_INPUT_DUPLICATE_ROW, "E_INPUT_DUPLICATE_ROW", error, false, false, true,
     "rows quarantined, reported", false},
    {MessageCode::E_INPUT_CONFLICT, "E_INPUT_CONFLICT", error, false, false, true, "rows quarantined, reported", false},
    {MessageCode::E_JOIN_MISSING, "E_JOIN_MISSING", error, false, false, true, "affected rows quarantined", false},
    {MessageCode::E_JOIN_AMBIGUOUS, "E_JOIN_AMBIGUOUS", error, false, false, true, "affected rows quarantined", false},
    {MessageCode::E_STALE_REVISION, "E_STALE_REVISION", warning, false, false, false,
     "candidate invalidated, holds released", false},
    {MessageCode::E_CALENDAR_CONFLICT, "E_CALENDAR_CONFLICT", warning, true, true, false,
     "date CALENDAR_UNRESOLVED, no slots", false},
    {MessageCode::E_NO_AUTHORIZED_SLOT, "E_NO_AUTHORIZED_SLOT", warning, true, true, true,
     "required qty left reported", false},
    {MessageCode::E_CARGO_FORM_UNMAPPED, "E_CARGO_FORM_UNMAPPED", warning, false, false, true,
     "no geometry claim", false},
    {MessageCode::E_CROSS_LANE_SOURCE_UNAPPROVED, "E_CROSS_LANE_SOURCE_UNAPPROVED", warning, true, false, true,
     "offered to own lane only, or quarantined", false},
    {MessageCode::E_HEIGHT_AT_LIMIT_UNRESOLVED, "E_HEIGHT_AT_LIMIT_UNRESOLVED", error, true, true, true,
     "stack not admissible; rebuilt lower or units not held", false},
    {MessageCode::E_SPLIT_NOT_SUPPORTED, "E_SPLIT_NOT_SUPPORTED", error, false, false, true, "refused", false},
    {MessageCode::E_UNKNOWN_EQUIPMENT, "E_UNKNOWN_EQUIPMENT", error, true, true, false, "slot refused",
     false},
    {MessageCode::E_CAPABILITY_MISSING, "E_CAPABILITY_MISSING", error, true, true, false, "slot refused",
     false},
    {MessageCode::E_MIXED_EQUIPMENT, "E_MIXED_EQUIPMENT", error, true, true, false, "refused (C9)", false},
    {MessageCode::E_VERDICT_KEY_MISMATCH, "E_VERDICT_KEY_MISMATCH", error, false, false, false,
     "not applied; logged", false},
    {MessageCode::W_DUPLICATE_BOOKING, "W_DUPLICATE_BOOKING", warning, true, true, true,
     "group adds no slots", false},
    {MessageCode::W_FUTURE_UNAVAILABLE, "W_FUTURE_UNAVAILABLE", info, false, false, true,
     "not pulled forward", false},
    {MessageCode::W_SEGREGATION, "W_SEGREGATION", info, true, true, false, "not mixed", false},
    {MessageCode::W_SAME_SITE_MAPPING_ABSENT, "W_SAME_SITE_MAPPING_ABSENT", info, true, false, false,
     "not mixed", false},
    {MessageCode::W_DEFAULT_EQUIPMENT, "W_DEFAULT_EQUIPMENT", info, true, true, false, "approved default used",
     false},
    {MessageCode::W_CLAIM_CONFLICT_REPLANNED, "W_CLAIM_CONFLICT_REPLANNED", info, true, true, false,
     "lane-date replanned", false},
    {MessageCode::W_NOT_FULL_NO_GOODS_LEFT, "W_NOT_FULL_NO_GOODS_LEFT", info, true, true, false,
     "CLI text not full - no goods left", false},
    {MessageCode::W_GEOMETRY_UNDECIDED, "W_GEOMETRY_UNDECIDED", warning, true, true, false,
     "Undecided, incumbent kept", false},
    {MessageCode::W_TIME_LIMIT_HIT, "W_TIME_LIMIT_HIT", warning, false, false, false, "Undecided; run excluded from replay and acceptance claims",
     false},
    {MessageCode::W_T3_REJECTED, "W_T3_REJECTED", warning, true, true, true, "candidate invalidated; unresolved cargo reported", false},
    {MessageCode::I_CTL_ELIGIBLE_NOT_REQUESTED, "I_CTL_ELIGIBLE_NOT_REQUESTED", info, true, true, false,
     "date NOT_REQUESTED, no slots; not a conflict", false},
    {MessageCode::X_INVALIDATION_REPEATED, "X_INVALIDATION_REPEATED", info, false, false, false,
     "no-op, nothing released twice", true},
    {MessageCode::X_MESSAGE_LOG_OVERFLOW, "X_MESSAGE_LOG_OVERFLOW", warning, false, false, false,
     "messages dropped and counted", true},
    {MessageCode::X_CONFIGURATION_REFUSED, "X_CONFIGURATION_REFUSED", error, false, false, false, "run refused",
     true},
    {MessageCode::X_LEGACY_ROW_EXCLUDED, "X_LEGACY_ROW_EXCLUDED", error, false, false, true,
     "row quarantined with the M5 validator's reason", true},
    {MessageCode::X_REPLAN_LIMIT_REACHED, "X_REPLAN_LIMIT_REACHED", error, true, true, false,
     "lane-date left unplanned after the bounded replans", true},
    {MessageCode::X_BOOKING_SKIPPED, "X_BOOKING_SKIPPED", warning, false, false, true,
     "booking adds no slot; its business reason is reported", true},
    {MessageCode::X_KNOWN_M5_DIFFERENCE, "X_KNOWN_M5_DIFFERENCE", info, true, true, true,
     "M5 skips this booking by its CTL window; M6 keeps its slots", true},
    {MessageCode::X_OUTSIDE_LEVEL_LOAD_WINDOW, "X_OUTSIDE_LEVEL_LOAD_WINDOW", info, true, true, false,
     "evidence only: requested departure outside the level-loading window", true},
    {MessageCode::X_PALLET_ASSIGNMENT_UNKNOWN, "X_PALLET_ASSIGNMENT_UNKNOWN", error, false, false, true,
     "line quarantined; never re-assigned by divisibility", true},
    {MessageCode::X_STATUS_NOT_ELIGIBLE, "X_STATUS_NOT_ELIGIBLE", info, false, false, true,
     "row not planned; ledger reason STATUS_NOT_ELIGIBLE", true},
};

auto dateKey(const optional<CalendarDate>& date) {
    return date ? make_tuple(1, date->year, date->month, date->day) : make_tuple(0, 0, 0, 0);
}

}  // namespace

const vector<CodeSpec>& messageRegistry() { return registry; }

const CodeSpec& codeSpec(MessageCode code) { return registry.at(static_cast<size_t>(code)); }

bool messageLess(const Message& left, const Message& right) {
    return forward_as_tuple(left.code, left.lane, dateKey(left.date), left.sourceRows, left.evidence) <
           forward_as_tuple(right.code, right.lane, dateKey(right.date), right.sourceRows, right.evidence);
}

MessageLog::MessageLog(size_t capacity) : capacity_(capacity) { kept_.reserve(capacity); }

optional<UnitError> MessageLog::add(Message message) {
    if (static_cast<size_t>(message.code) >= registry.size()) {
        return UnitError{"code", to_string(static_cast<int>(message.code)), "unknown diagnostic code"};
    }
    const CodeSpec& spec = codeSpec(message.code);
    const auto refuse = [&](const char* field) {
        return UnitError{field, spec.name, string("required by ") + spec.name};
    };
    if (spec.needsLane && message.lane.empty()) return refuse("lane");
    if (spec.needsDate && !message.date) return refuse("date");
    if (spec.needsSourceRows && message.sourceRows.empty()) return refuse("sourceRows");

    const lock_guard<mutex> lock(mutex_);
    if (kept_.size() < capacity_) {
        kept_.push_back(std::move(message));
        if (kept_.size() == capacity_) make_heap(kept_.begin(), kept_.end(), messageLess);
        return nullopt;
    }
    ++dropped_;
    if (capacity_ == 0 || !messageLess(message, kept_.front())) {
        return UnitError{"capacity", spec.name, "message log full; counted in droppedCount"};
    }
    pop_heap(kept_.begin(), kept_.end(), messageLess);
    kept_.back() = std::move(message);
    push_heap(kept_.begin(), kept_.end(), messageLess);
    return nullopt;
}

vector<Message> MessageLog::sorted() const {
    const lock_guard<mutex> lock(mutex_);
    vector<Message> result = kept_;
    if (dropped_ > 0) {
        result.push_back(Message{MessageCode::X_MESSAGE_LOG_OVERFLOW, "", nullopt, {},
                                 {{"capacity", to_string(capacity_)}, {"dropped", to_string(dropped_)}}});
    }
    sort(result.begin(), result.end(), messageLess);
    return result;
}

size_t MessageLog::droppedCount() const {
    const lock_guard<mutex> lock(mutex_);
    return dropped_;
}

}  // namespace ob::m6
