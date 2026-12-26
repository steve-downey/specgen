// tools/specgen/driver.hpp                                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// What the driver's commands share that is not wording: the version, the
// usage text, reading a file whole, and the commands themselves, one to a
// file, which main.cpp's table names.

#ifndef BEMAN_SPECGEN_TOOLS_SPECGEN_DRIVER_HPP
#define BEMAN_SPECGEN_TOOLS_SPECGEN_DRIVER_HPP

#include <cstdio>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::driver {

inline constexpr std::string_view kVersion   = BEMAN_SPECGEN_VERSION;
inline constexpr std::string_view kGitCommit = BEMAN_SPECGEN_GIT_COMMIT;

// Prints the usage text to `out` and returns `code`, so a command's early
// exit is `return usage(stderr, 2);`.
int usage(std::FILE* out, int code);

// The file at `path`, or standard input for "-", read whole; nothing when it
// cannot be opened. The second names the file in its error.
std::optional<std::string>              read_all(const std::string& path);
std::expected<std::string, std::string> read_all_or_fail(const std::string& path);

// The commands, each given the arguments after its own name, and returning
// the process's exit status.
int render_command(const std::vector<std::string>& args);     // render.cpp
int generate_command(const std::vector<std::string>& args);   // generate.cpp
int import_command(const std::vector<std::string>& args);     // import.cpp
int dump_decls_command(const std::vector<std::string>& args); // dump_decls.cpp
int header_command(const std::vector<std::string>& args);     // header.cpp: a group of commands
int conform_command(const std::vector<std::string>& args);    // conform.cpp: `header conform`
int expand_command(const std::vector<std::string>& args);     // expand.cpp: `header expand`
int new_command(const std::vector<std::string>& args);        // new.cpp: `header new`

} // namespace beman::specgen::driver

#endif // BEMAN_SPECGEN_TOOLS_SPECGEN_DRIVER_HPP
