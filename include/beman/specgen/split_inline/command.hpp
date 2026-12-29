// include/beman/specgen/split_inline/command.hpp         -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// split_inline -- the command: read the arguments, parse the header the way
// `specgen generate` would, plan the rewrite (rewrite.hpp), check that the
// result still parses, and write it. One function, which two executables call:
// `specgen header split` and, for one more release, `split_inline` itself
// (docs/plans/spectidy-specread.md, `executables`). What differs between them
// is the name a diagnostic and the usage text open with. `specgen header tidy`
// is the same command with a pass more.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_COMMAND_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_COMMAND_HPP

#include <beman/specgen/frontend/compile_args.hpp>
#include <beman/specgen/frontend/parse_header.hpp>

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// How the command was reached.
struct Invocation {
    // What the user typed to reach it, `split_inline` or `specgen header
    // split`: every diagnostic opens with it, and the usage line names it.
    std::string_view program;
    // What `--version` prints, without the newline.
    std::string_view version;
    // `specgen header tidy`: after the definitions are out of line, the
    // `\ref` groups of each class body are put into the order the Standard's
    // synopses keep (group_order.hpp).
    bool order_groups = false;
};

// `use`, given the path of a temporary file beside `header` that holds `text`,
// so that relative includes resolve as they did; the file is gone afterwards.
// False, said as `program`, when it could not be written.
bool beside_header(std::string_view                             program,
                   const std::string&                           header,
                   std::string_view                             text,
                   const std::function<void(std::string_view)>& use);

// `text` parsed in the place of `header`, under the same options, from such a
// file. No
// AST when the file could not be written, which is said as `program`. What
// every command that rewrites a header checks its result with. Clang's
// diagnostics go to `diagnostics` when it is given.
frontend::ParsedHeader parse_rewritten(std::string_view              program,
                                       const std::string&            header,
                                       const frontend::ParseOptions& options,
                                       std::string_view              text,
                                       clang::DiagnosticConsumer*    diagnostics = nullptr);

// The same, with nothing said of what Clang finds: its errors are given back
// in `errors`, each by its line of `text`, the first on a line, in Clang's
// words.
frontend::ParsedHeader parse_quietly(std::string_view                 program,
                                     const std::string&               header,
                                     const frontend::ParseOptions&    options,
                                     std::string_view                 text,
                                     std::map<unsigned, std::string>& errors);

// The usage text, as `--help` prints it.
std::string usage_text(const Invocation& invocation);

// Runs the command over the arguments after its name, and returns the
// process's exit status: 0 when every in-class definition moved, 1 when any
// was refused or the header did not parse, 2 for a usage error.
int run_command(const Invocation& invocation, const std::vector<std::string>& args);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_COMMAND_HPP
