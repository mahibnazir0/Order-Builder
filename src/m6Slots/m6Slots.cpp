#include "m6Slots.hpp"

#include "m6Canonical.hpp"

#include <map>
#include <stdexcept>

using namespace std;

namespace ob::m6 {

Parsed<SlotResult> buildSlots(const LegacySnapshot& snapshot, const LegacyConfig& config, const optional<LaneDateSet>& authorized) {
    SlotResult result;
    try {
        result.book = ob::buildReservationBook(snapshot.placeholders.placeholders, snapshot.demand.ctl, isoText(snapshot.runDate),
                                               config.reservations);
    } catch (const invalid_argument& error) {
        return Parsed<SlotResult>::failure("bookings", isoText(snapshot.runDate), error.what());
    }
    const vector<ob::PlaceholderRecord>& rows = snapshot.placeholders.placeholders;

    LaneDateSet slotted;
    for (const ob::Reservation& reservation : result.book.reservations) {
        const Parsed<CalendarDate> date = parseIsoDate(reservation.shipDate);
        if (!date.ok()) continue;  // the book admits only real dates
        const LaneDate laneDate{laneIdOf(reservation.origin, reservation.destination, reservation.shipCondition), *date.value};
        if (authorized && authorized->count(laneDate) == 0) continue;
        int64_t position = 0;
        for (const ob::ReservationEntry& entry : reservation.entries) {
            const ob::PlaceholderRecord& row = rows[entry.placeholderIndex];
            for (int truck = 0; truck < entry.trucks; ++truck, ++position) {
                const string slotId = contentId({"slot", laneDate.first, isoText(laneDate.second), to_string(position), row.datto_ta,
                                                 row.zzna_equip_size, to_string(row.no_of_loads), row.ebeln});
                result.slots.push_back(Slot{slotId, laneDate.first, laneDate.second, position, entry.equipment,
                                            entry.equipmentDefaulted, entry.placeholderIndex});
            }
        }
        if (position > 0) slotted.insert(laneDate);
    }

    map<LaneDate, vector<string>, LaneDateLess> duplicates;
    for (const ob::SkippedPlaceholder& skipped : result.book.skipped) {
        if (skipped.reason != ob::PlaceholderSkipReason::DuplicateLaneDate) continue;
        const ob::PlaceholderRecord& row = rows[skipped.placeholderIndex];
        const Parsed<CalendarDate> date = parseIsoDate(row.datfr_ta);
        if (!date.ok()) continue;
        duplicates[{laneIdOf(row.locfrno, row.loctono, row.ship_cond), *date.value}].push_back(
            "PH-" + to_string(skipped.placeholderIndex));
    }
    for (auto& [laneDate, sourceRows] : duplicates) {
        result.messages.push_back(Message{MessageCode::W_DUPLICATE_BOOKING, laneDate.first, laneDate.second, std::move(sourceRows),
                                          {{"rows", to_string(duplicates.at(laneDate).size())}}});
    }

    if (authorized) {
        for (const LaneDate& laneDate : *authorized) {
            if (slotted.count(laneDate) > 0) continue;
            vector<string> required;
            for (size_t line = 0; line < snapshot.demand.str.size(); ++line) {
                const ob::STRRecord& row = snapshot.demand.str[line];
                if (laneIdOf(row.locfrno, row.loctono, row.ship_cond) == laneDate.first && row.datfr_ta == isoText(laneDate.second)) {
                    required.push_back(sourceRowIdOf(row, line));
                }
            }
            if (required.empty()) continue;
            result.messages.push_back(Message{MessageCode::E_NO_AUTHORIZED_SLOT, laneDate.first, laneDate.second, required,
                                              {{"required_rows", to_string(required.size())}}});
        }
    }
    return Parsed<SlotResult>::success(std::move(result));
}

}  // namespace ob::m6
