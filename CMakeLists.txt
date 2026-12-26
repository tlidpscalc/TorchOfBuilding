cmake_minimum_required(VERSION 3.24)

project(TorchOfBuilding
    VERSION 0.13.5
    DESCRIPTION "Offline build planner and DPS calculator for Torchlight Infinite"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TOB_BUILD_APP   "Build the Qt desktop application" ON)
option(TOB_BUILD_TESTS "Build the engine unit tests"      ON)
option(TOB_DEBUG_INFO  "Debugger files (.pdb, .ilk) in MSVC's Debug builds" ON)

# Off in the engine-only tree (2026-12-22), whose Debug build only runs the checks: the debugger files were most of the
# 1.9 GB it wrote to the disk per header edit. The checks themselves (asserts, /RTC1) are the same.
if(MSVC AND NOT TOB_DEBUG_INFO)
    string(REPLACE "/Zi" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
    string(REPLACE "/debug" "" CMAKE_EXE_LINKER_FLAGS_DEBUG "${CMAKE_EXE_LINKER_FLAGS_DEBUG}")
    string(REPLACE "/INCREMENTAL" "/INCREMENTAL:NO" CMAKE_EXE_LINKER_FLAGS_DEBUG "${CMAKE_EXE_LINKER_FLAGS_DEBUG}")
endif()

if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

add_subdirectory(engine)
add_subdirectory(tools/coverage)

if(TOB_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(TOB_BUILD_APP)
    add_subdirectory(app)
endif()
