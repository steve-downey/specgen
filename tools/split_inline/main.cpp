// tools/split_inline/main.cpp                                     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// split_inline: move a header's in-class member function definitions out of
// line (docs/plans/split-inline.md). The command is `specgen header split`,
// and this executable is the name it had before, kept for one release: both
// call split_inline::run_command (decision split-inline-in-place-namespace).

#include <beman/specgen/split_inline/command.hpp>

#include <beman/specgen/frontend/crash_handler.hpp>

#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kVersion   = BEMAN_SPECGEN_VERSION;
constexpr std::string_view kGitCommit = BEMAN_SPECGEN_GIT_COMMIT;

} // namespace

int main(int argc, char** argv) {
    beman::specgen::frontend::install_crash_handler(
        argv[0],
        std::format(
            "split_inline {} (git {}) crashed. To report it, include this output and the header it was run on;\n"
            "the release's split_inline.debug asset resolves the offsets below.\n",
            kVersion,
            kGitCommit));
    const std::string version = std::format("split_inline {} (git {})", kVersion, kGitCommit);
    return beman::specgen::split_inline::run_command({.program = "split_inline", .version = version},
                                                     std::vector<std::string>(argv + 1, argv + argc));
}
