// src/beman/specgen/synopsis_order.cpp                            -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/synopsis_order.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::synopsis_order {

namespace {

// The table (ruling `group-table`): a row is a rank, and holds the titles the
// draft uses for it. Modifiers before observers is provisional (ruling
// `modifiers-observers`); swapping those two rows is the whole change.
struct Row {
    std::size_t      rank;
    std::string_view title;
};

constexpr auto kRows = std::to_array<Row>({
    {0, "constructors"},
    {0, "constructor"},
    {0, "construct/copy/destroy"},
    {0, "construct/copy"},
    {0, "constructors and destructor"},
    {0, "constructor and destructor"},
    {0, "constructor/destructor"},
    {0, "construction and destruction"},
    {0, "constructors with allocators"},
    {1, "destructor"},
    {2, "assignment"},
    {2, "assignment and swap"},
    {3, "swap"},
    {4, "iterators"},
    {4, "iterator support"},
    {5, "capacity"},
    {6, "element access"},
    {6, "data access"},
    {7, "modifiers"},
    {8, "observers"},
    {8, "observer"},
    {9, "comparisons"},
    {9, "comparison"},
    {9, "equality operators"},
    {9, "relational operators"},
});

bool is_space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

std::string_view trimmed(std::string_view s) {
    const auto first = std::ranges::find_if_not(s, is_space);
    const auto last  = std::ranges::find_if_not(s | std::views::reverse, is_space).base();
    return first < last ? std::string_view(first, last) : std::string_view();
}

std::size_t indent_of(std::string_view line) {
    return static_cast<std::size_t>(std::ranges::distance(line.begin(), std::ranges::find_if_not(line, is_space)));
}

// The scan of one synopsis: the latest-ranked group seen in the class body
// being read, and at what indent its headings are.
struct Scan {
    std::vector<Misplaced>                      found;
    std::optional<std::pair<std::size_t, Group>> latest; // rank, group
    std::size_t                                  indent = 0;
};

} // namespace

std::optional<std::size_t> group_rank(std::string_view title) {
    const std::string_view wanted = trimmed(title);
    const auto             row    = std::ranges::find_if(kRows, [&](const Row& r) {
        return std::ranges::equal(r.title, wanted, [](char a, char b) {
            return a == static_cast<char>(std::tolower(static_cast<unsigned char>(b)));
        });
    });
    return row == kRows.end() ? std::nullopt : std::optional(row->rank);
}

std::optional<Group> group_heading(std::string_view line) {
    constexpr std::string_view opener = "// \\ref{";
    const std::string_view     text   = trimmed(line);
    if (!text.starts_with(opener))
        return std::nullopt;
    const std::size_t close = text.find('}', opener.size());
    if (close == std::string_view::npos)
        return std::nullopt;
    const std::string_view rest = trimmed(text.substr(close + 1));
    if (!rest.starts_with(','))
        return std::nullopt;
    return Group{std::string(text.substr(opener.size(), close - opener.size())), std::string(trimmed(rest.substr(1)))};
}

std::vector<Misplaced> misplaced_groups(std::string_view synopsis) {
    return std::ranges::fold_left(synopsis | std::views::split('\n'),
                                  Scan{},
                                  [](Scan scan, auto&& chars) {
                                      const std::string_view line(chars);
                                      if (trimmed(line).empty())
                                          return scan;
                                      const std::size_t indent = indent_of(line);
                                      if (scan.latest && indent < scan.indent)
                                          scan.latest.reset(); // the class body has closed
                                      const std::optional<Group> group = group_heading(line);
                                      if (!group)
                                          return scan;
                                      const std::optional<std::size_t> rank = group_rank(group->title);
                                      if (!rank)
                                          return scan;
                                      if (scan.latest && indent != scan.indent)
                                          scan.latest.reset(); // a nested class's groups are its own
                                      if (scan.latest && *rank < scan.latest->first) {
                                          scan.found.push_back({*group, scan.latest->second});
                                          return scan;
                                      }
                                      scan.latest = std::pair(*rank, *group);
                                      scan.indent = indent;
                                      return scan;
                                  })
        .found;
}

} // namespace beman::specgen::synopsis_order
