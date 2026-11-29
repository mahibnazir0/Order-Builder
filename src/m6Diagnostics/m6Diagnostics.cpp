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

// Severities follow spec 12 as the handover records it. The required fields and effect texts are
// PROPOSED until UT-03-01 checks them against spec 12.
const vector<CodeSpec> registry = {
    {MessageCode::E_INPUT_SCHEMA, "E_INPUT_SCHEMA", error, false, false, false, "input refused", false},
    {MessageCode::E_UOM_UNSUPPORTED, "E_UOM_UNSUPPORTED", error, false, false, true, "row quarantined", false},
    {MessageCode::E_JOIN_MISSING, "E_JOIN_MISSING", error, false, false, true, "row quarantined", false},
    {MessageCode::E_JOIN_AMBIGUOUS, "E_JOIN_AMBIGUOUS", error, false, false, true, "row quarantined", false},
    {MessageCode::E_STALE_REVISION, "E_STALE_REVISION", warning, false, false, false,
     "affected candidates invalidated", false},
    {MessageCode::E_CALENDAR_CONFLICT, "E_CALENDAR_CONFLICT", warning, true, true, false,
     "lane-date unresolved, no slot", false},
    {MessageCode::E_NO_AUTHORIZED_SLOT, "E_NO_AUTHORIZED_SLOT", warning, true, true, true,
     "required quantity left unheld", false},
    {MessageCode::E_CARGO_FORM_UNMAPPED, "E_CARGO_FORM_UNMAPPED", warning, false, false, true,
     "unit needs mapping, no geometry", false},
    {MessageCode::E_CROSS_LANE_SOURCE_UNAPPROVED, "E_CROSS_LANE_SOURCE_UNAPPROVED", warning, true, false, true,
     "source not planned on the second lane", false},
    {MessageCode::E_HEIGHT_AT_LIMIT_UNRESOLVED, "E_HEIGHT_AT_LIMIT_UNRESOLVED", error, true, true, true,
     "stack refused at the height limit", false},
    {MessageCode::E_SPLIT_NOT_SUPPORTED, "E_SPLIT_NOT_SUPPORTED", error, false, false, true, "split refused", false},
    {MessageCode::E_UNKNOWN_EQUIPMENT, "E_UNKNOWN_EQUIPMENT", error, true, true, false, "lane-date not planned",
     false},
    {MessageCode::E_CAPABILITY_MISSING, "E_CAPABILITY_MISSING", error, true, true, false, "lane-date not planned",
     false},
    {MessageCode::E_MIXED_EQUIPMENT, "E_MIXED_EQUIPMENT", error, true, true, false, "lane-date not planned", false},
    {MessageCode::E_VERDICT_KEY_MISMATCH, "E_VERDICT_KEY_MISMATCH", error, false, false, false,
     "verdict refused, nothing released", false},
    {MessageCode::W_DUPLICATE_BOOKING, "W_DUPLICATE_BOOKING", warning, true, true, true,
     "duplicate group adds no slot", false},
    {MessageCode::W_FUTURE_UNAVAILABLE, "W_FUTURE_UNAVAILABLE", info, false, false, true,
     "not available in the window", false},
    {MessageCode::W_SEGREGATION, "W_SEGREGATION", info, true, true, false, "groups kept apart", false},
    {MessageCode::W_SAME_SITE_MAPPING_ABSENT, "W_SAME_SITE_MAPPING_ABSENT", info, true, false, false,
     "no mixed same-site truck", false},
    {MessageCode::W_DEFAULT_EQUIPMENT, "W_DEFAULT_EQUIPMENT", info, true, true, false, "default equipment used",
     false},
    {MessageCode::W_CLAIM_CONFLICT_REPLANNED, "W_CLAIM_CONFLICT_REPLANNED", info, true, true, false,
     "lane-date replanned", false},
    {MessageCode::W_NOT_FULL_NO_GOODS_LEFT, "W_NOT_FULL_NO_GOODS_LEFT", info, true, true, false,
     "not full - no goods left", false},
    {MessageCode::W_GEOMETRY_UNDECIDED, "W_GEOMETRY_UNDECIDED", warning, true, true, false,
     "floor result undecided", false},
    {MessageCode::W_TIME_LIMIT_HIT, "W_TIME_LIMIT_HIT", warning, false, false, false, "run not replay-comparable",
     false},
    {MessageCode::W_T3_REJECTED, "W_T3_REJECTED", warning, true, true, true, "candidate invalidated", false},
    {MessageCode::I_CTL_ELIGIBLE_NOT_REQUESTED, "I_CTL_ELIGIBLE_NOT_REQUESTED", info, true, true, false,
     "no slot, not a conflict", false},
    {MessageCode::X_INVALIDATION_REPEATED, "X_INVALIDATION_REPEATED", info, false, false, false,
     "no-op, nothing released twice", true},
    {MessageCode::X_MESSAGE_LOG_OVERFLOW, "X_MESSAGE_LOG_OVERFLOW", warning, false, false, false,
     "messages dropped and counted", true},
    {MessageCode::X_CONFIGURATION_REFUSED, "X_CONFIGURATION_REFUSED", error, false, false, false, "run refused",
     true},
};

auto dateKey(const optional<CalendarDate>& date) {
    return date ? make_tuple(1, date->year, date->month, date->day) : make_tuple(0, 0, 0, 0);
}

}  // namespace

const vector<CodeSpec>& messageRegistry() { return registry; }

const CodeSpec& codeSpec(MessageCode code) { return registry[static_cast<size_t>(code)]; }

bool messageLess(const Message& left, const Message& right) {
    return forward_as_tuple(left.code, left.lane, dateKey(left.date), left.sourceRows, left.evidence) <
           forward_as_tuple(right.code, right.lane, dateKey(right.date), right.sourceRows, right.evidence);
}

MessageLog::MessageLog(size_t capacity) : capacity_(capacity) { kept_.reserve(capacity); }

optional<UnitError> MessageLog::add(Message message) {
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
