# tests/header_new/CMakeLists.txt                                  -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# `specgen header new` (docs/plans/spectidy-specread.md, part 5): the skeleton
# of a header from the draft's synopses. Each case is the subclauses, the
# namespace, the header written and the report.

# header_new_add_case(<case> SECTIONS <stable-name>... SLICES <file>...
#                     NAMESPACE <name> [STATUS <n>] [FILES <file>...]
#                     [OPTIONS <option>...])
#
# Registers `header_new.<case>`: the classes of SECTIONS of the draft pieces
# SLICES written in NAMESPACE; what the command writes under `-o -` compared
# with `cases/<case>/expected.out`, and its standard error with
# `cases/<case>/expected.stderr`. STATUS is the exit status required, 1 by
# default: the draft seldom writes all of a class in C++. With FILES, the
# command writes a header for each section into a directory, and each
# `<file>` there is compared with `cases/<case>/expected.<file>.out`. OPTIONS
# are given to the command as well.
function(header_new_add_case case)
    cmake_parse_arguments(
        ARG
        ""
        "STATUS;NAMESPACE"
        "SECTIONS;SLICES;FILES;OPTIONS"
        ${ARGN}
    )
    if(NOT DEFINED ARG_STATUS)
        set(ARG_STATUS 1)
    endif()
    set(case_dir "${CMAKE_CURRENT_SOURCE_DIR}/cases/${case}")
    add_test(
        NAME header_new.${case}
        COMMAND
            ${CMAKE_COMMAND} "-DSPECGEN=$<TARGET_FILE:specgen>"
            "-DCASE_DIR=${case_dir}" "-DNAMESPACE=${ARG_NAMESPACE}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/${case}"
            "-DSECTIONS=${ARG_SECTIONS}" "-DSLICES=${ARG_SLICES}"
            "-DEXPECTED_STATUS=${ARG_STATUS}"
            "-DSTDLIB_ARG=${BEMAN_SPECGEN_TEST_STDLIB_ARG}"
            "-DFILES=${ARG_FILES}" "-DOPTIONS=${ARG_OPTIONS}" -P
            "${CMAKE_CURRENT_SOURCE_DIR}/run-case.cmake"
    )
endfunction()

set(slices "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices")

# A class the draft heads in C++: its members in the class, a stub for each
# one a group's subclause describes, `std::` on what the draft names bare,
# and the headers of those names. `swap` is `noexcept(see below)` and is
# reported, and the friend `swap` that names it does not parse without it.
header_new_add_case(
    unexpected
    SECTIONS expected.unexpected
    SLICES "${slices}/expected.unexpected.slice"
    NAMESPACE beman::expected
)
# A class template and the explicit specialization it is derived from, which
# the draft has after it: both declared first, the specialization defined
# first, and each, having no groups, with its one section over its stubs.
header_new_add_case(
    bad_expected_access
    SECTIONS expected.bad expected.bad.void
    SLICES "${slices}/expected.bad.slice"
    NAMESPACE beman::expected
    STATUS 0
)
# The same after a class with groups: that class's stubs stay in its own
# sections, above the class that follows them.
header_new_add_case(
    unexpected_and_bad
    SECTIONS expected.unexpected expected.bad expected.bad.void
    SLICES "${slices}/expected.unexpected.slice" "${slices}/expected.bad.slice"
    NAMESPACE beman::expected
)
# A class whose head is not C++ (`cv`, `noex`): reported, and nothing written.
header_new_add_case(
    function_ref
    SECTIONS func.wrap.ref
    SLICES "${slices}/func.wrap.ref.slice"
    NAMESPACE beman::function_ref
)

# A header for each section, in a directory: the two specializations of one
# name in the one header, though each has a section of its own.
header_new_add_case(
    two_headers
    SECTIONS expected.unexpected expected.bad expected.bad.void
    SLICES "${slices}/expected.unexpected.slice" "${slices}/expected.bad.slice"
    NAMESPACE beman::expected
    FILES unexpected.hpp bad_expected_access.hpp
)

# Two classes that name each other, made up for the case: the first header
# includes the second, and the second declares the first's class, with a
# report, since two headers cannot include each other.
header_new_add_case(
    each_other
    SECTIONS cyc.a cyc.b
    SLICES "${CMAKE_CURRENT_SOURCE_DIR}/cases/each_other/cyc.slice"
    NAMESPACE beman::cyc
    FILES a.hpp b.hpp
)

# A class derived from a class of another header's, made up for the case: a
# declaration is not enough to derive from, so the base class's header is
# written first and included. The base leaves a type to the implementation,
# which is reported in the draft's words and not written, and names `size_t`,
# which the C library declares outside `std`: it is `std::size_t` here, with
# its header. The section of the
# derived class is given first: the order is the base classes', not the
# sections'.
header_new_add_case(
    derived_class
    SECTIONS der.derived der.base
    SLICES "${CMAKE_CURRENT_SOURCE_DIR}/cases/derived_class/der.slice"
    NAMESPACE beman::der
    FILES derived.hpp base.hpp
)

# The same with module units: one for each header, which includes it and
# exports its class, the derived class's importing the base's; and one for
# the namespace, which exports both.
header_new_add_case(
    modules
    SECTIONS der.derived der.base
    SLICES "${CMAKE_CURRENT_SOURCE_DIR}/cases/derived_class/der.slice"
    NAMESPACE beman::der
    OPTIONS --modules
    FILES
        derived.hpp
        base.hpp
        beman.der.derived.cppm
        beman.der.base.cppm
        beman.der.cppm
)

# Two headers that name each other's classes are one module unit, named for
# both, which is reported.
header_new_add_case(
    modules_each_other
    SECTIONS cyc.a cyc.b
    SLICES "${CMAKE_CURRENT_SOURCE_DIR}/cases/each_other/cyc.slice"
    NAMESPACE beman::cyc
    OPTIONS --modules
    FILES a.hpp b.hpp beman.cyc.a_b.cppm beman.cyc.cppm
)

# A subclause with two descriptions that no declaration stands before, made up
# for the case: each goes into its section as a detached `\itemdescr` item,
# under the section's header where nothing is before it, and otherwise above
# the definition it is ahead of.
header_new_add_case(
    bare_itemdescr
    SECTIONS gad
    SLICES "${slices}/bare.itemdescr.slice"
    NAMESPACE beman::gad
    STATUS 0
)

# Three described constructors the draft does not write in C++, ahead of,
# between and after two it does, made up for the case: each detached item goes
# at its place in the draft's order, among the definitions and the section's
# prose.
header_new_add_case(
    detached_order
    SECTIONS wid
    SLICES "${slices}/see.below.order.slice"
    NAMESPACE beman::wid
    STATUS 0
)

# A subclause with no class and two descriptions that no declaration stands
# before, with prose around them, made up for the case: its section is written
# with them; the sibling that has prose alone is not.
header_new_add_case(
    bare_requirements
    SECTIONS req
    SLICES "${slices}/bare.requirements.slice"
    NAMESPACE beman::req
    STATUS 0
)
