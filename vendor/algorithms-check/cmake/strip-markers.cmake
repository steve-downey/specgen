# cmake/strip-markers.cmake                                      -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# The negative test (algorithms_check_strip_test): break every marker in a
# copy of a source file and require exactly that many findings, one per
# broken marker, since each marked loop carries its own marker.
#
#   cmake -DCLANG_TIDY=... -DPLUGIN=... [-DRUNTIME_DIR=<dir>]
#         -DSOURCE=<file> -DSCRATCH=<copy path> [-DMARKER=<text>]
#         [-DSTANDARD=<std>] [-DINCLUDE_DIRS=<dir|dir|...>]
#         [-DIMPLICIT_DIRS=<dir|dir|...>] -P cmake/strip-markers.cmake
#
# IMPLICIT_DIRS is the configured C++ compiler's implicit include search
# path, |-separated (a ;-list would not survive the test command line). It is
# handed to clang-tidy as explicit -isystem directories with -nostdinc++, so
# the parse uses exactly the standard library the build uses, independent of
# clang's own GCC-installation detection, which is what makes this test give
# one answer on every machine the tree builds on.

foreach(_required CLANG_TIDY PLUGIN SOURCE SCRATCH)
    if(NOT DEFINED ${_required})
        message(FATAL_ERROR "strip-markers.cmake: pass -D${_required}=...")
    endif()
endforeach()
if(NOT MARKER)
    set(MARKER "substrate generic algorithm")
endif()
if(NOT STANDARD)
    set(STANDARD c++23)
endif()

file(READ "${SOURCE}" _text)
string(REGEX MATCHALL "${MARKER}" _markers "${_text}")
list(LENGTH _markers _marker_count)
if(_marker_count EQUAL 0)
    message(FATAL_ERROR "${SOURCE} carries no markers; the test pins nothing")
endif()
string(REPLACE "${MARKER}" "redacted marker" _text "${_text}")
file(WRITE "${SCRATCH}" "${_text}")

set(_args "-std=${STANDARD}" -nostdinc -nostdinc++)
string(REPLACE "|" ";" _include_dirs "${INCLUDE_DIRS}")
foreach(_dir IN LISTS _include_dirs)
    list(APPEND _args -I "${_dir}")
endforeach()
string(REPLACE "|" ";" _implicit_dirs "${IMPLICIT_DIRS}")
foreach(_dir IN LISTS _implicit_dirs)
    list(APPEND _args -isystem "${_dir}")
endforeach()

if(RUNTIME_DIR)
    if(DEFINED ENV{LD_LIBRARY_PATH} AND NOT "$ENV{LD_LIBRARY_PATH}" STREQUAL "")
        set(ENV{LD_LIBRARY_PATH} "${RUNTIME_DIR}:$ENV{LD_LIBRARY_PATH}")
    else()
        set(ENV{LD_LIBRARY_PATH} "${RUNTIME_DIR}")
    endif()
endif()

execute_process(
    COMMAND
        "${CLANG_TIDY}" "--load=${PLUGIN}" --checks=-*,algorithms-no-raw-loops
        "${SCRATCH}" -- ${_args}
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _err
    RESULT_VARIABLE _status
)
if(NOT _status EQUAL 0)
    message(
        FATAL_ERROR
        "clang-tidy failed on ${SCRATCH} (exit ${_status}):\n${_out}\n${_err}"
    )
endif()

# Count by the bracketed check tag alone: the diagnostic's message text
# contains a semicolon, and a matched string with a `;` in it splits into two
# elements the moment it lands in a CMake list, doubling a count. The tag
# appears exactly once per finding and carries no `;`.
string(REGEX MATCHALL "\\[algorithms-no-raw-loops\\]" _findings "${_out}")
list(LENGTH _findings _finding_count)
if(NOT _finding_count EQUAL _marker_count)
    message(
        FATAL_ERROR
        "broke ${_marker_count} markers in ${SOURCE} but the check reported ${_finding_count} findings:\n${_out}"
    )
endif()
