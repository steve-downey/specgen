// include/beman/specgen/docblock_writer.hpp                       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen — the docblock writer: a description as the `//!` markup that reads
// back as it. The inverse of the docblock grammar (docs/architecture.md §4),
// and what `specgen header conform` and `specgen header expand` put above a
// declaration (docs/plans/spectidy-specread.md, part 1).
//
// One law: reading what was written gives the wording that was written, as
// the wording diff compares wording (`diff::compare` marks nothing). Where a
// description holds something a docblock cannot say, the writer says so in a
// finding and writes the nearest thing; it drops nothing silently.

#ifndef BEMAN_SPECGEN_DOCBLOCK_WRITER_HPP
#define BEMAN_SPECGEN_DOCBLOCK_WRITER_HPP

#include <beman/specgen/docblock.hpp>
#include <beman/specgen/ir.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::docblock_writer {

// Something in a description that the docblock grammar has no form for, or
// leaves to the front end. `construct` is one of a small fixed set of names,
// the same for every occurrence, so a census can count by it; `detail` is the
// occurrence.
struct Finding {
    std::string construct;
    std::string detail = {};

    friend bool operator==(const Finding&, const Finding&) = default;
};

struct Written {
    // The markup, one line per line, without comment decoration and without a
    // final newline. Empty for a description that says nothing.
    std::string          text;
    std::vector<Finding> findings = {};
};

// The description as docblock markup. Leading paragraphs first, then each
// element under its tag, in the order the description has them.
Written write_description(const ir::ItemDescr&);

// The description of an item as its docblock: that of `write_description`,
// after an `\itemdescr` line for one with no declaration
// (`ir::SpecItem::bare_itemdescr`), which is what makes the block a docblock
// of its own.
Written write_item(const ir::SpecItem&);

// A listing as its author would type it in a docblock: each span in the
// draft's own `@...@` escape, which is how the reader takes it back.
std::string write_listing(const ir::CodeText&);

// Markup as the `//!` lines of a header: each line after `//! `, a blank one
// as `//!` alone, every line after `indent` and ended by a newline.
std::string decorate(std::string_view markup, std::string_view indent = {});

// What a description becomes when it is written and read back.
struct RoundTrip {
    Written                          written;
    std::vector<grammar::Diagnostic> diagnostics; // the reader's, on what was written
    ir::ItemDescr                    read;        // what the reader made of it
    // The law: the wording diff of the description against `read` marks
    // nothing.
    bool same = false;
    // The law for what a docblock leaves to the front end: an exposition-only
    // name in a code inline is marked from the class the docblock is in, not
    // by the markup, so the description is compared with those marks off.
    // True of every description `same` is true of.
    bool same_given_names = false;
};

RoundTrip round_trip(const ir::ItemDescr&);

} // namespace beman::specgen::docblock_writer

#endif // BEMAN_SPECGEN_DOCBLOCK_WRITER_HPP
