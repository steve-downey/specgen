// src/beman/specgen/split_inline/section_order.cpp                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/section_order.hpp>

#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>
#include <beman/specgen/synopsis_order.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstddef>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::split_inline {

namespace {

constexpr std::string_view kBlank = " \t\r\n";

std::string_view rtrim(std::string_view text) {
    const std::size_t last = text.find_last_not_of(kBlank);
    return last == std::string_view::npos ? std::string_view() : text.substr(0, last + 1);
}

std::string_view trim(std::string_view text) {
    const std::size_t first = text.find_first_not_of(kBlank);
    return first == std::string_view::npos ? std::string_view() : rtrim(text.substr(first));
}

unsigned next_line_start(std::string_view source, unsigned at) {
    const std::size_t nl = source.find('\n', at);
    return nl == std::string_view::npos ? static_cast<unsigned>(source.size()) : static_cast<unsigned>(nl + 1);
}

std::string_view line_at(std::string_view source, unsigned at) {
    return trim(source.substr(at, next_line_start(source, at) - at));
}

// A `// \rSec<n>[stable]{...}` line: its depth and its stable name.
struct Header {
    int         depth = 0;
    std::string stable;
};

std::optional<Header> section_header(std::string_view line) {
    constexpr std::string_view prefix = "// \\rSec";
    if (!line.starts_with(prefix))
        return std::nullopt;
    const std::string_view rest  = line.substr(prefix.size());
    const std::size_t      open  = rest.find_first_not_of("0123456789");
    const std::size_t      close = rest.find(']');
    if (open == 0 || open == std::string_view::npos || rest[open] != '[' || close == std::string_view::npos)
        return std::nullopt;
    int depth = 0;
    std::from_chars(rest.data(), rest.data() + open, depth);
    return Header{depth, std::string(rest.substr(open + 1, close - open - 1))};
}

bool access_specifier(std::string_view line) {
    return line == "public:" || line == "protected:" || line == "private:";
}

const ClassBody& innermost(const ClassBody& body, unsigned at) {
    const auto inner =
        std::ranges::find_if(body.nested, [&](const ClassBody& n) { return at >= n.begin && at < n.end; });
    return inner == body.nested.end() ? body : innermost(*inner, at);
}

// The group the declaration at `declared` is in: the last heading of its
// own class above it, with no access specifier between.
std::optional<std::string> group_of(std::string_view source, const ClassBody& outer, unsigned declared) {
    const ClassBody& owner = innermost(outer, declared);
    return std::ranges::fold_left(line_starts(source, next_line_start(source, owner.begin), declared) |
                                      std::views::filter([&](unsigned at) { return &innermost(owner, at) == &owner; }),
                                  std::optional<std::string>(),
                                  [&](std::optional<std::string> group, unsigned at) -> std::optional<std::string> {
                                      const std::string_view line = line_at(source, at);
                                      if (access_specifier(line))
                                          return std::nullopt;
                                      if (const auto heading = synopsis_order::group_heading(line))
                                          return heading->stable;
                                      return group;
                                  });
}

// A definition as the text that moves, and the blank line after it.
struct Block {
    unsigned begin    = 0;
    unsigned end      = 0;
    unsigned past     = 0; // `end`, or past one blank line after it
    unsigned declared = 0;
};

struct Section {
    unsigned    begin = 0; // of the header's line
    unsigned    end   = 0;
    std::string stable;
    int         depth = 0;
};

// What follows one class: its groups, its definitions, and its sections.
struct Region {
    std::vector<std::string> groups; // the stable names, in class-body order
    std::vector<std::string> titles; // and each one's title, as a section's
    std::vector<Block>       blocks; // the class's own definitions after it
    std::vector<Section>     sections;
    std::string              problem; // why the sections cannot be touched

    std::optional<std::size_t> rank(std::string_view stable) const {
        const auto found = std::ranges::find(groups, stable);
        return found == groups.end() ? std::nullopt : std::optional<std::size_t>(found - groups.begin());
    }
    std::optional<std::size_t> section_holding(unsigned at) const {
        const auto found =
            std::ranges::find_if(sections, [&](const Section& s) { return at >= s.begin && at < s.end; });
        return found == sections.end() ? std::nullopt : std::optional<std::size_t>(found - sections.begin());
    }
    std::optional<std::size_t> section_named(std::string_view stable) const {
        const auto found = std::ranges::find(sections, stable, &Section::stable);
        return found == sections.end() ? std::nullopt : std::optional<std::size_t>(found - sections.begin());
    }
};

Region region_of(std::string_view                     source,
                 const ClassBody&                     body,
                 unsigned                             limit,
                 const std::vector<MemberDefinition>& definitions) {
    Region         region;
    const unsigned after = next_line_start(source, body.end);

    // substrate generic algorithm: effect walk: notes each group heading of the class, once.
    std::ranges::for_each(line_starts(source, next_line_start(source, body.begin), body.end), [&](unsigned at) {
        const auto heading = synopsis_order::group_heading(line_at(source, at));
        if (!heading || std::ranges::contains(region.groups, heading->stable))
            return;
        region.groups.push_back(heading->stable);
        region.titles.push_back(heading->title);
        if (!region.titles.back().empty())
            region.titles.back().front() =
                static_cast<char>(std::toupper(static_cast<unsigned char>(region.titles.back().front())));
    });

    // substrate generic algorithm: effect walk: notes each definition of the class's members that stands after it.
    std::ranges::for_each(definitions, [&](const MemberDefinition& d) {
        const Span block = definition_block(source, d);
        if (d.declared < body.begin || d.declared >= body.end || block.begin < after || block.end > limit)
            return;
        const bool blank_after = block.end < source.size() && line_at(source, block.end).empty() &&
                                 next_line_start(source, block.end) <= limit;
        region.blocks.push_back(
            {block.begin, block.end, blank_after ? next_line_start(source, block.end) : block.end, d.declared});
    });
    std::ranges::sort(region.blocks, {}, &Block::begin);

    // Every header after the class, then only those from the first to the
    // last one a group names.
    std::vector<Section> headers;
    // substrate generic algorithm: effect walk: notes each section header after the class.
    std::ranges::for_each(line_starts(source, after, limit), [&](unsigned at) {
        if (auto header = section_header(line_at(source, at)))
            headers.push_back({at, limit, std::move(header->stable), header->depth});
    });
    const auto known = [&](const Section& s) { return region.rank(s.stable).has_value(); };
    const auto first = std::ranges::find_if(headers, known);
    const auto last  = std::ranges::find_last_if(headers, known).begin();
    if (first == headers.end())
        return region;
    // The last one ends at the next header, or else with the last of the
    // class's definitions under it.
    const unsigned stop     = std::next(last) == headers.end() ? limit : std::next(last)->begin;
    const auto     under    = [&](const Block& b) { return b.begin > last->begin && b.begin < stop; };
    const auto     trailing = std::ranges::find_last_if(region.blocks, under);
    const unsigned last_end = !trailing.empty() ? trailing.front().end : next_line_start(source, last->begin);
    region.sections.assign(first, std::next(last));
    std::ranges::for_each(std::views::zip(region.sections, region.sections | std::views::drop(1)),
                          [](auto&& pair) { std::get<0>(pair).end = std::get<1>(pair).begin; });
    region.sections.back().end = last_end;
    // A block's blank line never reaches past its section.
    // substrate generic algorithm: effect walk: stops each block's blank line at the end of its section.
    std::ranges::for_each(region.blocks, [&](Block& b) {
        if (const auto holding = region.section_holding(b.begin))
            b.past = std::min(b.past, region.sections[*holding].end);
    });

    const unsigned begin = region.sections.front().begin;
    if (std::ranges::any_of(line_starts(source, begin, last_end),
                            [&](unsigned at) { return line_at(source, at).starts_with('#'); }))
        region.problem = "a preprocessor directive stands among its sections";
    else if (std::ranges::any_of(region.sections, [&](const Section& s) {
                 const std::string_view text = source.substr(s.begin, s.end - s.begin);
                 return std::ranges::count(text, '{') != std::ranges::count(text, '}');
             }))
        region.problem = "one of its sections does not close every brace it opens";
    return region;
}

// `fn(body, region)` for each of `classes`, the outermost ones, in order.
template <class Fn>
void for_each_region(std::string_view                     source,
                     const std::vector<ClassBody>&        classes,
                     const std::vector<MemberDefinition>& definitions,
                     Fn                                   fn) {
    std::ranges::for_each(classes, [&](const ClassBody& body) {
        const auto next =
            std::ranges::find_if(classes, [&](const ClassBody& other) { return other.begin > body.end; });
        const unsigned limit = next == classes.end() ? static_cast<unsigned>(source.size()) : next->begin;
        fn(body, region_of(source, body, limit, definitions));
    });
}

// Blocks joined as the passes write them: each without the blank lines after
// it, one blank line between two.
std::string joined(std::string out, std::string_view more) {
    const std::string_view text = rtrim(more);
    if (text.empty())
        return out;
    return std::move(out) + (out.empty() ? "" : "\n\n") + std::string(text);
}

} // namespace

Rewrite place_definitions(std::string_view                     source,
                          const std::vector<ClassBody>&        classes,
                          const std::vector<MemberDefinition>& definitions) {
    Rewrite plan;
    for_each_region(source, classes, definitions, [&](const ClassBody& body, const Region& region) {
        if (region.sections.empty() || !region.problem.empty())
            return;
        // A definition that moves: where it is, and the section it goes to.
        struct Move {
            Block                      block;
            std::optional<std::size_t> from;
            std::size_t                to = 0;
        };
        std::vector<Move> moves;
        // The groups with a definition and no section: each gets one, after
        // the last, numbered on from the sections there are.
        std::vector<std::string> fresh;
        const auto               fresh_section = [&](const std::string& stable) {
            if (!std::ranges::contains(fresh, stable))
                fresh.push_back(stable);
            return region.sections.size() + static_cast<std::size_t>(std::ranges::find(fresh, stable) - fresh.begin());
        };
        // substrate generic algorithm: effect walk: plans the move of each block that is not in its group's section.
        std::ranges::for_each(region.blocks, [&](const Block& b) {
            const auto group = group_of(source, body, b.declared);
            const auto from  = region.section_holding(b.begin);
            if (!group || (!from && b.end > region.sections.front().begin))
                return;
            const auto named = region.section_named(*group);
            if (!named || from != named)
                moves.push_back({b, from, named ? *named : fresh_section(*group)});
        });
        if (moves.empty())
            return;
        plan.moved += static_cast<unsigned>(moves.size());

        // The ones above the first section are taken out where they stand.
        // substrate generic algorithm: effect walk: takes out each moved block that stands above the first section.
        std::ranges::for_each(moves, [&](const Move& m) {
            if (!m.from)
                plan.edits.push_back({m.block.begin, m.block.past, ""});
        });
        // The sections are written anew: each without what leaves it, then
        // what comes to it, in the order of the declarations.
        const unsigned         begin   = region.sections.front().begin;
        const unsigned         end     = region.sections.back().end;
        const std::string_view whole   = source.substr(begin, end - begin);
        const int              depth   = region.sections.front().depth;
        const auto             text_of = [&](std::size_t index) {
            std::vector<Move> arriving;
            std::ranges::copy_if(moves, std::back_inserter(arriving), [&](const Move& m) { return m.to == index; });
            std::ranges::sort(arriving, {}, [](const Move& m) { return m.block.declared; });
            const auto with_arrivals = [&](std::string_view text) {
                return std::ranges::fold_left(arriving, joined({}, text), [&](std::string out, const Move& m) {
                    return joined(std::move(out), source.substr(m.block.begin, m.block.end - m.block.begin));
                });
            };
            if (index >= region.sections.size()) {
                const std::string& stable = fresh[index - region.sections.size()];
                return with_arrivals(
                    std::format("// \\rSec{}[{}]{{{}}}", depth, stable, region.titles[*region.rank(stable)]));
            }
            const Section&    s    = region.sections[index];
            std::string       text = std::string(source.substr(s.begin, s.end - s.begin));
            std::vector<Move> leaving;
            std::ranges::copy_if(moves, std::back_inserter(leaving), [&](const Move& m) { return m.from == index; });
            std::ranges::sort(leaving, std::ranges::greater(), [](const Move& m) { return m.block.begin; });
            // substrate generic algorithm: effect walk: erases what leaves the section, back to front so earlier
            // offsets hold.
            std::ranges::for_each(
                leaving, [&](const Move& m) { text.erase(m.block.begin - s.begin, m.block.past - m.block.begin); });
            return with_arrivals(text);
        };
        std::string text =
            std::ranges::fold_left(std::views::iota(std::size_t{0}, region.sections.size() + fresh.size()),
                                   std::string(),
                                   [&](std::string out, std::size_t i) { return joined(std::move(out), text_of(i)); });
        plan.edits.push_back({begin, end, std::move(text) + std::string(whole.substr(rtrim(whole).size()))});
    });
    std::ranges::sort(plan.edits, {}, &Edit::begin);
    return plan;
}

Rewrite order_sections(std::string_view                     source,
                       const std::vector<ClassBody>&        classes,
                       const std::vector<MemberDefinition>& definitions) {
    Rewrite plan;
    for_each_region(source, classes, definitions, [&](const ClassBody& body, const Region& region) {
        if (region.sections.empty())
            return;
        // A section a group names, and the ones no group names under it.
        struct Unit {
            unsigned    begin = 0;
            unsigned    end   = 0;
            std::size_t rank  = 0;
        };
        std::vector<Unit> units;
        // substrate generic algorithm: effect walk: makes a unit of each ranked section, the unranked ones after it
        // with it.
        std::ranges::for_each(region.sections, [&](const Section& s) {
            if (const auto rank = region.rank(s.stable))
                units.push_back({s.begin, s.end, *rank});
            else
                units.back().end = s.end;
        });
        std::vector<Unit> sorted = units;
        std::ranges::stable_sort(sorted, {}, &Unit::rank);
        const auto same_place = [](const Unit& a, const Unit& b) { return a.begin == b.begin; };
        if (std::ranges::equal(units, sorted, same_place))
            return;
        if (!region.problem.empty()) {
            plan.refusals.push_back(
                {body.line, std::format("the sections of `{}` are left as written: {}", body.name, region.problem)});
            return;
        }
        plan.moved +=
            static_cast<unsigned>(std::ranges::count_if(std::views::zip(units, sorted), [&](const auto& pair) {
                return !same_place(std::get<0>(pair), std::get<1>(pair));
            }));
        const unsigned         begin = units.front().begin;
        const unsigned         end   = units.back().end;
        const std::string_view whole = source.substr(begin, end - begin);
        std::string text = std::ranges::fold_left(sorted, std::string(), [&](std::string out, const Unit& u) {
            return joined(std::move(out), source.substr(u.begin, u.end - u.begin));
        });
        plan.edits.push_back({begin, end, std::move(text) + std::string(whole.substr(rtrim(whole).size()))});
    });
    return plan;
}

} // namespace beman::specgen::split_inline
