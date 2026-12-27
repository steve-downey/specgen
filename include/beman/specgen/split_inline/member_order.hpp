// include/beman/specgen/split_inline/member_order.hpp    -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header conform --reorder` -- the pass that puts the member
// functions of a class into the order of the draft's synopsis of it
// (docs/plans/spectidy-specread.md, part 4), members within a group
// included, which `header tidy`'s table of groups cannot give.
//
// A member the draft gives another access than the part of the class it
// stands in goes first to the end of the first part of that access
// (`move_to_access`), with its comment and without what stands under it;
// for one whose access the class has no part of, the part is written where
// the draft's synopsis has it. Then the
// members between two access specifiers are ordered among themselves
// (`order_members`). What moves there is a member the draft's synopsis has, with the comment
// lines above it and whatever stands under it up to the next such member: a
// member the draft lacks travels with the one above it, and what stands above
// the first stays. A `// \ref{stable}, title` heading of a group goes above
// the first of the group's members; a blank line stands between groups and
// nowhere else among what moved, as in the draft's synopses. Such
// a run is left as written, with a report, when a non-static data member
// stands among what would move (their order is the class's layout and their
// initialization order) or a preprocessor directive does.
//
// Text over a description of where things are, as group_order is. Whether
// the result still parses is the caller's to check: a move that puts a use
// ahead of its declaration does not.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_MEMBER_ORDER_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_MEMBER_ORDER_HPP

#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// The edits that move each member function of `classes` in `source` that the
// draft's synopsis gives another access into the first part of the class
// with that access, or into a part written for it where the class has none,
// and in `moved` how many moved. `order_members` is for the text
// with these applied.
Rewrite move_to_access(std::string_view                  source,
                       const std::vector<ClassBody>&     classes,
                       const std::vector<DraftSynopsis>& drafts);

// The edits that order the members of `classes` in `source`, one report
// (`Rewrite::refusals`) for each run left as written, and in `moved` how many
// members change place.
Rewrite order_members(std::string_view                  source,
                      const std::vector<ClassBody>&     classes,
                      const std::vector<DraftSynopsis>& drafts);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_MEMBER_ORDER_HPP
