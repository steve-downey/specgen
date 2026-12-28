// include/beman/specgen/split_inline/group_headings.hpp  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header conform` -- the pass that writes the draft's `\ref` groups
// into a class body (docs/plans/spectidy-specread.md, part 4, the scaffold).
//
// The draft's synopsis of a class heads its members with group comments,
// `// [optional.ctor], constructors`. Each member function the class declares
// is paired with the draft's declaration of it, as the synopsis check pairs
// them, and so has the draft's group; the heading `// \ref{stable}, title` is
// written above the first run of a group's members, over the comment lines
// directly above the first of them. A member of a group that stands elsewhere,
// after another group has begun, is reported and left where it is: moving
// members is `--reorder`. A group the class already has a heading for is left
// alone, and so is every line that is there: the pass only inserts.
//
// The pass is text over a description of where the classes are, so that it
// can be tested without Clang; group_order's class_bodies is the half that
// reaches it.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_GROUP_HEADINGS_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_GROUP_HEADINGS_HPP

#include <beman/specgen/ir.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>
#include <beman/specgen/synopsis_check.hpp>
#include <beman/specgen/synopsis_order.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// A subclause of the draft that a class's sections reproduce: one a group of
// its synopsis names, or one that encloses such a subclause.
struct DraftSection {
    std::string stable;
    std::string title;
    int         depth = 0;     // the N of its `\rSecN`
    bool        group = false; // a group of the synopsis names it
};

// The draft's synopsis of the class of this name, the declarations of the
// draft's items that describe its members, and the subclauses of its groups
// with those that enclose them, in the draft's order.
//
// `unparsed` is what `specgen header new` found of the class: a declaration
// of the synopsis, on one line, that is C++ as the draft writes it and does
// not parse in the class as the header has it, and what Clang said of it.
struct Unparsed {
    std::string shown;
    std::string why;
};
// A description with no declaration among the items of the draft's that
// describe a class's members, or in a subclause that encloses theirs: a run
// of a subclause's running prose, which a header writes as a detached
// `\asdraft` docblock in the section of the subclause, or an `itemdescr`
// that no `itemdecl` stands before, written as a detached `\itemdescr` one.
struct DraftBare {
    std::string stable;      // the subclause it is in
    std::size_t ordinal = 0; // among those of its kind in that subclause
    // The numbers of the subclause's items (`DraftSynopsis::item_of`): the
    // first of them, the first that stands after this description, and one
    // past the last.
    std::size_t begin = 0;
    std::size_t next  = 0;
    std::size_t end   = 0;
    bool        prose = false; // running prose, and no `itemdescr`
};

// The number (`DraftSynopsis::item_of`) of the first item of the subclause
// of this stable name.
struct DraftStart {
    std::string stable;
    std::size_t item = 0;
};

struct DraftSynopsis {
    std::string               name;
    ir::CodeText              code;
    std::vector<ir::CodeText> items    = {};
    std::vector<DraftSection> outline  = {};
    std::vector<Unparsed>     unparsed = {};
    // Which item of the draft's each of `items` is a declaration of, as a
    // number that two declarations of one item share: the draft describes
    // `operator->() const` and `operator->()` once. Empty when each is an
    // item of its own.
    std::vector<std::size_t> item_of = {};
    // The subclause the synopsis is in, when it has no groups: the draft
    // describes the class's members there, so it is the one section of the
    // class's, and every member's. Empty for a synopsis with groups.
    std::string within = {};
    // Those of the subclauses `items` are of.
    std::vector<DraftBare> bare = {};
    // Where each of those begins among `items`.
    std::vector<DraftStart> starts = {};
};

// The item of the draft's that `draft.items[declaration]` is a declaration of.
inline std::size_t draft_item(const DraftSynopsis& draft, std::size_t declaration) {
    return declaration < draft.item_of.size() ? draft.item_of[declaration] : declaration;
}

// The template arguments a class's head gives its name, without white space:
// `<T&>` of `class optional<T&> {`, and nothing for a class that is no
// specialization. `text` is searched for a definition of `name`, a head that
// reaches a `{` and no `;`: the first one, or with `last` the last, which for
// a text cut off just past a class's opening brace is that class's.
std::string class_arguments(std::string_view text, std::string_view name, bool last = false);

// Whether the head of the definition of `name` in `code` holds something
// that is not C++ as written, a placeholder: `function_ref<R(ArgTypes...) cv
// noexcept(noex)>` stands for each of the specializations it describes.
bool head_is_pattern(const ir::CodeText& code, std::string_view name);

// The draft's synopsis of the class `body` is of in `source`: of the same
// name and the same template arguments, so that a partial specialization
// (`optional<T&>`) is not taken for the class template; failing that, for a
// specialization, one whose head is a pattern; nothing when the draft's
// subclauses have neither.
const DraftSynopsis*
draft_of(const std::vector<DraftSynopsis>& drafts, std::string_view source, const ClassBody& body);

// A member function's declaration as it stands in `source`: from `begin` up
// to its body, its member initializers' first brace or its semicolon,
// whichever is first outside parentheses.
std::string_view member_declaration(std::string_view source, unsigned begin, unsigned end);

// Where the member that begins at `at` starts as a block: the start of the
// comment lines directly above its line, never above `floor`, and never over
// a group's heading.
unsigned member_block_begin(std::string_view source, unsigned at, unsigned floor);

// The group the draft's synopsis has the declaration at `at` in: the last
// heading above it, unless an access specifier or the end of a class comes
// between, after which members are in no group.
std::optional<synopsis_order::Group> draft_group_at(std::string_view synopsis, std::size_t at);

// The member functions of a class beside the draft's synopsis of it: the
// declarations of both as the synopsis check reads them, and for each of
// `ClassBody::functions`, in that order, which of the draft's it is and the
// declaration on one line, as a report names it.
struct DraftMembers {
    synopsis_check::MemberPairs             paired;
    std::vector<std::optional<std::size_t>> draft_of;
    std::vector<std::string>                shown;
};
DraftMembers draft_members(std::string_view source, const ClassBody& body, const DraftSynopsis& draft);

// The edits that write the headings into `classes` in `source`, one report
// (`Rewrite::refusals`) for each member that is not with its group, and in
// `moved` how many headings are written.
Rewrite
head_groups(std::string_view source, const std::vector<ClassBody>& classes, const std::vector<DraftSynopsis>& drafts);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_GROUP_HEADINGS_HPP
