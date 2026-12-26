// tools/specgen/new.cpp                                           -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header new`: the skeleton of a header that does not exist yet,
// from the draft's synopses (docs/plans/spectidy-specread.md, part 5). Each
// class the draft's subclauses have a synopsis of is written with no member,
// in the namespace asked for, and then scaffolded as `specgen header conform
// --insert` scaffolds a class: the draft's members, their stubs and sections,
// and the `\asdraft` markers. What the draft names of the library without
// `std::`, being inside `std` itself, is qualified last, by Clang's lookup
// (split_inline/qualify_std.hpp), and the headers of those names included.

#include "driver.hpp"
#include "scaffold.hpp"

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/option_table.hpp>
#include <beman/specgen/frontend/compile_args.hpp>
#include <beman/specgen/frontend/parse_header.hpp>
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
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::driver {

namespace {

constexpr std::string_view kProgram = "specgen header new";

struct Arguments {
    std::string              draft;
    std::vector<std::string> sections;
    std::string              name_space;
    std::string              output;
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
     "write the header to <file>; `-` is standard output",
     [](Arguments& a, std::string_view value) -> Set {
         a.output = value;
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
                       "C++ is reported and not written.\n"
                       "\n"
                       "The draft writes its synopses inside `std`, and so names the rest of the\n"
                       "library bare. Each such name is written `std::` here, by Clang's lookup, and\n"
                       "the standard headers that declare the names used are included. A name of\n"
                       "the standard header of a class written here is the author's to declare:\n"
                       "it is left without `std::`, and reported. The library's tags (`nullopt`)\n"
                       "stay the library's.\n"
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
    std::ranges::for_each(draft.missing, [&](const std::string& name) {
        std::println(stderr, "{}: '{}' is not in the draft at {}", kProgram, name, args.draft);
    });

    const frontend::ParseOptions options{.extra_args             = args.clang_args,
                                         .compile_commands_dir   = args.compile_commands_dir,
                                         .probe_compile_commands = !args.no_compile_commands};
    const bool                   to_stdout = args.output == "-";
    const std::string            path      = to_stdout ? std::string("specgen-header-new.hpp") : args.output;
    const std::string            guard     = to_stdout ? std::string() : guard_of(args.name_space, path);

    // The header as it is first parsed: each class with no member function
    // yet, every standard header that declares a name the synopses spell,
    // and `std` open in the namespace, so that what the draft names bare
    // resolves. The headers and the open `std` go at the end.
    std::vector<split_inline::DraftSynopsis> drafts = draft_synopses(draft.document);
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
        if (written.empty())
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
        std::ranges::for_each(written, place);
        const auto specialized = [&](const Written& one) {
            return std::ranges::any_of(
                written, [&](const Written& other) { return other.name == one.name && other.called != other.name; });
        };
        const auto  is_template = [](const Written& one) { return one.called == one.name; };
        std::string declarations;
        std::ranges::for_each(written | std::views::filter(specialized) | std::views::filter(is_template),
                              [&](const Written& one) { declarations += one.declared; });
        std::ranges::for_each(written | std::views::filter(std::not_fn(is_template)),
                              [&](const Written& one) { declarations += one.declared; });
        shells = declarations.empty() ? std::string() : declarations + "\n";
        std::ranges::for_each(ordered, [&](const Written* one) { shells += std::format("{}\n", one->text); });
        if (!guard.empty())
            out.text += std::format("#ifndef {0}\n#define {0}\n\n", guard);
        std::vector<std::string> trial = split_inline::headers_naming(named);
        if (!std::ranges::contains(trial, std::string("<utility>")))
            trial.emplace_back("<utility>");
        std::ranges::for_each(trial,
                              [&](const std::string& header) { out.text += std::format("#include {}\n", header); });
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
        const std::size_t before = drafts.front().unparsed.size();
        std::ranges::for_each(errors, [&](const std::pair<const unsigned, std::string>& error) {
            if (error.first == 0 || error.first > lines.size())
                return;
            std::string_view line = lines[error.first - 1];
            line.remove_prefix(std::min(line.find_first_not_of(" \t"), line.size()));
            if (!line.ends_with(';'))
                return;
            line.remove_suffix(1);
            std::ranges::for_each(drafts, [&](split_inline::DraftSynopsis& synopsis) {
                if (!std::ranges::contains(synopsis.unparsed, line, &split_inline::Unparsed::shown))
                    synopsis.unparsed.push_back({std::string(line), error.second});
            });
        });
        if (drafts.front().unparsed.size() == before) {
            // Nothing this command wrote a line of: Clang says it aloud.
            split_inline::parse_rewritten(kProgram, path, options, tried);
            std::println(
                stderr, "{}: the classes as the draft writes them do not parse, so nothing was written", kProgram);
            return 1;
        }
        begun = start();
    }
    std::ranges::for_each(begun.reports, [&](const std::string& report) {
        std::println(stderr, "{}: {}", kProgram, as_the_draft_says(report));
        ++found;
    });
    if (begun.text.empty() || empty.ast == nullptr) {
        std::println(stderr, "{}: the subclauses have no class to write, so nothing was written", kProgram);
        return 1;
    }
    const std::string&               text   = begun.text;
    const std::optional<std::string> filled = scaffold(kProgram,
                                                       path,
                                                       options,
                                                       text,
                                                       *empty.ast,
                                                       drafts,
                                                       {.insert = true, .fill_empty = true, .located = false},
                                                       found);
    if (!filled)
        return 1;

    // Last, `std::` on what resolved into `std` only because it was open.
    const frontend::ParsedHeader whole = split_inline::parse_rewritten(kProgram, path, options, *filled);
    if (whole.ast == nullptr || whole.had_error) {
        std::println(stderr, "{}: the header does not parse with `std` open, so nothing was written", kProgram);
        return 1;
    }
    // A class of the library's written here stands in place of its standard
    // header, and what else that header declares is the author's to declare:
    // it is left as the draft names it. The header is checked with all of
    // it qualified, as it does not parse without.
    std::vector<std::string>           own;
    std::map<std::string, std::string> written; // a standard header, and a class of it written here
    std::ranges::for_each(drafts, [&](const split_inline::DraftSynopsis& synopsis) {
        std::ranges::for_each(split_inline::headers_naming(synopsis.name), [&](const std::string& header) {
            own.push_back(header);
            written.try_emplace(header, synopsis.name);
        });
    });
    const split_inline::Qualified every = split_inline::qualify_std(*whole.ast);
    const split_inline::Qualified names = split_inline::qualify_std(*whole.ast, own);
    std::ranges::for_each(names.unknown, [&](const std::string& name) {
        std::println(stderr,
                     "{}: `{}` is used, and which standard header declares it is not known, so none is included "
                     "for it",
                     kProgram,
                     name);
        ++found;
    });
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
        std::string qualified = split_inline::apply_edits(*filled, with.edits);
        if (const std::size_t at = qualified.find(kUsing); at != std::string::npos)
            qualified.erase(at, kUsing.size());
        qualified = with_includes(qualified, with.headers);
        return split_inline::format_inserted(
            path, qualified, {split_inline::Span{0, static_cast<unsigned>(qualified.size())}});
    };
    const frontend::ParsedHeader check = split_inline::parse_rewritten(kProgram, path, options, closed(every));
    if (check.ast == nullptr || check.had_error) {
        std::println(stderr, "{}: the header does not parse once `std` is closed, so nothing was written", kProgram);
        return 1;
    }
    const std::string result = closed(names);
    if (to_stdout) {
        std::print(stdout, "{}", result);
    } else if (std::ofstream out(args.output, std::ios::binary | std::ios::trunc);
               !(out.write(result.data(), static_cast<std::streamsize>(result.size())))) {
        std::println(stderr, "{}: cannot write '{}'", kProgram, args.output);
        return 1;
    }
    return found == 0 ? 0 : 1;
}

} // namespace beman::specgen::driver
