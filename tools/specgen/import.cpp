// tools/specgen/import.cpp                                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen import`: the working draft's LaTeX in, IR JSON out
// (docs/plans/draft-import.md). Clang-free.

#include "driver.hpp"

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/ir_json.hpp>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <print>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

namespace beman::specgen::driver {

int import_command(const std::vector<std::string>& args) {
    std::string              file;
    std::string              output;
    std::vector<std::string> sections;
    // substrate generic algorithm: cursor scan: an option that takes a value consumes the
    // next argument, so the index is the loop's state (as in the other
    // commands' option loops).
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg  = args[i];
        const auto         next = [&](std::string& dest) {
            if (i + 1 >= args.size()) {
                std::println(stderr, "specgen: {} requires an argument", arg);
                return false;
            }
            dest = args[++i];
            return true;
        };
        if (arg == "-h" || arg == "--help") {
            return usage(stdout, 0);
        } else if (arg == "--section") {
            std::string name;
            if (!next(name))
                return 2;
            sections.push_back(std::move(name));
        } else if (arg == "-o" || arg == "--output") {
            if (!next(output))
                return 2;
        } else if (!arg.empty() && arg.front() != '-') {
            if (!file.empty()) {
                std::println(stderr, "specgen: import reads one source file, not '{}' and '{}'", file, arg);
                return 2;
            }
            file = arg;
        } else {
            std::println(stderr, "specgen: unknown option '{}'", arg);
            return usage(stderr, 2);
        }
    }
    if (file.empty()) {
        std::println(stderr, "specgen: import requires a draft source file");
        return usage(stderr, 2);
    }
    if (sections.empty()) {
        std::println(stderr, "specgen: import requires at least one --section <stable-name>");
        return 2;
    }
    const auto source = read_all(file);
    if (!source) {
        std::println(stderr, "specgen: cannot read '{}'", file);
        return 1;
    }

    const beman::specgen::draft_import::Result imported =
        beman::specgen::draft_import::import_sections(*source, {.sections = sections});
    const bool failed = std::ranges::any_of(imported.diagnostics, [](const auto& diagnostic) {
        return diagnostic.severity == beman::specgen::Severity::Error;
    });
    // substrate generic algorithm: effect walk: formatted output, not a fold.
    for (const auto& diagnostic : imported.diagnostics) {
        std::println(stderr,
                     "specgen: {}: {}{}{}",
                     beman::specgen::severity_label(diagnostic.severity),
                     diagnostic.section,
                     diagnostic.section.empty() ? "" : ": ",
                     diagnostic.message);
    }
    if (failed)
        return 1;

    const std::string json = ir::emit_json(imported.document);
    if (output.empty()) {
        std::println(stdout, "{}", json);
        return 0;
    }
    std::ofstream out(output, std::ios::binary);
    out << json << '\n';
    if (!out) {
        std::println(stderr, "specgen: cannot write '{}'", output);
        return 1;
    }
    return 0;
}

} // namespace beman::specgen::driver
