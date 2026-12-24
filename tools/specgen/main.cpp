// tools/specgen/main.cpp                                           -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The specgen driver.
//
// Four commands, each in a file of its own beside this one, on either side of
// the IR boundary (decision ir-boundary):
//
//   render      IR JSON in, wording fragments out. Runs no compiler, so the
//               backend goldens exercise it on checked-in IR alone (decision
//               clang-free-render-mode).
//   generate    headers in, wording out, in one pass: the IR stays in memory
//               and is never written anywhere unless `--emit-ir` asks for it,
//               in which case emitting it is all the command does. Parses
//               through the Clang front end, which every build has (decision
//               llvm-toolchain-pin).
//
//   import      the working draft's LaTeX in, IR JSON out: the way unchanged
//               wording enters a paper without being retyped
//               (docs/plans/draft-import.md). Clang-free, like `render`.
//   dump-decls  debug mode: prints the decl/comment interleave design
//               §3.2 builds for a header.
//
// Either rendering command takes a whole paper, not just a document: several
// headers or several `--from-ir` inputs render as one, validated against the
// union of their documented names, and written as the joined whole, as
// per-clause fragments, or as both (decision paper-is-the-invocation).
// `--depfile` then says what the run read to produce them, so a build can
// rebuild the wording when a header moves (decision depfile-emission).

#include "driver.hpp"

#include <beman/specgen/frontend/crash_handler.hpp>

#include <algorithm>
#include <format>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace driver = beman::specgen::driver;

// A command: its name on the command line, and what runs it, given the
// arguments after the name. Adding a command is adding a row here and a
// file beside this one.
struct Command {
    std::string_view name;
    int (*run)(const std::vector<std::string>& args);
};

constexpr Command kCommands[]{
    {"render", driver::render_command},
    {"generate", driver::generate_command},
    {"import", driver::import_command},
    {"dump-decls", driver::dump_decls_command},
    {"header", driver::header_command},
};

} // namespace

int main(int argc, char** argv) {
    beman::specgen::frontend::install_crash_handler(
        argv[0],
        std::format("specgen {} (git {}) crashed. To report it, include this output and the header it was run on;\n"
                    "the release's specgen.debug asset resolves the offsets below.\n",
                    driver::kVersion,
                    driver::kGitCommit));
    const std::vector<std::string> args(argv + 1, argv + argc);
    if (args.empty())
        return driver::usage(stderr, 2);

    const std::string& command = args.front();
    if (command == "-h" || command == "--help")
        return driver::usage(stdout, 0);
    if (command == "--version") {
        std::println(stdout, "specgen {} (git {})", driver::kVersion, driver::kGitCommit);
        return 0;
    }
    if (const auto found = std::ranges::find(kCommands, command, &Command::name); found != std::end(kCommands))
        return found->run({args.begin() + 1, args.end()});

    std::println(stderr, "specgen: unknown command '{}'", command);
    return driver::usage(stderr, 2);
}
