// tools/specgen/scaffold.hpp                                      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// What `specgen header conform -o` writes into a header, as `specgen header
// new` uses it too: the draft's `\\ref` groups, its members with `--insert`,
// their stubs and sections, the `\\asdraft` markers, and the draft's order
// with `--reorder` (docs/plans/spectidy-specread.md, parts 4 and 5).

#ifndef BEMAN_SPECGEN_TOOLS_SPECGEN_SCAFFOLD_HPP
#define BEMAN_SPECGEN_TOOLS_SPECGEN_SCAFFOLD_HPP

#include <beman/specgen/frontend/parse_header.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/insert_members.hpp>

#include <clang/Frontend/ASTUnit.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::driver {

// The draft's class synopses in a document read from it, each with the
// items that describe its members and the subclauses of its groups.
// A report in the draft's words: the importer's stand-in for `see below` in
// a listing's text is not what the draft prints.
std::string as_the_draft_says(std::string_view report);

std::vector<split_inline::DraftSynopsis> draft_synopses(const ir::Document& draft);

// The subclauses of a document read from the draft, a subclause before those
// under it, each with its descriptions with no declaration, less those of
// `excluded` and what is under them.
std::vector<split_inline::DescribedSection> described_sections(const ir::Document&             draft,
                                                               const std::vector<std::string>& excluded = {});

struct Scaffold {
    bool insert     = false; // write the draft's members a class lacks
    bool reorder    = false; // put a class's members into the draft's order
    bool fill_empty = false; // with insert: a class with no member function takes them all
    bool located    = true;  // a report names the header and a line of it
    // The caller writes the sections the classes lead to none of
    // (`split_inline::place_sections`).
    bool sections_follow = false;
    // Where the reports go, a line each, for the caller to print; standard
    // error when there is nowhere.
    std::vector<std::string>* said = nullptr;
};

// `source`, the text of the header at `path` that `ast` was parsed from,
// scaffolded against `drafts`; nothing, and the reason said, when what
// would be written does not declare what the header does. Each report is
// said as `program` and counted in `found`.
std::optional<std::string> scaffold(std::string_view                                program,
                                    const std::string&                              path,
                                    const frontend::ParseOptions&                   options,
                                    std::string_view                                source,
                                    clang::ASTUnit&                                 ast,
                                    const std::vector<split_inline::DraftSynopsis>& drafts,
                                    const Scaffold&                                 how,
                                    std::size_t&                                    found);

} // namespace beman::specgen::driver

#endif // BEMAN_SPECGEN_TOOLS_SPECGEN_SCAFFOLD_HPP
