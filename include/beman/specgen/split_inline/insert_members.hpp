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

#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <string>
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
// with `Options::only_body`); and a described one that is not C++ is left to
// `verbatim_items`, and not reported.
//
// With `fill_empty`, a class that declares no member function has nothing
// to place one by and takes them all, in the draft's order, before its
// closing brace: the class `specgen header new` writes.
Rewrite insert_members(std::string_view                  source,
                       const std::vector<ClassBody>&     classes,
                       const std::vector<DraftSynopsis>& drafts,
                       bool                              stubs      = false,
                       bool                              fill_empty = false);

// The class of the draft's synopsis with no member function: its head as the
// draft writes it, an access specifier where the draft's class is a `class`,
// the alias declarations of its public parts, each on a line, and its
// closing brace. No text when the head is not C++ as
// written; and a report for that, and for each member left out because it is
// not C++ or is `unparsed`.
struct Shell {
    std::string              text;
    std::vector<std::string> reports;
};
Shell class_shell(const DraftSynopsis& draft);

// A described declaration of the draft's that is not C++ as written, which a
// class lacks: what `insert_members` cannot write into the class. It is
// written after the class instead, as a detached item
// (ruling of 2026-12-26):
//
//   //! \asdraft
//   //! \verbatim-itemdecl
//   //! R operator()(ArgTypes... args) const noexcept(@\placeholder{noex}@);
//
// with the declaration as the draft's item has it.
//
// An item of the draft's is one item of the header's, so where one of an
// item's declarations is not C++ the whole item is detached: its C++
// declarations are listed with it, and `insert_members` writes them into
// the class as declarations alone, with no stub and no marker (ruling of
// 2026-12-26, fourth round).
struct Detached {
    std::string stable; // the subclause of its group; empty when it is in none
    std::string block;  // the lines above, each ended by a newline
    unsigned    line = 0;
    std::string shown; // "<class>: `<declaration>` <what is not C++>", for a report
    // Which of the drafts it is of, its number among that draft's items
    // (`DraftSynopsis::item_of`), and that of the first item of its group.
    std::size_t draft = 0;
    std::size_t item  = 0;
    std::size_t begin = 0;
};
std::vector<Detached> verbatim_items(std::string_view                  source,
                                     const std::vector<ClassBody>&     classes,
                                     const std::vector<DraftSynopsis>& drafts);

// The members of the draft's synopsis, as `draft_members` numbers them, that
// are of an item with a declaration that is not C++: those a detached item
// describes.
std::vector<std::size_t> detached_members(const DraftSynopsis& draft, const DraftMembers& members);

// The edits that write into `source` what of the draft's stands after a class
// and is no definition: each of `items` (`verbatim_items`), and each of the
// drafts' descriptions with no declaration (`DraftSynopsis::bare`) as a
// detached docblock, a run of running prose as
//
//   //! \asdraft
//
// and an `itemdescr` as
//
//   //! \itemdescr
//   //! \asdraft
//
// Each goes in the `// \rSecN[stable]` section of its subclause, at its place
// in the draft's order: under the section's header where the draft has nothing
// before it there, and otherwise above the first of the definitions, among
// those of the section, of the items the draft has after it, or at the
// section's end; and in the draft's order among those the section has.
// With `sections_follow`, a description whose section is lacked is not
// reported: `place_sections` writes the section.
//
// An item the source has, as written, is not written again; and a section that
// has as many detached docblocks of a kind as the draft has such descriptions
// up to this one has it already. A report for each item and each `itemdescr`
// whose section `source` lacks, and one for the prose of such a section.
Rewrite place_undeclared(std::string_view                     source,
                         const std::vector<ClassBody>&        classes,
                         const std::vector<MemberDefinition>& definitions,
                         const std::vector<DraftSynopsis>&    drafts,
                         const std::vector<Detached>&         items,
                         bool                                 sections_follow = false);

// A subclause of the draft that was asked for, or one under it, with what of
// it has no declaration.
struct DescribedSection {
    std::string stable;
    std::string title;
    int         depth = 0; // the N of its `\rSecN`
    // Its own descriptions with no declaration, in order: whether each is
    // running prose, and not an `itemdescr`.
    std::vector<bool> prose = {};
    // It, or a subclause under it, has an `itemdescr` with no `itemdecl`.
    bool describes = false;
};

// The edits that write into `text`, a header `specgen header new` has
// scaffolded, the sections of `sections` that have an `itemdescr` with no
// `itemdecl` and that no class of the draft's led to. `sections` are in the
// draft's order, a subclause before those under it. A section the text lacks
// is written where that order puts it, with its `// \rSecN` header, and, for
// one with an `itemdescr` of its own, its running prose and descriptions as
// `place_undeclared` writes them; a section with such a description under it
// and none of its own has its header alone. A section the text has, with
// neither written, takes them under its header.
Rewrite place_sections(std::string_view text, const std::vector<DescribedSection>& sections);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_INSERT_MEMBERS_HPP
