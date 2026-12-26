// tools/specgen/conform.cpp                                       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header conform`: a header against the draft's subclauses
// (docs/plans/spectidy-specread.md, part 4). This is the report: each class
// the header defines, beside the draft's synopsis of the class of that name,
// and what only one of them declares. It reads the header's declarations,
// as the synopsis `generate` extracts has them, and no markup; it writes
// nothing.

#include "driver.hpp"

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/option_table.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/frontend/build_document.hpp>
#include <beman/specgen/frontend/build_failure.hpp>
#include <beman/specgen/frontend/compile_args.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/synopsis_check.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <expected>
#include <format>
#include <iterator>
#include <print>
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
                       "`noexcept`, `static`, `friend`, `= default` or `= delete`. Nothing is written.\n"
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
    return args;
}

// Every synopsis that names a class, anywhere in the nodes.
void collect_synopses(const std::vector<ir::Node>& nodes, std::vector<const ir::Synopsis*>& out) {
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

} // namespace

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
    std::ranges::for_each(draft.missing, [&](const std::string& name) {
        std::println(stderr, "{}: '{}' is not in the draft at {}", kProgram, name, args.draft);
    });

    const std::vector<const ir::Synopsis*> ours   = synopses_of(built->result.document);
    const std::vector<const ir::Synopsis*> theirs = synopses_of(draft.document);
    std::size_t                            found  = draft.missing.size();
    const auto                             report = [&](std::string_view of, std::string_view message) {
        std::println(stderr, "{}: {}: {}: {}", kProgram, args.header, of, message);
        ++found;
    };
    std::ranges::for_each(ours, [&](const ir::Synopsis* synopsis) {
        const auto same = std::ranges::find(theirs, synopsis->name, &ir::Synopsis::name);
        if (same == theirs.end()) {
            report(synopsis->name, "the header defines this class, and the draft's subclauses have no synopsis of it");
            return;
        }
        std::ranges::for_each(
            synopsis_check::compare((*same)->code, synopsis->code), [&](const synopsis_check::Finding& finding) {
                report(synopsis->name, std::format("`{}`: {}", finding.declaration, in_these_words(finding.message)));
            });
    });
    std::ranges::for_each(theirs, [&](const ir::Synopsis* synopsis) {
        if (!std::ranges::contains(ours, synopsis->name, &ir::Synopsis::name))
            report(synopsis->name, "the draft has a synopsis of this class, and the header does not define it");
    });
    return found == 0 ? 0 : 1;
}

} // namespace beman::specgen::driver
