# tests/header_expand/CMakeLists.txt                               -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# `specgen header expand` (docs/plans/spectidy-specread.md, part 6): the
# draft's description written where an `\asdraft` stood for it. Each case is
# a header, what to expand in it, the header written and the report.

# header_expand_add_case(<case> INPUT <path> SLICES <file>... [NAMES <name>...]
#                        [STATUS <n>])
#
# Registers `header_expand.<case>`: INPUT expanded against the draft pieces
# SLICES, for the NAMES given or with `--all` when there are none; what it
# writes under `-o -` compared with `cases/<case>/expected.hpp`, and its
# standard error with `cases/<case>/expected.stderr`. STATUS is the exit
# status required, 0 by default.
function(header_expand_add_case case)
    cmake_parse_arguments(ARG "" "STATUS;INPUT" "NAMES;SLICES" ${ARGN})
    if(NOT DEFINED ARG_STATUS)
        set(ARG_STATUS 0)
    endif()
    set(case_dir "${CMAKE_CURRENT_SOURCE_DIR}/cases/${case}")
    add_test(
        NAME header_expand.${case}
        COMMAND
            ${CMAKE_COMMAND} "-DSPECGEN=$<TARGET_FILE:specgen>"
            "-DINPUT=${ARG_INPUT}" "-DEXPECTED_HEADER=${case_dir}/expected.hpp"
            "-DEXPECTED=${case_dir}/expected.stderr"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/${case}"
            "-DNAMES=${ARG_NAMES}" "-DSLICES=${ARG_SLICES}"
            "-DEXPECTED_STATUS=${ARG_STATUS}"
            "-DSTDLIB_ARG=${BEMAN_SPECGEN_TEST_STDLIB_ARG}" -P
            "${CMAKE_CURRENT_SOURCE_DIR}/run-case.cmake"
    )
endfunction()

set(slices "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices")
set(scaffolded
    "${PROJECT_SOURCE_DIR}/tests/header_conform/cases/function_ref_insert/expected.hpp"
)

# One section's item, a detached one: its `\asdraft` line becomes the draft's
# *Effects*, above the declaration it keeps, the exposition-only names the
# header does not declare in the draft's `@...@` escape.
header_expand_add_case(
    function_ref_inv
    INPUT "${scaffolded}"
    NAMES func.wrap.ref.inv
    SLICES "${slices}/func.wrap.ref.slice"
)
# Every marked item of a scaffolded header, the one in the class included.
header_expand_add_case(
    function_ref_all
    INPUT "${scaffolded}"
    SLICES "${slices}/func.wrap.ref.slice"
)
# Two descriptions with no declaration in one section: each `\asdraft` under an
# `\itemdescr` takes the draft's of the same place among them. The header is
# the one `header conform --insert` writes of the made-up [gad].
header_expand_add_case(
    bare_itemdescr
    INPUT
        "${PROJECT_SOURCE_DIR}/tests/header_conform/cases/bare_itemdescr/expected.hpp"
    SLICES "${slices}/bare.itemdescr.slice"
)
# A section's prose with a blank line under it and a class directly after: it
# is the section's, not the class's.
header_expand_add_case(
    prose_before_class
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/cases/prose_before_class/input.hpp"
    SLICES "${slices}/bare.itemdescr.slice"
)
