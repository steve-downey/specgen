// include/beman/specgen/split_inline/definition_order.hpp -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header tidy` -- the pass that puts a class's out-of-line member
// definitions into the order of their declarations in the class body
// (docs/plans/spectidy-specread.md, part 3, "Order the definition region").
//
// A definition is its text and the comment lines directly above it, a `//!`
// docblock included; a `\rSec` section header is not part of one. Definitions
// with nothing but blank lines between them are a run, and a run is sorted by
// where each member is declared. A definition with nothing written above it that
// follows one with a docblock is of that one's item, as `generate` reads it, and the
// item moves as one, by where its first member is declared. Anything else between two definitions (a
// section header, a free function, a directive, a comment standing alone)
// ends the run, so a definition never leaves its section and nothing that is
// not a member definition moves.
//
// Like group_order, the pass is text over a description of where things are,
// tested without Clang; member_definitions is the half that reaches it.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_DEFINITION_ORDER_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_DEFINITION_ORDER_HPP

#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <clang/Frontend/ASTUnit.h>

#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// An out-of-line member definition of the main file, by byte offsets into it.
struct MemberDefinition {
    unsigned begin    = 0; // of its first token, template heads included
    unsigned end      = 0; // just past its last token
    unsigned declared = 0; // of its declaration in the class body
};

// The out-of-line member function definitions of the main file of `ast`, in
// the order they are written.
std::vector<MemberDefinition> member_definitions(clang::ASTUnit& ast);

// The text `definition` moves as: from the first of the comment lines
// directly above it (a section header is not one) to the end of its last
// line.
Span definition_block(std::string_view source, const MemberDefinition& definition);

// The edits that put each run of `definitions` in `source` into the order of
// their declarations, and in `moved` how many definitions change place.
Rewrite order_definitions(std::string_view source, const std::vector<MemberDefinition>& definitions);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_DEFINITION_ORDER_HPP
