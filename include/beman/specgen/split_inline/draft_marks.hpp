// include/beman/specgen/split_inline/draft_marks.hpp     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header conform` -- the pass that writes `//! \asdraft` on the
// member definitions the draft describes (docs/plans/spectidy-specread.md,
// part 4, the scaffold).
//
// A member function of a class is paired with the draft's declaration of it
// (group_headings.hpp), and that declaration with the draft's item of it. A
// member the draft describes takes the draft's description with `\asdraft`,
// which is written on its definition outside the class, directly above it,
// when it has no docblock: one that is there is never rewritten. A member
// with no definition outside the class is reported, and nothing is written
// inside the class.
//
// Text over a description of where things are, as group_order is.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_DRAFT_MARKS_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_DRAFT_MARKS_HPP

#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// The edits that write the markers in `source`, one report
// (`Rewrite::refusals`) for each described member with no definition to
// mark, and in `moved` how many markers are written.
Rewrite mark_as_draft(std::string_view                     source,
                      const std::vector<ClassBody>&        classes,
                      const std::vector<MemberDefinition>& definitions,
                      const std::vector<DraftSynopsis>&    drafts);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_DRAFT_MARKS_HPP
