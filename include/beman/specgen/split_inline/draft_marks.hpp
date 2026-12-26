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
// that is defaulted or deleted in the class can have no such definition, and
// takes the marker on its declaration there (ruling of 2026-12-26). Any
// other member with no definition outside the class is reported, and nothing
// else is written inside the class.
//
// Text over a description of where things are, as group_order is.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_DRAFT_MARKS_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_DRAFT_MARKS_HPP

#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <cstddef>
#include <optional>
#include <utility>
#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// Which of the declarations of the draft's synopsis an item describes, as
// indices into `synopsis_check::pair_members(draft.code, ...).synopsis`.
std::vector<std::size_t> described_members(const DraftSynopsis& draft);

// The same, each with the item that describes it, as an index into
// `draft.items`.
std::vector<std::pair<std::size_t, std::size_t>> describing_items(const DraftSynopsis& draft);

// Which of `body.functions` a definition is of: the last one that begins at
// or before where it is declared, in this class and not in one nested;
// nothing for a definition of another class's member.
std::optional<std::size_t> member_of(const ClassBody& body, const MemberDefinition& definition);

// Whether a member's declaration, as `member_declaration` gives it or as the
// draft shows it, is defaulted or deleted.
bool is_defaulted_or_deleted(std::string_view declaration);

// The edits that write the markers in `source`, one report
// (`Rewrite::refusals`) for each described member with no definition to
// mark, and in `moved` how many markers are written.
Rewrite mark_as_draft(std::string_view                     source,
                      const std::vector<ClassBody>&        classes,
                      const std::vector<MemberDefinition>& definitions,
                      const std::vector<DraftSynopsis>&    drafts);

// The draft describes several declarations in one item where they read
// alike (`operator->() const` and `operator->()`), and `generate
// --inherit-draft` pairs an item of the header with an item of the draft's:
// two definitions marked apart are two items, and the second finds nothing
// left to pair with. A definition with no docblock is of the item above it,
// so the edits here put the definitions of one item's declarations together,
// in the item's order, where the first of them stands, and leave the marker
// on the first alone. Only a definition whose docblock is the marker and
// nothing else is moved. `moved` is how many markers go.
Rewrite join_items(std::string_view                     source,
                   const std::vector<ClassBody>&        classes,
                   const std::vector<MemberDefinition>& definitions,
                   const std::vector<DraftSynopsis>&    drafts);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_DRAFT_MARKS_HPP
