// src/beman/specgen/split_inline/expand_as_draft.cpp     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/expand_as_draft.hpp>

#include <beman/specgen/docblock_writer.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::split_inline {

namespace {

constexpr std::string_view kBlank    = " \t\r";
constexpr std::string_view kOpener   = "//!";
constexpr std::string_view kAsDraft  = "\\asdraft";
constexpr std::string_view kVerbatim = "\\verbatim-itemdecl";
// What says a docblock is a description with no declaration, which stays.
constexpr std::string_view kItemdescr = "\\itemdescr";

std::string_view trimmed(std::string_view text) {
    const std::size_t first = text.find_first_not_of(kBlank);
    if (first == std::string_view::npos)
        return {};
    return text.substr(first, text.find_last_not_of(kBlank) - first + 1);
}

// One line of a docblock: where its `//!` and its last byte are in the
// source, and what it says after the `//!`.
struct Line {
    unsigned         begin   = 0;
    unsigned         end     = 0;
    bool             comment = false;
    std::string_view says;
};

std::vector<Line> lines_of(std::string_view source, const Expansion& expansion) {
    const std::string_view block = source.substr(expansion.begin, expansion.end - expansion.begin);
    return block | std::views::split('\n') | std::views::transform([&](auto&& part) {
               const std::string_view text(part.begin(), part.end());
               const std::size_t      at   = std::min(text.find_first_not_of(kBlank), text.size());
               const std::string_view rest = text.substr(at);
               const auto begin = static_cast<unsigned>(expansion.begin + (text.data() - block.data()) + at);
               const bool is    = rest.starts_with(kOpener);
               return Line{begin,
                           static_cast<unsigned>(begin + rest.size()),
                           is,
                           is ? trimmed(rest.substr(kOpener.size())) : std::string_view{}};
           }) |
           std::ranges::to<std::vector<Line>>();
}

// The blank bytes before `at` on its line, or nothing when something else
// stands there.
std::string_view indent_of(std::string_view source, unsigned at) {
    const std::size_t      newline = source.rfind('\n', at);
    const std::size_t      start   = newline == std::string_view::npos || newline >= at ? 0 : newline + 1;
    const std::string_view before  = source.substr(start, at - start);
    return before.find_first_not_of(kBlank) == std::string_view::npos ? before : std::string_view{};
}

} // namespace

Rewrite expand_as_draft(std::string_view source, const std::vector<Expansion>& expansions) {
    Rewrite out;
    // substrate generic algorithm: effect walk: plans the edit that expands each item, or reports why not.
    std::ranges::for_each(expansions, [&](const Expansion& expansion) {
        const auto refuse = [&](std::string_view why) {
            const auto line = static_cast<unsigned>(1 + std::ranges::count(source.substr(0, expansion.begin), '\n'));
            out.refusals.push_back({line, std::format("`{}`: {}, so it is not expanded", expansion.name, why)});
        };
        const std::vector<Line> lines = lines_of(source, expansion);
        if (!std::ranges::all_of(lines, &Line::comment))
            return refuse("its docblock is not written in `//!` lines");
        const auto own  = std::ranges::subrange(lines.begin(), std::ranges::find_if(lines, [](const Line& line) {
                                                   return line.says.starts_with(kVerbatim);
                                                }));
        const auto mark = std::ranges::find(own, kAsDraft, &Line::says);
        if (mark == own.end())
            return refuse("its docblock has no `\\asdraft` line of its own");
        if (std::ranges::any_of(own, [](const Line& line) {
                return !line.says.empty() && line.says != kAsDraft && line.says != kItemdescr;
            }))
            return refuse("its docblock has markup of its own beside `\\asdraft`");
        if (expansion.markup.empty())
            return refuse("the draft describes it in no words");
        const std::string_view indent = indent_of(source, mark->begin);
        std::string            text   = docblock_writer::decorate(expansion.markup, indent);
        text.erase(0, indent.size());
        if (text.ends_with('\n'))
            text.pop_back();
        out.edits.push_back({mark->begin, mark->end, std::move(text)});
        ++out.moved;
    });
    std::ranges::sort(out.edits, {}, &Edit::begin);
    return out;
}

} // namespace beman::specgen::split_inline
