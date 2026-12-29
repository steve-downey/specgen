# tests/beman/specgen/split_inline/CMakeLists.txt                  -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# The split_inline rewrite's own tests, one file a header: the edit list and
# its application (edits), which need no Clang, and the planner (rewrite),
# which parses each case's snippet and reads the plan it gets. Whole
# conversions are the cases under tests/split_inline, which run the
# executable.
foreach(
    component
    definition_order
    draft_marks
    expand_as_draft
    draft_sections
    edits
    group_headings
    group_order
    insert_members
    member_order
    qualify_std
    rewrite
    section_order
    shape
)
    add_executable(beman.specgen.tests.split_inline.${component})
    target_sources(
        beman.specgen.tests.split_inline.${component}
        PRIVATE ${component}.test.cpp
    )
    target_link_libraries(
        beman.specgen.tests.split_inline.${component}
        PRIVATE beman::specgen.split_inline Catch2::Catch2WithMain
    )
    catch_discover_tests(beman.specgen.tests.split_inline.${component})
endforeach()
