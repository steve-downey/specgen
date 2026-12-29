# src/beman/specgen/split_inline/CMakeLists.txt                    -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# The split_inline rewrite (docs/plans/split-inline.md): in-class member
# definitions to out-of-line form, as a list of edits over a parsed header.
# Its own library, like the front end it builds on, so the executable under
# tools/split_inline and the tests under tests/beman/specgen/split_inline link
# one thing. Reaches Clang, so it is outside the module umbrella as the front
# end is.
add_library(beman.specgen.split_inline STATIC)
add_library(beman::specgen.split_inline ALIAS beman.specgen.split_inline)

target_sources(
    beman.specgen.split_inline
    PRIVATE
        command.cpp
        definition_order.cpp
        edits.cpp
        draft_marks.cpp
        expand_as_draft.cpp
        draft_sections.cpp
        group_headings.cpp
        group_order.cpp
        insert_members.cpp
        qualify_std.cpp
        member_order.cpp
        rewrite.cpp
        section_order.cpp
        shape.cpp
)
target_sources(
    beman.specgen.split_inline
    PUBLIC
        FILE_SET HEADERS
            BASE_DIRS "${PROJECT_SOURCE_DIR}/include"
            FILES
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/command.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/definition_order.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/draft_marks.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/expand_as_draft.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/draft_sections.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/edits.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/group_headings.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/group_order.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/insert_members.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/qualify_std.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/member_order.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/rewrite.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/section_order.hpp"
                "${PROJECT_SOURCE_DIR}/include/beman/specgen/split_inline/shape.hpp"
)
target_link_libraries(
    beman.specgen.split_inline
    PUBLIC beman::specgen.frontend beman::specgen
)
target_compile_features(beman.specgen.split_inline PUBLIC cxx_std_26)

# Match the LLVM build's RTTI setting, exactly as the front end does: against
# a no-RTTI LLVM (the official release binaries CI links), the typeinfo our
# `llvm::Expected` uses emit references base-class typeinfo the LLVM
# libraries never define, and the Debug link fails on
# `typeinfo for llvm::ErrorInfoBase`.
if(NOT LLVM_ENABLE_RTTI)
    target_compile_options(beman.specgen.split_inline PRIVATE -fno-rtti)
endif()
