#pragma once
// Synthetic legacy input files (demand, product master, bookings) for the M6 adapter tests.
// Every value here is made up for the tests; none is customer data.

#include "../../runTempFolder.hpp"
#include "doctest.h"
#include "m6Snapshot.hpp"
#include "m6Units.hpp"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace m6LegacyDay {

using ob::m6::LegacyConfig;
using ob::m6::LegacyInputPaths;
using ob::m6::LegacySnapshot;
using ob::m6::Parsed;

inline const std::string requestId = "#STR_PA4400_20261125154458#";  // run date Wednesday 2026-11-25
inline const std::string productHeader = "ID,Description,Length,Width,Height,Strength,UoM,Weight,Cases_Layer,Layers_Unit_Load,Cases_Unit_Load,Pallet_ID";
inline const std::string weekdayCtl = R"({"ZDATE":"","ZDAY":"WEDNESDAY","LEVEL_LOAD_START":2,"LEVEL_LOAD_END":6,"AUTO_O2":2})";

// The day before an ISO date: the fixtures' default AVAIL_DATE, so a line due on a departure
// can take it under either availability offset (0 or the default 1).
inline std::string dayBefore(const std::string& date) {
    return ob::m6::isoText(ob::m6::addDays(*ob::m6::parseIsoDate(date).value, -1));
}

inline std::string strRow(const std::string& idpr, const std::string& matnr, const std::string& date, const std::string& trans, const std::string& uom = "CS",
              const std::string& origin = "2027", const std::string& destination = "2528", const std::string& planner = "S1",
              const std::string& available = "") {
    const std::string availDate = available.empty() ? dayBefore(date) : available;
    return R"({"IDPR":")" + idpr + R"(","BNFPO":10,"LOCFRNO":")" + origin + R"(","LOCTONO":")" + destination + R"(","MATNR":")" +
           matnr + R"(","DATFR_TA":")" + date + R"(","DATTO_TA":")" + date + R"(","SHIP_COND":"TL","PLANNER_SNP":")" + planner + R"(","CONFIRMED_DATE":")" +
           date + R"(","AVAIL_DATE":")" + availDate + R"(","TPRIO":1,"TRANS":)" + trans + R"(,"AVAIL_QTY":0,"UNITOFMEAS":")" + uom +
           R"(","CTL_DATE":")" + date + R"("})";
}

inline std::string booking(const std::string& date, const std::string& loads, const std::string& origin = "2027", const std::string& destination = "2528") {
    return R"({"LOCFRNO":")" + origin + R"(","LOCTONO":")" + destination + R"(","SHIP_COND":"TL","DATFR_TA":")" + date +
           R"(","DATTO_TA":")" + date + R"(","ZZNA_EQUIP_SIZE":"53F","NO_OF_LOADS":)" + loads + R"(,"EBELN":""})";
}

// A booking row with every field given: departure, arrival, count, ship condition, equipment.
inline std::string bookingRow(const std::string& departure, const std::string& arrival, const std::string& loads,
                              const std::string& condition = "TL", const std::string& equipment = "53F",
                              const std::string& extraField = "") {
    return R"({"LOCFRNO":"2027","LOCTONO":"2528","SHIP_COND":")" + condition + R"(","DATFR_TA":")" + departure +
           R"(","DATTO_TA":")" + arrival + R"(","ZZNA_EQUIP_SIZE":")" + equipment + R"(","NO_OF_LOADS":)" + loads +
           R"(,"EBELN":"")" + extraField + "}";
}

inline std::string doNotMixRow(const std::string& planner, const std::string& origin = "2027") {
    return R"({"PLANNER_SNP":")" + planner + R"(","LOCFRNO":")" + origin + R"("})";
}

inline std::string joined(const std::vector<std::string>& parts) {
    std::string text;
    for (std::size_t index = 0; index < parts.size(); ++index) text += (index ? "," : "") + parts[index];
    return text;
}

struct Day {
    std::vector<std::string> demandRows = {strRow("R1", "UFX-PROD", "2026-11-27", "250")};
    std::vector<std::string> ctlRows = {weekdayCtl};
    std::vector<std::string> bookings = {booking("2026-11-27", "1")};
    std::vector<std::string> productRows = {"UFX-PROD,Synthetic,40,48,50,5,CS,2,10,10,100,TLD"};
    std::vector<std::string> doNotMixRows;
    std::string request = requestId;
};

inline LegacyInputPaths write(const std::string& name, const Day& day) {
    const std::filesystem::path folder = testTemp::runTempFolder() / ("m6_" + name);
    std::filesystem::create_directories(folder);
    LegacyInputPaths paths{(folder / "demand.json").string(), (folder / "products.csv").string(), (folder / "placeholder.json").string()};
    std::ofstream(paths.demand) << R"({"REQUEST_ID":")" << day.request << R"(","STR":[)" << joined(day.demandRows) << R"(],"CTL":[)"
                           << joined(day.ctlRows) << R"(],"DNM":[)" << joined(day.doNotMixRows) << "]}";
    std::ofstream products(paths.product);
    products << productHeader << "\n";
    for (const std::string& row : day.productRows) products << row << "\n";
    std::ofstream(paths.placeholder) << R"({"PHOLDER":[)" << joined(day.bookings) << "]}";
    return paths;
}

inline LegacySnapshot freeze(const std::string& name, const Day& day, const LegacyConfig& config = {}) {
    const Parsed<LegacySnapshot> snapshot = freezeLegacy(write(name, day), config);
    REQUIRE_MESSAGE(snapshot.ok(), (snapshot.error ? snapshot.error->reason : ""));
    return *snapshot.value;
}

}  // namespace m6LegacyDay
