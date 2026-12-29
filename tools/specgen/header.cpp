// tools/specgen/header.cpp                                        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header`: the commands that rewrite a header
// (docs/plans/spectidy-specread.md). Only a command in this group writes a
// header, and none of them renders anything (`conform` reads the synopsis the
// front end extracts from the declarations, and `expand` the markup only to
// find the items marked `\asdraft`), and each
// names itself in its diagnostics, `specgen header split: ...`, so there is
// no question whose reading of a comment is meant.

#include "driver.hpp"

#include <beman/specgen/split_inline/command.hpp>

#include <algorithm>
#include <format>
#include <iterator>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::driver {

namespace {

int split_command(const std::vector<std::string>& args) {
    const std::string version = std::format("specgen {} (git {})", kVersion, kGitCommit);
    return split_inline::run_command({.program = "specgen header split", .version = version, .order_groups = false},
                                     args);
}

// The group's commands, as main.cpp's table has the driver's.
struct HeaderCommand {
    std::string_view name;
    int (*run)(const std::vector<std::string>& args);
};

int tidy_command(const std::vector<std::string>& args) {
    const std::string version = std::format("specgen {} (git {})", kVersion, kGitCommit);
    return split_inline::run_command({.program = "specgen header tidy", .version = version, .order_groups = true},
                                     args);
}

constexpr HeaderCommand kHeaderCommands[]{
    {"conform", conform_command},
    {"expand", expand_command},
    {"new", new_command},
    {"split", split_command},
    {"tidy", tidy_command},
};

} // namespace

int header_command(const std::vector<std::string>& args) {
    if (args.empty()) {
        std::println(stderr, "specgen header: a command is required");
        return usage(stderr, 2);
    }
    const std::string& command = args.front();
    if (command == "-h" || command == "--help")
        return usage(stdout, 0);
    if (const auto found = std::ranges::find(kHeaderCommands, command, &HeaderCommand::name);
        found != std::end(kHeaderCommands))
        return found->run({args.begin() + 1, args.end()});

    std::println(stderr, "specgen header: unknown command '{}'", command);
    return usage(stderr, 2);
}

} // namespace beman::specgen::driver
