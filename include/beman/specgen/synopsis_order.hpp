// include/beman/specgen/synopsis_order.hpp                        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen — the order of a class synopsis's groups
// (docs/plans/spectidy-specread.md, part 3 and ruling `group-table`).
//
// A class synopsis in the Standard sets its members out in groups, each under
// a `// \ref{stable}, title` comment, and the groups come in a stereotyped
// order: constructors, destructor, assignment, swap, and so on. Nothing in the
// draft's tooling checks it, and [structure.specifications]/2 and the editors'
// style guide state it differently; the order here is the one table that the
// validator's Note and `specgen header tidy` both read, so the two cannot
// disagree and a change of mind is one edit. Clang-free: it reads text.
#ifndef BEMAN_SPECGEN_SYNOPSIS_ORDER_HPP
#define BEMAN_SPECGEN_SYNOPSIS_ORDER_HPP

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::synopsis_order {

// Where a group of this title goes among the groups the table knows, lower
// first; nothing for a title in no row, which keeps its place. Compared
// without regard to case or the space around it.
std::optional<std::size_t> group_rank(std::string_view title);

// A group's heading: the comment line `// \ref{stable}, title` of a header,
// which the IR's synopsis text holds as `// [stable], title`.
struct Group {
    std::string stable;
    std::string title;

    friend bool operator==(const Group&, const Group&) = default;
};

// The group a line of a synopsis opens, if it is a group's heading.
std::optional<Group> group_heading(std::string_view line);

// A group that comes after one the table puts later.
struct Misplaced {
    Group group; // the one out of place
    Group after; // the group before it that the table puts after it

    friend bool operator==(const Misplaced&, const Misplaced&) = default;
};

// The groups of a synopsis that are out of the table's order: each group
// that follows, in its own class body, a group of a later rank. Groups of
// titles the table does not know are passed over. A synopsis may hold several
// classes; a line set less deeply than a group's heading ends that class.
std::vector<Misplaced> misplaced_groups(std::string_view synopsis);

} // namespace beman::specgen::synopsis_order

#endif // BEMAN_SPECGEN_SYNOPSIS_ORDER_HPP
