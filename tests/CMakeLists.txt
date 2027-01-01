include(FetchContent)

FetchContent_Declare(Catch2
    URL https://github.com/catchorg/Catch2/archive/refs/tags/v3.5.4.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR none)   # only its sources: built below, not by its own CMakeLists
FetchContent_MakeAvailable(Catch2)
# Catch2 as the one file it ships for this (extras/catch_amalgamated.cpp, the same version, main() included) instead of
# its 109 (2026-12-22): those were 40% of a new worktree's Debug build. The tests keep including <catch2/...>, whose
# settings file Catch2's own CMake would have made with these two defaults.
set(CATCH_CONFIG_DEFAULT_REPORTER console)
set(CATCH_CONFIG_CONSOLE_WIDTH 80)
configure_file(${catch2_SOURCE_DIR}/src/catch2/catch_user_config.hpp.in
               ${CMAKE_CURRENT_BINARY_DIR}/catch2-config/catch2/catch_user_config.hpp)
add_library(tob_catch2 STATIC ${catch2_SOURCE_DIR}/extras/catch_amalgamated.cpp)
target_include_directories(tob_catch2 SYSTEM PUBLIC ${catch2_SOURCE_DIR}/src ${CMAKE_CURRENT_BINARY_DIR}/catch2-config)
if(MSVC)
    target_compile_options(tob_catch2 PRIVATE /W0)
endif()

# The tests' own code is built without inlining in Release (/Ob0): the build tests, then one file, compiled in 12 s
# instead of 23 s, and the test run takes about 1.3 s longer (6.7 s against 5.4 s; /Od compiles in 10 s but runs 8 s).
# The engine they call keeps /Ob2 (it is built in engine/). Directory-scoped, so only the targets here take it.
if(MSVC)
    string(REPLACE "/Ob2" "/Ob0" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
endif()

# The build tests are one file per area (test_build_*.cpp; whole builds in test_build.cpp), with their helpers in
# build_fixtures.cpp: a change to one area recompiles only its file, and the files compile in parallel.
add_executable(tob_tests
    test_moddb.cpp
    test_calc.cpp
    test_parser.cpp
    test_parser_golden.cpp
    build_fixtures.h
    build_fixtures.cpp
    test_build.cpp
    test_build_boards.cpp
    test_build_attacks.cpp
    test_build_skills.cpp
    test_build_ailments.cpp
    test_build_buffs.cpp
    test_build_copies.cpp
    test_build_damage.cpp
    test_build_defences.cpp
    test_build_netherrealm.cpp
    test_void_chart.cpp
    test_build_heroes.cpp
    test_build_minions.cpp
    test_build_legendaries.cpp
    test_build_rulings.cpp
    test_build_dummy.cpp
    test_upgrades.cpp
    test_upgrade_sets.cpp
    test_loadouts.cpp
    test_versions.cpp
    test_empty_entries.cpp
    test_coverage_json.cpp
    test_coverage_serve.cpp
    test_coverage_upgrades.cpp
    ${CMAKE_SOURCE_DIR}/tools/coverage/json_report.cpp
    ${CMAKE_SOURCE_DIR}/tools/coverage/text_report.cpp
    ${CMAKE_SOURCE_DIR}/tools/coverage/serve.cpp
    ${CMAKE_SOURCE_DIR}/tools/coverage/upgrades_json.cpp
    no_dialogs.cpp
)
target_link_libraries(tob_tests PRIVATE tob_engine tob_catch2)
target_include_directories(tob_tests PRIVATE ${CMAKE_SOURCE_DIR}/tools/coverage)
target_compile_definitions(tob_tests PRIVATE TOB_DATA_DIR="${CMAKE_SOURCE_DIR}/data")
# The test files all include the same big headers: those are compiled once, into a precompiled header, instead of in
# every file (a test file then compiles in ~2 s instead of ~4.5 s). Not the engine's own headers: they change often,
# and every change would rebuild it.
target_precompile_headers(tob_tests PRIVATE
    <catch2/catch_approx.hpp> <catch2/catch_test_macros.hpp> <nlohmann/json.hpp>
    <algorithm> <cmath> <format> <fstream> <map> <memory> <set> <string> <string_view> <vector>)
set_source_files_properties(no_dialogs.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
# The build tests held more sections than MSVC's default object format allows while they were one file; kept so a
# growing file never hits the limit.
if(MSVC)
    target_compile_options(tob_tests PRIVATE /bigobj)
endif()

# The whole suite as TOB_TEST_SHARDS processes, each running its share of the tests (2026-12-22). One process per test
# spent 90% of the run starting up and loading the game data (261 s of processes for 30 s of tests). Shuffled with a
# fixed seed, so the slow tests, neighbours in their files, are spread over the shards and every run is the same.
# Label "shard"; the test presets run these. The tests one by one (label "single") are for picking some by name:
# tools\check.ps1 -Tests "<regex>", or the presets ending in -single.
set(TOB_TEST_SHARDS 48)
math(EXPR last_shard "${TOB_TEST_SHARDS} - 1")
foreach(shard RANGE ${last_shard})
    add_test(NAME "Engine tests ${shard}"
             COMMAND tob_tests --order rand --rng-seed 1 --shard-count ${TOB_TEST_SHARDS} --shard-index ${shard})
    set_tests_properties("Engine tests ${shard}" PROPERTIES LABELS shard)
endforeach()

include(${catch2_SOURCE_DIR}/extras/Catch.cmake)
# PRE_TEST: the test list is read at ctest time, one per configuration. The default (POST_BUILD) keeps one list for
# Debug and Release alike, so `ctest -C Debug` ran the Release tob_tests.exe whenever Release was linked last
# (found 2026-12-07), and the other way round.
catch_discover_tests(tob_tests DISCOVERY_MODE PRE_TEST PROPERTIES LABELS single)

# Every build's main skill DPS against its pinned value (tests/dps_baselines.json), one test per build so they run in
# parallel; each also checks buildDps (the hover's DPS, no sheet) against the full calculation. A build with no pinned
# value is skipped once that matches. Re-pin only when a DPS change is meant:
#   tob_coverage data --pin-dps tests/dps_baselines.json
file(GLOB TOB_BUILD_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/data/builds/*.json")
foreach(build ${TOB_BUILD_FILES})
    get_filename_component(name ${build} NAME_WE)
    add_test(NAME "DPS pinned: ${name}"
             COMMAND tob_coverage "${CMAKE_SOURCE_DIR}/data" --check-dps "${build}" "${CMAKE_CURRENT_SOURCE_DIR}/dps_baselines.json")
    set_tests_properties("DPS pinned: ${name}" PROPERTIES SKIP_RETURN_CODE 77 LABELS dps)
endforeach()

# Like --stat inert, unsupported lines first, keeping repeated lines. No summary or DPS.
add_test(NAME "Coverage diagnostics"
         COMMAND tob_coverage "${CMAKE_SOURCE_DIR}/data" --build "${CMAKE_CURRENT_SOURCE_DIR}/coverage_diagnostics.json" --diagnostics)
set(inert "  INERT Extra modifiers [|] Minions are immune to Frostbite and Freeze")
set_tests_properties("Coverage diagnostics" PROPERTIES
    PASS_REGULAR_EXPRESSION "^UNSUPPORTED  Extra modifiers [|] no such line [|] [^\n]+\n${inert}\n${inert}\n$")
