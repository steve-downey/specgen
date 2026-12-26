// include/beman/specgen/split_inline/draft_sections.hpp  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header conform` -- the pass that writes the draft's `\rSec`
// sections after a class (docs/plans/spectidy-specread.md, part 4, the
// scaffold; ruling of 2026-12-26).
//
// `generate --inherit-draft` pairs an `\asdraft` item with the draft's
// inside the section of the same stable name, found from the top down, so a
// class's definitions want the draft's sections around them, nested as the
// draft nests them: the subclauses its groups name, and those that enclose
// them (`DraftSynopsis::outline`). The headers are
// `// \rSecN[stable]{Title}` at the draft's depths. A group's header goes
// above the first of the class's out-of-line definitions of its members; a
// group with none gets an empty section after the group before it in the
// draft; the enclosing subclauses' go above them all. A class with no
// definition gets them after its closing brace.
//
// A class that has a header for any of those subclauses already is left
// alone: its sections are the author's, and `header tidy` places and orders
// them. One whose definitions of a group are not together is reported, and
// gets none.
//
// Text over a description of where things are, as group_order is.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_DRAFT_SECTIONS_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_DRAFT_SECTIONS_HPP

#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// The edits that write the headers in `source`, one report
// (`Rewrite::refusals`) for each class refused, and in `moved` how many
// headers are written.
Rewrite write_sections(std::string_view                     source,
                       const std::vector<ClassBody>&        classes,
                       const std::vector<MemberDefinition>& definitions,
                       const std::vector<DraftSynopsis>&    drafts);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_DRAFT_SECTIONS_HPP
