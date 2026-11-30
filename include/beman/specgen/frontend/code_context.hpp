// include/beman/specgen/frontend/code_context.hpp                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// What it takes to turn a range of the source into the code the document
// shows (design §3.5, §4.1): where the text is read from, and how it is
// respelled. The four travel together through every derivation and every
// extraction, so they travel as one value (issue #447).

#ifndef BEMAN_SPECGEN_FRONTEND_CODE_CONTEXT_HPP
#define BEMAN_SPECGEN_FRONTEND_CODE_CONTEXT_HPP

#include <clang/AST/DeclBase.h>
#include <clang/Basic/LangOptions.h>
#include <clang/Basic/SourceManager.h>

#include <map>
#include <set>
#include <string>

namespace beman::specgen::frontend {

// A view: it owns nothing, and what it refers to outlives it. One is built
// for a translation unit once its pre-passes have run (build_document.cpp).
// A function that needs one of the four spelled differently for the calls it
// makes builds its own from this one, as attach_function does for a
// definition whose parameters are renamed.
struct CodeContext {
    const clang::SourceManager& sm;
    const clang::LangOptions&   lang_opts;
    // The namespaces whose qualifiers are dropped from written code
    // (directive_sets.hpp).
    const std::set<std::string>& ns_drop_set;
    // The exposition-only declarations, each with the name the document
    // spells it by (directive_sets.hpp).
    const std::map<const clang::Decl*, std::string>& expos_set;
};

} // namespace beman::specgen::frontend

#endif // BEMAN_SPECGEN_FRONTEND_CODE_CONTEXT_HPP
