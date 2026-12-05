cmake_minimum_required(VERSION 3.16)

# Compile the M6 build identity into the executable, even when the source is unchanged.
if(DEFINED OB_M6_IDENTITY_HEADER)
  set(commit "unknown")
  set(clean false)
  if(OB_M6_GIT_EXECUTABLE)
    # MSBuild can drop empty environment values from an inherited Git config array.
    # Build identity only needs the repository's own Git configuration.
    unset(ENV{GIT_CONFIG_COUNT})
    execute_process(COMMAND "${OB_M6_GIT_EXECUTABLE}" -C "${SOURCE_DIR}" rev-parse --verify HEAD
                    RESULT_VARIABLE git_result OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE
                    ERROR_QUIET)
    if(git_result STREQUAL "0")
      set(commit "${head}")
      execute_process(COMMAND "${OB_M6_GIT_EXECUTABLE}" -C "${SOURCE_DIR}" status --porcelain
                      RESULT_VARIABLE git_result OUTPUT_VARIABLE changes ERROR_QUIET)
      if(git_result STREQUAL "0" AND changes STREQUAL "")
        set(clean true)
      endif()
    endif()
  endif()
  set(header "#pragma once\n#define OB_M6_COMMIT \"${commit}\"\n#define OB_M6_CLEAN ${clean}\n")
  if(EXISTS "${OB_M6_IDENTITY_HEADER}")
    file(READ "${OB_M6_IDENTITY_HEADER}" current)
  endif()
  if(NOT header STREQUAL current)
    file(WRITE "${OB_M6_IDENTITY_HEADER}" "${header}")
  endif()
  return()
endif()
project(order_builder LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Emit build/compile_commands.json so editors (VS Code IntelliSense, clangd)
# pick up the real include paths and flags instead of guessing.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug)
endif()

# ---------------------------------------------------------------------------
# Warning flags: zero warnings on both MSVC and GCC.
# ---------------------------------------------------------------------------
add_library(ob_warnings INTERFACE)
if(MSVC)
  target_compile_options(ob_warnings INTERFACE /W4 /WX /utf-8)
else()
  target_compile_options(ob_warnings INTERFACE -Wall -Wextra -Wpedantic -Werror)
endif()

# ---------------------------------------------------------------------------
# ob_core: static library containing all module implementations.
# ---------------------------------------------------------------------------
add_library(ob_core STATIC
  src/importer/importer.cpp
  src/importer/product_importer.cpp
  src/importer/placeholder_importer.cpp
  src/converter/converter.cpp
  src/validator/validator.cpp
  src/joiner/joiner.cpp
  src/reporter/reporter.cpp
  src/pipeline.cpp
  src/params/paramsLoader.cpp
  src/segregation/segregation.cpp
  src/stackRules/stackRules.cpp
  src/bindingConstraint/bindingConstraint.cpp
  src/stackBuilder/stackBuilder.cpp
  src/stackReporter/stackReporter.cpp
  src/trailerSpec/trailerSpec.cpp
  src/palletSpec/palletSpec.cpp
  src/unitLoadMetrics/unitLoadMetrics.cpp
  src/floorBound/floorBound.cpp
  src/floorPlanner/floorPlanner.cpp
  src/demandSelector/demandSelector.cpp
  src/floorReporter/floorReporter.cpp
  src/isoDate/isoDate.cpp
  src/shipCalendar/shipCalendar.cpp
  src/reservationBook/reservationBook.cpp
  src/selectionItem/selectionItem.cpp
  src/floorPattern/floorPattern.cpp
  src/laneClassifier/laneClassifier.cpp
  src/knapsack/knapsack.cpp
  src/patternPacker/patternPacker.cpp
  src/columnGeneration/columnGeneration.cpp
  src/binPacker/binPacker.cpp
  src/selector/selector.cpp
  src/largeLanePlanner/largeLanePlanner.cpp
  src/shipDatePlanner/shipDatePlanner.cpp
  src/selectionReporter/selectionReporter.cpp
  src/benchmarkHarness/benchmarkHarness.cpp
  src/selectionParams/selectionParams.cpp
  src/truckCheck/truckCheck.cpp
  src/m5Types/m5Types.cpp
  src/m5UnitLoads/m5UnitLoads.cpp
  src/m5FloorSearch/m5FloorSearch.cpp
  src/m5Policy/m5Policy.cpp
  src/m5Budget/m5Budget.cpp
  src/m5Ledger/m5Ledger.cpp
  src/m5Physical/m5Physical.cpp
  src/m5Allocation/m5Allocation.cpp
  src/m5Validation/m5Validation.cpp
  src/m5Repair/m5Repair.cpp
  src/m5Methods/m5Methods.cpp
  src/m5Commit/m5Commit.cpp
  src/m5Solver/m5Solver.cpp
  src/m5Orchestrator/m5Orchestrator.cpp
  src/m5Report/m5Report.cpp
  src/m5Integration/m5Integration.cpp
)

target_include_directories(ob_core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

target_link_libraries(ob_core PRIVATE ob_warnings)

# ---------------------------------------------------------------------------
# order_builder: the CLI executable.
# ---------------------------------------------------------------------------
add_executable(order_builder src/main.cpp)
target_link_libraries(order_builder PRIVATE ob_core ob_warnings)

# ---------------------------------------------------------------------------
# ob_tests: unit tests (doctest, single-header, vendored in third_party/).
# ---------------------------------------------------------------------------
enable_testing()

add_executable(ob_tests
  tests/importer/test_importer.cpp
  tests/importer/test_product_importer.cpp
  tests/importer/test_placeholder_importer.cpp
  tests/converter/test_converter.cpp
  tests/validator/test_validator.cpp
  tests/joiner/test_joiner.cpp
  tests/reporter/test_reporter.cpp
  tests/test_end_to_end.cpp
  tests/params/testParamsLoader.cpp
  tests/segregation/testSegregation.cpp
  tests/segregation/testCrossDaySegregation.cpp
  tests/importer/testProductHeaders.cpp
  tests/stackRules/testStackRules.cpp
  tests/bindingConstraint/testBindingConstraint.cpp
  tests/stackBuilder/testStackBuilder.cpp
  tests/stackReporter/testStackReporter.cpp
  tests/testPipelineMilestone2.cpp
  tests/testPipelineMilestone3.cpp
  tests/testCrossDayPipeline.cpp
  tests/testPipelineDeterminism.cpp
  tests/testMilestone2Guarantees.cpp
  tests/testNewExtracts.cpp
  tests/testCustomerData.cpp
  tests/cli/testCli.cpp
  tests/trailerSpec/testTrailerSpec.cpp
  tests/palletSpec/testPalletSpec.cpp
  tests/unitLoadMetrics/testUnitLoadMetrics.cpp
  tests/floorBound/testFloorBound.cpp
  tests/floorPlanner/testFloorPlanner.cpp
  tests/demandSelector/testDemandSelector.cpp
  tests/floorReporter/testFloorReporter.cpp
  tests/acceptance/acceptanceHarness.cpp
  tests/acceptance/testAcceptanceHarness.cpp
  tests/isoDate/testIsoDate.cpp
  tests/shipCalendar/testShipCalendar.cpp
  tests/reservationBook/testReservationBook.cpp
  tests/selectionItem/testSelectionItem.cpp
  tests/selectionItem/testInputTrucks.cpp
  tests/selectionItem/testSelectionProperties.cpp
  tests/floorPattern/testFloorPattern.cpp
  tests/laneClassifier/testLaneClassifier.cpp
  tests/knapsack/testKnapsack.cpp
  tests/patternPacker/testPatternPacker.cpp
  tests/binPacker/testBinPacker.cpp
  tests/selector/testSelector.cpp
  tests/shipDatePlanner/testShipDatePlanner.cpp
  tests/selectionReporter/testSelectionReporter.cpp
  tests/benchmarkHarness/testBenchmarkHarness.cpp
  tests/benchmarkHarness/testM4Benchmark.cpp
  tests/selectionParams/testSelectionParams.cpp
  tests/testPipelineMilestone4.cpp
  tests/m5/testM5Policy.cpp
  tests/m5/testM5Solver.cpp
  tests/m5/testM5Planning.cpp
  tests/m5/testM5Orchestrator.cpp
  tests/m5/testM5Integration.cpp
  tests/m5/testM5RealData.cpp
  tests/m5/testM5Physical.cpp
  tests/m5/testM5Scenarios.cpp
  tests/m5/testM5Routing.cpp
  tests/m5/testM5Coverage.cpp
  tests/m5/testM5Fixtures.cpp
  tests/m5/testM5Checkers.cpp
  tests/m5/testM5TomRegressions.cpp
  tests/m5/testM5UnitLoadCap.cpp
  tests/m5/testM5FloorSearch.cpp
  tests/m5/testM5TieRule.cpp
  tests/m5/testM5RepairLoop.cpp
  tests/m5/testM5CrossCompiler.cpp
  tests/m5/m5EvidenceListener.cpp
)

# The bin packer's termination test runs the packer on its own thread against a deadline.
find_package(Threads REQUIRED)
target_link_libraries(ob_tests PRIVATE ob_core ob_warnings Threads::Threads)

# Set ON for sanitizer or coverage builds, so timing tests scale their budgets. ASan, TSan and
# Clang's UBSan are detected automatically; GCC's UBSan is not, and needs this.
option(OB_INSTRUMENTED_TESTS "Tests run under sanitizers or other instrumentation" OFF)
if(OB_INSTRUMENTED_TESTS)
  target_compile_definitions(ob_tests PRIVATE OB_INSTRUMENTED_TESTS)
endif()

# The CLI tests run the real executable, so it must be built first and found by path.
add_dependencies(ob_tests order_builder)
target_compile_definitions(ob_tests PRIVATE OB_CLI_PATH="$<TARGET_FILE:order_builder>")
# U-AC-08/freshProcess re-runs ob_tests itself to compare with a fresh process.
target_compile_definitions(ob_tests PRIVATE OB_TESTS_PATH="$<TARGET_FILE:ob_tests>")
# The M4 benchmark suite writes its report for the client here, beside the build, and beside it
# the diagnosis of what limits each truck's fill.
target_compile_definitions(ob_tests PRIVATE OB_M4_BENCHMARK_REPORT="${CMAKE_BINARY_DIR}/m4BenchmarkReport.txt"
                                            OB_M4_FILL_DIAGNOSIS="${CMAKE_BINARY_DIR}/m4FillDiagnosis.txt"
                                            OB_M4_PROOF_COVERAGE="${CMAKE_BINARY_DIR}/m4ProofCoverage.txt"
                                            OB_M4_LANE_DATES="${CMAKE_BINARY_DIR}/m4LaneDates.csv"
                                            OB_M4_CLIENT_GOODS_CHECK="${CMAKE_BINARY_DIR}/m4ClientGoodsCheck.txt")
# M5 evidence records (traceability Section 11) go beside the build, under the commit the build came
# from; the identity is rewritten at every build so a record never names a stale commit.
add_custom_target(m5BuildIdentity ALL
                  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
                          -DOUTPUT=${CMAKE_BINARY_DIR}/m5BuildIdentity.txt
                          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/m5BuildIdentity.cmake
                  VERBATIM)
add_dependencies(ob_tests m5BuildIdentity)
target_compile_definitions(ob_tests PRIVATE OB_M5_EVIDENCE_DIR="${CMAKE_BINARY_DIR}/m5Evidence"
                                            OB_M5_BUILD_IDENTITY="${CMAKE_BINARY_DIR}/m5BuildIdentity.txt"
                                            OB_M5_COMPILER="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
                                            OB_M5_BUILD_CONFIG="$<CONFIG>")
# X-RUN-09/crossCompilerGate: each compiler's build writes a record beside the others', under
# OB_M5_MATRIX_DIR, naming the warning flags it was built with; the gate compares the compilers.
if(MSVC)
  set(OB_M5_STRICT_FLAGS "/W4 /WX /utf-8")
else()
  set(OB_M5_STRICT_FLAGS "-Wall -Wextra -Wpedantic -Werror")
endif()
set(OB_M5_MATRIX_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build-msvc-m5matrix" CACHE PATH "Where each compiler's build records itself for the cross-compiler gate")
target_compile_definitions(ob_tests PRIVATE OB_M5_STRICT_FLAGS="${OB_M5_STRICT_FLAGS}"
                                            OB_M5_EXTRA_FLAGS="${CMAKE_CXX_FLAGS}"
                                            OB_M5_MATRIX_DIR="${OB_M5_MATRIX_DIR}")

# The data-dependent tests open their fixtures by paths relative to the repo
# root (tests/importer/...), so run the binary from there rather than build/.
add_test(NAME ob_tests COMMAND ob_tests
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
# The 4-6 August acceptance run on its own; it fails, naming each file, when the data is absent
# (reports it skipped instead under OB_CUSTOMER_DATA=optional, as the PR checks set).
add_test(NAME augustAcceptance COMMAND ob_tests -ts=augustAcceptance
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
# The M4 benchmark over every extract held. Its presence check is skipped in the full run, so a
# clean clone passes; here --no-skip runs it, so a missing extract fails by name.
add_test(NAME m4Benchmark COMMAND ob_tests -ts=m4Benchmark --no-skip
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
# M5's synthetic suite on its own (the m5 test suite inside ob_tests).
add_test(NAME m5Core COMMAND ob_tests -ts=m5
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
# M5 on the real 4-6 August extracts; fails, naming each file, when the data is absent.
add_test(NAME m5RealData COMMAND ob_tests -ts=m5RealData --no-skip
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
# U-PF-04: the M4 thread test runs clean under --success.
add_test(NAME m4BenchmarkThreadsSuccess
         COMMAND ob_tests "-tc=m4Benchmark: every held extract plans the same at one thread*" --no-skip --success
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
# PUB-01..03 (ACC-1) on OR-Library's binpack1.txt (tests/m5/data/orlib/, SHA-256 in README.txt there).
add_test(NAME m5Published COMMAND ob_tests -ts=m5Published --no-skip
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
# The state of every manifest variant at this build, from the evidence records the entries above
# wrote: <build>/m5Evidence/<commit>/m5EvidenceStatus.txt. It reports; it does not accept. The
# acceptance gate itself is ob_tests "-tc=m5Acceptance*" --no-skip (X-RUN-09).
add_test(NAME m5EvidenceStatus COMMAND ob_tests "-tc=m5EvidenceStatus*" --no-skip
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
set_tests_properties(m5EvidenceStatus PROPERTIES DEPENDS "ob_tests;augustAcceptance;m5Core;m5RealData;m5Published")
# The cross-compiler gate (X-RUN-09/crossCompilerGate): compares the compilers' builds of this commit and
# their evidence; needs each compiler's routine set to have been run. It writes its own evidence record.
add_test(NAME m5CrossCompiler COMMAND ob_tests "-tc=X-RUN-09/crossCompilerGate*" --no-skip
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
set_tests_properties(m5CrossCompiler PROPERTIES DEPENDS "m5EvidenceStatus")
# The acceptance gate (X-RUN-09): fails, naming each variant, until every selected variant has a PASS,
# a PARTIAL, or a BLOCKED / NOT_RUN with a recorded reason. Needs the whole evidence set of the entries above.
add_test(NAME m5Acceptance COMMAND ob_tests "-tc=m5Acceptance*" --no-skip
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
set_tests_properties(m5Acceptance PROPERTIES DEPENDS "m5CrossCompiler")

# ---------------------------------------------------------------------------
# M6. The core and geometry libraries link nothing from ob_core, so the layout validator (slice 2)
# can be shown to link the core alone. M6 tests run in their own executable: a shared binary would
# let the m6 suite filter hide M6 cases from m5Core while the unfiltered ob_tests entry ran them.
# ---------------------------------------------------------------------------
add_library(ob_m6_core STATIC
  src/m6Units/m6Units.cpp
  src/m6Boundary/m6Boundary.cpp
  src/m6Diagnostics/m6Diagnostics.cpp
  src/m6Canonical/m6Canonical.cpp
)
target_include_directories(ob_m6_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
                                      PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_link_libraries(ob_m6_core PRIVATE ob_warnings)

# The layout validator links the core alone (UT-44-10), so it shares no code with the solver.
add_library(ob_m6_validator STATIC
  src/m6LayoutValidator/m6LayoutValidator.cpp
)
target_link_libraries(ob_m6_validator PUBLIC ob_m6_core PRIVATE ob_warnings)

add_library(ob_m6_geometry STATIC
  src/m6Footprint/m6Footprint.cpp
  src/m6RowEnumerator/m6RowEnumerator.cpp
  src/m6RowOptimizer/m6RowOptimizer.cpp
  src/m6FloorChecker/m6FloorChecker.cpp
  src/m6ProofRecord/m6ProofRecord.cpp
)
target_link_libraries(ob_m6_geometry PUBLIC ob_m6_core ob_m6_validator PRIVATE ob_warnings)

# Planning, ledger, candidates and outputs. Later slices add the M5 adapters here, linking ob_core.
add_library(ob_m6 STATIC
  src/m6RunLedger/m6RunLedger.cpp
  src/m6Candidate/m6Candidate.cpp
  src/m6Snapshot/m6Snapshot.cpp
  src/m6Joins/m6Joins.cpp
  src/m6Ctl/m6Ctl.cpp
  src/m6Slots/m6Slots.cpp
  src/m6Conversion/m6Conversion.cpp
  src/m6Authorization/m6Authorization.cpp
  src/m6SevenDayView/m6SevenDayView.cpp
  src/m6HandlingUnits/m6HandlingUnits.cpp
  src/m6Stacks/m6Stacks.cpp
  src/m6Equipment/m6Equipment.cpp
  src/m6ServiceClass/m6ServiceClass.cpp
  src/m6Filler/m6Filler.cpp
  src/m6Segregation/m6Segregation.cpp
  src/m6LaneDatePlanner/m6LaneDatePlanner.cpp
  src/m6RunOrchestrator/m6RunOrchestrator.cpp
  src/m6LegacyRun/m6LegacyRun.cpp
  src/m6Invalidation/m6Invalidation.cpp
  src/m6T3Projection/m6T3Projection.cpp
  src/m6M7Interface/m6M7Interface.cpp
  src/m6DefaultParameter/m6DefaultParameter.cpp
  src/m6Board/m6Board.cpp
  src/m6LedgerReport/m6LedgerReport.cpp
  src/m6MachineJson/m6MachineJson.cpp
  src/m6EvidenceManifest/m6EvidenceManifest.cpp
  src/m6ClientFeed/m6ClientFeed.cpp
)
target_include_directories(ob_m6 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_link_libraries(ob_m6 PUBLIC ob_m6_geometry ob_core PRIVATE ob_warnings)

add_executable(order_builder_m6 src/m6Cli/m6Cli.cpp src/m6Cli/m6CliInputs.cpp)
find_package(Git QUIET)
set(OB_M6_IDENTITY_HEADER "${CMAKE_CURRENT_BINARY_DIR}/m6BuildIdentity.hpp")
set(OB_M6_GIT_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}" CACHE STRING "Source directory as seen by Git")
add_custom_target(m6BuildIdentity
  COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${OB_M6_GIT_SOURCE_DIR}
          -DOB_M6_GIT_EXECUTABLE=${GIT_EXECUTABLE}
          -DOB_M6_IDENTITY_HEADER=${OB_M6_IDENTITY_HEADER} -P ${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt
  BYPRODUCTS "${OB_M6_IDENTITY_HEADER}"
  VERBATIM)
add_dependencies(order_builder_m6 m6BuildIdentity)
target_include_directories(order_builder_m6 PRIVATE ${CMAKE_CURRENT_BINARY_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
target_compile_definitions(order_builder_m6 PRIVATE OB_M6_PLATFORM="${CMAKE_SYSTEM_NAME} ${CMAKE_SYSTEM_PROCESSOR}"
                                                   OB_M6_COMPILER="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
                                                   OB_M6_BUILD_CONFIG="$<CONFIG>")
target_link_libraries(order_builder_m6 PRIVATE ob_m6 ob_warnings Threads::Threads)

# UT-44-10: an executable that links the validator without the geometry library builds and runs.
add_executable(ob_m6_validator_alone tests/m6/m6ValidatorAlone.cpp)
target_link_libraries(ob_m6_validator_alone PRIVATE ob_m6_validator ob_warnings)
add_test(NAME m6ValidatorAlone COMMAND ob_m6_validator_alone)

add_executable(ob_m6_tests
  tests/m6/m6TestMain.cpp
  tests/m6/testM6Units.cpp
  tests/m6/testM6Boundary.cpp
  tests/m6/testM6Diagnostics.cpp
  tests/m6/testM6Footprint.cpp
  tests/m6/testM6RowEnumerator.cpp
  tests/m6/testM6Canonical.cpp
  tests/m6/testM6LayoutValidator.cpp
  tests/m6/testM6RowOptimizer.cpp
  tests/m6/testM6FloorChecker.cpp
  tests/m6/testM6ProofRecord.cpp
  tests/m6/testM6RunLedger.cpp
  tests/m6/testM6Candidate.cpp
  tests/m6/testM6Adapters.cpp
  tests/m6/testM6Calendar.cpp
  tests/m6/testM6Cargo.cpp
  tests/m6/testM6Equipment.cpp
  tests/m6/testM6Planning.cpp
  tests/m6/testM6Handoff.cpp
  tests/m6/testM6Outputs.cpp
  tests/m6/testM6ClientFeed.cpp
  tests/m6/testM6Cli.cpp
)
target_include_directories(ob_m6_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party
                                               ${CMAKE_CURRENT_SOURCE_DIR}/tests/m6/support
                                               ${CMAKE_CURRENT_SOURCE_DIR}/tests/m5/support)
target_link_libraries(ob_m6_tests PRIVATE ob_m6 ob_m6_geometry ob_m6_validator ob_m6_core ob_warnings Threads::Threads)
add_dependencies(ob_m6_tests order_builder_m6)
target_compile_definitions(ob_m6_tests PRIVATE OB_M6_CLI_PATH="$<TARGET_FILE:order_builder_m6>")
add_test(NAME m6Core COMMAND ob_m6_tests -ts=m6
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME m6RealData COMMAND ob_m6_tests -ts=m6RealData --no-skip --success
         WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
set_tests_properties(m6RealData PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP: November customer data directory is absent")
