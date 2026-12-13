# cmake/marker-baseline.cmake                                    -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# The ratchet on marker kinds (algorithms_check_marker_baseline): how many
# markers in each file name each of KINDS, against BASELINE. Every count may
# fall and none may rise, and either change goes into the baseline in the
# same change, so a new marker of a ratcheted kind is a reviewed edit to
# that file and not one more marker.
#
#   cmake -DROOT=<root> -DBASELINE=<file> -DKINDS=<kind|kind...>
#         -DGLOBS=<glob|glob...> [-DMARKER=<text>] [-DUPDATE=ON]
#         [-DUPDATE_TARGET=<target>] -P cmake/marker-baseline.cmake
#
# GLOBS are relative to ROOT. A marker is counted wherever its text is, as
# the loop check reads it: `<MARKER>: <kind>` followed by anything but a
# letter or digit.

cmake_minimum_required(VERSION 3.28)

foreach(_required ROOT BASELINE KINDS GLOBS)
    if(NOT DEFINED ${_required})
        message(FATAL_ERROR "marker-baseline.cmake: pass -D${_required}=...")
    endif()
endforeach()
if(NOT MARKER)
    set(MARKER "substrate generic algorithm")
endif()
string(REPLACE "|" ";" _kinds "${KINDS}")
string(REPLACE "|" ";" _globs "${GLOBS}")

set(_patterns "")
foreach(_glob IN LISTS _globs)
    list(APPEND _patterns "${ROOT}/${_glob}")
endforeach()
file(GLOB_RECURSE _files LIST_DIRECTORIES false RELATIVE "${ROOT}" ${_patterns})
list(SORT _files)

set(_counted "")
foreach(_file IN LISTS _files)
    file(READ "${ROOT}/${_file}" _text)
    foreach(_kind IN LISTS _kinds)
        string(
            REGEX MATCHALL "${MARKER}: ${_kind}[^A-Za-z0-9]"
            _found
            "${_text}\n"
        )
        list(LENGTH _found _count)
        if(_count GREATER 0)
            string(APPEND _counted "${_file}\t${_kind}\t${_count}\n")
        endif()
    endforeach()
endforeach()

if(UPDATE_TARGET)
    set(_regenerate "build the ${UPDATE_TARGET} target")
else()
    set(_regenerate "run cmake/marker-baseline.cmake with -DUPDATE=ON")
endif()
set(_header
    "# Loop markers per file whose kind is ratcheted: ${KINDS}.\n# Every count may fall and none may rise. To rewrite this file, ${_regenerate}.\n"
)

if(UPDATE)
    # A baseline that already opens with comments keeps them: a project's
    # licence line or its own note survives a rewrite.
    if(EXISTS "${BASELINE}")
        file(READ "${BASELINE}" _existing)
        if(_existing MATCHES "^(#[^\n]*\n)+")
            set(_header "${CMAKE_MATCH_0}")
        endif()
    endif()
    file(WRITE "${BASELINE}" "${_header}${_counted}")
    message(STATUS "marker-baseline: wrote ${BASELINE}")
    return()
endif()

if(NOT EXISTS "${BASELINE}")
    message(
        FATAL_ERROR
        "marker-baseline: ${BASELINE} does not exist; to write it, ${_regenerate}"
    )
endif()
file(READ "${BASELINE}" _recorded)
string(REGEX REPLACE "(^|\n)#[^\n]*" "" _recorded "${_recorded}")
string(REGEX REPLACE "^\n+" "" _recorded "${_recorded}")

if(NOT _recorded STREQUAL _counted)
    message(
        FATAL_ERROR
        "marker-baseline: the count of ratcheted markers (${KINDS}) moved.\n"
        "A count that fell is progress: to record it, ${_regenerate}, in the same change.\n"
        "A count that rose is a new marker of a ratcheted kind, which needs review.\n"
        "--- recorded (${BASELINE}) ---\n${_recorded}--- counted ---\n${_counted}"
    )
endif()
