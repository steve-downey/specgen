// include/beman/specgen/frontend/classify.hpp                    -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// Stage 1 of the document build (decision document-build-stages): each raw
// declaration or comment, in document order, classified into a
// document_build::DocEvent. The only stage that touches a clang::Decl*.

#ifndef BEMAN_SPECGEN_FRONTEND_CLASSIFY_HPP
#define BEMAN_SPECGEN_FRONTEND_CLASSIFY_HPP

#include <beman/specgen/document_build.hpp>
#include <beman/specgen/frontend/code_context.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/frontend/attach.hpp>
#include <beman/specgen/frontend/build_failure.hpp>
#include <beman/specgen/frontend/compile_args.hpp>
#include <beman/specgen/frontend/declaration_masks.hpp>
#include <beman/specgen/frontend/directive_sets.hpp>
#include <beman/specgen/frontend/document_files.hpp>
#include <beman/specgen/frontend/file_views.hpp>
#include <beman/specgen/frontend/specified_macros.hpp>
#include <beman/specgen/frontend/synopsis_extraction.hpp>

#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Frontend/ASTUnit.h>

#include <expected>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::frontend {

// One offset-ordered raw item: either a still-typed top-level decl or a
// comment's raw text, collected before classify() (the pipeline's first
// stage) converts it to a document_build::DocEvent. Mirrors SourceItem,
// but keeps the clang::Decl* (SourceItem only keeps a formatted label) so
// classify() can dispatch on it. Not to be confused with
// document_build::DocEvent, classify's clang-free output.
struct RawItem {
    unsigned     offset = 0;
    clang::Decl* decl   = nullptr; // non-null: a decl event
    std::string  comment_text;     // decl == nullptr: a comment event
    // Non-null: a `#define` the header specifies (issue #494), neither a
    // declaration nor a comment.
    const SpecifiedMacro* macro = nullptr;
};

// The main-file byte ranges of raw comments some processed declaration
// consumed as its own docblock (top-level decls and class members alike).
// classify() consults this for every markup comment: attached, the block
// belongs to its declaration's event, so the comment's own RawItem must not
// produce a second node or report its findings twice (issues #4, #216).
using AttachedCommentRanges = std::vector<std::pair<unsigned, unsigned>>;

// What classify() knows about the translation unit an item is in: everything
// build_document() worked out before the first item is classified. A view,
// built once. A pre-pass result a new entity rule needs is a new member here,
// and reaches the rule without widening classify() or anything between the
// two (issue #447).
struct UnitContext {
    CodeContext          code;     // how written code is read and respelled
    SynopsisRules        synopsis; // what a class synopsis shows
    const DocumentFiles& doc;
    // The nested namespaces that render as interface (design §3.5, issue #209).
    const std::set<std::string>& specified_set;
    const AttachedCommentRanges& attached_comments;
    // The items built in the source files' parses (issue #149).
    const SourceMarkupMap& source_markup;
};

// The function `decl` declares at namespace scope, when it is a declaration
// without a body: the shape whose definition may be in a source file (issue
// #175). A member, a hidden friend and a definition are none of them it.
const clang::FunctionDecl* declared_free_function(const clang::Decl* decl);

beman::specgen::document_build::DocEvent classify(const RawItem& ev, const UnitContext& unit);

} // namespace beman::specgen::frontend

#endif // BEMAN_SPECGEN_FRONTEND_CLASSIFY_HPP
