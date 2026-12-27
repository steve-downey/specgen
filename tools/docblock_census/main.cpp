// tools/docblock_census/main.cpp                                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// docblock_census — how much of the draft's wording a docblock can say.
//
//   docblock_census [--examples N] [--details] <draft source file>...
//
// Every description of every clause the files hold is written as docblock
// markup and read back (docblock_writer.hpp). The report is the number that
// come back the same wording, and, for the others, what the writer found that
// a docblock cannot say and what the reader said of what was written.

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/docblock_writer.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/ir.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <map>
#include <print>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

namespace specgen = beman::specgen;
using specgen::foundation::overloaded;

// One description, and the subclause it is in.
struct Described {
    std::string                  section;
    const specgen::ir::SpecItem* item;
};

// substrate generic algorithm: tree walk: every item of a section and of the sections in it.
void collect(const std::vector<specgen::ir::Node>& nodes, std::string_view section, std::vector<Described>& out) {
    // substrate generic algorithm: tree walk: the children of one section.
    for (const specgen::ir::Node& node : nodes)
        std::visit(overloaded{[&](const specgen::ir::Section& s) { collect(s.children, s.stable_name, out); },
                              [&](const specgen::ir::SpecItem& item) {
                                  if (specgen::ir::has_description(item.descr))
                                      out.push_back(Described{std::string(section), &item});
                              },
                              [](const specgen::ir::Synopsis&) {},
                              [](const specgen::ir::FreeParagraph&) {}},
                   node);
}

// The stable names of a draft source file's clauses: its `\rSec0` headings.
std::vector<std::string> clauses(std::string_view tex) {
    constexpr std::string_view heading = "\\rSec0[";
    std::vector<std::string>   out;
    // substrate generic algorithm: cursor scan from one heading to the next; the position is the loop's state.
    for (std::size_t at = tex.find(heading); at != std::string_view::npos; at = tex.find(heading, at + 1)) {
        const std::size_t begin = at + heading.size();
        const std::size_t end   = tex.find(']', begin);
        if (end != std::string_view::npos)
            out.emplace_back(tex.substr(begin, end - begin));
    }
    return out;
}

// What went wrong with one description: the constructs the writer named and
// the errors the reader gave, as one line that is the same for every
// description it happened to.
std::string signature(const specgen::docblock_writer::RoundTrip& trip) {
    std::set<std::string> parts;
    // substrate generic algorithm: effect walk: each construct into the set once.
    for (const auto& finding : trip.written.findings)
        parts.insert(finding.construct);
    // substrate generic algorithm: effect walk: each error into the set once.
    for (const auto& diagnostic : trip.diagnostics)
        if (diagnostic.severity == specgen::Severity::Error)
            parts.insert("reader: " + diagnostic.message);
    if (parts.empty())
        return "(nothing found; the writer or the reader is wrong)";
    return parts | std::views::join_with(std::string_view(" + ")) | std::ranges::to<std::string>();
}

// What an occurrence of a construct is an occurrence of, for counting alike
// ones together: the macro a piece of raw LaTeX opens with, the kind of a span,
// and otherwise the start of the detail.
std::string detail_key(const specgen::docblock_writer::Finding& finding) {
    const std::string_view     detail = finding.detail;
    constexpr std::string_view begin  = "\\begin{";
    if (detail.starts_with(begin)) // an environment, by its name
        return std::string(detail.substr(0, std::min(detail.size(), detail.find('}') + 1)));
    if (detail.starts_with('\\')) {
        const auto end = std::ranges::find_if_not(
            detail.substr(1), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); });
        return std::string(detail.begin(), end);
    }
    if (const std::size_t in = detail.find(" in `"); in != std::string_view::npos)
        return std::string(detail.substr(0, in));
    return std::string(detail.substr(0, 48));
}

struct Tally {
    std::size_t              count = 0;
    std::vector<std::string> examples;
};

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> arguments(argv + 1, argv + argc);
    std::size_t                    examples = 0;
    bool                           details  = false;
    std::vector<std::string>       files;
    // substrate generic algorithm: cursor scan: an option takes the argument after it.
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        if (arguments[i] == "--examples" && i + 1 < arguments.size())
            examples = std::stoul(arguments[++i]);
        else if (arguments[i] == "--details")
            details = true;
        else
            files.push_back(arguments[i]);
    }
    if (files.empty()) {
        std::println(stderr, "usage: docblock_census [--examples N] [--details] <draft source file>...");
        return 2;
    }

    std::size_t                  total       = 0;
    std::size_t                  same        = 0;
    std::size_t                  named       = 0; // the same once the front end has resolved the exposition-only names
    std::size_t                  clean       = 0; // descriptions the importer kept nothing of as raw LaTeX
    std::size_t                  clean_named = 0;
    std::map<std::string, Tally> failures;
    std::map<std::string, std::pair<std::size_t, std::size_t>> constructs;  // in a description that survived, and not
    std::map<std::string, std::map<std::string, std::size_t>>  occurrences; // of each construct, by what it was
    std::map<std::string, std::size_t> raw_sets; // descriptions that did not survive, by the raw LaTeX in each
    // substrate generic algorithm: effect walk: one draft source file at a time, into the tallies.
    for (const std::string& file : files) {
        std::ifstream     in(file, std::ios::binary);
        const std::string tex((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (!in) {
            std::println(stderr, "docblock_census: cannot read {}", file);
            return 1;
        }
        const auto imported = specgen::draft_import::import_sections(
            tex, {.sections = clauses(tex), .source_name = std::filesystem::path(file).filename().string()});
        std::vector<Described> described;
        collect(imported.document.nodes, {}, described);
        std::size_t file_same = 0;
        // substrate generic algorithm: effect walk: one description at a time, into the tallies.
        for (const Described& one : described) {
            const auto trip = specgen::docblock_writer::round_trip(one.item->descr);
            ++total;
            std::set<std::string> seen;
            // substrate generic algorithm: effect walk: each construct of the description counted once.
            for (const auto& finding : trip.written.findings) {
                ++occurrences[finding.construct][detail_key(finding)];
                if (seen.insert(finding.construct).second)
                    ++(trip.same ? constructs[finding.construct].first : constructs[finding.construct].second);
            }
            const bool raw = seen.contains("raw LaTeX");
            clean += raw ? 0 : 1;
            if (trip.same_given_names) {
                same += trip.same ? 1 : 0;
                ++named;
                ++file_same;
                clean_named += raw ? 0 : 1;
                continue;
            }
            if (raw && std::getenv("CENSUS_RAW") != nullptr)
                // substrate generic algorithm: effect walk: each raw piece of one description, for a look.
                for (const auto& finding : trip.written.findings)
                    if (finding.construct == "raw LaTeX" && finding.detail.starts_with(std::getenv("CENSUS_RAW")))
                        std::println(stderr, "[{}] {}", one.section, finding.detail);
            if (raw)
                ++raw_sets[trip.written.findings |
                           std::views::filter([](const auto& finding) { return finding.construct == "raw LaTeX"; }) |
                           std::views::transform(detail_key) | std::ranges::to<std::set>() |
                           std::views::join_with(std::string_view(" ")) | std::ranges::to<std::string>()];
            Tally& tally = failures[signature(trip)];
            ++tally.count;
            if (tally.examples.size() < examples)
                tally.examples.push_back(std::format(
                    "[{}] {}\n{}",
                    one.section,
                    one.item->decl.signatures.empty() ? std::string{} : one.item->decl.signatures.front().text,
                    trip.written.text));
        }
        std::println("{:<24} {:>5} of {:>5} descriptions",
                     std::filesystem::path(file).filename().string(),
                     file_same,
                     described.size());
    }

    const auto share = [](std::size_t part, std::size_t whole) {
        return whole == 0 ? 0.0 : 100.0 * static_cast<double>(part) / static_cast<double>(whole);
    };
    std::println("\n{} of {} descriptions read back as the wording that was written ({:.1f}%),",
                 named,
                 total,
                 share(named, total));
    std::println(
        "  {} of them ({:.1f}%) with no exposition-only name left to the front end;", same, share(same, total));
    std::println(
        "  of the {} the importer kept no raw LaTeX in, {} ({:.1f}%).", clean, clean_named, share(clean_named, clean));

    std::println("\nWhat the writer found, by the descriptions it is in (read back the same / not):");
    // substrate generic algorithm: effect walk: one line of the report for each construct.
    for (const auto& [construct, counts] : constructs)
        std::println("  {:>5} / {:>5}  {}", counts.first, counts.second, construct);

    if (details) {
        std::println("\nEach construct, by what it was (occurrences):");
        // substrate generic algorithm: effect walk: one block of the report for each construct.
        for (const auto& [construct, kinds] : occurrences) {
            std::vector<std::pair<std::string, std::size_t>> by_count(kinds.begin(), kinds.end());
            std::ranges::sort(by_count, std::greater{}, [](const auto& entry) { return entry.second; });
            std::println("  {}", construct);
            // substrate generic algorithm: effect walk: the commonest forty of one construct.
            for (const auto& [what, count] : by_count | std::views::take(40))
                std::println("    {:>5}  {}", count, what);
        }
    }

    if (details) {
        std::vector<std::pair<std::string, std::size_t>> by_count(raw_sets.begin(), raw_sets.end());
        std::ranges::sort(by_count, std::greater{}, [](const auto& entry) { return entry.second; });
        std::println("\nDescriptions with raw LaTeX that did not read back the same, by all the raw LaTeX in each:");
        // substrate generic algorithm: effect walk: the commonest sixty sets.
        for (const auto& [what, count] : by_count | std::views::take(60))
            std::println("  {:>5}  {}", count, what);
    }

    std::vector<std::pair<std::string, Tally>> ranked(failures.begin(), failures.end());
    std::ranges::sort(ranked, std::greater{}, [](const auto& entry) { return entry.second.count; });
    std::println("\nDescriptions that did not read back the same, by what was found in them:");
    // substrate generic algorithm: effect walk: one line of the report for each reason, and its examples.
    for (const auto& [reason, tally] : ranked) {
        std::println("  {:>5}  {}", tally.count, reason);
        // substrate generic algorithm: effect walk: the examples kept for one reason.
        for (const std::string& example : tally.examples)
            std::println("----\n{}\n----", example);
    }
    return 0;
}
