#include "m6Slots.hpp"

#include "isoDate.hpp"
#include "m6Canonical.hpp"
#include "validator.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <stdexcept>

using namespace std;

namespace ob::m6 {

namespace {

bool isBlank(const string& text) {
    return all_of(text.begin(), text.end(), [](char character) { return isspace(static_cast<unsigned char>(character)) != 0; });
}

// M5's checks in M5's order, without its CTL window.
optional<ob::PlaceholderSkipReason> bookingDefect(const ob::PlaceholderRecord& row, const ob::ReservationBookSettings& settings) {
    using Reason = ob::PlaceholderSkipReason;
    const bool countReadable = row.no_of_loads >= 0 && row.no_of_loads <= ob::kMaxLoadsPerPlaceholder;
    const string& equipment = isBlank(row.zzna_equip_size) ? settings.defaultEquipment : row.zzna_equip_size;
    if (isBlank(row.locfrno) || isBlank(row.loctono) || isBlank(row.ship_cond)) return Reason::MissingLane;
    if (ob::hasPaddedLaneCode(row.locfrno, row.loctono, row.ship_cond)) return Reason::PaddedLaneCode;
    if (!ob::isIsoDate(row.datfr_ta)) return Reason::InvalidShipDate;
    if (!ob::isIsoDate(row.datto_ta) || row.datto_ta < row.datfr_ta) return Reason::InvalidDeliveryDate;
    if (!countReadable) return Reason::InvalidLoadCount;
    if (row.no_of_loads == 0) return Reason::ZeroLoads;
    if (find(settings.knownEquipment.begin(), settings.knownEquipment.end(), equipment) == settings.knownEquipment.end()) {
        return Reason::UnknownEquipment;
    }
    return nullopt;
}

string bookingId(size_t index) { return "PH-" + to_string(index); }

}  // namespace

const char* bookingSkipText(ob::PlaceholderSkipReason reason) {
    using Reason = ob::PlaceholderSkipReason;
    switch (reason) {
        case Reason::MissingLane: return "origin, destination or ship condition missing";
        case Reason::PaddedLaneCode: return "lane code has leading or trailing spaces";
        case Reason::InvalidShipDate: return "departure date is not a real date";
        case Reason::InvalidDeliveryDate: return "arrival precedes departure, or is not a real date";
        case Reason::InvalidLoadCount: return "truck count is missing, negative, fractional or above the cap";
        case Reason::ZeroLoads: return "zero trucks booked";
        case Reason::UnknownEquipment: return "equipment type is not known";
        case Reason::BeforeWindow: return "departure before the level-loading window";
        case Reason::AfterWindow: return "departure after the level-loading window";
        case Reason::DuplicateLaneDate: return "another booking row has the same lane and departure";
    }
    return "unknown";
}

Parsed<SlotResult> buildSlots(const LegacySnapshot& snapshot, const LegacyConfig& config, const optional<LaneDateSet>& requiredOn) {
    const ob::ReservationBookSettings& settings = config.reservations;
    if (isBlank(settings.defaultEquipment) ||
        find(settings.knownEquipment.begin(), settings.knownEquipment.end(), settings.defaultEquipment) == settings.knownEquipment.end()) {
        return Parsed<SlotResult>::failure("defaultEquipment", settings.defaultEquipment, "blank or not a known equipment type");
    }
    const vector<ob::PlaceholderRecord>& rows = snapshot.placeholders.placeholders;
    SlotResult result;
    const Parsed<CtlWindow> window = ctlWindow(snapshot.demand.ctl, snapshot.runDate);
    if (window.ok()) result.ctlWindow = *window.value;
    else result.ctlDefect = window.error->reason;
    try {
        result.m5Book = ob::buildReservationBook(rows, snapshot.demand.ctl, isoText(snapshot.runDate), settings);
    } catch (const invalid_argument&) {
        result.m5Book.reset();
    }

    result.bookings.resize(rows.size());
    map<LaneDate, vector<size_t>, LaneDateLess> validByLaneDate;
    for (size_t index = 0; index < rows.size(); ++index) {
        const ob::PlaceholderRecord& row = rows[index];
        const bool countReadable = row.no_of_loads >= 0 && row.no_of_loads <= ob::kMaxLoadsPerPlaceholder;
        BookingDisposition& disposition = result.bookings[index];
        disposition = BookingDisposition{index, false, "", countReadable ? row.no_of_loads : 0};
        if (const optional<ob::PlaceholderSkipReason> defect = bookingDefect(row, settings)) {
            disposition.reason = bookingSkipText(*defect);
            result.messages.push_back(Message{MessageCode::X_BOOKING_SKIPPED, laneIdOf(row.locfrno, row.loctono, row.ship_cond), nullopt,
                                              {bookingId(index)},
                                              {{"reason", disposition.reason}, {"departure", row.datfr_ta}, {"arrival", row.datto_ta}}});
            continue;
        }
        validByLaneDate[{laneIdOf(row.locfrno, row.loctono, row.ship_cond), *parseIsoDate(row.datfr_ta).value}].push_back(index);
    }

    LaneDateSet slotted;
    for (const auto& [laneDate, indices] : validByLaneDate) {
        if (indices.size() > 1) {
            vector<string> sourceRows;
            long long trucks = 0;
            for (const size_t index : indices) {
                sourceRows.push_back(bookingId(index));
                trucks += rows[index].no_of_loads;
                result.bookings[index].reason = bookingSkipText(ob::PlaceholderSkipReason::DuplicateLaneDate);
            }
            result.messages.push_back(Message{MessageCode::W_DUPLICATE_BOOKING, laneDate.first, laneDate.second, sourceRows,
                                              {{"rows", to_string(indices.size())}, {"skipped_trucks", to_string(trucks)}}});
            continue;
        }
        const size_t index = indices.front();
        const ob::PlaceholderRecord& row = rows[index];
        const bool defaulted = isBlank(row.zzna_equip_size);
        const string equipment = defaulted ? settings.defaultEquipment : row.zzna_equip_size;
        for (int64_t position = 0; position < row.no_of_loads; ++position) {
            const string slotId = contentId({"slot", laneDate.first, isoText(laneDate.second), to_string(position), row.datto_ta,
                                             row.zzna_equip_size, to_string(row.no_of_loads), row.ebeln});
            result.slots.push_back(Slot{slotId, laneDate.first, laneDate.second, position, equipment, defaulted, index});
        }
        result.bookings[index].authorized = true;
        slotted.insert(laneDate);
        if (result.ctlWindow && !result.ctlWindow->contains(laneDate.second)) {
            result.messages.push_back(Message{MessageCode::X_OUTSIDE_LEVEL_LOAD_WINDOW, laneDate.first, laneDate.second, {},
                                              {{"window", isoText(result.ctlWindow->firstShipDate) + ".." + isoText(result.ctlWindow->lastShipDate)}}});
        }
    }

    if (result.m5Book) {
        for (const ob::SkippedPlaceholder& skipped : result.m5Book->skipped) {
            const bool windowSkip = skipped.reason == ob::PlaceholderSkipReason::BeforeWindow ||
                                    skipped.reason == ob::PlaceholderSkipReason::AfterWindow;
            if (!windowSkip || !result.bookings[skipped.placeholderIndex].authorized) continue;
            const ob::PlaceholderRecord& row = rows[skipped.placeholderIndex];
            result.messages.push_back(Message{MessageCode::X_KNOWN_M5_DIFFERENCE, laneIdOf(row.locfrno, row.loctono, row.ship_cond),
                                              *parseIsoDate(row.datfr_ta).value, {bookingId(skipped.placeholderIndex)},
                                              {{"m5_reason", bookingSkipText(skipped.reason)}}});
        }
    }

    if (requiredOn) {
        for (const LaneDate& laneDate : *requiredOn) {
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
    sort(result.slots.begin(), result.slots.end(), [](const Slot& left, const Slot& right) {
        if (left.laneId != right.laneId) return left.laneId < right.laneId;
        if (left.date != right.date) return left.date < right.date;
        return left.position < right.position;
    });
    return Parsed<SlotResult>::success(std::move(result));
}

}  // namespace ob::m6
