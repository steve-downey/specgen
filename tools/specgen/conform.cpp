// tools/specgen/conform.cpp                                       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header conform`: a header against the draft's subclauses
// (docs/plans/spectidy-specread.md, part 4). This is the report: each class
// the header defines, beside the draft's synopsis of the class of that name,
// and what only one of them declares. It reads the header's declarations,
// as the synopsis `generate` extracts has them, and no markup. And, asked
// for an output, the first of the scaffold: the draft's `\ref` groups written
// into the classes (split_inline/group_headings.hpp). With `--insert` or
// `--reorder` the report leaves out what writing the header resolved.

#include "driver.hpp"
#include "scaffold.hpp"

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/option_table.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/frontend/build_document.hpp>
#include <beman/specgen/frontend/build_failure.hpp>
#include <beman/specgen/frontend/compile_args.hpp>
#include <beman/specgen/frontend/parse_header.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/split_inline/command.hpp>
#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/draft_marks.hpp>
#include <beman/specgen/split_inline/draft_sections.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/insert_members.hpp>
#include <beman/specgen/split_inline/member_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>
#include <beman/specgen/split_inline/shape.hpp>
#include <beman/specgen/synopsis_order.hpp>
#include <beman/specgen/synopsis_check.hpp>

#include <clang/Frontend/ASTUnit.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <format>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <print>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::driver {

namespace {

constexpr std::string_view kProgram = "specgen header conform";

struct Arguments {
    std::string              header;
    std::string              draft;
    std::vector<std::string> sections;
    std::string              output; // empty: the report alone
    bool                     in_place = false;
    bool                     insert   = false;
    bool                     reorder  = false;
    std::string              compile_commands_dir;
    bool                     no_compile_commands = false;
    std::vector<std::string> clang_args;
};

using Set = std::expected<void, std::string>;

constexpr foundation::option<Arguments> kOptions[]{
    {"--draft",
     "",
     "<dir>",
     "the working draft's `source` directory",
     [](Arguments& a, std::string_view value) -> Set {
         a.draft = value;
         return {};
     }},
    {"--section",
     "",
     "<stable-name>",
     "a subclause of the draft to compare the header\n"
     "with, and its subsections; may be given more than\n"
     "once",
     [](Arguments& a, std::string_view value) -> Set {
         a.sections.emplace_back(value);
         return {};
     }},
    {"-o",
     "",
     "<file>",
     "write <header> with the draft's `\\ref` group\n"
     "headings and `\\asdraft` markers to <file>; `-` is standard\n"
     "output. Without this or --in-place only the report\n"
     "is made, and nothing is written",
     [](Arguments& a, std::string_view value) -> Set {
         a.output = value;
         return {};
     }},
    {"--in-place",
     "",
     "",
     "write the headings into <header> itself",
     [](Arguments& a, std::string_view) -> Set {
         a.in_place = true;
         return {};
     }},
    {"--insert",
     "",
     "",
     "also write into each class the public member\n"
     "functions the draft declares and it does not",
     [](Arguments& a, std::string_view) -> Set {
         a.insert = true;
         return {};
     }},
    {"--reorder",
     "",
     "",
     "also put each class's member functions into the\n"
     "order of the draft's synopsis",
     [](Arguments& a, std::string_view) -> Set {
         a.reorder = true;
         return {};
     }},
    {"--compile-commands",
     "",
     "<dir>",
     "read compile flags for <header> from <dir>'s\ncompile_commands.json",
     [](Arguments& a, std::string_view value) -> Set {
         a.compile_commands_dir = value;
         return {};
     }},
    {"--no-compile-commands",
     "",
     "",
     "suppress the search for a compile_commands.json\n"
     "above <header>, which is otherwise done by default",
     [](Arguments& a, std::string_view) -> Set {
         a.no_compile_commands = true;
         return {};
     }},
    {"--", "", "<clang args>...", "pass these to Clang verbatim instead of consulting\nany compile_commands.json"},
    {"-h", "--help", "", "print this text and exit"},
};

std::string usage_text() {
    return std::format("usage: {} <header> --draft <dir> --section <stable-name>... [options] [-- <clang args>...]\n"
                       "\n"
                       "Compare the classes <header> defines with the draft's synopses of the classes\n"
                       "of the same names, in the subclauses given, and report what only one of them\n"
                       "declares and where a declaration both have differs in `constexpr`, `explicit`,\n"
                       "`noexcept`, `static`, `friend`, `= default` or `= delete`.\n"
                       "\n"
                       "With -o or --in-place, also write the header with a `// \\ref{{stable}}, title`\n"
                       "heading above the first run of each of the draft's groups of members, where the\n"
                       "class has none for the group yet, and `//! \\asdraft` above the definition\n"
                       "outside the class of each member the draft describes, where it has no docblock.\n"
                       "A member of a group that stands elsewhere, and a described member with no such\n"
                       "definition, are reported and left as they are. After a class that has none\n"
                       "of them, the draft's `// \\rSecN[stable]{{Title}}` section headers are written\n"
                       "around its definitions, which is where `generate --inherit-draft` looks for\n"
                       "what `\\asdraft` names. Only these comment lines are\n"
                       "inserted, and nothing is written unless the result parses and declares what\n"
                       "the header did.\n"
                       "\n"
                       "With --insert, the public member functions the draft declares and a class does\n"
                       "not are written into the class as the draft declares them, each after the\n"
                       "member before it in the draft or above the first of its group. One the draft\n"
                       "neither describes nor writes in C++ (`see below`, a placeholder), or that the class has\n"
                       "nothing to place by, is reported and not written. One the draft describes\n"
                       "also gets a definition after the class, under the section of its group, with\n"
                       "`//! \\asdraft` above it and the body `{{ std::unreachable(); }}`: a stub to\n"
                       "write over, with `#include <utility>` added where the header lacks it.\n"
                       "One the draft describes and does not write in C++ goes after the class as a\n"
                       "detached `//! \\asdraft` / `//! \\verbatim-itemdecl` item. The sections'\n"
                       "running prose is written as detached `//! \\asdraft` docblocks, and a\n"
                       "description of the draft's that has no declaration as a detached\n"
                       "`//! \\itemdescr` / `//! \\asdraft` item. Each of these goes into its section\n"
                       "where the draft has it, ahead of the definitions the draft has it ahead of.\n"
                       "\n"
                       "With --reorder, the member functions of a class between two access\n"
                       "specifiers are put into the order of the draft's synopsis, each with the\n"
                       "comment above it; a member the draft lacks goes with the one above it, and a\n"
                       "group's heading above the first of its members. A run with a data member or\n"
                       "a preprocessor directive among what would move is reported and left as\n"
                       "written. Before that, a member the draft gives another access goes to the\n"
                       "first part of the class with that access, or to one written for it.\n"
                       "\n"
                       "With --insert or --reorder, the report and the exit status are of what would\n"
                       "remain after the header is written: what writing it resolves is left out,\n"
                       "with -o or --in-place and without. Without them nothing is written.\n"
                       "\n"
                       "options:\n"
                       "{}"
                       "\n"
                       "Exit status is 0 when the header and the draft agree, 1 when anything is\n"
                       "reported or the header or the draft could not be read, 2 for a usage error.\n",
                       kProgram,
                       foundation::option_rows<Arguments>(kOptions));
}

std::expected<Arguments, int> parse_arguments(const std::vector<std::string>& argv) {
    const auto dash_dash = std::ranges::find(argv, std::string_view("--"));
    Arguments  initial;
    initial.clang_args.assign(dash_dash == argv.end() ? argv.end() : std::next(dash_dash), argv.end());
    auto scanned = foundation::parse_options<Arguments>(
        kOptions, std::span<const std::string>(argv.begin(), dash_dash), std::move(initial));
    if (!scanned) {
        const foundation::option_stop& stop = scanned.error();
        if (stop.handled_by_caller == "-h") {
            std::print(stdout, "{}", usage_text());
            return std::unexpected(0);
        }
        std::println(stderr, "{}: {}", kProgram, stop.message);
        if (stop.show_usage)
            std::print(stderr, "{}", usage_text());
        return std::unexpected(2);
    }
    const auto usage_error = [](std::string_view message) {
        std::println(stderr, "{}: {}", kProgram, message);
        std::print(stderr, "{}", usage_text());
        return std::unexpected(2);
    };
    Arguments args = std::move(scanned->options);
    if (scanned->positional.size() != 1)
        return usage_error(scanned->positional.empty() ? "a header path is required" : "one header per run");
    if (args.draft.empty())
        return usage_error("--draft <dir> is required");
    if (args.sections.empty())
        return usage_error("at least one --section is required");
    args.header = scanned->positional.front();
    if (args.in_place && !args.output.empty())
        return usage_error("--in-place and -o name two destinations; give one");
    if (args.in_place)
        args.output = args.header;
    return args;
}

// Every synopsis that names a class, anywhere in the nodes.
void collect_synopses(const std::vector<ir::Node>& nodes, std::vector<const ir::Synopsis*>& out) {
    // substrate generic algorithm: tree walk: collects the synopses among the nodes, and in the sections among them.
    std::ranges::for_each(nodes, [&](const ir::Node& node) {
        std::visit(foundation::overloaded{
                       [&](const ir::Section& section) { collect_synopses(section.children, out); },
                       [&](const ir::Synopsis& synopsis) {
                           if (!synopsis.name.empty())
                               out.push_back(&synopsis);
                       },
                       [](const ir::SpecItem&) {},
                       [](const ir::FreeParagraph&) {},
                   },
                   node);
    });
}

std::vector<const ir::Synopsis*> synopses_of(const ir::Document& document) {
    std::vector<const ir::Synopsis*> out;
    collect_synopses(document.nodes, out);
    return out;
}

// The declarations of every item in the nodes of the subclause `stable`, each
// with the number of its item, and its descriptions with no declaration.
void collect_items(const std::vector<ir::Node>& nodes, const std::string& stable, split_inline::DraftSynopsis& out) {
    const auto        next_item = [&] { return out.item_of.empty() ? std::size_t{0} : out.item_of.back() + 1; };
    const std::size_t begin     = next_item();
    const std::size_t first     = out.bare.size();
    std::size_t       bare      = 0;
    std::size_t       prose     = 0;
    if (!stable.empty())
        out.starts.push_back({stable, begin});
    // substrate generic algorithm: tree walk: collects the items among the nodes, and in the sections among them.
    std::ranges::for_each(nodes, [&](const ir::Node& node) {
        std::visit(foundation::overloaded{
                       [&](const ir::Section& section) { collect_items(section.children, section.stable_name, out); },
                       [&](const ir::SpecItem& item) {
                           if (item.decl.signatures.empty() && !stable.empty())
                               out.bare.push_back({stable,
                                                   item.bare_itemdescr ? bare++ : prose++,
                                                   begin,
                                                   next_item(),
                                                   0,
                                                   !item.bare_itemdescr});
                           const std::size_t number = next_item();
                           std::ranges::copy(item.decl.signatures, std::back_inserter(out.items));
                           out.item_of.resize(out.items.size(), number);
                       },
                       [](const ir::Synopsis&) {},
                       [](const ir::FreeParagraph&) {},
                   },
                   node);
    });
    // substrate generic algorithm: effect walk: ends the subclause at what follows its last item.
    std::ranges::for_each(out.bare | std::views::drop(first), [&](split_inline::DraftBare& one) {
        if (one.stable == stable)
            one.end = next_item();
    });
}

// The declarations of the items of the subclause of this stable name.
void collect_items_of(const std::vector<ir::Node>& nodes, std::string_view stable, split_inline::DraftSynopsis& out) {
    // substrate generic algorithm: tree walk: finds the section of that name, and collects its items.
    std::ranges::for_each(nodes, [&](const ir::Node& node) {
        const auto* section = std::get_if<ir::Section>(&node);
        if (section == nullptr)
            return;
        if (section->stable_name == stable)
            collect_items(section->children, section->stable_name, out);
        else
            collect_items_of(section->children, stable, out);
    });
}

// An `#include` line for `source`, and where it goes: after its last one;
// with none, after the `#define` of its guard; with neither, after the
// comment lines the file opens with, between blank lines.
split_inline::Edit include_line(std::string_view source, std::string_view line) {
    const auto after_line = [&](std::size_t at) {
        const std::size_t end = source.find('\n', at);
        return static_cast<unsigned>(end == std::string_view::npos ? source.size() : end + 1);
    };
    const auto at = [&](unsigned where, std::string text) {
        return split_inline::Edit{where, where, std::move(text)};
    };
    if (const std::size_t last = source.rfind("#include "); last != std::string_view::npos)
        return at(after_line(last), std::format("{}\n", line));
    if (const std::size_t guard = source.find("#define "); guard != std::string_view::npos)
        return at(after_line(guard), std::format("\n{}\n", line));
    auto           comments = source | std::views::split('\n') | std::views::take_while([](auto&& part) {
                        return std::string_view(part.begin(), part.end()).starts_with("//");
                              });
    const unsigned where    = std::ranges::fold_left(comments, 0U, [](unsigned sum, auto&& part) {
        return sum + static_cast<unsigned>(std::ranges::distance(part)) + 1;
    });
    return at(where,
              source.substr(where).starts_with("\n") ? std::format("\n{}\n", line) : std::format("{}\n\n", line));
}

// The N of the `\rSecN` a top-level section of the draft was read from; 3,
// the depth of a subclause of a library clause, when its source cannot say.
int depth_of(const ir::Section& section) {
    constexpr int kDefault = 3;
    if (section.origin.range == nullptr)
        return kDefault;
    const std::optional<std::string> text = read_all(section.origin.range->file);
    if (!text)
        return kDefault;
    constexpr std::string_view kHeading = "\\rSec";
    const std::size_t          at       = text->find(kHeading, section.origin.range->begin);
    const std::size_t          digit    = at == std::string::npos ? at : at + kHeading.size();
    return digit < text->size() && (*text)[digit] >= '0' && (*text)[digit] <= '9' ? (*text)[digit] - '0' : kDefault;
}

// The subclauses in `nodes` that `groups` name, and those that enclose one,
// in order, each at its depth.
void collect_outline(const std::vector<ir::Node>&             nodes,
                     int                                      depth,
                     const std::vector<std::string>&          groups,
                     std::vector<split_inline::DraftSection>& out) {
    // substrate generic algorithm: tree walk: outlines each section that is a group or holds one.
    std::ranges::for_each(nodes, [&](const ir::Node& node) {
        const auto* section = std::get_if<ir::Section>(&node);
        if (section == nullptr)
            return;
        std::vector<split_inline::DraftSection> inner;
        collect_outline(section->children, depth + 1, groups, inner);
        const bool group = std::ranges::contains(groups, section->stable_name);
        if (!group && inner.empty())
            return;
        out.push_back({section->stable_name, section->title, depth, group});
        std::ranges::move(inner, std::back_inserter(out));
    });
}

// The descriptions with no declaration that stand in a subclause of `outline`
// that no group names, one that encloses the groups': its own, and not those
// of its subsections. No item of the class's is in it, so each heads its
// section.
void collect_enclosing(const std::vector<ir::Node>&                   nodes,
                       const std::vector<split_inline::DraftSection>& outline,
                       split_inline::DraftSynopsis&                   out) {
    // substrate generic algorithm: tree walk: finds each enclosing subclause among the sections.
    std::ranges::for_each(nodes, [&](const ir::Node& node) {
        const auto* section = std::get_if<ir::Section>(&node);
        if (section == nullptr)
            return;
        collect_enclosing(section->children, outline, out);
        const auto found = std::ranges::find(outline, section->stable_name, &split_inline::DraftSection::stable);
        if (found == outline.end() || found->group)
            return;
        std::size_t bare  = 0;
        std::size_t prose = 0;
        // substrate generic algorithm: effect walk: notes each description of the subclause's own.
        std::ranges::for_each(section->children, [&](const ir::Node& child) {
            const auto* item = std::get_if<ir::SpecItem>(&child);
            if (item != nullptr && item->decl.signatures.empty())
                out.bare.push_back(
                    {section->stable_name, item->bare_itemdescr ? bare++ : prose++, 0, 0, 0, !item->bare_itemdescr});
        });
    });
}

// The subclauses in `nodes`, at `depth`, with what of each has no
// declaration.
void collect_described(const std::vector<ir::Node>&                 nodes,
                       int                                          depth,
                       const std::vector<std::string>&              excluded,
                       std::vector<split_inline::DescribedSection>& out) {
    // substrate generic algorithm: tree walk: notes each subclause, and then those under it.
    std::ranges::for_each(nodes, [&](const ir::Node& node) {
        const auto* section = std::get_if<ir::Section>(&node);
        if (section == nullptr || std::ranges::contains(excluded, section->stable_name))
            return;
        split_inline::DescribedSection one{section->stable_name, section->title, depth, {}, false};
        // substrate generic algorithm: effect walk: notes each description of the subclause's own.
        std::ranges::for_each(section->children, [&](const ir::Node& child) {
            const auto* item = std::get_if<ir::SpecItem>(&child);
            if (item != nullptr && item->decl.signatures.empty()) {
                one.prose.push_back(!item->bare_itemdescr);
                one.describes = one.describes || item->bare_itemdescr;
            }
        });
        const std::size_t at = out.size();
        out.push_back(std::move(one));
        collect_described(section->children, depth + 1, excluded, out);
        if (std::ranges::any_of(out | std::views::drop(at + 1), &split_inline::DescribedSection::describes))
            out[at].describes = true;
    });
}

// The draft's class synopses in `nodes`, each with the items that describe
// its members: those of the subclauses its group headings name, or, for a
// synopsis with no groups, those of the subclause it is in.
void collect_drafts(const std::vector<ir::Node>&              nodes,
                    const ir::Document&                       document,
                    const std::string&                        within,
                    std::vector<split_inline::DraftSynopsis>& out) {
    // substrate generic algorithm: tree walk: makes a draft of each synopsis, with the section it is in.
    std::ranges::for_each(nodes, [&](const ir::Node& node) {
        if (const auto* section = std::get_if<ir::Section>(&node)) {
            collect_drafts(section->children, document, section->stable_name, out);
            return;
        }
        const auto* synopsis = std::get_if<ir::Synopsis>(&node);
        if (synopsis == nullptr || synopsis->name.empty())
            return;
        split_inline::DraftSynopsis draft{synopsis->name, synopsis->code};
        std::vector<std::string>    groups;
        std::ranges::for_each(synopsis->code.text | std::views::split('\n'), [&](auto&& part) {
            if (const auto group = synopsis_order::group_heading(std::string_view(part.begin(), part.end()))) {
                groups.push_back(group->stable);
                collect_items_of(document.nodes, group->stable, draft);
            }
        });
        if (groups.empty()) {
            collect_items(nodes, within, draft);
            draft.within = within;
            if (!within.empty())
                groups.push_back(within);
        }
        // Each top-level subclause at the depth the draft's source gives it.
        // substrate generic algorithm: effect walk: outlines each top-level subclause at its depth.
        std::ranges::for_each(document.nodes, [&](const ir::Node& top) {
            if (const auto* section = std::get_if<ir::Section>(&top))
                collect_outline(std::vector<ir::Node>{top}, depth_of(*section), groups, draft.outline);
        });
        collect_enclosing(document.nodes, draft.outline, draft);
        out.push_back(std::move(draft));
    });
}

// What the synopsis check says, in the words of this command: its synopsis
// is the draft's, and its code and its declaration are the header's.
std::string in_these_words(std::string message) {
    static constexpr std::pair<std::string_view, std::string_view> kWords[]{
        {"the synopsis", "the draft"},
        {"the declaration", "the header"},
        {"the code", "the header"},
    };
    return std::ranges::fold_left(kWords, std::move(message), [](std::string text, const auto& word) {
        const std::size_t at = text.find(word.first);
        return at == std::string::npos ? std::move(text) : text.replace(at, word.first.size(), word.second);
    });
}

// How the classes `ours` differ from the draft's synopses `theirs` of them, a
// report of the header `header` for each, in the order of the classes and then
// of the draft's synopses that no class answers. `whole` are `ours` with the
// private members in them, where a member the draft declares private is
// looked for.
std::vector<std::string> differences(std::string_view                        header,
                                     const std::vector<const ir::Synopsis*>& ours,
                                     const std::vector<const ir::Synopsis*>& whole,
                                     const std::vector<const ir::Synopsis*>& theirs) {
    std::vector<std::string> out;
    const auto               report = [&](std::string_view of, std::string_view message) {
        out.push_back(std::format("{}: {}: {}: {}", kProgram, header, of, as_the_draft_says(message)));
    };
    // A class is the one of the same name and the same template arguments:
    // `optional<T&>` is not `optional`.
    const auto called = [](const ir::Synopsis* synopsis) {
        return synopsis->name + split_inline::class_arguments(synopsis->code.text, synopsis->name);
    };
    // The draft's of a class of the header's: the one called the same, or
    // for a specialization one whose head is a pattern of several.
    const auto draft_of = [&](const ir::Synopsis* synopsis) {
        const auto same = std::ranges::find(theirs, called(synopsis), called);
        if (same != theirs.end() || called(synopsis) == synopsis->name)
            return same;
        return std::ranges::find_if(theirs, [&](const ir::Synopsis* theirs_one) {
            return theirs_one->name == synopsis->name &&
                   split_inline::head_is_pattern(theirs_one->code, theirs_one->name);
        });
    };
    // substrate generic algorithm: effect walk: reports how each class differs from the draft's synopsis of it.
    std::ranges::for_each(ours, [&](const ir::Synopsis* synopsis) {
        const auto same = draft_of(synopsis);
        if (same == theirs.end()) {
            report(called(synopsis),
                   "the header defines this class, and the draft's subclauses have no synopsis of it");
            return;
        }
        const auto          all    = std::ranges::find(whole, called(synopsis), called);
        const ir::CodeText* hidden = all == whole.end() ? nullptr : &(*all)->code;
        // substrate generic algorithm: effect walk: reports each difference.
        std::ranges::for_each(synopsis_check::compare((*same)->code, synopsis->code, {}, hidden),
                              [&](const synopsis_check::Finding& finding) {
                                  report(
                                      called(synopsis),
                                      std::format("`{}`: {}", finding.declaration, in_these_words(finding.message)));
                              });
    });
    // substrate generic algorithm: effect walk: reports each synopsis of the draft that the header has no class for.
    std::ranges::for_each(theirs, [&](const ir::Synopsis* synopsis) {
        if (std::ranges::none_of(ours, [&](const ir::Synopsis* one) {
                const auto same = draft_of(one);
                return same != theirs.end() && *same == synopsis;
            }))
            report(called(synopsis), "the draft has a synopsis of this class, and the header does not define it");
    });
    return out;
}

// What the front end builds of `header` with the private members in its
// synopses.
auto with_private_members(std::string_view header, const frontend::ParseOptions& options) {
    frontend::ParseOptions everything = options;
    everything.keep_private_members   = true;
    return frontend::build_document_with_sources(header, everything);
}

// The reports of `given` that are still so of `text`, written in the place of
// the header at `path`; all of them when it cannot be read as a header. A
// report is only ever dropped, never added.
std::vector<std::string> still_differing(std::vector<std::string>                given,
                                         const std::string&                      path,
                                         const frontend::ParseOptions&           options,
                                         std::string_view                        text,
                                         const std::vector<const ir::Synopsis*>& theirs) {
    split_inline::beside_header(kProgram, path, text, [&](std::string_view written) {
        const auto built = frontend::build_document_with_sources(written, options);
        const auto whole = with_private_members(written, options);
        if (!built || !whole)
            return;
        const std::vector<std::string> left =
            differences(path, synopses_of(built->result.document), synopses_of(whole->result.document), theirs);
        std::erase_if(given, [&](const std::string& report) { return !std::ranges::contains(left, report); });
    });
    return given;
}

void print_reports(const std::vector<std::string>& reports) {
    // substrate generic algorithm: effect walk: prints each report.
    std::ranges::for_each(reports, [](const std::string& report) { std::println(stderr, "{}", report); });
}

} // namespace

namespace {

// `text` with each `@\impdefx{...}@` of the draft's source as the draft
// prints it.
std::string without_impdefx(std::string text) {
    const std::size_t open  = text.find("@\\impdefx{");
    const std::size_t close = open == std::string::npos ? open : text.find("}@", open);
    if (close == std::string::npos)
        return text;
    return without_impdefx(text.replace(open, close + 2 - open, "implementation-defined"));
}

} // namespace

std::string as_the_draft_says(std::string_view report) {
    static constexpr std::string_view kStandIn = "SEEBELOW";
    return without_impdefx(report | std::views::split(kStandIn) |
                           std::views::join_with(std::string_view("see below")) | std::ranges::to<std::string>());
}

std::vector<split_inline::DescribedSection> described_sections(const ir::Document&             draft,
                                                               const std::vector<std::string>& excluded) {
    std::vector<split_inline::DescribedSection> out;
    // substrate generic algorithm: effect walk: each top-level subclause at the depth the draft's source gives it.
    std::ranges::for_each(draft.nodes, [&](const ir::Node& top) {
        if (const auto* section = std::get_if<ir::Section>(&top))
            collect_described(std::vector<ir::Node>{top}, depth_of(*section), excluded, out);
    });
    return out;
}

std::vector<split_inline::DraftSynopsis> draft_synopses(const ir::Document& draft) {
    std::vector<split_inline::DraftSynopsis> drafts;
    collect_drafts(draft.nodes, draft, std::string(), drafts);
    return drafts;
}

std::optional<std::string> scaffold(std::string_view                                program,
                                    const std::string&                              path,
                                    const frontend::ParseOptions&                   options,
                                    std::string_view                                source,
                                    clang::ASTUnit&                                 ast,
                                    const std::vector<split_inline::DraftSynopsis>& drafts,
                                    const Scaffold&                                 how,
                                    std::size_t&                                    found) {
    // A report of one place in the header, which a header being written for
    // the first time does not have.
    const auto say = [&](unsigned line, std::string_view reason) {
        const std::string report = how.located
                                       ? std::format("{}: {}:{}: {}", program, path, line, as_the_draft_says(reason))
                                       : std::format("{}: {}", program, as_the_draft_says(reason));
        if (how.said != nullptr)
            how.said->push_back(report);
        else
            std::println(stderr, "{}", report);
    };
    const std::vector<split_inline::ClassBody> classes = split_inline::class_bodies(ast);
    // Two passes over the one text, which insert in different places: the
    // headings in the classes, the markers at the definitions after them.
    const split_inline::Rewrite                       headings    = split_inline::head_groups(source, classes, drafts);
    const std::vector<split_inline::MemberDefinition> definitions = split_inline::member_definitions(ast);
    const split_inline::Rewrite marks = split_inline::mark_as_draft(source, classes, definitions, drafts);
    const split_inline::Rewrite inserts =
        how.insert ? split_inline::insert_members(source, classes, drafts, /*stubs=*/true, how.fill_empty)
                   : split_inline::Rewrite{};
    // A stub's body names `std::unreachable`, so the header includes its header.
    const bool            stubs = std::ranges::any_of(inserts.edits, [](const split_inline::Edit& edit) {
        return edit.text.find(split_inline::kStubBody) != std::string::npos;
    });
    split_inline::Rewrite include;
    if (stubs && source.find("#include <utility>") == std::string::npos)
        include.edits.push_back(include_line(source, "#include <utility>"));
    // The sections of a class whose synopsis has groups. One with none has
    // the one section, which is written once its stubs are out of the class:
    // they go directly after it, and the section's header above them.
    const auto outlined = [&](bool grouped) {
        std::vector<split_inline::DraftSynopsis> some = drafts;
        // substrate generic algorithm: effect walk: clears the outline of each draft of the other kind.
        std::ranges::for_each(some, [&](split_inline::DraftSynopsis& one) {
            if (one.within.empty() != grouped)
                one.outline.clear();
        });
        return some;
    };
    const bool ungrouped = std::ranges::any_of(
        drafts, [](const split_inline::DraftSynopsis& one) { return !one.within.empty() && !one.outline.empty(); });
    const split_inline::Rewrite sections =
        split_inline::write_sections(source, classes, definitions, outlined(/*grouped=*/true));
    // In this order: where a heading and a declaration go in at one place,
    // the heading is above, and a section's header is above a marker.
    std::vector<split_inline::Edit>    all;
    std::vector<split_inline::Refusal> refusals;
    // substrate generic algorithm: effect walk: gathers each pass's edits and refusals.
    std::ranges::for_each(
        std::array<const split_inline::Rewrite*, 5>{&include, &headings, &inserts, &sections, &marks},
        [&](const split_inline::Rewrite* pass) {
            std::ranges::copy(pass->edits, std::back_inserter(all));
            std::ranges::copy(pass->refusals, std::back_inserter(refusals));
        });
    std::ranges::stable_sort(all, {}, &split_inline::Edit::begin);
    std::vector<split_inline::Edit> edits;
    // substrate generic algorithm: effect walk: joins the edits at one place into one.
    std::ranges::for_each(all, [&](split_inline::Edit& edit) {
        if (!edits.empty() && edits.back().begin == edit.begin)
            edits.back().text += edit.text;
        else
            edits.push_back(std::move(edit));
    });
    std::ranges::stable_sort(refusals, {}, &split_inline::Refusal::line);
    // substrate generic algorithm: effect walk: reports each refusal.
    std::ranges::for_each(refusals, [&](const split_inline::Refusal& r) { say(r.line, r.reason); });
    found += refusals.size();
    // What `--insert` wrote takes the header's own style, as `split` has it.
    const split_inline::Applied applied = split_inline::apply_edits_tracked(source, edits);
    std::string                 text =
        inserts.moved > 0 ? split_inline::format_inserted(path, applied.text, applied.inserted) : applied.text;
    if (how.insert || how.reorder || ungrouped || headings.moved + marks.moved + inserts.moved + sections.moved > 0) {
        // Only comments went in, so the header declares what it did: checked,
        // as `tidy` checks itself (split_inline/shape.hpp).
        frontend::ParsedHeader check = split_inline::parse_rewritten(program, path, options, text);
        // The stubs then go out of the class, each under the section of its
        // group, as `header split --move-comments` would move them; no
        // definition of the author's is touched.
        if (stubs && check.ast != nullptr && !check.had_error) {
            split_inline::Options moving;
            moving.comments                  = split_inline::Comments::Move;
            moving.only_body                 = std::string(split_inline::kStubBody);
            const split_inline::Rewrite plan = split_inline::plan_rewrite(*check.ast, moving);
            // substrate generic algorithm: effect walk: reports each refusal.
            std::ranges::for_each(plan.refusals, [&](const split_inline::Refusal& r) {
                say(r.line, std::format("the stub stays in the class: {}", r.reason));
            });
            found += plan.refusals.size();
            const split_inline::Applied moved = split_inline::apply_edits_tracked(text, plan.edits);
            text                              = split_inline::format_inserted(path, moved.text, moved.inserted);
            check                             = split_inline::parse_rewritten(program, path, options, text);
        }
        // The one section of a class whose synopsis has no groups.
        if (ungrouped && check.ast != nullptr && !check.had_error) {
            const split_inline::Rewrite lone =
                split_inline::write_sections(text,
                                             split_inline::class_bodies(*check.ast),
                                             split_inline::member_definitions(*check.ast),
                                             outlined(/*grouped=*/false));
            // substrate generic algorithm: effect walk: reports each refusal.
            std::ranges::for_each(lone.refusals, [&](const split_inline::Refusal& r) { say(r.line, r.reason); });
            found += lone.refusals.size();
            if (!lone.edits.empty()) {
                text  = split_inline::apply_edits(text, lone.edits);
                check = split_inline::parse_rewritten(program, path, options, text);
            }
        }
        // What the draft describes once is one item here: the definitions
        // of an item's declarations together, under one marker.
        if (check.ast != nullptr && !check.had_error) {
            const split_inline::Rewrite joined = split_inline::join_items(
                text, split_inline::class_bodies(*check.ast), split_inline::member_definitions(*check.ast), drafts);
            // substrate generic algorithm: effect walk: reports each refusal.
            std::ranges::for_each(joined.refusals, [&](const split_inline::Refusal& r) { say(r.line, r.reason); });
            found += joined.refusals.size();
            if (!joined.edits.empty()) {
                text  = split_inline::apply_edits(text, joined.edits);
                check = split_inline::parse_rewritten(program, path, options, text);
            }
        }
        // What `--insert` cannot write into a class, because the draft does
        // not write it in C++, goes after it as a detached item of the
        // draft's, and so do the draft's descriptions with no declaration:
        // each among the definitions of its section, at its place in the
        // draft's order.
        if (how.insert && check.ast != nullptr && !check.had_error) {
            const split_inline::Rewrite bare =
                split_inline::place_undeclared(text,
                                               split_inline::class_bodies(*check.ast),
                                               split_inline::member_definitions(*check.ast),
                                               drafts,
                                               split_inline::verbatim_items(source, classes, drafts),
                                               how.sections_follow);
            // substrate generic algorithm: effect walk: reports each refusal.
            std::ranges::for_each(bare.refusals, [&](const split_inline::Refusal& r) { say(r.line, r.reason); });
            found += bare.refusals.size();
            if (!bare.edits.empty()) {
                text  = split_inline::apply_edits(text, bare.edits);
                check = split_inline::parse_rewritten(program, path, options, text);
            }
        }
        // Last, the members of each class into the draft's order, over the
        // text as it now is.
        if (how.reorder && check.ast != nullptr && !check.had_error) {
            // First to the access the draft gives it, which the order within
            // a part of the class then takes in.
            const split_inline::Rewrite across =
                split_inline::move_to_access(text, split_inline::class_bodies(*check.ast), drafts);
            // substrate generic algorithm: effect walk: reports each refusal.
            std::ranges::for_each(across.refusals, [&](const split_inline::Refusal& r) { say(r.line, r.reason); });
            found += across.refusals.size();
            if (!across.edits.empty()) {
                text  = split_inline::apply_edits(text, across.edits);
                check = split_inline::parse_rewritten(program, path, options, text);
            }
        }
        if (how.reorder && check.ast != nullptr && !check.had_error) {
            const split_inline::Rewrite ordered =
                split_inline::order_members(text, split_inline::class_bodies(*check.ast), drafts);
            // substrate generic algorithm: effect walk: reports each refusal.
            std::ranges::for_each(ordered.refusals, [&](const split_inline::Refusal& r) { say(r.line, r.reason); });
            found += ordered.refusals.size();
            if (!ordered.edits.empty()) {
                // What moved keeps its bytes: the header's formatter realigns
                // a member among new neighbours.
                text  = split_inline::apply_edits(text, ordered.edits);
                check = split_inline::parse_rewritten(program, path, options, text);
            }
        }
        // With `--insert` it declares more, and must still declare all of it.
        const auto declares = [&]() -> std::optional<std::string> {
            const std::vector<std::string> before = split_inline::shape(ast);
            const std::vector<std::string> after  = split_inline::shape(*check.ast);
            if (inserts.moved == 0)
                return split_inline::shape_difference(before, after);
            const auto lost = std::ranges::find_if(
                before, [&](const std::string& line) { return !std::ranges::binary_search(after, line); });
            return lost == before.end() ? std::nullopt : std::optional<std::string>(std::format("lost `{}`", *lost));
        };
        const auto difference =
            check.ast == nullptr || check.had_error ? std::optional<std::string>("it does not parse") : declares();
        if (difference) {
            std::println(stderr,
                         "{}: the scaffolded '{}' does not declare what the header does ({}), so nothing was "
                         "written",
                         program,
                         path,
                         *difference);
            return std::nullopt;
        }
    }
    return text;
}

int conform_command(const std::vector<std::string>& argv) {
    const std::expected<Arguments, int> parsed = parse_arguments(argv);
    if (!parsed)
        return parsed.error();
    const Arguments& args = *parsed;

    const frontend::ParseOptions options{.extra_args             = args.clang_args,
                                         .compile_commands_dir   = args.compile_commands_dir,
                                         .probe_compile_commands = !args.no_compile_commands};
    const auto                   built = frontend::build_document_with_sources(args.header, options);
    if (!built) {
        std::println(stderr, "{}: {}", kProgram, built.error().message);
        return 1;
    }

    const draft_import::TreeResult draft = draft_import::import_from_directory(args.draft, args.sections);
    if (std::ranges::any_of(draft.diagnostics, [](const draft_import::Diagnostic& diagnostic) {
            return diagnostic.severity == Severity::Error;
        })) {
        std::println(stderr, "{}: cannot read the draft at '{}'", kProgram, args.draft);
        return 1;
    }
    // substrate generic algorithm: effect walk: reports each name the draft lacks.
    std::ranges::for_each(draft.missing, [&](const std::string& name) {
        std::println(stderr, "{}: '{}' is not in the draft at {}", kProgram, name, args.draft);
    });

    const auto whole = with_private_members(args.header, options);
    if (!whole) {
        std::println(stderr, "{}: {}", kProgram, whole.error().message);
        return 1;
    }
    const std::vector<const ir::Synopsis*> theirs = synopses_of(draft.document);
    const std::vector<std::string>         given =
        differences(args.header, synopses_of(built->result.document), synopses_of(whole->result.document), theirs);
    // The report is of the header as given, less, when its members are written
    // or moved, what that resolves, whether or not the result goes anywhere.
    const bool rewrites = args.insert || args.reorder;
    if (!rewrites)
        print_reports(given);
    std::size_t found = draft.missing.size() + (rewrites ? 0 : given.size());
    if (args.output.empty() && !rewrites)
        return found == 0 ? 0 : 1;

    // The scaffold: the draft's group headings and `\asdraft` markers, into
    // the header's own text.
    const std::optional<std::string> source = read_all(args.header);
    frontend::ParsedHeader           header = frontend::parse_header(args.header, options);
    if (!source || header.ast == nullptr || header.had_error) {
        if (rewrites)
            print_reports(given);
        std::println(stderr, "{}: cannot read '{}' to write it, so nothing was written", kProgram, args.header);
        return 1;
    }
    const std::vector<split_inline::DraftSynopsis> drafts = draft_synopses(draft.document);
    std::vector<std::string>                       refused;
    const std::optional<std::string>               written =
        scaffold(kProgram,
                 args.header,
                 options,
                 *source,
                 *header.ast,
                 drafts,
                 {.insert = args.insert, .reorder = args.reorder, .said = rewrites ? &refused : nullptr},
                 found);
    if (rewrites) {
        // With nothing written the header is as given, and so is the report.
        const std::vector<std::string> left =
            written ? still_differing(given, args.header, options, *written, theirs) : given;
        print_reports(left);
        print_reports(refused);
        found += left.size();
    }
    if (!written)
        return 1;
    const std::string& text = *written;
    if (args.output.empty()) {
        // A run that only says what writing the header would leave.
    } else if (args.output == "-") {
        std::print(stdout, "{}", text);
    } else if (std::ofstream out(args.output, std::ios::binary | std::ios::trunc);
               !(out.write(text.data(), static_cast<std::streamsize>(text.size())))) {
        std::println(stderr, "{}: cannot write '{}'", kProgram, args.output);
        return 1;
    }
    return found == 0 ? 0 : 1;
}

} // namespace beman::specgen::driver
