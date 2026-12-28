// src/beman/specgen/split_inline/command.cpp                      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/command.hpp>

#include <beman/specgen/foundation/option_table.hpp>
#include <beman/specgen/frontend/compile_args.hpp>
#include <beman/specgen/frontend/parse_header.hpp>
#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>
#include <beman/specgen/split_inline/section_order.hpp>
#include <beman/specgen/split_inline/shape.hpp>

#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/ASTUnit.h>

#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <expected>
#include <format>
#include <functional>
#include <fstream>
#include <ios>
#include <iterator>
#include <optional>
#include <print>
#include <span>
#include <sstream>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace beman::specgen::split_inline {

namespace {

struct Arguments {
    std::string              header;
    std::string              output    = "-";
    bool                     in_place  = false;
    bool                     unchecked = false;
    bool                     no_format = false;
    Options                  options;
    std::string              compile_commands_dir;
    bool                     no_compile_commands = false;
    std::vector<std::string> clang_args;
};

using Set = std::expected<void, std::string>;

// The options, once: what the scan reads and what the usage text shows
// (foundation/option_table.hpp). The last three rows are the caller's: `--`
// is cut off before the scan, and the other two stop it.
constexpr foundation::option<Arguments> kOptions[]{
    {"-o",
     "",
     "<file>",
     "write the converted header to <file>; `-` (the\ndefault) is standard output",
     [](Arguments& a, std::string_view value) -> Set {
         a.output = value;
         return {};
     }},
    {"--in-place",
     "",
     "",
     "write the converted header over <header>",
     [](Arguments& a, std::string_view) -> Set {
         a.in_place = true;
         return {};
     }},
    {"--move-comments",
     "",
     "",
     "carry the `//!` docblock above a moved definition\n"
     "along with it, and place the definition under the\n"
     "`\\rSec` section its `\\ref` group names, writing\n"
     "the section header when the header has none yet;\n"
     "without this every comment stays where it is",
     [](Arguments& a, std::string_view) -> Set {
         a.options.comments = Comments::Move;
         return {};
     }},
    {"--section-depth",
     "",
     "<n>",
     "the `\\rSec` depth of a header the tool writes when\n"
     "no sibling section is there to copy it from\n"
     "(default 3)",
     [](Arguments& a, std::string_view value) -> Set {
         const auto [end, ec] = std::from_chars(value.data(), value.data() + value.size(), a.options.section_depth);
         if (ec != std::errc{} || end != value.data() + value.size() || a.options.section_depth < 0)
             return std::unexpected(
                 std::format("--section-depth wants a small non-negative integer, not '{}'", value));
         return {};
     }},
    {"--no-format",
     "",
     "",
     "leave what the tool writes as copied bytes; by\n"
     "default the inserted definitions take the\n"
     "`.clang-format` found above <header>",
     [](Arguments& a, std::string_view) -> Set {
         a.no_format = true;
         return {};
     }},
    {"--unchecked",
     "",
     "",
     "write the result even if it no longer parses",
     [](Arguments& a, std::string_view) -> Set {
         a.unchecked = true;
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
    {"--version", "", "", "print the version and exit"},
    {"-h", "--help", "", "print this text and exit"},
};

std::optional<std::string> read_all(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::nullopt;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

bool write_all(const std::string& path, std::string_view text) {
    if (path == "-") {
        std::fwrite(text.data(), 1, text.size(), stdout);
        return std::fflush(stdout) == 0;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(out);
}

// The parse `generate` would do of the same header: the same precedence of
// compile-argument sources, resolved once.
frontend::ParseOptions parse_options(const Invocation& invocation, const Arguments& args) {
    const frontend::ParseOptions raw{.extra_args             = args.clang_args,
                                     .compile_commands_dir   = args.compile_commands_dir,
                                     .probe_compile_commands = !args.no_compile_commands};
    const frontend::ResolvedArgs resolved = frontend::resolve_extra_args(args.header, raw);
    if (!resolved.source.empty())
        std::println(stderr,
                     "{}: using compile flags for '{}' from the database entry in '{}'",
                     invocation.program,
                     args.header,
                     resolved.source);
    return frontend::ParseOptions{
        .extra_args = resolved.args, .compile_commands_dir = {}, .probe_compile_commands = false};
}

frontend::ParsedHeader parse_text(const Invocation&             invocation,
                                  const Arguments&              args,
                                  const frontend::ParseOptions& options,
                                  std::string_view              text) {
    return parse_rewritten(invocation.program, args.header, options, text);
}

// Whether the converted text parses without errors.
bool reparses_clean(const Invocation&             invocation,
                    const Arguments&              args,
                    const frontend::ParseOptions& options,
                    std::string_view              text) {
    const frontend::ParsedHeader check = parse_text(invocation, args, options, text);
    return check.ast != nullptr && !check.had_error;
}

// The arguments as the command's settings, or the exit status of a run that
// ends with them: a usage error, `--help` or `--version`.
std::expected<Arguments, int> parse_arguments(const Invocation& invocation, const std::vector<std::string>& argv) {
    const auto usage_error = [&](bool show_usage) {
        if (show_usage)
            std::print(stderr, "{}", usage_text(invocation));
        return std::unexpected(2);
    };
    const auto dash_dash = std::ranges::find(argv, std::string_view("--"));
    Arguments  initial;
    initial.clang_args.assign(dash_dash == argv.end() ? argv.end() : std::next(dash_dash), argv.end());

    auto scanned = foundation::parse_options<Arguments>(
        kOptions, std::span<const std::string>(argv.begin(), dash_dash), std::move(initial));
    if (!scanned) {
        const foundation::option_stop& stop = scanned.error();
        if (stop.handled_by_caller == "-h") {
            std::print(stdout, "{}", usage_text(invocation));
            return std::unexpected(0);
        }
        if (stop.handled_by_caller == "--version") {
            std::println(stdout, "{}", invocation.version);
            return std::unexpected(0);
        }
        std::println(stderr, "{}: {}", invocation.program, stop.message);
        return usage_error(stop.show_usage);
    }
    Arguments args = std::move(scanned->options);
    if (scanned->positional.empty()) {
        std::println(stderr, "{}: a header path is required", invocation.program);
        return usage_error(true);
    }
    if (scanned->positional.size() > 1) {
        std::println(stderr,
                     "{}: converts one header per run; '{}' and '{}' were both given",
                     invocation.program,
                     scanned->positional[0],
                     scanned->positional[1]);
        return usage_error(false);
    }
    args.header = scanned->positional.front();
    if (args.in_place && args.output != "-") {
        std::println(stderr, "{}: --in-place and -o name two destinations; give one", invocation.program);
        return usage_error(false);
    }
    if (args.in_place)
        args.output = args.header;
    return args;
}

} // namespace

namespace {

// What `tidy` does beyond `split`, for its usage text.
constexpr std::string_view kGroupsUsage =
    "Then put the `\\ref` groups of each class body into the order the Standard's\n"
    "class synopses keep: constructors, destructor, assignment, swap, iterators,\n"
    "capacity, element access, modifiers, observers, comparisons. A group moves\n"
    "whole, between the same two access specifiers; one whose title is none of\n"
    "those travels with the group above it. A class whose non-static data members\n"
    "would change order is refused and left as written.\n"
    "\n"
    "Then put each run of out-of-line member definitions into the order of their\n"
    "declarations in the class body, each with the comment lines directly above\n"
    "it. A `\\rSec` section header, or anything else between two definitions, ends\n"
    "a run, so a definition stays in its section.\n"
    "\n"
    "Before that, where `\\rSec` sections follow the class: a definition under\n"
    "another section than the one its `\\ref` group names moves to the end of its\n"
    "own, which is written after the last when there is none for that group, and\n"
    "the sections go into the order of the class's groups. A section no group\n"
    "names travels with the one above it.\n"
    "\n"
    "Nothing is written unless the result declares what the header did: the same\n"
    "classes with their data members in the same order, the same functions.\n"
    "\n";

} // namespace

bool beside_header(std::string_view                             program,
                   const std::string&                           header,
                   std::string_view                             text,
                   const std::function<void(std::string_view)>& use) {
    llvm::SmallString<256> model(llvm::sys::path::parent_path(header));
    llvm::sys::path::append(model, ".split_inline-%%%%%%.hpp");
    llvm::SmallString<256> temp;
    int                    fd = -1;
    if (llvm::sys::fs::createUniqueFile(model, fd, temp)) {
        std::println(stderr, "{}: could not create a temporary file beside '{}'", program, header);
        return false;
    }
    {
        llvm::raw_fd_ostream out(fd, /*shouldClose=*/true);
        out << text;
    }
    use(std::string_view(temp));
    llvm::sys::fs::remove(temp);
    return true;
}

frontend::ParsedHeader parse_rewritten(std::string_view              program,
                                       const std::string&            header,
                                       const frontend::ParseOptions& options,
                                       std::string_view              text,
                                       clang::DiagnosticConsumer*    diagnostics) {
    frontend::ParsedHeader parsed;
    beside_header(program, header, text, [&](std::string_view path) {
        parsed = frontend::parse_header(path, options, diagnostics);
    });
    return parsed;
}

namespace {

// The errors of a parse, each by its line of the main file.
class ErrorLines : public clang::DiagnosticConsumer {
  public:
    explicit ErrorLines(std::map<unsigned, std::string>& found) : found_(found) {}

    void HandleDiagnostic(clang::DiagnosticsEngine::Level level, const clang::Diagnostic& info) override {
        clang::DiagnosticConsumer::HandleDiagnostic(level, info);
        if (level < clang::DiagnosticsEngine::Error || !info.hasSourceManager() || !info.getLocation().isValid())
            return;
        const clang::SourceManager& sm  = info.getSourceManager();
        const clang::SourceLocation loc = sm.getFileLoc(info.getLocation());
        if (sm.getFileID(loc) != sm.getMainFileID())
            return;
        llvm::SmallString<128> message;
        info.FormatDiagnostic(message);
        found_.try_emplace(sm.getSpellingLineNumber(loc), std::string(message));
    }

  private:
    std::map<unsigned, std::string>& found_;
};

} // namespace

frontend::ParsedHeader parse_quietly(std::string_view                 program,
                                     const std::string&               header,
                                     const frontend::ParseOptions&    options,
                                     std::string_view                 text,
                                     std::map<unsigned, std::string>& errors) {
    ErrorLines quiet(errors);
    return parse_rewritten(program, header, options, text, &quiet);
}

std::string usage_text(const Invocation& invocation) {
    // The rows are passed to std::format as an argument, never as part of the
    // format string (decision format-print-output).
    return std::format("usage: {} <header> [options] [-- <clang args>...]\n"
                       "\n"
                       "Move the in-class member function definitions of every class in <header> out\n"
                       "of line, after the class and inside the namespace block that encloses it.\n"
                       "Hidden friends, defaulted and deleted members stay in the class.\n"
                       "\n"
                       "{}"
                       "options:\n"
                       "{}"
                       "\n"
                       "A member the tool will not move is reported on standard error and left in the\n"
                       "class; the rest of the header is still converted. Exit status is 0 when every\n"
                       "in-class definition moved, 1 when any was refused or the header did not parse,\n"
                       "2 for a usage error.\n",
                       invocation.program,
                       invocation.order_groups ? kGroupsUsage : std::string_view(),
                       foundation::option_rows<Arguments>(kOptions));
}

int run_command(const Invocation& invocation, const std::vector<std::string>& argv) {
    const std::expected<Arguments, int> parsed = parse_arguments(invocation, argv);
    if (!parsed)
        return parsed.error();
    const Arguments& args = *parsed;

    const std::optional<std::string> source = read_all(args.header);
    if (!source) {
        std::println(stderr, "{}: cannot read '{}'", invocation.program, args.header);
        return 1;
    }
    const frontend::ParseOptions options       = parse_options(invocation, args);
    frontend::ParsedHeader       parsed_header = frontend::parse_header(args.header, options);
    if (parsed_header.ast == nullptr) {
        std::println(stderr, "{}: Clang could not parse '{}'", invocation.program, args.header);
        return 1;
    }
    if (parsed_header.had_error) {
        std::println(stderr,
                     "{}: Clang reported errors parsing '{}'; a rewrite of a partial AST is not safe, so "
                     "nothing was written. Fix the header, or pass the compile flags it needs after `--`",
                     invocation.program,
                     args.header);
        return 1;
    }

    const Rewrite     plan    = plan_rewrite(*parsed_header.ast, args.options);
    const Applied     applied = apply_edits_tracked(*source, plan.edits);
    const std::string result =
        args.no_format ? applied.text : format_inserted(args.header, applied.text, applied.inserted);
    // substrate generic algorithm: effect walk: reports each refusal.
    std::ranges::for_each(plan.refusals, [&](const Refusal& r) {
        std::println(stderr, "{}: {}:{}: refused: {}", invocation.program, args.header, r.line, r.reason);
    });

    const auto not_clean = [&] {
        std::println(stderr,
                     "{}: the converted '{}' does not parse cleanly, so nothing was written; "
                     "--unchecked writes it anyway for inspection",
                     invocation.program,
                     args.header);
        return 1;
    };
    if (!invocation.order_groups) {
        if (!args.unchecked && plan.moved > 0 && !reparses_clean(invocation, args, options, result))
            return not_clean();
        if (!write_all(args.output, result)) {
            std::println(stderr, "{}: cannot write '{}'", invocation.program, args.output);
            return 1;
        }
        return plan.refusals.empty() ? 0 : 1;
    }

    // Each further pass reads the result of the one before it, so that is
    // parsed again when it changed anything: the check `split` makes of its
    // own result, and the AST the next pass finds its classes in.
    using Pass = Rewrite (*)(std::string_view, clang::ASTUnit&);
    static constexpr std::array<Pass, 4> passes{
        [](std::string_view text, clang::ASTUnit& ast) { return order_groups(text, class_bodies(ast)); },
        [](std::string_view text, clang::ASTUnit& ast) {
            return place_definitions(text, class_bodies(ast), member_definitions(ast));
        },
        [](std::string_view text, clang::ASTUnit& ast) {
            return order_sections(text, class_bodies(ast), member_definitions(ast));
        },
        [](std::string_view text, clang::ASTUnit& ast) { return order_definitions(text, member_definitions(ast)); },
    };
    const std::vector<std::string> original = shape(*parsed_header.ast);
    std::string                    text     = result;
    frontend::ParsedHeader         current  = std::move(parsed_header);
    bool                           stale    = plan.moved > 0;
    bool                           refused  = !plan.refusals.empty();
    // all_of for its short circuit: a pass that cannot be given a clean
    // parse ends the run.
    const bool clean = std::ranges::all_of(passes, [&](Pass pass) {
        if (stale)
            current = parse_text(invocation, args, options, text);
        if (current.ast == nullptr || current.had_error)
            return false;
        const Rewrite step = pass(text, *current.ast);
        // substrate generic algorithm: effect walk: reports each refusal.
        std::ranges::for_each(step.refusals, [&](const Refusal& r) {
            std::println(stderr, "{}: {}:{}: refused: {}", invocation.program, args.header, r.line, r.reason);
        });
        refused = refused || !step.refusals.empty();
        stale   = step.moved > 0;
        if (stale)
            text = apply_edits(text, step.edits);
        return true;
    });
    // `--unchecked` writes what there is, for inspection.
    if (!args.unchecked) {
        if (clean && stale)
            current = parse_text(invocation, args, options, text);
        if (!clean || current.ast == nullptr || current.had_error)
            return not_clean();
        // The oracle: a rewrite that only moves text declares what the
        // header declared, each class's data members in the order they had.
        if (const auto difference = shape_difference(original, shape(*current.ast))) {
            std::println(stderr,
                         "{}: the tidied '{}' does not declare what the header does ({}), so nothing was "
                         "written; --unchecked writes it anyway for inspection",
                         invocation.program,
                         args.header,
                         *difference);
            return 1;
        }
    }
    if (!write_all(args.output, text)) {
        std::println(stderr, "{}: cannot write '{}'", invocation.program, args.output);
        return 1;
    }
    return refused ? 1 : 0;
}

} // namespace beman::specgen::split_inline
