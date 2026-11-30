#include "m6Joins.hpp"

#include <algorithm>
#include <map>
#include <set>

using namespace std;

namespace ob::m6 {

LegacyJoin joinLegacy(const LegacySnapshot& snapshot, const LegacyConfig& config) {
    const vector<ob::STRRecord>& lines = snapshot.demand.str;
    const ob::ProductIndex index = ob::Joiner::build_index(snapshot.products.products);
    const ob::JoinResult join = ob::Joiner::join(lines, index, config.palletPreference);
    const ob::ValidationReport report = ob::Validator::validate(join, {}, config.validation);

    map<size_t, vector<Message>> reasons;
    const auto quarantine = [&](size_t line, MessageCode code, map<string, string> evidence) {
        reasons[line].push_back(Message{code, "", nullopt, {sourceRowIdOf(lines[line], line)}, std::move(evidence)});
    };

    map<string, vector<size_t>> linesById;
    for (size_t line = 0; line < lines.size(); ++line) linesById[sourceRowIdOf(lines[line], line)].push_back(line);
    for (const auto& [id, sharing] : linesById) {
        if (sharing.size() < 2) continue;
        for (const size_t line : sharing) quarantine(line, MessageCode::E_INPUT_DUPLICATE_ROW, {{"rows_sharing_id", to_string(sharing.size())}});
    }

    const set<string> supported(config.validation.allowed_uom.begin(), config.validation.allowed_uom.end());
    for (size_t line = 0; line < lines.size(); ++line) {
        const ob::STRRecord& row = lines[line];
        if (supported.count(row.unitofmeas) == 0) {
            quarantine(line, MessageCode::E_UOM_UNSUPPORTED, {{"uom", row.unitofmeas}});
        }
        const auto variants = index.find(row.matnr);
        if (variants == index.end()) {
            quarantine(line, MessageCode::E_JOIN_MISSING, {{"matnr", row.matnr}});
            continue;
        }
        set<string> palletTypes;
        for (const ob::ProductRecord& variant : variants->second) {
            if (!palletTypes.insert(variant.pallet_id).second) {
                quarantine(line, MessageCode::E_JOIN_AMBIGUOUS, {{"matnr", row.matnr}, {"pallet_id", variant.pallet_id}});
                break;
            }
        }
    }

    // M5's own exclusions, kept as M5 decides them; the unit rule is reported above in M6's terms.
    for (const ob::ValidationIssue& issue : report.issues) {
        if (issue.line_index < 0 || static_cast<size_t>(issue.line_index) >= lines.size() || !ob::Validator::excludesLine(issue)) continue;
        quarantine(static_cast<size_t>(issue.line_index), MessageCode::X_LEGACY_ROW_EXCLUDED, {{"m5_rule", issue.rule}});
    }

    LegacyJoin result;
    for (size_t line = 0; line < lines.size(); ++line) {
        const auto found = reasons.find(line);
        if (found != reasons.end()) {
            result.quarantined.push_back(line);
            for (Message& message : found->second) result.exceptions.push_back(std::move(message));
            continue;
        }
        const ob::STRRecord& row = lines[line];
        result.rows.push_back(JoinedRow{line, sourceRowIdOf(row, line), laneIdOf(row.locfrno, row.loctono, row.ship_cond),
                                        index.at(row.matnr)});
    }
    return result;
}

}  // namespace ob::m6
