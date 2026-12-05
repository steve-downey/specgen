// include/beman/specgen/frontend/code_context.hpp                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// What it takes to turn a range of the source into the code the document
// shows (design §3.5, §4.1): where the text is read from, what of it the
// preprocessor skipped, and how it is respelled. They travel together through every derivation and every
// extraction, so they travel as one value (issue #447).

#ifndef BEMAN_SPECGEN_FRONTEND_CODE_CONTEXT_HPP
#define BEMAN_SPECGEN_FRONTEND_CODE_CONTEXT_HPP

#include <beman/specgen/frontend/file_views.hpp>

#include <clang/AST/DeclBase.h>
#include <clang/Basic/LangOptions.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>

#include <map>
#include <set>
#include <string>

namespace beman::specgen::frontend {

// Where the text is read from: the SourceManager and the LangOptions it is
// lexed under, which every offset computation needs together, and the offset
// arithmetic over them spelled once (issue #447). A view, like CodeContext.
// A function that reads source text and respells nothing takes one of these;
// a function that respells takes the CodeContext, which is one.
struct Source {
    const clang::SourceManager& sm;
    const clang::LangOptions&   lang_opts;

    // The offset of `loc` in the file it is in. A macro location is in no
    // file, so a caller that may hold one asks for file_offset instead.
    unsigned offset(clang::SourceLocation loc) const { return sm.getDecomposedLoc(loc).second; }
    // The offset of the file location `loc` is at or expands from.
    unsigned file_offset(clang::SourceLocation loc) const { return offset(sm.getFileLoc(loc)); }
    // The location just past the token that starts at `loc`.
    clang::SourceLocation end_of_token(clang::SourceLocation loc) const {
        return clang::Lexer::getLocForEndOfToken(loc, 0, sm, lang_opts);
    }
    // The offset just past the token that starts at `loc`.
    unsigned token_end(clang::SourceLocation loc) const { return offset(end_of_token(loc)); }
};

// A view: it owns nothing, and what it refers to outlives it. One is built
// for a translation unit once its pre-passes have run (build_document.cpp).
// A function that needs one of them spelled differently for the calls it
// makes builds its own from this one, as attach_function does for a
// definition whose parameters are renamed.
struct CodeContext : Source {
    // The namespaces whose qualifiers are dropped from written code
    // (directive_sets.hpp).
    const std::set<std::string>& ns_drop_set;
    // The exposition-only declarations, each with the name the document
    // spells it by (directive_sets.hpp).
    const std::map<const clang::Decl*, std::string>& expos_set;
    // The ranges the preprocessor skipped, which an `\effects-equiv` body
    // keeps as written (file_views.hpp).
    const SkippedRanges& skipped;
    // The specifier macros, each mapped to its expansion
    // (macro_spellings.hpp). A declaration is written with them expanded
    // before it is formatted, so that its line is wrapped at the width the
    // wording has (issue #488).
    const std::map<std::string, std::string>& specifier_macros;
};

} // namespace beman::specgen::frontend

#endif // BEMAN_SPECGEN_FRONTEND_CODE_CONTEXT_HPP
