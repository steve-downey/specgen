# tests/beman/specgen/frontend/CMakeLists.txt                      -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Front-end tests. They need LLVM, which every build has, and the
# parent guards before add_subdirectory(frontend).
foreach(
    component
    build_document
    interleave
    document
    synopsis
    template
    attach
    base_members
    macro_spellings
    markers
    aliases
    class_at
    class_description
    leading_description
    constraints
    conditional_equiv
    equiv
    expos_uses
    expos_static_items
    header_synopsis
    index
    mandates
    build_failure
    compile_args
    decl_projections
    declaration_masks
    docblock_lookup
    document_files
    file_views
    parse_header
    qualifiers
    crash_handler
    draft_format
    smoke_check
    diagnostics
    doxygen
    expos_spellings
    merged_twins
    record_members
    requires_clauses
    synopsis_extraction
    itemdecl
    class_head_mandates
    inclass_items
    coverage_roster
    directive_sets
    foreign_names
    body_uses
    classify
    code_context
    declaration_trace
    source_files
    source_file
)
    add_executable(beman.specgen.tests.frontend.${component})
    target_sources(
        beman.specgen.tests.frontend.${component}
        PRIVATE ${component}.test.cpp
    )
    target_link_libraries(
        beman.specgen.tests.frontend.${component}
        PRIVATE beman::specgen.frontend Catch2::Catch2WithMain
    )
    # interleave.test.cpp reads the hand-curated corpus header (decision hermetic-corpus); point
    # it at the corpus directory instead of hard-coding a relative path that
    # would depend on the test's working directory.
    target_compile_definitions(
        beman.specgen.tests.frontend.${component}
        PRIVATE BEMAN_SPECGEN_CORPUS_DIR="${PROJECT_SOURCE_DIR}/tests/corpus"
    )
    catch_discover_tests(beman.specgen.tests.frontend.${component})
endforeach()
