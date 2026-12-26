// include/beman/specgen/split_inline/insert_members.hpp  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header conform --insert` -- the pass that writes the member
// functions the draft declares and a class does not into the class
// (docs/plans/spectidy-specread.md, part 4, "Insert").
//
// The members are the public ones of the draft's synopsis of the class that
// pair with none the class declares (group_headings.hpp). Each is written as
// the draft declares it, at the draft's position: after the member the class
// has for the draft's nearest one before it, or, when that one is in another
// group, above the first member the class has of its own group; with a
// heading of its own, after the nearest one before it, when the class has no
// member of its group at all.
//
// A declaration the draft does not write in C++ (`see below`, a placeholder,
// an exposition-only name) is reported and not written, and so is one the
// class has nothing to place by. Only declarations are written here: the
// definitions are another pass's.
//
// Text over a description of where things are, as group_order is.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_INSERT_MEMBERS_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_INSERT_MEMBERS_HPP

#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// The edits that write the declarations into `classes` in `source`, one
// report (`Rewrite::refusals`) for each that is not written, and in `moved`
// how many are.
//
// With `stubs`, a member the draft describes, and neither defaults nor
// deletes, is written as a definition with the body `kStubBody` under
// `//! \asdraft`, for the caller to move out of the class (`plan_rewrite`
// with `Options::only_body`).
Rewrite insert_members(std::string_view                  source,
                       const std::vector<ClassBody>&     classes,
                       const std::vector<DraftSynopsis>& drafts,
                       bool                              stubs = false);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_INSERT_MEMBERS_HPP
