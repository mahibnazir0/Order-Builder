#pragma once
// ============================================================================
// m6ClientFeed.hpp - MOD-11: the versioned schema of the new 12-column file (IN-01..05).
//
// Mechanics only: columns are matched by exact name against a known schema version, an unknown
// or missing column or version refuses the file (E_INPUT_SCHEMA), Qty is kept as an exact decimal,
// blank and "0" stay different, and IDs and WMSIDs stay text. No column meaning is assumed: a
// column pending verification is never a decision input, Qty has no approved unit, and
// AvailableBy has no approved time zone, so those steps return BLOCKED. Importance is ranked with
// 0 first (Tom, 26 Nov: read it as days of supply).
//
// Status (decided 5 Dec 2026, m6.eligibleStatuses): a row is eligible when its Status is one of the
// eligible values, by default "0" and blank. Any other value is not planned: the row is kept out of
// the planning rows with the ledger reason STATUS_NOT_ELIGIBLE and reported (X_STATUS_NOT_ELIGIBLE).
// The legacy STR feed carries no Status, so this applies to the client feed only.
// ============================================================================

#include "m6Diagnostics.hpp"
#include "m6Units.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ob::m6 {

enum class FeedColumnKind { Text, ExactDecimal, Integer };

struct FeedColumn {
    std::string name;
    FeedColumnKind kind;
    bool pendingVerification = false;
};

struct FeedSchema {
    std::string version;
    std::vector<FeedColumn> columns;
    bool extraColumnsIgnorable = false;
};

// FEED-0.1-PROPOSED: the 12 columns as written in the preview.
const std::vector<FeedSchema>& knownFeedSchemas();

struct FeedRow {
    std::size_t line;  // 1-based data line
    std::map<std::string, std::optional<std::string>> cells;  // empty optional: blank cell
    std::optional<ExactQty> quantity;
};

struct FeedParse {
    std::vector<FeedRow> rows;  // rows kept, in file order
    std::vector<std::size_t> quarantinedLines;
    std::vector<Message> messages;
};

// Refused, with E_INPUT_SCHEMA in the reason, for an unknown version, a missing column or an
// unknown one the version does not mark ignorable. A UTF-8 byte-order mark and CRLF line endings
// are accepted.
Parsed<FeedParse> parseClientFeed(std::string_view text, const std::string& declaredVersion,
                                  const std::vector<FeedSchema>& schemas = knownFeedSchemas());

// A cell usable for a decision. Refused for a column pending verification.
Parsed<std::string> decisionValue(const FeedRow& row, const std::string& column, const FeedSchema& schema);

// BLOCKED (A1) until the unit of Qty and the AvailableBy time zone and cut-off are approved.
std::optional<UnitError> convertFeedQuantity(const FeedRow& row);
std::optional<UnitError> availabilityCutoff(const FeedRow& row);

// The Status values a row may carry and still be planned when m6.eligibleStatuses is not set: "0"
// and blank (written ""). Values are compared as exact text: " 0" and "00" are not "0".
const std::vector<std::string>& defaultEligibleStatuses();

// The ledger reason of a row kept out of planning by its Status.
inline constexpr const char* statusNotEligibleReason = "STATUS_NOT_ELIGIBLE";

struct StatusExclusion {
    std::size_t line;    // 1-based data line
    std::string id;      // the row's ID, blank when it has none
    std::string status;  // as given; "" for a blank cell
    std::string reason;  // STATUS_NOT_ELIGIBLE
};

struct StatusScreen {
    std::vector<FeedRow> eligible;          // in file order
    std::vector<StatusExclusion> excluded;  // in file order
    std::vector<Message> messages;          // one X_STATUS_NOT_ELIGIBLE per excluded row
};

// Splits parsed rows by Status. A blank Status is eligible only when "" is listed.
StatusScreen screenByStatus(std::vector<FeedRow> rows, const std::vector<std::string>& eligibleStatuses = defaultEligibleStatuses());

// Row indices ordered by Importance, 0 first, ties by file line. Refused when an Importance is
// blank or not a whole number: blank-value behaviour is not approved (UT-11-13).
Parsed<std::vector<std::size_t>> rankByImportance(const std::vector<FeedRow>& rows);

}  // namespace ob::m6
