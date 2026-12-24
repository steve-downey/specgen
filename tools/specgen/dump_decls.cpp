// tools/specgen/dump_decls.cpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen dump-decls`: prints the decl/comment interleave design §3.2 builds
// for a header (debug).

#include "driver.hpp"

#include <beman/specgen/frontend/build_failure.hpp>
#include <beman/specgen/frontend/compile_args.hpp>
#include <beman/specgen/frontend/build_document.hpp>
#include <beman/specgen/frontend/interleave.hpp>

#include <algorithm>
#include <cstdio>
#include <expected>
#include <print>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::driver {

namespace {

// Debug output is one line per item, so a multi-line raw comment
// (a docblock, or several merged `//` lines) is collapsed to its first line;
// the full text is still what frontend::SourceItem::label carries.
std::string first_line(const std::string& text) {
    const auto newline = text.find('\n');
    return newline == std::string::npos ? text : text.substr(0, newline);
}

} // namespace

int dump_decls_command(const std::vector<std::string>& args) {
    namespace frontend = beman::specgen::frontend;

    // Same "--" tail split as generate_command.
    const auto                     dash_dash = std::ranges::find(args, std::string_view("--"));
    const std::vector<std::string> head(args.begin(), dash_dash);
    const std::vector<std::string> tail(dash_dash == args.end() ? args.end() : dash_dash + 1, args.end());

    // Every header named, so a second one is reported rather than silently
    // winning over the first (issue #144).
    std::vector<std::string> headers;
    std::string              compile_commands_dir;
    bool                     no_compile_commands = false;

    // substrate generic algorithm: cursor scan: same index-load-bearing shape as
    // generate_command's identical loop above, and for the same reason --
    // next() advances i from inside the body.
    for (std::size_t i = 0; i < head.size(); ++i) {
        const std::string& arg  = head[i];
        auto               next = [&](std::string& dest) {
            if (i + 1 >= head.size()) {
                std::println(stderr, "specgen: {} requires an argument", arg);
                return false;
            }
            dest = head[++i];
            return true;
        };
        if (arg == "-h" || arg == "--help") {
            // An early *success* exit, the same as generate_command's:
            // `dump-decls --help` -- a command the examples document
            // advertises -- prints usage to stdout and exits 0 like its two
            // sibling commands, rather than falling into the "requires a
            // header path" error below.
            // The empty-argument case is separate and unaffected:
            // headers stays empty and the check below reports it verbatim.
            return usage(stdout, 0);
        } else if (arg == "--compile-commands") {
            if (!next(compile_commands_dir))
                return 2;
        } else if (arg == "--no-compile-commands") {
            no_compile_commands = true;
        } else if (!arg.empty() && arg.front() != '-') {
            headers.push_back(arg);
        } else {
            std::println(stderr, "specgen: unknown option '{}'", arg);
            return usage(stderr, 2);
        }
    }

    if (headers.empty()) {
        std::println(stderr, "specgen: dump-decls requires a header path");
        return usage(stderr, 2);
    }
    // One parse is one view; the interleave of several headers would be one
    // list with nothing in it to say where each began.
    if (headers.size() > 1) {
        std::println(stderr,
                     "specgen: dump-decls shows one header's parse, so it takes one header, not {}; "
                     "run it once per header",
                     headers.size());
        return 2;
    }
    const std::string& header = headers.front();

    // Same resolve-once-and-reuse shape as generate_command's --emit-ir path.
    const frontend::ParseOptions raw_options{.extra_args             = tail,
                                             .compile_commands_dir   = compile_commands_dir,
                                             .probe_compile_commands = !no_compile_commands};
    const frontend::ResolvedArgs resolved = frontend::resolve_extra_args(header, raw_options);
    if (!resolved.source.empty())
        std::println(
            stderr, "specgen: using compile flags for '{}' from the database entry in '{}'", header, resolved.source);
    const frontend::ParseOptions options{
        .extra_args = resolved.args, .compile_commands_dir = {}, .probe_compile_commands = false};

    const std::expected<frontend::InterleaveResult, frontend::BuildFailure> collected =
        frontend::collect_interleaved(header, options);
    // No header at all is not a partial parse: there is nothing to show, and
    // exiting 0 with nothing printed reads as an empty header (issue #144).
    // The same message and status as `generate` gives the same file.
    if (!collected) {
        std::println(stderr, "specgen: {}", collected.error().message);
        return 1;
    }
    const frontend::InterleaveResult& interleaved = *collected;
    // dump-decls keeps running on a partial parse rather than failing
    // on it -- generate does the opposite (see build_document's BuildFailure)
    // because this command's whole point is a debugging view of exactly what
    // the parse produced, and a partial collection is that view when the
    // parse is partial, not a reason to withhold it.
    if (interleaved.had_parse_error)
        std::println(stderr,
                     "specgen: warning: Clang reported an error parsing '{}'; the interleave below may be "
                     "incomplete or wrong",
                     header);

    // substrate generic algorithm: effect walk
    // Formatted output, not a fold: nothing is accumulated and nothing is
    // returned, so there is no verb to name here (same shape as render's
    // warning printer and generate's diagnostic printer above).
    for (const frontend::SourceItem& item : interleaved.items) {
        std::println(stdout,
                     "[{}] {}{}",
                     item.offset,
                     item.kind == frontend::SourceItem::Kind::Declaration ? "DECL " : "COMMENT ",
                     first_line(item.label));
    }
    return 0;
}

} // namespace beman::specgen::driver
