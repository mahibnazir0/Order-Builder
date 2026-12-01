#pragma once
// ============================================================================
// m6Board.hpp - MOD-90: the provisional seven-day dispatch board (OUT-01).
//
// Display only: it never authorizes a truck. Zero-slot days are shown. A requested date outside the
// level-loading window shows as authorized with that relation as evidence; a NOT_REQUESTED date is
// shown as such, never as authorized. The T3 status is the candidate's
// own field: PENDING in M6, and never shown as approved.
// ============================================================================

#include "m6Authorization.hpp"
#include "m6RunOrchestrator.hpp"
#include "m6SevenDayView.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace ob::m6 {

struct BoardHeader {
    std::string runId;
    CalendarDate runDate;
    std::string dateSource;
    std::size_t requestedOutsideLevelLoadWindow;  // evidence only
    std::size_t authorizedSlots;
    std::size_t usedSlots;
    std::int64_t heldUnitLoadHundredths;
    std::int64_t notHeldUnitLoadHundredths;
};

struct BoardRow {
    std::string laneId;
    CalendarDate date;
    std::string status;  // AUTHORIZED, NOT_REQUESTED, NOT_AUTHORIZED
    bool outsideLevelLoadWindow;  // evidence only
    std::size_t slots;
    std::int64_t dueHeldHundredths;
    std::int64_t earlyHeldHundredths;
    std::string result;  // FULL, not full - no goods left, ...
    std::string t3;      // PENDING, ACCEPTED, REJECTED, or "-" with no candidate
};

struct Board {
    BoardHeader header;
    std::vector<CalendarDate> dates;  // the seven displayed
    std::vector<BoardRow> rows;       // per lane, per displayed date
    std::vector<CalendarDate> authorizedOutsideWindow;
};

// `statuses` is the authorization result (legacy or explicit). Unit loads are derived per source
// from its unit-load size; the stored quantities stay native.
Board buildBoard(const RunResult& run, const RunInputs& inputs, const AuthorizationResult& statuses, const SevenDayView& view,
                 const std::string& dateSource);

std::string renderBoardText(const Board& board);

// "FULL", "not full - no goods left", ...: the board's wording for a fullness label.
const char* fullnessText(FullnessLabel label);

// Hundredths as a decimal string: 1900 -> "19", 250 -> "2.5".
std::string hundredthsText(std::int64_t hundredths);

}  // namespace ob::m6
