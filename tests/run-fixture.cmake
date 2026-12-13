# tests/run-fixture.cmake                                        -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# The package end to end, from outside: configure tests/fixture as a
# consumer would, with this build's plugin, then
#
#   clean   build everything and the style gates, and run the fixture's
#           ctest, which must all pass;
#   dirty   reconfigure with FIXTURE_DIRTY and build the gates again, which
#           must fail on exactly the planted findings in dirty.cpp and on
#           nothing in the excluded test source.
#
#   cmake -DFIXTURE=<tests/fixture> -DHOME=<algorithms-check source>
#         -DBINARY=<scratch build dir> -DPLUGIN=<plugin>
#         -DCLANG_TIDY=<clang-tidy> -DCLANG_DIR=<Clang_DIR>
#         -DGENERATOR=<generator> [-DMAKE_PROGRAM=<program>]
#         -DC_COMPILER=<cc> -DCXX_COMPILER=<c++>
#         [-DTOOLCHAIN_FILE=<file>] [-DBUILD_TYPE=<type>]
#         [-DRUNTIME_DIR=<dir>] -P run-fixture.cmake
#
# Every build runs with --parallel 1: the edges are the package's, and a
# ctest case must never fan out on its own.

foreach(
    _required
    FIXTURE
    HOME
    BINARY
    PLUGIN
    CLANG_TIDY
    CLANG_DIR
    GENERATOR
    C_COMPILER
    CXX_COMPILER
)
    if(NOT DEFINED ${_required})
        message(FATAL_ERROR "run-fixture.cmake: pass -D${_required}=...")
    endif()
endforeach()

file(REMOVE_RECURSE "${BINARY}")

set(_configure
    ${CMAKE_COMMAND}
    -S
    "${FIXTURE}"
    -B
    "${BINARY}"
    -G
    "${GENERATOR}"
    "-DALGORITHMS_CHECK_SOURCE=${HOME}"
    "-DALGORITHMS_CHECK_PLUGIN=${PLUGIN}"
    "-DALGORITHMS_CHECK_CLANG_TIDY=${CLANG_TIDY}"
    "-DClang_DIR=${CLANG_DIR}"
    "-DCMAKE_C_COMPILER=${C_COMPILER}"
    "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}"
)
if(MAKE_PROGRAM)
    list(APPEND _configure "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
endif()
if(TOOLCHAIN_FILE)
    list(APPEND _configure "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}")
endif()
if(BUILD_TYPE)
    list(APPEND _configure "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}")
endif()
if(DEFINED RUNTIME_DIR)
    list(APPEND _configure "-DALGORITHMS_CHECK_RUNTIME_DIR=${RUNTIME_DIR}")
endif()

function(_run what expect)
    execute_process(
        COMMAND ${ARGN}
        OUTPUT_VARIABLE _out
        ERROR_VARIABLE _out
        RESULT_VARIABLE _status
    )
    set(_output "${_out}" PARENT_SCOPE)
    if(expect STREQUAL "pass" AND NOT _status EQUAL 0)
        message(FATAL_ERROR "fixture: ${what} failed (${_status}):\n${_out}")
    endif()
    if(expect STREQUAL "fail" AND _status EQUAL 0)
        message(FATAL_ERROR "fixture: ${what} passed, and must fail:\n${_out}")
    endif()
endfunction()

function(_require text what)
    string(FIND "${_output}" "${text}" _at)
    if(_at EQUAL -1)
        message(FATAL_ERROR "fixture: ${what}; no '${text}' in:\n${_output}")
    endif()
endfunction()

function(_forbid text what)
    string(FIND "${_output}" "${text}" _at)
    if(NOT _at EQUAL -1)
        message(FATAL_ERROR "fixture: ${what}; found '${text}' in:\n${_output}")
    endif()
endfunction()

# Clean.
_run("configure" pass ${_configure} -DFIXTURE_DIRTY=OFF)
_require(
    "algorithms-check: style over 2 TUs"
    "the scope is walk.cpp, walk.hpp's verification TU and nothing from tests/"
)
_run("build" pass ${CMAKE_COMMAND} --build "${BINARY}" --parallel 1)
_run(
    "the style gates"
    pass
    ${CMAKE_COMMAND}
    --build
    "${BINARY}"
    --target
    style
    --parallel
    1
)
_run(
    "the census"
    pass
    ${CMAKE_COMMAND}
    --build
    "${BINARY}"
    --target
    census
    --parallel
    1
)
if(NOT EXISTS "${BINARY}/census.md")
    message(FATAL_ERROR "fixture: the census wrote no ${BINARY}/census.md")
endif()
_run(
    "the fixture's ctest"
    pass
    ${CMAKE_CTEST_COMMAND}
    --test-dir
    "${BINARY}"
    --output-on-failure
)
foreach(
    _test
    style.no-raw-loops
    style.no-raw-switch
    style.plugin-loads
    style.marker-baseline
    style.strip-markers
)
    _require("${_test}" "ctest ran ${_test}")
endforeach()

# Dirty: the planted findings, and only those.
_run("reconfigure dirty" pass ${_configure} -DFIXTURE_DIRTY=ON)
_require("algorithms-check: style over 3 TUs" "dirty.cpp joined the scope")
_run(
    "the style gates, dirty"
    fail
    ${CMAKE_COMMAND}
    --build
    "${BINARY}"
    --target
    style
    --parallel
    1
    --
    -k
    0
)
_require("dirty.cpp:11:5: error: raw loop outside" "the unmarked loop")
_require(
    "dirty.cpp:20:5: error: the marker's reason does not open with its kind"
    "the fixture's .clang-tidy narrowed the kinds"
)
_require(
    "the kind one of 'effect walk' or 'cursor scan'"
    "the message names the fixture's kinds"
)
_require("dirty.cpp:27:5: error:" "the raw switch")
_require("[algorithms-no-raw-switch" "the switch check ran")
_forbid("walk.test.cpp" "the test source is out of scope")
_forbid("walk.cpp:" "the marked loops pass")
_forbid("walk.hpp:" "the header's marked loop passes")
