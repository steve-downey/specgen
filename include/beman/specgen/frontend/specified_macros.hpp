// include/beman/specgen/frontend/specified_macros.hpp            -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The macros a header specifies: each `#define` with a `//! \specified`
// docblock directly above it. A header synopsis region that holds one writes
// it, as the draft writes [cerrno.syn]'s `#define errno see below`; every
// other macro is the implementation's own and stays out (issue #494).

#ifndef BEMAN_SPECGEN_FRONTEND_SPECIFIED_MACROS_HPP
#define BEMAN_SPECGEN_FRONTEND_SPECIFIED_MACROS_HPP

#include <beman/specgen/document_build.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/frontend/document_files.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Preprocessor.h>

#include <string>
#include <utility>
#include <vector>

namespace beman::specgen::frontend {

struct SpecifiedMacro {
    unsigned offset = 0; // the document offset of the directive's line
    // `#define NAME(params) replacement`, as written, the name a Macro span
    // and continued lines joined.
    beman::specgen::ir::CodeText code;
    // Where it was written, for a finding about it.
    unsigned    line = 0;
    std::string file;
};

struct SpecifiedMacros {
    std::vector<SpecifiedMacro> macros; // in document order
    // The marker docblocks, in document offsets: each belongs to its macro,
    // not to the document's wording.
    std::vector<std::pair<unsigned, unsigned>>              docblocks;
    std::vector<beman::specgen::document_build::Diagnostic> diagnostics;
};

// Every `#define` in the document's files with a markup docblock on the lines
// directly above it, a blank line not between them. A docblock that says
// anything but `\specified` is an Error: a macro has no wording of its own.
SpecifiedMacros collect_specified_macros(const clang::Preprocessor&  pp,
                                         const clang::ASTContext&    ctx,
                                         const clang::SourceManager& sm,
                                         const DocumentFiles&        doc);

} // namespace beman::specgen::frontend

#endif // BEMAN_SPECGEN_FRONTEND_SPECIFIED_MACROS_HPP
