# tools/tidy/marker-baseline.cmake                                  -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# The ratchet on two loop-marker kinds (docs/CODING_RULES.md, "No raw
# loops"): how many markers in each file say `cursor scan` and how many say
# `awaiting rewrite`, against tools/tidy/marker-baseline.tsv. Both counts may
# fall and may not rise, and either change goes into the baseline in the same
# pull request, so a new hand scanner or a new deferred rewrite is a reviewed
# change to that file and not one more marker.
#
#   cmake -DREPO_ROOT=<root> -P marker-baseline.cmake             check
#   cmake -DREPO_ROOT=<root> -DUPDATE=ON -P marker-baseline.cmake  rewrite it
#
# The files are the no-raw-loops gate's: src/, tools/, examples/ and the
# headers under include/. A marker is counted wherever its text is, as the
# gate reads it, and the check itself keeps a marker on a loop.

cmake_minimum_required(VERSION 3.30)

if(NOT REPO_ROOT)
    message(FATAL_ERROR "marker-baseline: REPO_ROOT is not set")
endif()

set(_baseline "${REPO_ROOT}/tools/tidy/marker-baseline.tsv")
set(_kinds "cursor scan" "awaiting rewrite")

file(
    GLOB_RECURSE _files
    LIST_DIRECTORIES false
    RELATIVE "${REPO_ROOT}"
    "${REPO_ROOT}/src/*.cpp"
    "${REPO_ROOT}/src/*.hpp"
    "${REPO_ROOT}/include/*.hpp"
    "${REPO_ROOT}/tools/*.cpp"
    "${REPO_ROOT}/tools/*.hpp"
    "${REPO_ROOT}/examples/*.cpp"
    "${REPO_ROOT}/examples/*.hpp"
)
list(SORT _files)

set(_counted "")
foreach(_file IN LISTS _files)
    file(READ "${REPO_ROOT}/${_file}" _text)
    foreach(_kind IN LISTS _kinds)
        string(
            REGEX MATCHALL "substrate generic algorithm: ${_kind}[^A-Za-z0-9]"
            _found
            "${_text}\n"
        )
        list(LENGTH _found _count)
        if(_count GREATER 0)
            string(APPEND _counted "${_file}\t${_kind}\t${_count}\n")
        endif()
    endforeach()
endforeach()

set(_header
    "# tools/tidy/marker-baseline.tsv\n# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception\n#\n# Loop markers per file whose kind is `cursor scan` or `awaiting rewrite`,\n# checked by tools/tidy/marker-baseline.cmake (ctest -R style.marker-baseline).\n# Regenerate with: cmake -DREPO_ROOT=. -DUPDATE=ON -P tools/tidy/marker-baseline.cmake\n"
)

if(UPDATE)
    file(WRITE "${_baseline}" "${_header}${_counted}")
    message(STATUS "marker-baseline: wrote ${_baseline}")
    return()
endif()

if(NOT EXISTS "${_baseline}")
    message(FATAL_ERROR "marker-baseline: ${_baseline} does not exist")
endif()
file(READ "${_baseline}" _recorded)
string(REGEX REPLACE "(^|\n)#[^\n]*" "" _recorded "${_recorded}")
string(REGEX REPLACE "^\n+" "" _recorded "${_recorded}")

if(NOT _recorded STREQUAL _counted)
    message(
        FATAL_ERROR
        "marker-baseline: the count of `cursor scan` or `awaiting rewrite` markers moved.\n"
        "A count that fell is progress: regenerate the baseline in the same change.\n"
        "A count that rose is a new hand scanner or a deferred rewrite, which needs review.\n"
        "--- recorded (${_baseline}) ---\n${_recorded}--- counted ---\n${_counted}"
    )
endif()
