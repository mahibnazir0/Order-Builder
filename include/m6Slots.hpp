#pragma once
// ============================================================================
// m6Slots.hpp - MOD-22: slots only from bookings on authorized lane-dates (CAL-05).
//
// The M5 reservation book reads the bookings unchanged. A lane-date booked on more than one row
// adds no slot (W_DUPLICATE_BOOKING); one row with count n adds n slots. Demand never creates a
// slot. Slot IDs come from content only, so the same bookings give the same IDs in every run.
// ============================================================================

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

struct SlotResult {
    std::vector<Slot> slots;  // sorted by lane, date, position
    std::vector<Message> messages;
    ob::ReservationBook book;
};

// With `authorized` empty (legacy mode) every lane-date M5 reserves inside its CTL window is
// authorized, as in M5. With an explicit set, a booking on any other lane-date gives no slot, and
// an authorized lane-date with demand but no slot raises E_NO_AUTHORIZED_SLOT listing that
// demand. Refused when M5 refuses the CTL calendar or the equipment settings.
Parsed<SlotResult> buildSlots(const LegacySnapshot& snapshot, const LegacyConfig& config,
                              const std::optional<LaneDateSet>& authorized = std::nullopt);

}  // namespace ob::m6
