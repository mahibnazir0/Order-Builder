// MOD-11 m6ClientFeed: schema mechanics and safe refusals on UFX-FEED (synthetic).
#include "doctest.h"
#include "m6ClientFeed.hpp"

#include <string>
#include <vector>

using namespace std;
using namespace ob::m6;

namespace {

const string version = "FEED-0.1-PROPOSED";
const string header = "ID,OrderID,PalletID,ProductID,WMSID,OrigOrderItemID,Status,Qty,VLBType,Importance,APALImportance,AvailableBy";

// UFX-FEED (synthetic): the 12 preview column names; every value made up for the tests.
string feedRow(const string& id, const string& qty = "2016", const string& importance = "2", const string& origItem = "") {
    return id + ",ORD-" + id + ",PTL,105500001,261123120350-2467-2323-TL-158-1-1," + origItem + ",0," + qty + ",,"
           + importance + ",,2026-11-24T12:00";
}

string statusRow(const string& id, const string& status, const string& importance = "2") {
    return id + ",ORD-" + id + ",PTL,105500001,WMS-" + id + ",," + status + ",10,," + importance + ",,2026-11-24T12:00";
}

string feed(const vector<string>& rows, const string& head = header, const string& lineEnd = "\n") {
    string text = head + lineEnd;
    for (const string& row : rows) text += row + lineEnd;
    return text;
}

FeedParse parsed(const string& text) {
    const Parsed<FeedParse> result = parseClientFeed(text, version);
    REQUIRE_MESSAGE(result.ok(), (result.error ? result.error->reason : ""));
    return *result.value;
}

}  // namespace

TEST_SUITE("m6") {

TEST_CASE("UT-11-01: headers exactly as the schema parse") {
    const FeedParse result = parsed(feed({feedRow("1"), feedRow("2", "36")}));
    CHECK(result.rows.size() == 2);
    CHECK(result.messages.empty());
}

TEST_CASE("UT-11-02: an unknown column refuses the file unless the version marks it ignorable") {
    const Parsed<FeedParse> refused = parseClientFeed(feed({feedRow("1") + ",x"}, header + ",Extra"), version);
    REQUIRE_FALSE(refused.ok());
    CHECK(refused.error->reason.find("E_INPUT_SCHEMA") == 0);
    vector<FeedSchema> schemas = knownFeedSchemas();
    schemas[0].extraColumnsIgnorable = true;
    CHECK(parseClientFeed(feed({feedRow("1") + ",x"}, header + ",Extra"), version, schemas).ok());
}

TEST_CASE("UT-11-03: a missing Qty column refuses the file") {
    string withoutQty = header;
    withoutQty.replace(withoutQty.find(",Qty"), 4, "");
    const Parsed<FeedParse> refused = parseClientFeed(withoutQty + "\n", version);
    REQUIRE_FALSE(refused.ok());
    CHECK(refused.error->text == "Qty");
}

TEST_CASE("UT-11-04: columns pending verification are text only, never a decision input") {
    const FeedParse result = parsed(feed({feedRow("1")}));
    CHECK_FALSE(decisionValue(result.rows[0], "VLBType", knownFeedSchemas()[0]).ok());
    CHECK_FALSE(decisionValue(result.rows[0], "APALImportance", knownFeedSchemas()[0]).ok());
    CHECK(*decisionValue(result.rows[0], "Importance", knownFeedSchemas()[0]).value == "2");
}

TEST_CASE("UT-11-05: columns in another order give the same rows") {
    const string reordered = "Qty,ID,OrderID,PalletID,ProductID,WMSID,OrigOrderItemID,Status,VLBType,Importance,APALImportance,AvailableBy";
    const string row = "2016,1,ORD-1,PTL,105500001,261123120350-2467-2323-TL-158-1-1,,0,,2,,2026-11-24T12:00";
    const FeedParse moved = parsed(reordered + "\n" + row + "\n");
    const FeedParse original = parsed(feed({feedRow("1")}));
    CHECK(moved.rows[0].cells == original.rows[0].cells);
}

TEST_CASE("UT-11-06: an unknown schema version refuses the file") {
    CHECK_FALSE(parseClientFeed(feed({feedRow("1")}), "FEED-9.9").ok());
}

TEST_CASE("UT-11-07: Qty is kept as an exact decimal with no conversion") {
    const FeedParse result = parsed(feed({feedRow("1", "2016"), feedRow("2", "36")}));
    CHECK(result.rows[0].quantity->canonicalText() == "2016");
    CHECK(result.rows[1].quantity->canonicalText() == "36");
}

TEST_CASE("UT-11-08: converting Qty is BLOCKED while its unit is not approved") {
    const optional<UnitError> blocked = convertFeedQuantity(parsed(feed({feedRow("1")})).rows[0]);
    REQUIRE(blocked);
    CHECK(blocked->reason.find("BLOCKED (A1)") == 0);
}

TEST_CASE("UT-11-09: Qty meaning" * doctest::skip() * doctest::description("SKIP: blocked by A1 - Qty unit not approved")) { FAIL("blocked by A1"); }

TEST_CASE("UT-11-10: AvailableBy is kept as text and no cut-off is decided") {
    const FeedRow row = parsed(feed({feedRow("1")})).rows[0];
    CHECK(*row.cells.at("AvailableBy") == "2026-11-24T12:00");
    CHECK(availabilityCutoff(row)->reason.find("BLOCKED (A1)") == 0);
}

TEST_CASE("UT-11-11: availability at the departure time" * doctest::skip() *
          doctest::description("SKIP: real feed - AvailableBy time zone and cut-off need the real file (A1); legacy pinned in testM6Cli")) {
    FAIL("real feed - AvailableBy time zone and cut-off need the real file");
}

TEST_CASE("UT-11-12: Importance 0 ranks before 2, and 2 before 11") {
    const FeedParse result = parsed(feed({feedRow("1", "10", "11"), feedRow("2", "10", "0"), feedRow("3", "10", "2")}));
    const vector<size_t> order = *rankByImportance(result.rows).value;
    CHECK(order == vector<size_t>{1, 2, 0});
    CHECK_FALSE(rankByImportance(parsed(feed({feedRow("1", "10", "")})).rows).ok());
    CHECK_FALSE(rankByImportance(parsed(feed({feedRow("1", "10", "2.5")})).rows).ok());
    CHECK_FALSE(rankByImportance(parsed(feed({feedRow("1", "10", "-1")})).rows).ok());
}

TEST_CASE("UT-11-13: Status \"0\" and blank are eligible by default; any other Status is not planned, reason STATUS_NOT_ELIGIBLE") {
    CHECK(defaultEligibleStatuses() == vector<string>{"0", ""});
    const FeedParse result = parsed(feed({statusRow("1", "0", "11"), statusRow("2", ""), statusRow("3", "7", "0"), statusRow("4", "00"),
                                          statusRow("5", "0", "0")}));
    REQUIRE(result.rows.size() == 5);
    const StatusScreen screen = screenByStatus(result.rows);
    REQUIRE(screen.eligible.size() == 3);
    CHECK(*screen.eligible[0].cells.at("ID") == "1");
    CHECK(*screen.eligible[1].cells.at("ID") == "2");
    CHECK(*screen.eligible[2].cells.at("ID") == "5");
    REQUIRE(screen.excluded.size() == 2);
    CHECK(screen.excluded[0].id == "3");
    CHECK(screen.excluded[0].status == "7");
    CHECK(screen.excluded[0].line == 3);
    CHECK(screen.excluded[1].status == "00");
    for (const StatusExclusion& exclusion : screen.excluded) CHECK(exclusion.reason == "STATUS_NOT_ELIGIBLE");
    REQUIRE(screen.messages.size() == 2);
    CHECK(screen.messages[0].code == MessageCode::X_STATUS_NOT_ELIGIBLE);
    CHECK(screen.messages[0].sourceRows == vector<string>{"line-3"});
    CHECK(screen.messages[0].evidence.at("ledger_reason") == "STATUS_NOT_ELIGIBLE");
    CHECK(screen.messages[0].evidence.at("status") == "7");
    // Importance ranks only what is eligible; the excluded Importance 0 row does not rank first.
    CHECK(*rankByImportance(screen.eligible).value == vector<size_t>{2, 1, 0});
}

TEST_CASE("UT-11-13: m6.eligibleStatuses replaces the default list") {
    const FeedParse result = parsed(feed({statusRow("1", "0"), statusRow("2", ""), statusRow("3", "7")}));
    const StatusScreen zeroOnly = screenByStatus(result.rows, {"0"});
    CHECK(zeroOnly.eligible.size() == 1);
    CHECK(zeroOnly.excluded.size() == 2);
    CHECK(zeroOnly.excluded[0].status.empty());
    const StatusScreen withSeven = screenByStatus(result.rows, {"0", "", "7"});
    CHECK(withSeven.eligible.size() == 3);
    CHECK(withSeven.excluded.empty());
    CHECK(withSeven.messages.empty());
}

TEST_CASE("UT-11-14: two identical rows with one ID are E_INPUT_DUPLICATE_ROW, both listed, neither kept") {
    const FeedParse result = parsed(feed({feedRow("7"), feedRow("7"), feedRow("8")}));
    CHECK(result.rows.size() == 1);
    REQUIRE(result.messages.size() == 1);
    CHECK(result.messages[0].code == MessageCode::E_INPUT_DUPLICATE_ROW);
    CHECK(result.messages[0].sourceRows == vector<string>{"line-1", "line-2"});
}

TEST_CASE("UT-11-15: two rows with one ID and different Qty are E_INPUT_CONFLICT, neither merged") {
    const FeedParse result = parsed(feed({feedRow("7", "10"), feedRow("7", "12")}));
    CHECK(result.rows.empty());
    CHECK(result.messages[0].code == MessageCode::E_INPUT_CONFLICT);
    CHECK(result.quarantinedLines == vector<size_t>{1, 2});
}

TEST_CASE("UT-11-16: a blank OrigOrderItemID and \"0\" stay different") {
    const FeedParse result = parsed(feed({feedRow("1", "10", "2", ""), feedRow("2", "10", "2", "0")}));
    CHECK_FALSE(result.rows[0].cells.at("OrigOrderItemID"));
    CHECK(*result.rows[1].cells.at("OrigOrderItemID") == "0");
}

TEST_CASE("UT-11-17: WMSID is kept as text") {
    CHECK(*parsed(feed({feedRow("1")})).rows[0].cells.at("WMSID") == "261123120350-2467-2323-TL-158-1-1");
}

TEST_CASE("UT-11-18: a byte-order mark and CRLF line endings give the same rows") {
    const FeedParse plain = parsed(feed({feedRow("1"), feedRow("2")}));
    const FeedParse windows = parsed("\xEF\xBB\xBF" + feed({feedRow("1"), feedRow("2")}, header, "\r\n"));
    REQUIRE(windows.rows.size() == plain.rows.size());
    for (size_t index = 0; index < plain.rows.size(); ++index) CHECK(windows.rows[index].cells == plain.rows[index].cells);
}

TEST_CASE("UT-11-19: the real file" * doctest::skip() * doctest::description("SKIP: real feed - raw file and data dictionary not received (A1)")) {
    FAIL("real feed - raw file and data dictionary not received");
}

TEST_CASE("UT-11-20: the parser keeps a nonzero Status as given; only the Status screen excludes the row") {
    string status7 = feedRow("2", "10", "2");
    status7.replace(status7.find(",0,10,"), 6, ",7,10,");
    const FeedParse zero = parsed(feed({feedRow("1", "10", "11"), feedRow("2", "10", "2")}));
    const FeedParse seven = parsed(feed({feedRow("1", "10", "11"), status7}));
    REQUIRE(seven.rows.size() == 2);
    CHECK(*seven.rows[1].cells.at("Status") == "7");
    CHECK(*zero.rows[1].cells.at("Status") == "0");
    CHECK(seven.quarantinedLines.empty());
    CHECK(*rankByImportance(seven.rows).value == *rankByImportance(zero.rows).value);
    CHECK(screenByStatus(zero.rows).excluded.empty());
    const StatusScreen screened = screenByStatus(seven.rows);
    REQUIRE(screened.excluded.size() == 1);
    CHECK(screened.excluded[0].id == "2");
}

TEST_CASE("m6ClientFeed: a malformed Qty or short row is quarantined, not guessed") {
    const FeedParse result = parsed(feed({feedRow("1", "1e3"), "1,2,3", feedRow("3", "12,5")}));
    CHECK(result.rows.empty());
    CHECK(result.quarantinedLines.size() == 3);
    for (const Message& message : result.messages) CHECK(message.code == MessageCode::E_INPUT_SCHEMA);
}

}  // TEST_SUITE
