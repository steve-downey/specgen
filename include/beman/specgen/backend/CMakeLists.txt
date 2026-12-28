# include/beman/specgen/backend/CMakeLists.txt                     -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

target_sources(
    beman.specgen
    PUBLIC
        FILE_SET HEADERS
            FILES
                code_spans.hpp
                draft_edit.hpp
                draft_spans.hpp
                element_label.hpp
                equation_refs.hpp
                indent_lines.hpp
                iref_spacing.hpp
                render_fold.hpp
                section_title.hpp
                tied_text.hpp
                latex.hpp
                mpark.hpp
                org.hpp
)
