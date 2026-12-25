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

// The latest-ranked group seen so far in one class body, whose headings
// are at `indent`.
struct Body {
    std::size_t indent = 0;
    std::size_t rank   = 0;
    Group       group;
};

// The scan of one synopsis: the class bodies being read, innermost last.
struct Scan {
    std::vector<Misplaced> found;
    std::vector<Body>      open;
};

// `open` without the bodies a line at `indent` has left: those whose
// headings are set more deeply than `limit`.
std::vector<Body> still_open(std::vector<Body> open, std::size_t limit) {
    open.erase(std::ranges::find_if(open, [&](const Body& b) { return b.indent > limit; }), open.end());
    return open;
}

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
    // The reference as a header writes it, and as the IR's code text holds it
    // once the front end has read it (a Ref span over `[stable]`).
    struct Form {
        std::string_view opener;
        char             close;
    };
    constexpr auto         forms = std::to_array<Form>({{"// \\ref{", '}'}, {"// [", ']'}});
    const std::string_view text  = trimmed(line);
    const auto form = std::ranges::find_if(forms, [&](const Form& f) { return text.starts_with(f.opener); });
    if (form == forms.end())
        return std::nullopt;
    const std::size_t close = text.find(form->close, form->opener.size());
    if (close == std::string_view::npos)
        return std::nullopt;
    const std::string_view rest = trimmed(text.substr(close + 1));
    if (!rest.starts_with(','))
        return std::nullopt;
    return Group{std::string(text.substr(form->opener.size(), close - form->opener.size())),
                 std::string(trimmed(rest.substr(1)))};
}

std::vector<Misplaced> misplaced_groups(std::string_view synopsis) {
    return std::ranges::fold_left(synopsis | std::views::split('\n'),
                                  Scan{},
                                  [](Scan scan, auto&& chars) {
                                      const std::string_view line(chars);
                                      if (trimmed(line).empty())
                                          return scan;
                                      const std::size_t          indent = indent_of(line);
                                      const std::optional<Group> group  = group_heading(line);
                                      // A line closes the bodies set more deeply than it is.
                                      scan.open = still_open(std::move(scan.open), indent);
                                      if (!group)
                                          return scan;
                                      const std::optional<std::size_t> rank = group_rank(group->title);
                                      if (!rank)
                                          return scan;
                                      if (scan.open.empty() || scan.open.back().indent != indent) {
                                          scan.open.push_back({indent, *rank, *group});
                                          return scan;
                                      }
                                      if (*rank < scan.open.back().rank)
                                          scan.found.push_back({*group, scan.open.back().group});
                                      else
                                          scan.open.back() = {indent, *rank, *group};
                                      return scan;
                                  })
        .found;
}

} // namespace beman::specgen::synopsis_order
