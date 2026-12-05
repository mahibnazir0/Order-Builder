#pragma once
// ============================================================================
// m6Slots.hpp - MOD-22: slots from valid bookings (CAL-05, FOLLOW_REQUESTED_DEPARTURES).
//
// A valid booking is itself a request, so it always yields its slots on its booked date and
// count, in both input modes. Each row is checked in M5's order (lane, padded codes, departure,
// arrival, count, zero, equipment) but M5's CTL window is not applied: a valid booking outside the
// level-loading window keeps its slots, and the booking M5 would skip there is reported as a known
// difference from M5. Valid rows sharing a lane-date are skipped as a group (W_DUPLICATE_BOOKING).
// Every skipped booking is reported with its business reason. Demand never creates a slot, and
// slot IDs come from content only.
// ============================================================================

#include "m6Ctl.hpp"
#include "m6Diagnostics.hpp"
#include "m6Snapshot.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ob::m6 {

struct Slot {
    std::string slotId;
    std::string laneId;
    CalendarDate date;
    std::int64_t position;  // 0.. within its lane-date
    std::string equipment;
    bool equipmentDefaulted;
    std::size_t placeholderIndex;
};

using LaneDate = std::pair<std::string, CalendarDate>;

struct LaneDateLess {
    bool operator()(const LaneDate& left, const LaneDate& right) const {
        return left.first != right.first ? left.first < right.first : left.second < right.second;
    }
};
using LaneDateSet = std::set<LaneDate, LaneDateLess>;

struct BookingDisposition {
    std::size_t placeholderIndex;
    bool authorized;
    std::string reason;  // empty when authorized; else the business reason
    long long trucks;    // readable count, 0 when unreadable
};

struct SlotResult {
    std::vector<Slot> slots;  // sorted by lane, date, position
    std::vector<BookingDisposition> bookings;  // one per booking row, in file order
    std::vector<Message> messages;
    std::optional<CtlWindow> ctlWindow;  // evidence; empty when the CTL calendar is invalid
    std::string ctlDefect;               // why it is invalid; the run still keeps every valid booking (UT-21-18)
    std::optional<ob::ReservationBook> m5Book;  // M5's own book, for the known-difference report
};

// `requiredOn`, when given, is the set of lane-dates the calendar authorized: one of them with
// demand and no booking raises E_NO_AUTHORIZED_SLOT listing that demand. Refused only for
// equipment settings M5's reader refuses.
Parsed<SlotResult> buildSlots(const LegacySnapshot& snapshot, const LegacyConfig& config,
                              const std::optional<LaneDateSet>& requiredOn = std::nullopt);

// The business reason for a booking M5 skips, e.g. "arrival precedes departure".
const char* bookingSkipText(ob::PlaceholderSkipReason reason);

}  // namespace ob::m6
