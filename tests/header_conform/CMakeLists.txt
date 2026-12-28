# tests/header_conform/CMakeLists.txt                              -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# `specgen header conform` (docs/plans/spectidy-specread.md, part 4): a header
# beside the draft's subclauses. Each case is a header, the subclauses it is
# compared with, and the report, which is the command's standard error.

# header_conform_add_case(<case> SECTIONS <stable-name>... SLICES <file>...
#                         [STATUS <n>] [SCAFFOLD] [INSERT] [REORDER] [DRY]
#                         [INPUT <path>])
#
# Registers `header_conform.<case>`: `cases/<case>/input.hpp` against the
# SECTIONS of the draft pieces SLICES, the report compared with
# `cases/<case>/expected.stderr`. STATUS is the exit status required, 1 by
# default: a case is ordinarily a header that does not conform yet. SCAFFOLD
# runs the command with `-o -` and compares what it writes with
# `cases/<case>/expected.hpp`, and requires a second run over that file to
# write it again; INSERT is SCAFFOLD with `--insert`, and REORDER with
# `--reorder`. DRY, with INSERT or REORDER, gives the option and no `-o`:
# nothing is written, and the report alone is compared. INPUT is another case's
# header.
function(header_conform_add_case case)
    cmake_parse_arguments(
        ARG
        "SCAFFOLD;INSERT;REORDER;DRY"
        "STATUS;INPUT"
        "SECTIONS;SLICES"
        ${ARGN}
    )
    if(NOT DEFINED ARG_STATUS)
        set(ARG_STATUS 1)
    endif()
    set(case_dir "${CMAKE_CURRENT_SOURCE_DIR}/cases/${case}")
    set(input "${case_dir}/input.hpp")
    if(ARG_INPUT)
        set(input "${ARG_INPUT}")
    endif()
    set(scaffold "")
    if(ARG_SCAFFOLD OR ARG_INSERT OR ARG_REORDER)
        set(scaffold "-DEXPECTED_HEADER=${case_dir}/expected.hpp")
    endif()
    if(ARG_INSERT)
        list(APPEND scaffold "-DEXTRA_OPTIONS=--insert")
    endif()
    if(ARG_REORDER)
        list(APPEND scaffold "-DEXTRA_OPTIONS=--reorder")
    endif()
    if(ARG_DRY)
        list(REMOVE_AT scaffold 0)
        list(APPEND scaffold "-DDRY=ON")
    endif()
    add_test(
        NAME header_conform.${case}
        COMMAND
            ${CMAKE_COMMAND} "-DSPECGEN=$<TARGET_FILE:specgen>"
            "-DINPUT=${input}" ${scaffold}
            "-DEXPECTED=${case_dir}/expected.stderr"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/${case}"
            "-DSECTIONS=${ARG_SECTIONS}" "-DSLICES=${ARG_SLICES}"
            "-DEXPECTED_STATUS=${ARG_STATUS}"
            "-DSTDLIB_ARG=${BEMAN_SPECGEN_TEST_STDLIB_ARG}" -P
            "${CMAKE_CURRENT_SOURCE_DIR}/run-case.cmake"
    )
endfunction()

set(slices "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices")

# A header part of the way to [func.wrap.ref]: members the draft has and the
# header does not, one the header has and the draft does not, a specifier that
# differs, and a class the draft's subclause has no synopsis of.
header_conform_add_case(
    function_ref
    SECTIONS func.wrap.ref
    SLICES "${slices}/func.wrap.ref.slice"
)
# The same header scaffolded: the draft's two groups headed in the class, the
# report unchanged.
header_conform_add_case(
    function_ref_scaffold
    SCAFFOLD
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/cases/function_ref/input.hpp"
    SECTIONS func.wrap.ref
    SLICES "${slices}/func.wrap.ref.slice"
)
# Members defined after the class: `\asdraft` on the definition the draft
# describes and no docblock is on; a docblock is left, and a member defined in
# the class is reported.
header_conform_add_case(
    function_ref_marks
    SCAFFOLD
    SECTIONS func.wrap.ref
    SLICES "${slices}/func.wrap.ref.slice"
)
# `--insert`: the draft's members the class lacks written into it, at the
# draft's places; the one the draft does not write in C++ reported.
header_conform_add_case(
    function_ref_insert
    INSERT
    SECTIONS func.wrap.ref
    SLICES "${slices}/func.wrap.ref.slice"
)
# The same without an output: the report and the status of the written run,
# and nothing written.
header_conform_add_case(
    function_ref_insert_dry
    INSERT
    DRY
    INPUT
        "${CMAKE_CURRENT_SOURCE_DIR}/cases/function_ref_insert/input.hpp"
    SECTIONS func.wrap.ref
    SLICES "${slices}/func.wrap.ref.slice"
)
# `--reorder`: the class's members into the order of the draft's synopsis,
# the heading of each group above its first; the header's own member with
# the one above it.
header_conform_add_case(
    function_ref_reorder
    REORDER
    SECTIONS func.wrap.ref
    SLICES "${slices}/func.wrap.ref.slice"
)
# `--reorder` across access specifiers, over a class made up for the case: a
# member the draft has in another part of the class goes there, with its
# comment, and is then ordered with that part's; for one the draft makes
# protected a `protected:` part is written, where the draft has it. What that
# puts right is not reported, and here it is everything.
header_conform_add_case(
    access_reorder
    REORDER
    STATUS 0
    SECTIONS acc.box
    SLICES "${CMAKE_CURRENT_SOURCE_DIR}/cases/access_reorder/acc.slice"
)
# Without an output too: what the reorder would put right is not reported.
header_conform_add_case(
    access_reorder_dry
    REORDER
    DRY
    STATUS 0
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/cases/access_reorder/input.hpp"
    SECTIONS acc.box
    SLICES "${CMAKE_CURRENT_SOURCE_DIR}/cases/access_reorder/acc.slice"
)
# A part written above members with no specifier over them, which keep their
# access by one written for them. Nothing is left to report: the member the
# draft declares private is found in the header, where it is private already.
header_conform_add_case(
    access_written
    REORDER
    STATUS 0
    SECTIONS acc.pod
    SLICES "${CMAKE_CURRENT_SOURCE_DIR}/cases/access_written/acc.slice"
)
# What `access_written` writes, compared again: the member the draft declares
# private, which is private now, is found there and nothing is reported.
header_conform_add_case(
    access_written_again
    STATUS 0
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/cases/access_written/expected.hpp"
    SECTIONS acc.pod
    SLICES "${CMAKE_CURRENT_SOURCE_DIR}/cases/access_written/acc.slice"
)
# `--insert` over a subclause with two descriptions that no declaration stands
# before, made up for the case: each written as a detached `\itemdescr` item,
# the first under the section's header and the second above the header's own
# definition, which the draft has it ahead of.
header_conform_add_case(
    bare_itemdescr
    INSERT
    STATUS 0
    SECTIONS gad
    SLICES "${slices}/bare.itemdescr.slice"
)
