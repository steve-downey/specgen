# tests/fixture/CMakeLists.txt                                   -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# A project that takes algorithms-check the way a consumer does, so the
# package's functions are tested from outside: tests/run-fixture.cmake
# configures and builds it, clean and with FIXTURE_DIRTY on.

cmake_minimum_required(VERSION 3.28...4.3)
project(fixture LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_VERIFY_INTERFACE_HEADER_SETS ON)

option(FIXTURE_DIRTY "Add a source with an unmarked loop and a raw switch")
option(FIXTURE_PREAMBLE "Open the census with census-preamble.txt")

enable_testing()

add_subdirectory("${ALGORITHMS_CHECK_SOURCE}" algorithms-check)

add_subdirectory(src/fixture)
add_subdirectory(tests)

set(_preamble "")
if(FIXTURE_PREAMBLE)
    set(_preamble CENSUS_PREAMBLE census-preamble.txt)
endif()
algorithms_check_style_gates(
    CHECKS
        no-raw-loops=algorithms-no-raw-loops
        no-raw-switch=algorithms-no-raw-switch
    TESTS
    CENSUS_TARGET census
    CENSUS_OUT "${PROJECT_BINARY_DIR}/census.md"
    CENSUS_SHAPES "${PROJECT_SOURCE_DIR}/shapes.tsv"
    ${_preamble}
)
algorithms_check_marker_baseline(
    NAME style.marker-baseline
    BASELINE "${PROJECT_SOURCE_DIR}/marker-baseline.tsv"
    KINDS "cursor scan"
    GLOBS "src/*.cpp" "src/*.hpp"
)
algorithms_check_strip_test(
    NAME style.strip-markers
    SOURCE src/fixture/walk.cpp
    INCLUDE_DIRS "${PROJECT_SOURCE_DIR}/src"
)
