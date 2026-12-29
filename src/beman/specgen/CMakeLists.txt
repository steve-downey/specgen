# src/beman/specgen/CMakeLists.txt                                 -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# The specgen core (clang-free): semantic IR, docblock grammar, lowering
# between them, and the serializers under backend/.
# These translation units make beman.specgen a compiled library.
target_sources(
    beman.specgen
    PRIVATE
        baseline_tree.cpp
        code_tokens.cpp
        ir.cpp
        ir_json.cpp
        docblock.cpp
        docblock_writer.cpp
        markers.cpp
        rsec.cpp
        section_markers.cpp
        lower.cpp
        conjuncts.cpp
        depfile.cpp
        diff.cpp
        draft_import.cpp
        inherit.cpp
        pairing.cpp
        document_build.cpp
        fragments.cpp
        span_sentinels.cpp
        synopsis_check.cpp
        synopsis_edits.cpp
        synopsis_order.cpp
)

add_subdirectory(backend)
add_subdirectory(validate)
