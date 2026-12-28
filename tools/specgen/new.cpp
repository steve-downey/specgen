// tools/specgen/new.cpp                                           -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header new`: the skeleton of a header that does not exist yet,
// from the draft's synopses (docs/plans/spectidy-specread.md, part 5). Each
// class the draft's subclauses have a synopsis of is written with no member,
// in the namespace asked for, and then scaffolded as `specgen header conform
// --insert` scaffolds a class: the draft's members, their stubs and sections,
// and the `\asdraft` markers. A section with a description that has no
// declaration is written whether or not a class leads to it. What the draft
// names of the library without
// `std::`, being inside `std` itself, is qualified last, by Clang's lookup
// (split_inline/qualify_std.hpp), and the headers of those names included.

#include "driver.hpp"
#include "scaffold.hpp"

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/option_table.hpp>
#include <beman/specgen/frontend/compile_args.hpp>
#include <beman/specgen/frontend/parse_header.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/split_inline/command.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/insert_members.hpp>
#include <beman/specgen/split_inline/qualify_std.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <map>
#include <optional>
#include <print>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace beman::specgen::driver {

namespace {

constexpr std::string_view kProgram = "specgen header new";

struct Arguments {
    std::string                draft;
    std::vector<std::string>   sections;
    std::string                name_space;
    std::string                output;
    std::optional<std::string> include_prefix;
    bool                       modules = false;
    std::string                compile_commands_dir;
    bool                       no_compile_commands = false;
    std::vector<std::string>   clang_args;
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
     "a subclause of the draft whose classes are\n"
     "written, with its subsections; may be given more\n"
     "than once",
     [](Arguments& a, std::string_view value) -> Set {
         a.sections.emplace_back(value);
         return {};
     }},
    {"--namespace",
     "",
     "<name>",
     "the namespace the classes are written in, as\n"
     "`beman::optional`; never `std`",
     [](Arguments& a, std::string_view value) -> Set {
         a.name_space = value;
         return {};
     }},
    {"-o",
     "",
     "<file>",
     "write the header to <file>; `-` is standard output.\n"
     "With several --section, a directory: a header for\n"
     "each is written in it, named for its class",
     [](Arguments& a, std::string_view value) -> Set {
         a.output = value;
         return {};
     }},
    {"--include-prefix",
     "",
     "<dir>",
     "the directory a header of the command's includes\n"
     "another under, as `<dir>/unexpected.hpp`; by\n"
     "default the namespace's names, `beman/expected`.\n"
     "Empty, the file's name alone, in quotes",
     [](Arguments& a, std::string_view value) -> Set {
         a.include_prefix = std::string(value);
         return {};
     }},
    {"--modules",
     "",
     "",
     "write a module unit for each header too, which\n"
     "exports its classes, and one that exports them\n"
     "all; -o names a directory",
     [](Arguments& a, std::string_view) -> Set {
         a.modules = true;
         return {};
     }},
    {"--compile-commands",
     "",
     "<dir>",
     "read compile flags for the header from <dir>'s\n"
     "compile_commands.json",
     [](Arguments& a, std::string_view value) -> Set {
         a.compile_commands_dir = value;
         return {};
     }},
    {"--no-compile-commands",
     "",
     "",
     "do not look for a compile_commands.json",
     [](Arguments& a, std::string_view) -> Set {
         a.no_compile_commands = true;
         return {};
     }},
    {"--", "", "<clang args>...", "pass these to Clang verbatim instead of consulting\nany compile_commands.json"},
    {"-h", "--help", "", "print this text and exit"},
};

std::string usage_text() {
    return std::format("usage: {} --draft <dir> --section <stable-name>... --namespace <name> -o <file>\n"
                       "       [options] [-- <clang args>...]\n"
                       "\n"
                       "Write the skeleton of a header from the draft: each class the subclauses\n"
                       "given have a synopsis of, in the namespace given, with the public member\n"
                       "functions the draft declares in C++, a definition after the class for each one\n"
                       "the draft describes, with `//! \\asdraft` above it and the body\n"
                       "`{{ std::unreachable(); }}`, and the draft's `// \\ref` group headings and\n"
                       "`// \\rSecN` section headers, as `specgen header conform --insert` writes them\n"
                       "into a class. A member the draft describes and does not write in C++\n"
                       "(`see below`, a placeholder) goes after the class as a detached\n"
                       "`//! \\asdraft` / `//! \\verbatim-itemdecl` item; one it neither describes nor\n"
                       "writes in C++ is reported. A class whose head the draft does not write in\n"
                       "C++ is reported and not written. The sections' running prose is written as\n"
                       "detached `//! \\asdraft` docblocks, and a description of the draft's that has\n"
                       "no declaration as a detached `//! \\itemdescr` / `//! \\asdraft` item, each\n"
                       "where the draft has it. A section with such a description is written whether\n"
                       "or not a class's synopsis names it.\n"
                       "\n"
                       "The draft writes its synopses inside `std`, and so names the rest of the\n"
                       "library bare. Each such name is written `std::` here, by Clang's lookup, and\n"
                       "the standard headers that declare the names used are included. A name of\n"
                       "the standard header of a class written here is the author's to declare:\n"
                       "it is left without `std::`, and reported. The library's tags (`nullopt`)\n"
                       "stay the library's.\n"
                       "\n"
                       "Each --section is a header of its own, named for its class: `unexpected.hpp`\n"
                       "for [expected.unexpected]. A header holds the classes of its subclause that\n"
                       "no narrower --section names, and a specialization goes with its class\n"
                       "template. With more than one header, -o names the directory they are\n"
                       "written in. A header includes the header of a class it names, as\n"
                       "`<beman/expected/unexpected.hpp>` in the namespace `beman::expected`; where\n"
                       "that would have two include each other, the class is declared and the pair\n"
                       "reported. The header of a base class is always included. Under `-o -` all\n"
                       "the classes are one header.\n"
                       "\n"
                       "With --modules each header has a module unit beside it,\n"
                       "`beman.expected.unexpected.cppm`, which includes the header and exports its\n"
                       "classes, and `beman.expected.cppm` exports them all. Headers that name each\n"
                       "other's classes are one unit, which is reported.\n"
                       "\n"
                       "Nothing is written unless the result parses.\n"
                       "\n"
                       "options:\n"
                       "{}"
                       "\n"
                       "Exit status is 0 when the header was written and nothing reported, 1 when\n"
                       "anything is reported or the draft could not be read, 2 for a usage error.\n",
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
    if (!scanned->positional.empty())
        return usage_error("there is no header to read; the one to write is -o <file>");
    if (args.draft.empty())
        return usage_error("--draft <dir> is required");
    if (args.sections.empty())
        return usage_error("at least one --section is required");
    if (args.name_space.empty())
        return usage_error("--namespace <name> is required");
    if (args.name_space == "std" || args.name_space.starts_with("std::"))
        return usage_error("--namespace cannot be `std`: a header cannot define the library's own classes");
    if (args.output.empty())
        return usage_error("-o <file> is required");
    if (args.modules && args.output == "-")
        return usage_error("--modules writes a file for each module unit: -o names a directory");
    return args;
}

// The include guard of a header of this file name in this namespace: the
// namespace's names and then the file's, their letters and digits in
// capitals, and an underscore for anything else between them.
std::string guard_of(std::string_view name_space, const std::string& path) {
    const std::string name = std::format("{}_{}",
                                         name_space | std::views::split(std::string_view("::")) |
                                             std::views::join_with('_') | std::ranges::to<std::string>(),
                                         std::filesystem::path(path).filename().string());
    return name | std::views::transform([](char c) {
               const auto u = static_cast<unsigned char>(c);
               return std::isalnum(u) != 0 ? static_cast<char>(std::toupper(u)) : '_';
           }) |
           std::ranges::to<std::string>();
}

constexpr std::string_view kUsing = " using namespace std;";

// `text` without its `#include <...>` lines, and with `headers` included
// where the first of them stood.
std::string with_includes(std::string_view text, const std::vector<std::string>& headers) {
    std::string out;
    bool        written = false;
    std::ranges::for_each(text | std::views::split('\n'), [&](auto&& part) {
        const std::string_view line(part.begin(), part.end());
        if (!line.starts_with("#include <")) {
            out += line;
            out += '\n';
            return;
        }
        if (std::exchange(written, true))
            return;
        std::ranges::for_each(headers,
                              [&](const std::string& header) { out += std::format("#include {}\n", header); });
    });
    // The split gives a part after the last newline, which is not a line.
    if (!out.empty())
        out.pop_back();
    return out;
}

} // namespace

// A header of the command's: its text, and whether it leaves a name of the
// library's bare, so that it does not parse until the author declares it.
struct Skeleton {
    std::string text;
    bool        bare = false;
};

// The header of the classes of `drafts`, and of the descriptions with no
// declaration of the sections `described`, as it is written at `path` with
// the include guard `guard` (none when empty). `foreign` is declarations of
// classes that other headers of the command's define, each ended by a
// newline: they are written in a namespace block of their own, above the
// one the classes are in, for `new_command` to make includes of. Nothing
// when the header cannot be written, which is reported; `found` counts the
// reports.
std::optional<Skeleton> skeleton(const Arguments&                                   args,
                                 const frontend::ParseOptions&                      options,
                                 std::vector<split_inline::DraftSynopsis>           drafts,
                                 const std::vector<split_inline::DescribedSection>& described,
                                 const std::string&                                 path,
                                 const std::string&                                 guard,
                                 const std::string&                                 foreign,
                                 std::size_t&                                       found) {

    // The header as it is first parsed: each class with no member function
    // yet, every standard header that declares a name the synopses spell,
    // and `std` open in the namespace, so that what the draft names bare
    // resolves. The headers and the open `std` go at the end.
    struct Start {
        std::string              text;
        std::vector<std::string> reports;
    };
    const auto start = [&]() {
        Start       out;
        std::string shells;
        std::string named;
        // A class as it is first written: its head without its base
        // classes, as a declaration; the base classes; and what it is
        // called, template arguments and all.
        struct Written {
            std::string text;
            std::string declared;
            std::string bases;
            std::string name;
            std::string called;
        };
        std::vector<Written> written;
        // substrate generic algorithm: effect walk: writes the shell of each class whose synopsis gives one, with its
        // reports.
        std::ranges::for_each(drafts, [&](const split_inline::DraftSynopsis& synopsis) {
            split_inline::Shell shell = split_inline::class_shell(synopsis);
            std::ranges::move(shell.reports, std::back_inserter(out.reports));
            if (shell.text.empty())
                return;
            const std::string_view head  = std::string_view(shell.text).substr(0, shell.text.find(" {\n"));
            const std::size_t      colon = head.find(" : ");
            const auto             tight = [](std::string_view s) {
                return s | std::views::filter([](char c) { return c != ' '; }) | std::ranges::to<std::string>();
            };
            written.push_back({shell.text,
                               std::format("{};\n", head.substr(0, colon)),
                               colon == std::string_view::npos ? std::string() : tight(head.substr(colon + 3)),
                               synopsis.name,
                               synopsis.name + split_inline::class_arguments(shell.text, synopsis.name)});
            named += synopsis.code.text;
        });
        if (written.empty() && std::ranges::none_of(described, &split_inline::DescribedSection::describes))
            return out;
        // A class goes after the classes written here that it derives from:
        // the draft has `bad_expected_access<E>` before the
        // `bad_expected_access<void>` it is derived from. And a name with a
        // specialization is declared before any class, the template first.
        const auto derives = [&](const Written& one, const Written& from) {
            const std::size_t at = one.bases.find(from.called);
            return &one != &from && at != std::string::npos &&
                   (from.called != from.name || !one.bases.substr(at + from.called.size()).starts_with('<'));
        };
        std::vector<const Written*> ordered;
        const auto                  place = [&](this const auto& self, const Written& one) -> void {
            if (std::ranges::contains(ordered, &one))
                return;
            ordered.push_back(&one);
            std::ranges::for_each(written, [&](const Written& from) {
                if (derives(one, from))
                    self(from);
            });
            std::ranges::rotate(std::ranges::find(ordered, &one), std::ranges::find(ordered, &one) + 1, ordered.end());
        };
        // substrate generic algorithm: tree walk: places each class after the classes it derives from.
        std::ranges::for_each(written, place);
        const auto specialized = [&](const Written& one) {
            return std::ranges::any_of(
                written, [&](const Written& other) { return other.name == one.name && other.called != other.name; });
        };
        const auto  is_template = [](const Written& one) { return one.called == one.name; };
        std::string declarations;
        declarations.append_range(written | std::views::filter(specialized) | std::views::filter(is_template) |
                                  std::views::transform(&Written::declared) | std::views::join);
        declarations.append_range(written | std::views::filter(std::not_fn(is_template)) |
                                  std::views::transform(&Written::declared) | std::views::join);
        shells = declarations.empty() ? std::string() : declarations + "\n";
        shells.append_range(ordered |
                            std::views::transform([](const Written* one) { return std::format("{}\n", one->text); }) |
                            std::views::join);
        if (!guard.empty())
            out.text += std::format("#ifndef {0}\n#define {0}\n\n", guard);
        std::vector<std::string> trial = split_inline::headers_naming(named);
        if (!std::ranges::contains(trial, std::string("<utility>")))
            trial.emplace_back("<utility>");
        out.text.append_range(trial | std::views::transform([](const std::string& header) {
                                  return std::format("#include {}\n", header);
                              }) |
                              std::views::join);
        if (!foreign.empty())
            out.text += std::format("\nnamespace {0} {{\n{1}}} // namespace {0}\n", args.name_space, foreign);
        out.text += std::format(
            "\nnamespace {} {{{}\n\n{}}} // namespace {}\n", args.name_space, kUsing, shells, args.name_space);
        if (!guard.empty())
            out.text += std::format("\n#endif // {}\n", guard);
        return out;
    };

    // What the draft writes in C++ may still not parse here: a member that
    // names a type the draft leaves to the implementation, or another member
    // that is not written. Clang says which: the declarations are written
    // into the classes, one a line, and each line it finds an error on is
    // left out of the next try, until what is left parses.
    Start                  begun = start();
    frontend::ParsedHeader empty;
    // substrate generic algorithm: effect walk: each try parses, and what Clang finds is left
    // out of the next; it ends when a try leaves nothing more out.
    while (!begun.text.empty()) {
        std::map<unsigned, std::string> errors;
        empty = split_inline::parse_quietly(kProgram, path, options, begun.text, errors);
        if (empty.ast == nullptr)
            break;
        std::string tried = begun.text;
        if (!empty.had_error) {
            const split_inline::Rewrite declared = split_inline::insert_members(
                begun.text, split_inline::class_bodies(*empty.ast), drafts, /*stubs=*/false, /*fill_empty=*/true);
            tried = split_inline::apply_edits(begun.text, declared.edits);
            errors.clear();
            if (const frontend::ParsedHeader whole =
                    split_inline::parse_quietly(kProgram, path, options, tried, errors);
                whole.ast == nullptr || !whole.had_error)
                break;
        }
        const std::vector<std::string_view> lines =
            tried | std::views::split('\n') |
            std::views::transform([](auto&& part) { return std::string_view(part.begin(), part.end()); }) |
            std::ranges::to<std::vector>();
        // An error is on the declaration of some class's synopsis: which
        // class does not matter to what is left out, so each takes it.
        const std::size_t before = drafts.empty() ? 0 : drafts.front().unparsed.size();
        // substrate generic algorithm: effect walk: files each error on a line this command wrote as a member that
        // does not parse.
        std::ranges::for_each(errors, [&](const std::pair<const unsigned, std::string>& error) {
            if (error.first == 0 || error.first > lines.size())
                return;
            std::string_view line = lines[error.first - 1];
            line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
            if (!line.ends_with(';'))
                return;
            line.remove_suffix(1);
            // substrate generic algorithm: effect walk: notes the line in each class that does not have it yet.
            std::ranges::for_each(drafts, [&](split_inline::DraftSynopsis& synopsis) {
                if (!std::ranges::contains(synopsis.unparsed, line, &split_inline::Unparsed::shown))
                    synopsis.unparsed.push_back({std::string(line), error.second});
            });
        });
        if (drafts.empty() || drafts.front().unparsed.size() == before) {
            // Nothing this command wrote a line of: Clang says it aloud.
            split_inline::parse_rewritten(kProgram, path, options, tried);
            std::println(
                stderr, "{}: the classes as the draft writes them do not parse, so nothing was written", kProgram);
            return std::nullopt;
        }
        begun = start();
    }
    // substrate generic algorithm: effect walk: reports each thing the shells left out, and counts it.
    std::ranges::for_each(begun.reports, [&](const std::string& report) {
        std::println(stderr, "{}: {}", kProgram, as_the_draft_says(report));
        ++found;
    });
    if (begun.text.empty() || empty.ast == nullptr) {
        std::println(stderr, "{}: the subclauses have no class to write, so nothing was written", kProgram);
        return std::nullopt;
    }
    const std::string&               text = begun.text;
    const std::optional<std::string> filled =
        scaffold(kProgram,
                 path,
                 options,
                 text,
                 *empty.ast,
                 drafts,
                 {.insert = true, .fill_empty = true, .located = false, .sections_follow = true},
                 found);
    if (!filled)
        return std::nullopt;

    // The sections no class led to, comments all.
    const std::string complete =
        split_inline::apply_edits(*filled, split_inline::place_sections(*filled, described).edits);

    // Last, `std::` on what resolved into `std` only because it was open.
    const frontend::ParsedHeader whole = split_inline::parse_rewritten(kProgram, path, options, complete);
    if (whole.ast == nullptr || whole.had_error) {
        std::println(stderr, "{}: the header does not parse with `std` open, so nothing was written", kProgram);
        return std::nullopt;
    }
    // A class of the library's written here stands in place of its standard
    // header, and what else that header declares is the author's to declare:
    // it is left as the draft names it. The header is checked with all of
    // it qualified, as it does not parse without.
    std::vector<std::string>           own;
    std::map<std::string, std::string> written; // a standard header, and a class of it written here
    // substrate generic algorithm: effect walk: notes the standard headers that name each class written here.
    std::ranges::for_each(drafts, [&](const split_inline::DraftSynopsis& synopsis) {
        // substrate generic algorithm: effect walk: notes the header, and the class of it written here.
        std::ranges::for_each(split_inline::headers_naming(synopsis.name), [&](const std::string& header) {
            own.push_back(header);
            written.try_emplace(header, synopsis.name);
        });
    });
    const split_inline::Qualified every = split_inline::qualify_std(*whole.ast);
    const split_inline::Qualified names = split_inline::qualify_std(*whole.ast, own);
    // substrate generic algorithm: effect walk: reports each name no standard header is known for, and counts it.
    std::ranges::for_each(names.unknown, [&](const std::string& name) {
        std::println(stderr,
                     "{}: `{}` is used, and which standard header declares it is not known, so none is included "
                     "for it",
                     kProgram,
                     name);
        ++found;
    });
    // substrate generic algorithm: effect walk: reports each name left without `std::`, and counts it.
    std::ranges::for_each(names.bare, [&](const split_inline::Bare& name) {
        std::println(stderr,
                     "{}: `{}` is declared by {}, which this header writes `{}` of, and is not written here, so "
                     "it is left without `std::`; the header does not parse until it is declared",
                     kProgram,
                     name.name,
                     name.header,
                     written[name.header]);
        ++found;
    });
    // All of it is this command's, so all of it takes the style found above
    // where it is written.
    const auto closed = [&](const split_inline::Qualified& with) {
        std::string qualified = split_inline::apply_edits(complete, with.edits);
        if (const std::size_t at = qualified.find(kUsing); at != std::string::npos)
            qualified.erase(at, kUsing.size());
        qualified = with_includes(qualified, with.headers);
        return split_inline::format_inserted(
            path, qualified, {split_inline::Span{0, static_cast<unsigned>(qualified.size())}});
    };
    const frontend::ParsedHeader check = split_inline::parse_rewritten(kProgram, path, options, closed(every));
    if (check.ast == nullptr || check.had_error) {
        std::println(stderr, "{}: the header does not parse once `std` is closed, so nothing was written", kProgram);
        return std::nullopt;
    }
    return Skeleton{closed(names), !names.bare.empty()};
}

// A header of the command's among several: its file's name, and the classes
// it holds.
struct File {
    std::string                                 name;
    std::vector<split_inline::DraftSynopsis>    drafts;
    std::vector<split_inline::DescribedSection> described;
};

bool describes(const File& file) {
    return std::ranges::any_of(file.described, &split_inline::DescribedSection::describes);
}

// The headers of `sections`, whose classes are `classes`, one list for each,
// and whose subclauses are `described`: a header for each section, holding its
// classes that no narrower section has, a specialization going where its class
// template is, and the descriptions with no declaration of its subclauses that
// no narrower section has. A header is named for the class its section's
// stable name ends in, or its first; one with no class, for the last part of
// that name, or all of it where another header has the last part.
std::vector<File> files_of(const std::vector<std::string>&                                 sections,
                           const std::vector<std::vector<split_inline::DraftSynopsis>>&    classes,
                           const std::vector<std::vector<split_inline::DescribedSection>>& described) {
    // The narrowest first: a class is of the first section that has it.
    std::vector<std::size_t> order =
        std::views::iota(std::size_t{0}, sections.size()) | std::ranges::to<std::vector>();
    std::ranges::stable_sort(order, {}, [&](std::size_t section) { return classes[section].size(); });
    std::vector<File>                  files(sections.size());
    std::vector<std::string>           claimed; // each synopsis a section before had
    std::map<std::string, std::size_t> home;    // a class's name, and the header it is in
    // substrate generic algorithm: effect walk: gives the classes of each section, the narrowest first, to their
    // headers.
    std::ranges::for_each(order, [&](std::size_t section) {
        const auto key = [](const split_inline::DraftSynopsis& one) {
            return std::format("{}\n{}", one.name, one.code.text);
        };
        // substrate generic algorithm: effect walk: files each class no narrower section had under its header.
        std::ranges::for_each(classes[section], [&](const split_inline::DraftSynopsis& one) {
            if (!std::ranges::contains(claimed, key(one)))
                files[home.try_emplace(one.name, section).first->second].drafts.push_back(one);
        });
        std::ranges::transform(classes[section], std::back_inserter(claimed), key);
    });
    // substrate generic algorithm: effect walk: names each header for the class its section ends in, or for its first
    // class.
    std::ranges::for_each(std::views::zip(files, sections, described), [&](auto&& header) {
        auto&& [file, section, subclauses] = header;
        file.described                     = subclauses;
        if (file.drafts.empty())
            return;
        const std::string_view stable = section;
        const std::string_view last   = stable.substr(stable.rfind('.') + 1);
        file.name = std::format("{}.hpp",
                                std::ranges::contains(file.drafts, last, &split_inline::DraftSynopsis::name)
                                    ? last
                                    : file.drafts.front().name);
    });
    // Then those with no class, whose names must be none of those.
    // substrate generic algorithm: effect walk: names each header that has descriptions and no class.
    std::ranges::for_each(std::views::zip(files, sections), [&](auto&& header) {
        auto&& [file, section] = header;
        if (!file.drafts.empty() || !describes(file))
            return;
        const std::string last = std::format("{}.hpp", section.substr(section.rfind('.') + 1));
        file.name = std::ranges::contains(files, last, &File::name) ? std::format("{}.hpp", section) : last;
    });
    std::erase_if(files, [](const File& file) { return file.drafts.empty() && !describes(file); });
    return files;
}

// A class template or class of another header's as a declaration, ended by
// a newline; nothing for a specialization, or a head that is not C++.
std::string declaration_of(const split_inline::DraftSynopsis& synopsis) {
    const split_inline::Shell shell = split_inline::class_shell(synopsis);
    if (shell.text.empty() || !split_inline::class_arguments(shell.text, synopsis.name).empty())
        return {};
    const std::string_view head = std::string_view(shell.text).substr(0, shell.text.find(" {\n"));
    return std::format("{};\n", head.substr(0, head.find(" : ")));
}

// Whether `text` names `name` in what it declares: on a line of code or of
// a docblock, and not as part of a longer name. A plain comment, a
// directive and a namespace's own lines name nothing.
bool names_class(std::string_view text, std::string_view name) {
    const auto in_name = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
    return std::ranges::any_of(text | std::views::split('\n'), [&](auto&& part) {
        std::string_view line(part.begin(), part.end());
        line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
        if ((line.starts_with("//") && !line.starts_with("//!")) || line.starts_with('#') ||
            line.starts_with("namespace ") || line.starts_with('}'))
            return false;
        return std::ranges::any_of(std::views::iota(std::size_t{0}, line.size()), [&](std::size_t at) {
            const std::string_view rest   = line.substr(at);
            const std::string_view before = line.substr(0, at);
            return rest.starts_with(name) && (before.empty() || !in_name(before.back())) &&
                   (rest.size() == name.size() || !in_name(rest[name.size()]));
        });
    });
}

// `text` without the first block of `name_space`, which holds the other
// headers' declarations, and the blank line after it.
std::string without_declarations(std::string_view text, std::string_view name_space) {
    const std::string open  = std::format("namespace {} {{\n", name_space);
    const std::string close = std::format("}} // namespace {}\n", name_space);
    const std::size_t begin = text.find(open);
    const std::size_t end   = begin == std::string_view::npos ? begin : text.find(close, begin);
    if (end == std::string_view::npos)
        return std::string(text);
    const std::size_t after = end + close.size();
    return std::format(
        "{}{}", text.substr(0, begin), text.substr(after + (text.substr(after).starts_with('\n') ? 1 : 0)));
}

// The base classes of a class of the draft's as its synopsis writes them;
// empty when it has none, or its head is not C++.
std::string bases_of(const split_inline::DraftSynopsis& synopsis) {
    const split_inline::Shell shell = split_inline::class_shell(synopsis);
    const std::string_view    head  = std::string_view(shell.text).substr(0, shell.text.find(" {\n"));
    const std::size_t         colon = head.find(" : ");
    return colon == std::string_view::npos ? std::string() : std::format("{}\n", head.substr(colon + 3));
}

// `options` with `more` after the flags they resolve to for `path`.
frontend::ParseOptions
with_arguments(const frontend::ParseOptions& options, const std::string& path, const std::vector<std::string>& more) {
    if (more.empty())
        return options;
    frontend::ParseOptions out = options;
    if (out.extra_args.empty())
        out.extra_args = frontend::resolve_extra_args(path, options).args;
    out.extra_args.append_range(more);
    return out;
}

int new_command(const std::vector<std::string>& argv) {
    const std::expected<Arguments, int> parsed = parse_arguments(argv);
    if (!parsed)
        return parsed.error();
    const Arguments& args = *parsed;

    const draft_import::TreeResult draft = draft_import::import_from_directory(args.draft, args.sections);
    if (std::ranges::any_of(draft.diagnostics, [](const draft_import::Diagnostic& diagnostic) {
            return diagnostic.severity == Severity::Error;
        })) {
        std::println(stderr, "{}: cannot read the draft at '{}'", kProgram, args.draft);
        return 1;
    }
    std::size_t found = draft.missing.size();
    // substrate generic algorithm: effect walk: reports each name the draft lacks.
    std::ranges::for_each(draft.missing, [&](const std::string& name) {
        std::println(stderr, "{}: '{}' is not in the draft at {}", kProgram, name, args.draft);
    });

    const frontend::ParseOptions options{.extra_args             = args.clang_args,
                                         .compile_commands_dir   = args.compile_commands_dir,
                                         .probe_compile_commands = !args.no_compile_commands};
    const bool                   to_stdout = args.output == "-";
    // The classes of each section alone, which say what header each is of,
    // and its subclauses but for those of a narrower section.
    const std::vector<File> per_section = [&] {
        if (to_stdout)
            return std::vector<File>{};
        const std::vector<ir::Document> alone =
            args.sections | std::views::transform([&](const std::string& section) {
                return draft_import::import_from_directory(args.draft, std::span<const std::string>(&section, 1))
                    .document;
            }) |
            std::ranges::to<std::vector>();
        return files_of(args.sections,
                        alone | std::views::transform(draft_synopses) | std::ranges::to<std::vector>(),
                        std::views::zip(args.sections, alone) | std::views::transform([&](const auto& one) {
                            const auto& [section, document] = one;
                            const std::vector<std::string> others =
                                args.sections |
                                std::views::filter([&](const std::string& other) { return other != section; }) |
                                std::ranges::to<std::vector>();
                            return described_sections(document, others);
                        }) | std::ranges::to<std::vector>());
    }();
    const std::string path = to_stdout ? std::string("specgen-header-new.hpp") : args.output;

    if (to_stdout || (per_section.size() < 2 && !args.modules && !std::filesystem::is_directory(args.output))) {
        const std::optional<Skeleton> one = skeleton(args,
                                                     options,
                                                     draft_synopses(draft.document),
                                                     described_sections(draft.document),
                                                     path,
                                                     to_stdout ? std::string() : guard_of(args.name_space, path),
                                                     std::string(),
                                                     found);
        if (!one)
            return 1;
        if (to_stdout) {
            std::print(stdout, "{}", one->text);
        } else if (std::ofstream out(args.output, std::ios::binary | std::ios::trunc);
                   !(out.write(one->text.data(), static_cast<std::streamsize>(one->text.size())))) {
            std::println(stderr, "{}: cannot write '{}'", kProgram, args.output);
            return 1;
        }
        return found == 0 ? 0 : 1;
    }

    // A header for each section, in the directory `-o` names.
    if (std::filesystem::exists(args.output) && !std::filesystem::is_directory(args.output)) {
        std::println(stderr,
                     "{}: -o names the file '{}', and the sections given make {} headers: name a directory",
                     kProgram,
                     args.output,
                     per_section.size());
        return 2;
    }
    // The directory first: a header is parsed where it is to be written.
    std::error_code failed;
    std::filesystem::create_directories(args.output, failed);
    if (failed) {
        std::println(stderr, "{}: cannot make the directory '{}'", kProgram, args.output);
        return 1;
    }
    const auto at = [&](const File& file) { return (std::filesystem::path(args.output) / file.name).string(); };
    // A header includes another of the command's by its path under the
    // namespace's names, or under --include-prefix.
    const std::string prefix =
        args.include_prefix.value_or(args.name_space | std::views::split(std::string_view("::")) |
                                     std::views::join_with('/') | std::ranges::to<std::string>());
    const auto include_of = [&](std::size_t file) {
        return prefix.empty() ? std::format("#include \"{}\"\n", per_section[file].name)
                              : std::format("#include <{}/{}>\n", prefix, per_section[file].name);
    };
    // Each is first written with every other header's classes declared
    // above it, so that it parses alone.
    struct Other {
        std::string name;
        std::size_t file = 0;
        std::string declared;
    };
    std::vector<Other> others;
    // substrate generic algorithm: effect walk: collects the declarations of each header's classes.
    std::ranges::for_each(std::views::iota(std::size_t{0}, per_section.size()), [&](std::size_t file) {
        // substrate generic algorithm: effect walk: notes each class that can be declared, with its header.
        std::ranges::for_each(per_section[file].drafts, [&](const split_inline::DraftSynopsis& synopsis) {
            if (std::string declared = declaration_of(synopsis); !declared.empty())
                others.push_back({synopsis.name, file, std::move(declared)});
        });
    });
    // A class cannot be derived from one that is only declared: the headers
    // of a header's base classes are written before it, and it is parsed
    // with them included.
    const std::vector<std::vector<std::size_t>> base_files =
        std::views::iota(std::size_t{0}, per_section.size()) | std::views::transform([&](std::size_t file) {
            const std::string bases = per_section[file].drafts | std::views::transform(bases_of) | std::views::join |
                                      std::ranges::to<std::string>();
            const std::set<std::size_t> files = others | std::views::filter([&](const Other& other) {
                                                    return other.file != file && names_class(bases, other.name);
                                                }) |
                                                std::views::transform(&Other::file) | std::ranges::to<std::set>();
            return std::vector<std::size_t>(files.begin(), files.end());
        }) |
        std::ranges::to<std::vector>();
    std::vector<std::size_t> seen;
    std::vector<std::size_t> order;
    const auto               after_bases = [&](this const auto& self, std::size_t file) -> void {
        if (std::ranges::contains(seen, file))
            return;
        seen.push_back(file);
        // substrate generic algorithm: tree walk: the headers of its base classes go first.
        std::ranges::for_each(base_files[file], self);
        order.push_back(file);
    };
    // substrate generic algorithm: tree walk: orders each header after the headers of its base classes.
    std::ranges::for_each(std::views::iota(std::size_t{0}, per_section.size()), after_bases);

    std::vector<Skeleton> written(per_section.size());
    const bool            all = std::ranges::all_of(order, [&](std::size_t file) {
        const std::vector<std::size_t>& bases   = base_files[file];
        const std::string               foreign = others | std::views::filter([&](const Other& other) {
                                        return other.file != file && !std::ranges::contains(bases, other.file);
                                                  }) |
                                                  std::views::transform(&Other::declared) | std::views::join |
                                                  std::ranges::to<std::string>();
        const std::string               path_of = at(per_section[file]);
        const std::vector<std::string>  included =
            bases | std::views::transform([&](std::size_t base) {
                return std::vector<std::string>{"-include", at(per_section[base])};
            }) |
            std::views::join | std::ranges::to<std::vector>();
        std::optional<Skeleton> one = skeleton(args,
                                               with_arguments(options, path_of, included),
                                               per_section[file].drafts,
                                               per_section[file].described,
                                               path_of,
                                               guard_of(args.name_space, path_of),
                                               foreign,
                                               found);
        if (!one)
            return false;
        // As it parses alone, for the headers derived from it to be parsed with.
        if (std::ofstream out(path_of, std::ios::binary | std::ios::trunc);
            !out.write(one->text.data(), static_cast<std::streamsize>(one->text.size()))) {
            std::println(stderr, "{}: cannot write '{}'", kProgram, path_of);
            return false;
        }
        if (!foreign.empty())
            one->text = without_declarations(one->text, args.name_space);
        written[file] = std::move(*one);
        return true;
    });
    if (!all)
        return 1;

    // A header includes the header of a class it names, the headers taken
    // in order, unless that one already reaches this one by its includes:
    // then the class stays declared, and the two are reported.
    std::vector<std::vector<std::size_t>> includes = base_files;
    // The module unit each header is of: its own, until two name each other.
    std::vector<std::size_t> unit = std::views::iota(std::size_t{0}, written.size()) | std::ranges::to<std::vector>();
    const auto               reaches = [&](this const auto& self, std::size_t from, std::size_t to) -> bool {
        return from == to || std::ranges::any_of(includes[from], [&](std::size_t next) { return self(next, to); });
    };
    // substrate generic algorithm: effect walk: gives each header its includes and the declarations it keeps.
    std::ranges::for_each(std::views::iota(std::size_t{0}, written.size()), [&](std::size_t file) {
        std::string declared;
        // substrate generic algorithm: effect walk: includes the header of each class named, or declares the class
        // where that would be a cycle.
        std::ranges::for_each(others, [&](const Other& other) {
            if (other.file == file || !names_class(written[file].text, other.name))
                return;
            if (!reaches(other.file, file)) {
                if (!std::ranges::contains(includes[file], other.file))
                    includes[file].push_back(other.file);
                return;
            }
            declared += other.declared;
            const std::size_t one = std::min(unit[file], unit[other.file]);
            std::ranges::replace(unit, std::max(unit[file], unit[other.file]), one);
            std::println(stderr,
                         "{0}: {1} names `{2}`, and {3} includes {1}, so {1} declares `{2}` and does not include "
                         "{3}",
                         kProgram,
                         per_section[file].name,
                         other.name,
                         per_section[other.file].name);
            ++found;
        });
        std::string&      text  = written[file].text;
        const std::string open  = std::format("namespace {} {{\n", args.name_space);
        const std::size_t space = text.find(open);
        if (!declared.empty() && space != std::string::npos) {
            const std::string block = std::format("{}{}}} // namespace {}\n\n", open, declared, args.name_space);
            text.insert(space, block);
            text = split_inline::format_inserted(
                at(per_section[file]),
                text,
                {split_inline::Span{static_cast<unsigned>(space), static_cast<unsigned>(space + block.size())}});
        }
        const std::string lines =
            includes[file] | std::views::transform(include_of) | std::views::join | std::ranges::to<std::string>();
        if (const std::size_t first = std::min(text.find("#include <"), text.find(open));
            !lines.empty() && first != std::string::npos)
            text.insert(first, lines + "\n");
    });

    const bool stored = std::ranges::all_of(std::views::iota(std::size_t{0}, written.size()), [&](std::size_t file) {
        const std::string  path_of = at(per_section[file]);
        const std::string& text    = written[file].text;
        std::ofstream      out(path_of, std::ios::binary | std::ios::trunc);
        if (out.write(text.data(), static_cast<std::streamsize>(text.size())))
            return true;
        std::println(stderr, "{}: cannot write '{}'", kProgram, path_of);
        return false;
    });
    if (!stored)
        return 1;
    // Each as it stands in the directory, with what it includes: one that
    // leaves a name bare does not parse, and has said so.
    // substrate generic algorithm: effect walk: parses each header that leaves no name bare, and reports one that
    // does not parse.
    //
    // They include each other by a path the directory is the end of, so a
    // directory that holds it under that path stands in for the one their
    // includes are found from.
    const std::filesystem::path root = std::filesystem::path(args.output) / ".specgen-header-new";
    std::vector<std::string>    found_from;
    if (!prefix.empty()) {
        const std::filesystem::path link = root / prefix;
        std::filesystem::create_directories(link.parent_path(), failed);
        if (!failed)
            std::filesystem::create_directory_symlink(std::filesystem::absolute(args.output), link, failed);
        if (failed) {
            std::filesystem::remove_all(root, failed);
            std::println(stderr,
                         "{}: cannot make a directory in '{}' to find the headers' includes from, so they are not "
                         "parsed as they are written",
                         kProgram,
                         args.output);
            return 1;
        }
        found_from.push_back(std::format("-I{}", root.string()));
    }
    std::ranges::for_each(std::views::zip(written, per_section), [&](const auto& header) {
        const auto& [one, file] = header;
        if (one.bare)
            return;
        const frontend::ParsedHeader check =
            split_inline::parse_rewritten(kProgram, at(file), with_arguments(options, at(file), found_from), one.text);
        if (check.ast == nullptr || check.had_error) {
            std::println(stderr, "{}: {} does not parse as it is written", kProgram, file.name);
            ++found;
        }
    });
    if (args.modules) {
        // A module unit for each header, or for the headers that name each
        // other: the headers in its global module fragment, and their
        // classes exported from the namespace. And one that exports them all.
        const std::string module = args.name_space | std::views::split(std::string_view("::")) |
                                   std::views::join_with('.') | std::ranges::to<std::string>();
        // A unit is named for its header, or for each of the headers it is of.
        const auto named = [&](std::size_t of) {
            return std::format("{}.{}",
                               module,
                               std::views::iota(std::size_t{0}, unit.size()) |
                                   std::views::filter([&](std::size_t file) { return unit[file] == of; }) |
                                   std::views::transform([&](std::size_t file) {
                                       return std::filesystem::path(per_section[file].name).stem().string();
                                   }) |
                                   std::views::join_with('_') | std::ranges::to<std::string>());
        };
        const auto store = [&](const std::string& name, const std::string& text) {
            const std::string path_of = (std::filesystem::path(args.output) / name).string();
            std::ofstream     out(path_of, std::ios::binary | std::ios::trunc);
            if (out.write(text.data(), static_cast<std::streamsize>(text.size())))
                return true;
            std::println(stderr, "{}: cannot write '{}'", kProgram, path_of);
            return false;
        };
        const std::vector<std::size_t> units =
            std::views::iota(std::size_t{0}, unit.size()) |
            std::views::filter([&](std::size_t file) { return unit[file] == file; }) | std::ranges::to<std::vector>();
        const bool        units_stored = std::ranges::all_of(units, [&](std::size_t of) {
            const std::vector<std::size_t> members =
                std::views::iota(std::size_t{0}, unit.size()) |
                std::views::filter([&](std::size_t file) { return unit[file] == of; }) |
                std::ranges::to<std::vector>();
            if (members.size() > 1) {
                std::println(stderr,
                             "{}: {} name each other's classes, so they are the one module unit `{}`",
                             kProgram,
                             members |
                                 std::views::transform([&](std::size_t file) { return per_section[file].name; }) |
                                 std::views::join_with(std::string_view(" and ")) | std::ranges::to<std::string>(),
                             named(of));
                ++found;
            }
            const std::string included =
                members | std::views::transform(include_of) | std::views::join | std::ranges::to<std::string>();
            const std::set<std::size_t> imported =
                members | std::views::transform([&](std::size_t file) -> const std::vector<std::size_t>& {
                    return includes[file];
                }) |
                std::views::join | std::views::transform([&](std::size_t file) { return unit[file]; }) |
                std::views::filter([&](std::size_t other) { return other != of; }) | std::ranges::to<std::set>();
            const std::string imports =
                imported |
                std::views::transform([&](std::size_t other) { return std::format("import {};\n", named(other)); }) |
                std::views::join | std::ranges::to<std::string>();
            // Each class once, a specialization being its template's name.
            const std::set<std::string> classes =
                members |
                std::views::transform([&](std::size_t file) -> const std::vector<split_inline::DraftSynopsis>& {
                    return per_section[file].drafts;
                }) |
                std::views::join | std::views::filter([](const split_inline::DraftSynopsis& synopsis) {
                    return !split_inline::class_shell(synopsis).text.empty();
                }) |
                std::views::transform(&split_inline::DraftSynopsis::name) | std::ranges::to<std::set>();
            const std::string exported = classes | std::views::transform([&](const std::string& name) {
                                             return std::format("using {}::{};\n", args.name_space, name);
                                         }) |
                                         std::views::join | std::ranges::to<std::string>();
            const auto        text     = [&](std::string_view with) {
                return std::format(
                    "module;\n\n{}\nexport module {};\n\n{}export namespace {} {{\n{}}} // namespace {}\n",
                    included,
                    named(of),
                    with,
                    args.name_space,
                    exported,
                    args.name_space);
            };
            const std::string file_of = std::format("{}.cppm", named(of));
            if (!store(file_of, text(imports.empty() ? std::string() : imports + "\n")))
                return false;
            // Without its imports, which need the other units built.
            const std::string            path_of = (std::filesystem::path(args.output) / file_of).string();
            const frontend::ParsedHeader check   = split_inline::parse_rewritten(
                kProgram, path_of, with_arguments(options, path_of, found_from), text(std::string_view()));
            if (check.ast == nullptr || check.had_error) {
                std::println(stderr, "{}: {} does not parse as it is written", kProgram, file_of);
                ++found;
            }
            return true;
        });
        const std::string all_of_them  = std::format("export module {};\n\n{}",
                                                     module,
                                                     units | std::views::transform([&](std::size_t of) {
                                                        return std::format("export import {};\n", named(of));
                                                     }) | std::views::join |
                                                         std::ranges::to<std::string>());
        if (!units_stored || !store(std::format("{}.cppm", module), all_of_them)) {
            std::filesystem::remove_all(root, failed);
            return 1;
        }
    }
    std::filesystem::remove_all(root, failed);
    return found == 0 ? 0 : 1;
}

} // namespace beman::specgen::driver
