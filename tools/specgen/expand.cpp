// tools/specgen/expand.cpp                                        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header expand`: the draft's description written where an
// `\asdraft` stood for it (docs/plans/spectidy-specread.md, part 6). It reads
// the header's markup only to find the items marked `\asdraft` and where
// their docblocks are; the description is the draft's item each pairs with,
// as `generate --inherit-draft` pairs them (inherit.hpp), written as docblock
// markup (docblock_writer.hpp) over the `\asdraft` line
// (split_inline/expand_as_draft.hpp).

#include "driver.hpp"

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/docblock_writer.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/option_table.hpp>
#include <beman/specgen/frontend/build_document.hpp>
#include <beman/specgen/frontend/build_failure.hpp>
#include <beman/specgen/frontend/compile_args.hpp>
#include <beman/specgen/frontend/parse_header.hpp>
#include <beman/specgen/inherit.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/split_inline/command.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/expand_as_draft.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>
#include <beman/specgen/split_inline/shape.hpp>

#include <algorithm>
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
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::driver {

namespace {

constexpr std::string_view kProgram = "specgen header expand";

struct Arguments {
    std::string              header;
    std::string              draft;
    std::vector<std::string> names; // sections and entities whose items to expand
    bool                     all = false;
    std::string              output;
    bool                     in_place = false;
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
    {"--all",
     "",
     "",
     "expand every `\\asdraft` item of <header>",
     [](Arguments& a, std::string_view) -> Set {
         a.all = true;
         return {};
     }},
    {"-o",
     "",
     "<file>",
     "write the expanded header to <file>; `-` is\nstandard output",
     [](Arguments& a, std::string_view value) -> Set {
         a.output = value;
         return {};
     }},
    {"--in-place",
     "",
     "",
     "write the expanded header over <header>",
     [](Arguments& a, std::string_view) -> Set {
         a.in_place = true;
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
    return std::format("usage: {} <header> --draft <dir> (<name>... | --all) (-o <file> | --in-place)\n"
                       "       [options] [-- <clang args>...]\n"
                       "\n"
                       "Write the draft's description where `\\asdraft` stands for it: in the docblock\n"
                       "of each item named, the `//! \\asdraft` line becomes the description of the\n"
                       "draft's item it pairs with, as docblock markup, for a paper to change. An item\n"
                       "pairs as it does for `generate --inherit-draft`: in the `\\rSec` section of the\n"
                       "draft's stable name, by the name it declares.\n"
                       "\n"
                       "A <name> is the stable name of a section, for every `\\asdraft` item in it and\n"
                       "in its subsections, or the name an item declares (`f`, `operator=`).\n"
                       "\n"
                       "A docblock that has markup of its own beside `\\asdraft` (other than a\n"
                       "`\\verbatim-itemdecl` after it) is reported and left as it is, as is an item\n"
                       "the draft has no description for. What a docblock cannot say is reported, and\n"
                       "the nearest thing is written. Nothing is written unless the result parses\n"
                       "and declares what the header did.\n"
                       "\n"
                       "options:\n"
                       "{}"
                       "\n"
                       "Exit status is 0 when every item named was expanded and nothing was\n"
                       "reported, 1 when anything is reported or the header or the draft could not be\n"
                       "read, 2 for a usage error.\n",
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
    if (scanned->positional.empty())
        return usage_error("a header path is required");
    if (args.draft.empty())
        return usage_error("--draft <dir> is required");
    args.header = scanned->positional.front();
    args.names.assign(std::next(scanned->positional.begin()), scanned->positional.end());
    if (args.names.empty() != args.all)
        return usage_error(args.all ? "--all and a name are two ways to say what to expand; give one"
                                    : "name what to expand, or give --all");
    if (args.in_place && !args.output.empty())
        return usage_error("--in-place and -o name two destinations; give one");
    if (args.in_place)
        args.output = args.header;
    if (args.output.empty())
        return usage_error("give -o <file> or --in-place");
    return args;
}

// An item of the header that is marked `\asdraft`, as the document has it.
struct Marked {
    std::size_t              index = 0; // among the document's items, in its order
    std::vector<std::string> sections;  // the stable names it is under, outermost first
    std::vector<std::string> entities;
    std::string              name;
    ir::NodeOrigin           docblock;
};

// Calls `visit(item, sections)` for every item of `nodes`, in order.
template <class Nodes, class Visit>
void each_item(Nodes& nodes, std::vector<std::string>& sections, const Visit& visit) {
    std::ranges::for_each(nodes, [&](auto& node) {
        if (auto* section = std::get_if<ir::Section>(&node)) {
            sections.push_back(section->stable_name);
            each_item(section->children, sections, visit);
            sections.pop_back();
        } else if (auto* item = std::get_if<ir::SpecItem>(&node)) {
            visit(*item, sections);
        }
    });
}

// How a report names an item: what it declares, or failing that how its
// declaration reads, on one line.
std::string name_of(const ir::SpecItem& item) {
    if (!item.decl.entities.empty())
        return item.decl.entities.front();
    if (item.decl.signatures.empty())
        return "an item";
    // Its words, one space between them.
    return item.decl.signatures.front().text | std::views::split(' ') |
           std::views::transform([](auto&& word) { return std::string_view(word.begin(), word.end()); }) |
           std::views::transform([](std::string_view word) {
               const std::size_t first = word.find_first_not_of('\n');
               return first == std::string_view::npos ? std::string_view{}
                                                      : word.substr(first, word.find_last_not_of('\n') - first + 1);
           }) |
           std::views::filter([](std::string_view word) { return !word.empty(); }) | std::views::join_with(' ') |
           std::ranges::to<std::string>();
}

// Whether `name` says `marked`: a section it is under, or what it declares,
// qualified or not.
bool names(std::string_view name, const Marked& marked) {
    return std::ranges::contains(marked.sections, name) ||
           std::ranges::any_of(marked.entities, [&](std::string_view entity) {
               const std::size_t scope = entity.rfind("::");
               return entity == name || (scope != std::string_view::npos && entity.substr(scope + 2) == name);
           });
}

} // namespace

int expand_command(const std::vector<std::string>& argv) {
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
    std::size_t found  = 0;
    const auto  report = [&](std::string_view message) {
        std::println(stderr, "{}: {}: {}", kProgram, args.header, message);
        ++found;
    };

    // The items marked, and of them the ones named.
    ir::Document             document = built->result.document;
    std::vector<Marked>      marked;
    std::vector<std::string> sections;
    std::size_t              count = 0;
    each_item(document.nodes, sections, [&](ir::SpecItem& item, const std::vector<std::string>& under) {
        if (item.as_draft)
            marked.push_back({count, under, item.decl.entities, name_of(item), item.descr_origin});
        // The description wanted is the draft's alone: what the header
        // derives for the item is the header's to derive again.
        if (item.as_draft) {
            item.descr  = {};
            item.covers = {};
        }
        ++count;
    });
    // substrate generic algorithm: effect walk: reports each name that names no item.
    std::ranges::for_each(args.names, [&](const std::string& name) {
        if (std::ranges::none_of(marked, [&](const Marked& one) { return names(name, one); }))
            report(std::format("`{}` names no `\\asdraft` item of the header", name));
    });
    std::vector<Marked> wanted = marked | std::views::filter([&](const Marked& one) {
                                     return args.all || std::ranges::any_of(args.names, [&](const std::string& name) {
                                                return names(name, one);
                                            });
                                 }) |
                                 std::ranges::to<std::vector<Marked>>();
    // In the header's order, which is the order a reader of the report has.
    std::ranges::stable_sort(wanted, {}, [](const Marked& one) {
        return one.docblock.range == nullptr ? std::size_t{0} : one.docblock.range->begin;
    });
    if (wanted.empty()) {
        if (args.all)
            report("no item of the header is marked `\\asdraft`");
        return 1;
    }

    // The draft's subclauses of the header's sections, and each marked item
    // resolved against them.
    const std::vector<std::string> stable =
        document.nodes |
        std::views::filter([](const ir::Node& node) { return std::holds_alternative<ir::Section>(node); }) |
        std::views::transform([](const ir::Node& node) { return std::get<ir::Section>(node).stable_name; }) |
        std::ranges::to<std::vector<std::string>>();
    const draft_import::TreeResult draft = draft_import::import_from_directory(args.draft, stable);
    if (std::ranges::any_of(draft.diagnostics, [](const draft_import::Diagnostic& diagnostic) {
            return diagnostic.severity == Severity::Error;
        })) {
        std::println(stderr, "{}: cannot read the draft at '{}'", kProgram, args.draft);
        return 1;
    }
    inherit::resolve(document, draft.document);
    std::vector<const ir::SpecItem*> items;
    each_item(std::as_const(document).nodes, sections, [&](const ir::SpecItem& item, const std::vector<std::string>&) {
        items.push_back(&item);
    });

    const std::optional<std::string> source = read_all(args.header);
    frontend::ParsedHeader           header = frontend::parse_header(args.header, options);
    if (!source || header.ast == nullptr || header.had_error) {
        std::println(stderr, "{}: cannot read '{}' to write it, so nothing was written", kProgram, args.header);
        return 1;
    }
    std::vector<split_inline::Expansion> expansions;
    // substrate generic algorithm: effect walk: plans each item's expansion, or reports why not.
    std::ranges::for_each(wanted, [&](const Marked& one) {
        const ir::SpecItem&    item  = *items[one.index];
        const ir::SourceRange* range = one.docblock.range.get();
        if (range == nullptr || !range->file.empty() || range->end > source->size())
            return report(
                std::format("`{}`: its docblock is not in the header itself, so it is not expanded", one.name));
        const auto at = [&](std::string_view message) {
            std::println(stderr,
                         "{}: {}:{}: `{}`: {}",
                         kProgram,
                         args.header,
                         1 + std::ranges::count(std::string_view(*source).substr(0, range->begin), '\n'),
                         one.name,
                         message);
            ++found;
        };
        if (item.as_draft)
            return at("the draft's subclauses have no item it pairs with, so it is not expanded");
        docblock_writer::Written written = docblock_writer::write_description(item.descr);
        // What a docblock cannot say, in one line an item: each kind of
        // thing once, with its occurrences.
        std::vector<docblock_writer::Finding> lost = std::move(written.findings);
        std::ranges::sort(lost, {}, [](const docblock_writer::Finding& f) { return std::tie(f.construct, f.detail); });
        lost.erase(std::ranges::unique(lost).begin(), lost.end());
        if (!lost.empty())
            at(std::format(
                "a docblock cannot say all of it, so the nearest thing is written: {}",
                lost | std::views::chunk_by([](const docblock_writer::Finding& a, const docblock_writer::Finding& b) {
                    return a.construct == b.construct;
                }) | std::views::transform([](auto&& kind) {
                    const std::string details = kind | std::views::transform(&docblock_writer::Finding::detail) |
                                                std::views::filter([](const std::string& d) { return !d.empty(); }) |
                                                std::views::join_with(std::string_view(", ")) |
                                                std::ranges::to<std::string>();
                    return std::format("{}{}{}", kind.front().construct, details.empty() ? "" : ": ", details);
                }) | std::views::join_with(std::string_view("; ")) |
                    std::ranges::to<std::string>()));
        expansions.push_back({static_cast<unsigned>(range->begin),
                              static_cast<unsigned>(range->end),
                              one.name,
                              std::move(written.text)});
    });
    const split_inline::Rewrite rewrite = split_inline::expand_as_draft(*source, expansions);
    // substrate generic algorithm: effect walk: reports each refusal.
    std::ranges::for_each(rewrite.refusals, [&](const split_inline::Refusal& r) {
        std::println(stderr, "{}: {}:{}: {}", kProgram, args.header, r.line, r.reason);
    });
    found += rewrite.refusals.size();
    const std::string text = split_inline::apply_edits(*source, rewrite.edits);
    if (!rewrite.edits.empty()) {
        // Only comment lines changed, so the header declares what it did.
        const frontend::ParsedHeader check = split_inline::parse_rewritten(kProgram, args.header, options, text);
        const auto                   difference =
            check.ast == nullptr || check.had_error
                ? std::optional<std::string>("it does not parse")
                : split_inline::shape_difference(split_inline::shape(*header.ast), split_inline::shape(*check.ast));
        if (difference) {
            std::println(stderr,
                         "{}: the expanded '{}' does not declare what the header does ({}), so nothing was "
                         "written",
                         kProgram,
                         args.header,
                         *difference);
            return 1;
        }
    }
    if (args.output == "-") {
        std::print(stdout, "{}", text);
    } else if (std::ofstream out(args.output, std::ios::binary | std::ios::trunc);
               !(out.write(text.data(), static_cast<std::streamsize>(text.size())))) {
        std::println(stderr, "{}: cannot write '{}'", kProgram, args.output);
        return 1;
    }
    return found == 0 ? 0 : 1;
}

} // namespace beman::specgen::driver
