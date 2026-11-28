// include/beman/specgen/split_inline/edits.hpp           -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// split_inline -- the edit list a rewrite is planned as, and its application
// (docs/plans/split-inline.md). plan_rewrite (rewrite.hpp) answers with a
// list of byte-range edits over the main file's text; apply_edits turns the
// list into the converted header. Nothing here reaches Clang, so the edit
// list can be inspected and its application tested without it.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_EDITS_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_EDITS_HPP

#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// Replace the bytes [begin, end) of the main file with `text`. An insertion
// has begin == end. Edits never overlap; several insertions at one offset
// apply in list order.
struct Edit {
    unsigned    begin = 0;
    unsigned    end   = 0;
    std::string text;
};

// A byte range of the converted text.
struct Span {
    unsigned begin                         = 0;
    unsigned end                           = 0;
    bool     operator==(const Span&) const = default;
};

// `source` with `edits` applied, and where each *insertion* (an edit with
// begin == end: a definition block, a section header) landed in the result.
struct Applied {
    std::string       text;
    std::vector<Span> inserted;
};
Applied     apply_edits_tracked(std::string_view source, const std::vector<Edit>& edits);
std::string apply_edits(std::string_view source, const std::vector<Edit>& edits);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_EDITS_HPP
