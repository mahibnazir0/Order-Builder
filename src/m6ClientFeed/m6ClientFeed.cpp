#include "m6ClientFeed.hpp"

#include <algorithm>
#include <set>

using namespace std;

namespace ob::m6 {

namespace {

vector<string> splitLines(string_view text) {
    if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    vector<string> lines;
    string current;
    for (const char character : text) {
        if (character == '\n') {
            if (!current.empty() && current.back() == '\r') current.pop_back();
            lines.push_back(std::move(current));
            current.clear();
        } else {
            current.push_back(character);
        }
    }
    if (!current.empty() && current.back() == '\r') current.pop_back();
    if (!current.empty()) lines.push_back(std::move(current));
    return lines;
}

// Comma-separated cells; a quoted cell may hold commas and doubled quotes.
vector<string> splitCells(const string& line) {
    vector<string> cells(1);
    bool quoted = false;
    for (size_t index = 0; index < line.size(); ++index) {
        const char character = line[index];
        if (quoted) {
            if (character == '"' && index + 1 < line.size() && line[index + 1] == '"') {
                cells.back().push_back('"');
                ++index;
            } else if (character == '"') {
                quoted = false;
            } else {
                cells.back().push_back(character);
            }
        } else if (character == '"') {
            quoted = true;
        } else if (character == ',') {
            cells.emplace_back();
        } else {
            cells.back().push_back(character);
        }
    }
    return cells;
}

const FeedColumn* columnNamed(const FeedSchema& schema, const string& name) {
    for (const FeedColumn& column : schema.columns) {
        if (column.name == name) return &column;
    }
    return nullptr;
}

}  // namespace

const vector<FeedSchema>& knownFeedSchemas() {
    static const vector<FeedSchema> schemas = {
        {"FEED-0.1-PROPOSED",
         {{"ID", FeedColumnKind::Text},
          {"OrderID", FeedColumnKind::Text},
          {"PalletID", FeedColumnKind::Text},
          {"ProductID", FeedColumnKind::Text},
          {"WMSID", FeedColumnKind::Text},
          {"OrigOrderItemID", FeedColumnKind::Text},
          {"Status", FeedColumnKind::Text},
          {"Qty", FeedColumnKind::ExactDecimal},
          {"VLBType", FeedColumnKind::Text, true},
          {"Importance", FeedColumnKind::Integer},
          {"APALImportance", FeedColumnKind::Text, true},
          {"AvailableBy", FeedColumnKind::Text}},
         false},
    };
    return schemas;
}

Parsed<FeedParse> parseClientFeed(string_view text, const string& declaredVersion, const vector<FeedSchema>& schemas) {
    const auto refuse = [](const string& field, const string& value, const string& reason) {
        return Parsed<FeedParse>::failure(field, value, "E_INPUT_SCHEMA: " + reason);
    };
    const auto schemaFound = find_if(schemas.begin(), schemas.end(), [&](const FeedSchema& schema) { return schema.version == declaredVersion; });
    if (schemaFound == schemas.end()) return refuse("schema_version", declaredVersion, "unknown schema version");
    const FeedSchema& schema = *schemaFound;

    const vector<string> lines = splitLines(text);
    if (lines.empty()) return refuse("header", "", "no header row");
    const vector<string> header = splitCells(lines[0]);
    set<string> seen;
    for (const string& name : header) {
        if (!seen.insert(name).second) return refuse("header", name, "column listed twice");
        if (columnNamed(schema, name) == nullptr && !schema.extraColumnsIgnorable) return refuse("header", name, "unknown column");
    }
    for (const FeedColumn& column : schema.columns) {
        if (seen.count(column.name) == 0) return refuse("header", column.name, "missing column");
    }

    FeedParse parse;
    for (size_t lineIndex = 1; lineIndex < lines.size(); ++lineIndex) {
        if (lines[lineIndex].empty()) continue;
        const vector<string> cells = splitCells(lines[lineIndex]);
        FeedRow row{lineIndex, {}, nullopt};
        if (cells.size() != header.size()) {
            parse.quarantinedLines.push_back(lineIndex);
            parse.messages.push_back(Message{MessageCode::E_INPUT_SCHEMA, "", nullopt, {"line-" + to_string(lineIndex)},
                                             {{"reason", "cell count differs from the header"}}});
            continue;
        }
        bool valid = true;
        for (size_t index = 0; index < header.size(); ++index) {
            const FeedColumn* column = columnNamed(schema, header[index]);
            if (column == nullptr) continue;
            optional<string> cell;
            if (!cells[index].empty()) cell = cells[index];
            if (cell && column->kind == FeedColumnKind::ExactDecimal) {
                const Parsed<ExactQty> quantity = ExactQty::parse(*cell);
                if (!quantity.ok()) valid = false;
                else row.quantity = *quantity.value;
            }
            row.cells[column->name] = cell;
        }
        if (!valid) {
            parse.quarantinedLines.push_back(lineIndex);
            parse.messages.push_back(Message{MessageCode::E_INPUT_SCHEMA, "", nullopt, {"line-" + to_string(lineIndex)},
                                             {{"reason", "Qty is not a plain decimal"}}});
            continue;
        }
        parse.rows.push_back(std::move(row));
    }

    // Two rows with one ID: identical rows are duplicates, differing rows conflict. Neither is kept.
    map<string, vector<size_t>> byId;
    for (size_t index = 0; index < parse.rows.size(); ++index) {
        const optional<string>& id = parse.rows[index].cells["ID"];
        byId[id.value_or("")].push_back(index);
    }
    set<size_t> dropped;
    for (const auto& [id, indices] : byId) {
        if (indices.size() < 2) continue;
        bool identical = true;
        for (const size_t index : indices) identical = identical && parse.rows[index].cells == parse.rows[indices.front()].cells;
        vector<string> lineIds;
        for (const size_t index : indices) {
            lineIds.push_back("line-" + to_string(parse.rows[index].line));
            dropped.insert(index);
        }
        parse.messages.push_back(Message{identical ? MessageCode::E_INPUT_DUPLICATE_ROW : MessageCode::E_INPUT_CONFLICT, "", nullopt, lineIds,
                                         {{"id", id}}});
    }
    vector<FeedRow> kept;
    for (size_t index = 0; index < parse.rows.size(); ++index) {
        if (dropped.count(index) > 0) parse.quarantinedLines.push_back(parse.rows[index].line);
        else kept.push_back(std::move(parse.rows[index]));
    }
    parse.rows = std::move(kept);
    sort(parse.quarantinedLines.begin(), parse.quarantinedLines.end());
    return Parsed<FeedParse>::success(std::move(parse));
}

const vector<string>& defaultEligibleStatuses() {
    static const vector<string> statuses = {"0", ""};
    return statuses;
}

StatusScreen screenByStatus(vector<FeedRow> rows, const vector<string>& eligibleStatuses) {
    const set<string> eligible(eligibleStatuses.begin(), eligibleStatuses.end());
    StatusScreen screen;
    for (FeedRow& row : rows) {
        const auto status = row.cells.find("Status");
        const string value = status == row.cells.end() || !status->second ? string() : *status->second;
        if (eligible.count(value) > 0) {
            screen.eligible.push_back(std::move(row));
            continue;
        }
        const auto id = row.cells.find("ID");
        const string rowId = id == row.cells.end() || !id->second ? string() : *id->second;
        screen.excluded.push_back(StatusExclusion{row.line, rowId, value, statusNotEligibleReason});
        screen.messages.push_back(Message{MessageCode::X_STATUS_NOT_ELIGIBLE, "", nullopt, {"line-" + to_string(row.line)},
                                          {{"id", rowId}, {"status", value}, {"ledger_reason", statusNotEligibleReason}}});
    }
    return screen;
}

Parsed<string> decisionValue(const FeedRow& row, const string& column, const FeedSchema& schema) {
    const FeedColumn* spec = columnNamed(schema, column);
    if (spec == nullptr) return Parsed<string>::failure("column", column, "not in the schema");
    if (spec->pendingVerification) return Parsed<string>::failure("column", column, "name pending verification: text only");
    const auto found = row.cells.find(column);
    if (found == row.cells.end() || !found->second) return Parsed<string>::failure("column", column, "blank");
    return Parsed<string>::success(*found->second);
}

optional<UnitError> convertFeedQuantity(const FeedRow& row) {
    return UnitError{"Qty", row.quantity ? row.quantity->canonicalText() : "", "BLOCKED (A1): the unit of Qty is not approved"};
}

optional<UnitError> availabilityCutoff(const FeedRow& row) {
    const auto found = row.cells.find("AvailableBy");
    return UnitError{"AvailableBy", found != row.cells.end() && found->second ? *found->second : "",
                     "BLOCKED (A1): time zone and cut-off rule not approved"};
}

Parsed<vector<size_t>> rankByImportance(const vector<FeedRow>& rows) {
    vector<pair<long long, size_t>> keys;
    for (size_t index = 0; index < rows.size(); ++index) {
        const auto found = rows[index].cells.find("Importance");
        if (found == rows[index].cells.end() || !found->second) {
            return Parsed<vector<size_t>>::failure("Importance", "", "BLOCKED (A1): blank Importance behaviour not approved");
        }
        const Parsed<ExactQty> value = ExactQty::parse(*found->second);
        if (!value.ok() || value.value->scale() != 0 || value.value->isNegative()) {
            return Parsed<vector<size_t>>::failure("Importance", *found->second, "not a whole number of days");
        }
        keys.emplace_back(value.value->digits(), rows[index].line);
    }
    vector<size_t> order(rows.size());
    for (size_t index = 0; index < order.size(); ++index) order[index] = index;
    stable_sort(order.begin(), order.end(), [&](size_t left, size_t right) { return keys[left] < keys[right]; });
    return Parsed<vector<size_t>>::success(std::move(order));
}

}  // namespace ob::m6
