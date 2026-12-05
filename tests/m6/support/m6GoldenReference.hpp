#pragma once
// The frozen M5 reference (commit 29dce40) for UT-10-01 and UT-63-01. This header uses M5 types
// only, so the same text compiles at 29dce40, where it produced the golden files in
// tests/m6/data/golden29dce40, and at the tip, where the tests compare M6 against them.

#include "demand_types.hpp"
#include "placeholder_types.hpp"
#include "product_importer.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace m6Golden {

inline const char* const directory = "tests/m6/data/golden29dce40";

inline std::string fileText(const std::string& name) {
    std::ifstream file(std::string(directory) + "/" + name, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

// %.17g round-trips a double; NaN and infinity are spelled out because C libraries differ there.
inline std::string exactDouble(double value) {
    if (std::isnan(value)) return "nan";
    if (std::isinf(value)) return value > 0 ? "inf" : "-inf";
    char text[64];
    std::snprintf(text, sizeof text, "%.17g", value);
    return text;
}

inline std::string optionalDouble(const std::optional<double>& value) { return value ? exactDouble(*value) : "-"; }

// Every field the M5 readers produce, one record per line, in file order.
inline std::string dumpParsed(const ob::DemandFile& demand, const ob::ProductLoadResult& products,
                              const ob::PlaceholderLoadResult& placeholders) {
    std::ostringstream out;
    out << "request_id " << demand.request_id << "\n";
    for (const ob::STRRecord& row : demand.str) {
        out << "STR " << row.idpr << '|' << row.bnfpo << '|' << row.locfrno << '|' << row.loctono << '|' << row.matnr << '|'
            << row.datfr_ta << '|' << row.datto_ta << '|' << row.ship_cond << '|' << row.planner_trans << '|' << row.planner_snp << '|'
            << row.planner_trans_nmix << '|' << row.confirmed_date << '|' << row.avail_date << '|' << row.tprio << '|'
            << exactDouble(row.trans) << '|' << row.avail_qty << '|' << row.unitofmeas << '|' << row.ctl_date << '|' << row.bstrf << '|'
            << row.gr_proc_time << '|' << row.gi_proc_time << '|' << row.pl_deliv_time << "\n";
    }
    for (const ob::CTLRecord& row : demand.ctl) {
        out << "CTL " << row.zdate << '|' << row.zday << '|' << row.level_load_start << '|' << row.level_load_end << '|' << row.auto_o2 << "\n";
    }
    for (const ob::DNMRecord& row : demand.dnm) out << "DNM " << row.planner_snp << '|' << row.locfrno << "\n";
    out << "products rows_read " << products.rows_read << " duplicate_ids " << products.duplicate_ids << " without_unit_load "
        << products.rowsWithoutUnitLoad << " misaligned " << products.misalignedRows << "\n";
    for (const ob::ProductRecord& row : products.products) {
        out << "PRODUCT " << row.id << '|' << row.description << '|' << exactDouble(row.length_in) << '|' << exactDouble(row.width_in) << '|'
            << exactDouble(row.height_in) << '|' << row.strength << '|' << row.uom << '|' << exactDouble(row.weight_lb) << '|'
            << row.cases_layer << '|' << row.layers_unit_load << '|' << row.cases_unit_load << '|' << row.pallet_id << '|'
            << optionalDouble(row.palletWeightLb) << '|' << optionalDouble(row.palletHeightIn) << '|'
            << optionalDouble(row.palletFootprintLengthIn) << '|' << optionalDouble(row.palletFootprintWidthIn) << '|'
            << optionalDouble(row.layerLengthIn) << '|' << optionalDouble(row.layerWidthIn) << "\n";
    }
    out << "placeholders total_loads " << placeholders.total_loads << " duplicate_lanes " << placeholders.duplicateLaneEntries << "\n";
    for (const ob::PlaceholderRecord& row : placeholders.placeholders) {
        out << "PLACEHOLDER " << row.locfrno << '|' << row.loctono << '|' << row.ship_cond << '|' << row.datfr_ta << '|' << row.datto_ta << '|'
            << row.zzna_equip_size << '|' << row.no_of_loads << '|' << row.ebeln << "\n";
    }
    return out.str();
}

// One side of a comparison in the units both comparators read exactly: whole pounds and cubic
// inches, unit-load thousandths per class.
struct ComparatorCase {
    std::vector<long long> shippedByClass;
    long long loadedTrucks;
    long long weightLb;
    long long cubeCubicIn;
    std::vector<std::pair<std::string, std::string>> records;
    std::vector<std::vector<std::string>> membership;
};

// A fixed pseudo-random draw (64-bit LCG, Knuth's constants) from small value sets, so every step
// of the order is reached and ties at each step are common.
inline std::vector<ComparatorCase> comparatorCases(std::size_t count = 160) {
    std::uint64_t state = 20261205;
    const auto draw = [&state](std::uint64_t bound) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<std::size_t>((state >> 33) % bound);
    };
    const std::vector<std::vector<long long>> classes = {{0, 0}, {1000, 0}, {1000, 500}, {0, 500}, {2000, 0}, {1000, 500, 0}};
    const std::vector<long long> trucks = {0, 1, 2, 3, 4};
    const std::vector<long long> weights = {0, 100, 200, 300, 400, 600};
    const std::vector<long long> cubes = {0, 1000, 2000, 3000, 4000, 6000};
    const std::vector<std::vector<std::pair<std::string, std::string>>> records = {
        {}, {{"R1", "U1"}}, {{"R1", "U2"}}, {{"R2", "U1"}}, {{"R1", "U1"}, {"R2", "U1"}}};
    const std::vector<std::vector<std::vector<std::string>>> memberships = {{}, {{"U1"}}, {{"U1", "U2"}}, {{"U2"}}, {{"U1"}, {"U2"}}};
    std::vector<ComparatorCase> cases;
    for (std::size_t index = 0; index < count; ++index) {
        ComparatorCase next{classes[draw(classes.size())], trucks[draw(trucks.size())], weights[draw(weights.size())],
                            cubes[draw(cubes.size())], records[draw(records.size())], memberships[draw(memberships.size())]};
        cases.push_back(std::move(next));
    }
    return cases;
}

// Hex of the comparison bits better(cases[i], cases[j]) for every ordered pair, row by row, four
// bits a digit, the last digit padded with zeros.
template <class Better>
std::string comparisonBits(const std::vector<ComparatorCase>& cases, Better better) {
    std::string hex;
    unsigned nibble = 0;
    std::size_t bits = 0;
    for (const ComparatorCase& left : cases) {
        for (const ComparatorCase& right : cases) {
            nibble = (nibble << 1) | (better(left, right) ? 1u : 0u);
            if (++bits % 4 == 0) {
                hex += "0123456789abcdef"[nibble];
                nibble = 0;
            }
        }
    }
    if (bits % 4 != 0) hex += "0123456789abcdef"[nibble << (4 - bits % 4)];
    return hex;
}

}  // namespace m6Golden
