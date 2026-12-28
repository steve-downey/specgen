// include/beman/specgen/split_inline/expand_as_draft.hpp -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header expand` -- the pass that writes the draft's description
// where an `\asdraft` stood for it (docs/plans/spectidy-specread.md, part 6):
// the `//! \asdraft` line of a docblock becomes the description as docblock
// markup, so the paper that changes the item has its words to change.
//
// A first cut, with these limits. The docblock is `//!` lines, and what it
// holds beside the `\asdraft` line is nothing, an `\itemdescr`, or a
// `\verbatim-itemdecl` and its declaration after it: a docblock with markup of its own is the
// author's wording over the draft's, and is left with a report, as is one
// whose description says nothing.
//
// Text over a description of where things are, as the other passes are. The
// description is the caller's to find and to write as markup
// (docblock_writer.hpp).

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_EXPAND_AS_DRAFT_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_EXPAND_AS_DRAFT_HPP

#include <beman/specgen/split_inline/rewrite.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// One docblock to expand.
struct Expansion {
    unsigned    begin = 0; // the docblock's markup, from its first `//!`
    unsigned    end   = 0;
    std::string name;   // the item, as a report names it
    std::string markup; // its description as docblock markup, undecorated
};

// The edits that put each description where its `\asdraft` line is, at that
// line's indentation. `moved` counts the docblocks expanded; one that is not
// is a refusal, at the line of its docblock.
Rewrite expand_as_draft(std::string_view source, const std::vector<Expansion>& expansions);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_EXPAND_AS_DRAFT_HPP
