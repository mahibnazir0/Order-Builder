#include "m6Board.hpp"

#include <map>
#include <set>
#include <sstream>

using namespace std;

namespace ob::m6 {

namespace {

const char* statusText(DateStatus status) {
    switch (status) {
        case DateStatus::Authorized: return "AUTHORIZED";
        case DateStatus::NotRequested: return "NOT_REQUESTED";
    }
    return "NOT_AUTHORIZED";
}

const char* t3Text(T3Status status) {
    switch (status) {
        case T3Status::Pending: return "PENDING";
        case T3Status::Accepted: return "ACCEPTED";
        case T3Status::Rejected: return "REJECTED";
    }
    return "PENDING";
}

int64_t unitLoadHundredths(const ExactQty& quantity, int64_t casesPerUnitLoad) {
    int64_t scale = 1;
    for (int step = 0; step < quantity.scale(); ++step) scale *= 10;
    const optional<int64_t> numerator = checkedMultiply(quantity.digits(), 100);
    const optional<int64_t> denominator = checkedMultiply(scale, casesPerUnitLoad);
    if (!numerator || !denominator || *denominator <= 0) return 0;
    return *numerator / *denominator + (*numerator % *denominator != 0 ? 1 : 0);
}

}  // namespace

const char* fullnessText(FullnessLabel label) {
    switch (label) {
        case FullnessLabel::Full: return "FULL";
        case FullnessLabel::NotFullNoGoodsLeft: return "not full - no goods left";
        case FullnessLabel::RuleLimited: return "not full - rule limited";
        case FullnessLabel::FitCheckIncomplete: return "not full - fit check incomplete";
    }
    return "not full - fit check incomplete";
}

string hundredthsText(int64_t hundredths) {
    const string sign = hundredths < 0 ? "-" : "";
    const int64_t magnitude = hundredths < 0 ? -hundredths : hundredths;
    string text = sign + to_string(magnitude / 100);
    const int64_t fraction = magnitude % 100;
    if (fraction != 0) text += "." + string(fraction < 10 ? "0" : "") + to_string(fraction % 10 == 0 ? fraction / 10 : fraction);
    return text;
}

Board buildBoard(const RunResult& run, const RunInputs& inputs, const AuthorizationResult& statuses, const SevenDayView& view,
                 const string& dateSource) {
    map<string, int64_t> casesPerUnitLoad;
    for (const PlanSource& source : inputs.sources) casesPerUnitLoad[source.sourceRowId] = source.model.casesPerUnitLoad;
    const auto unitLoadsOf = [&](const string& sourceRowId, const ExactQty& quantity) {
        const auto found = casesPerUnitLoad.find(sourceRowId);
        return found == casesPerUnitLoad.end() ? int64_t{0} : unitLoadHundredths(quantity, found->second);
    };

    Board board;
    board.header.runId = run.store.runId();
    board.header.runDate = view.runDate;
    board.header.dateSource = dateSource;
    board.header.requestedOutsideLevelLoadWindow = 0;
    for (const LaneDateStatus& status : statuses.statuses) board.header.requestedOutsideLevelLoadWindow += status.outsideLevelLoadWindow;
    board.header.authorizedSlots = inputs.slots.size();
    board.header.usedSlots = 0;
    board.header.heldUnitLoadHundredths = 0;
    board.header.notHeldUnitLoadHundredths = 0;
    for (const auto& [key, entry] : run.ledger.entries()) {
        board.header.heldUnitLoadHundredths += unitLoadsOf(key.sourceRowId, entry.heldTotal);
        board.header.notHeldUnitLoadHundredths += unitLoadsOf(key.sourceRowId, entry.unheld);
    }
    for (const DisplayedDate& displayed : view.dates) board.dates.push_back(displayed.date);
    board.authorizedOutsideWindow = view.authorizedOutsideWindow;

    set<string> lanes;
    for (const PlanSource& source : inputs.sources) {
        if (!source.laneId.empty()) lanes.insert(source.laneId);
    }
    for (const LaneDateStatus& status : statuses.statuses) lanes.insert(status.laneId);
    for (const PlannedSlot& slot : inputs.slots) lanes.insert(slot.slot.laneId);

    for (const string& lane : lanes) {
        for (const CalendarDate date : board.dates) {
            BoardRow row{lane, date, "NOT_AUTHORIZED", false, 0, 0, 0, "no truck invented", "-"};
            for (const LaneDateStatus& status : statuses.statuses) {
                if (status.laneId != lane || status.date != date) continue;
                row.status = statusText(status.status);
                row.outsideLevelLoadWindow = status.outsideLevelLoadWindow;
            }
            if (row.status == "AUTHORIZED") {
                for (const PlannedSlot& slot : inputs.slots) row.slots += slot.slot.laneId == lane && slot.slot.date == date;
            }
            for (const LaneDateOutcome& outcome : run.laneDates) {
                if (outcome.laneDate.first != lane || outcome.laneDate.second != date || row.status != "AUTHORIZED") continue;
                if (outcome.candidates.empty()) row.result = "no truck (nothing eligible)";
                for (size_t index = 0; index < outcome.candidates.size(); ++index) {
                    const CandidateRecord& record = *run.store.find(outcome.candidates[index]);
                    ++board.header.usedSlots;
                    for (const HandlingUnitRecord& unit : record.content().handlingUnits) {
                        for (const Constituent& part : unit.constituents) {
                            (part.serviceClass == ServiceClass::MustGo ? row.dueHeldHundredths : row.earlyHeldHundredths) +=
                                unitLoadsOf(part.sourceRowId, part.quantity);
                        }
                    }
                    row.result = fullnessText(outcome.fullness[index]);
                    row.t3 = t3Text(record.statuses().t3);
                }
            }
            if (row.slots > 0 && row.t3 == "-" && row.result == "no truck invented") row.result = "no truck (nothing eligible)";
            board.rows.push_back(row);
        }
    }
    return board;
}

string renderBoardText(const Board& board) {
    ostringstream text;
    text << "PROVISIONAL DISPATCH BOARD - display only, authorizes nothing\n"
         << "run " << board.header.runId << ", run date " << isoText(board.header.runDate) << " (" << weekdayName(board.header.runDate)
         << "), date source " << board.header.dateSource << "\n"
 << "requested dates outside the level-loading window (evidence only) " << board.header.requestedOutsideLevelLoadWindow
         << ", authorized slots " << board.header.authorizedSlots
         << ", used slots " << board.header.usedSlots << ", held " << hundredthsText(board.header.heldUnitLoadHundredths)
         << " UL, not held " << hundredthsText(board.header.notHeldUnitLoadHundredths) << " UL\n";
    for (const BoardRow& row : board.rows) {
 text << row.laneId << ' ' << isoText(row.date) << ' ' << row.status
             << (row.outsideLevelLoadWindow ? " (outside level-loading window)" : "") << " slots " << row.slots << " due "
             << hundredthsText(row.dueHeldHundredths) << " UL early " << hundredthsText(row.earlyHeldHundredths) << " UL | " << row.result
             << " | T3 " << row.t3 << "\n";
    }
    for (const CalendarDate date : board.authorizedOutsideWindow) text << "outside displayed window: " << isoText(date) << " authorized\n";
    return text.str();
}

}  // namespace ob::m6
