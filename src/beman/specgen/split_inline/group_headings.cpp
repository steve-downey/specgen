// src/beman/specgen/split_inline/group_headings.cpp      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/group_headings.hpp>

#include <beman/specgen/ir.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>
#include <beman/specgen/synopsis_check.hpp>
#include <beman/specgen/synopsis_order.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::split_inline {

namespace {

using synopsis_order::Group;

constexpr std::string_view kBlank = " \t\r\n";

std::string_view trimmed(std::string_view s) {
    const std::size_t first = s.find_first_not_of(kBlank);
    if (first == std::string_view::npos)
        return {};
    return s.substr(first, s.find_last_not_of(kBlank) - first + 1);
}

bool ends_groups(std::string_view line) {
    const std::string_view t = trimmed(line);
    return t == "public:" || t == "protected:" || t == "private:" || t.starts_with("}");
}

// The group the draft's synopsis has the declaration at `at` in: the last
// heading above it, unless an access specifier or the end of a class comes
// between, after which members are in no group.
std::optional<Group> group_at(std::string_view synopsis, std::size_t at) {
    return std::ranges::fold_left(synopsis.substr(0, at) | std::views::split('\n'),
                                  std::optional<Group>{},
                                  [](std::optional<Group> group, auto&& part) {
                                      const std::string_view line(part.begin(), part.end());
                                      if (auto heading = synopsis_order::group_heading(line))
                                          return heading;
                                      return ends_groups(line) ? std::nullopt : group;
                                  });
}

class Header {
  public:
    Header(std::string_view source, const std::vector<DraftSynopsis>& drafts) : source_(source), drafts_(drafts) {}

    void head(const ClassBody& body) {
        std::ranges::for_each(body.nested, [&](const ClassBody& inner) { head(inner); });
        const auto draft = std::ranges::find(drafts_, body.name, &DraftSynopsis::name);
        if (draft == drafts_.end() || body.functions.empty())
            return;

        // The draft's group of each member function, by its place in the class.
        const DraftMembers                members = draft_members(source_, body, *draft);
        std::vector<std::optional<Group>> groups(body.functions.size());
        std::ranges::transform(members.draft_of, groups.begin(), [&](const std::optional<std::size_t>& of) {
            return of ? group_at(draft->code.text, members.paired.synopsis[*of].begin) : std::optional<Group>{};
        });

        // The headings the class has already: those groups are the author's,
        // and a member of one is taken to be under it.
        std::vector<std::string> authored;
        std::ranges::for_each(
            source_.substr(body.begin, body.end - body.begin) | std::views::split('\n'), [&](auto&& part) {
                if (const auto heading = synopsis_order::group_heading(std::string_view(part.begin(), part.end())))
                    authored.push_back(heading->stable);
            });

        std::vector<std::string>   headed;
        std::optional<std::string> open;
        std::ranges::for_each(std::views::iota(std::size_t{0}, groups.size()), [&](std::size_t function) {
            const std::optional<Group>& group = groups[function];
            if (!group || group->stable == open)
                return;
            const unsigned at = body.functions[function];
            if (std::ranges::contains(headed, group->stable)) {
                // Its group began above, and another has begun since.
                refusals_.push_back({line_of(at),
                                     std::format("`{}` is in the draft's group `{}` ([{}]), and is not with it",
                                                 members.shown[function],
                                                 group->title,
                                                 group->stable)});
                return;
            }
            open = group->stable;
            if (std::ranges::contains(authored, group->stable))
                return;
            headed.push_back(group->stable);
            edits_.push_back(heading_above(at, *group, body.begin));
            ++moved_;
        });
    }

    Rewrite result() && {
        std::ranges::sort(edits_, {}, &Edit::begin);
        std::ranges::sort(refusals_, {}, &Refusal::line);
        return Rewrite{std::move(edits_), std::move(refusals_), moved_};
    }

  private:
    unsigned line_of(unsigned at) const {
        return static_cast<unsigned>(std::ranges::count(source_.substr(0, at), '\n')) + 1;
    }

    unsigned line_start(unsigned at) const {
        const std::size_t before = at == 0 ? std::string_view::npos : source_.rfind('\n', at - 1);
        return before == std::string_view::npos ? 0 : static_cast<unsigned>(before + 1);
    }

    std::string_view line_at(unsigned start) const { return source_.substr(start, source_.find('\n', start) - start); }

    // The start of the comment lines directly above the line at `start`, or
    // `start` when there are none; never above `floor`, and never over a
    // group's heading.
    unsigned over_comments(unsigned start, unsigned floor) const {
        if (start == 0 || start <= floor)
            return start;
        const unsigned         above = line_start(start - 1);
        const std::string_view line  = line_at(above);
        if (above < floor || !trimmed(line).starts_with("//") || synopsis_order::group_heading(line))
            return start;
        return over_comments(above, floor);
    }

    Edit heading_above(unsigned at, const Group& group, unsigned floor) const {
        const unsigned         start  = over_comments(line_start(at), floor);
        const std::string_view first  = line_at(start);
        const std::string_view indent = first.substr(0, first.find_first_not_of(" \t"));
        const std::string_view above  = start == 0 ? std::string_view() : trimmed(line_at(line_start(start - 1)));
        const bool             apart  = !above.empty() && !above.ends_with('{') && !above.ends_with(':');
        return Edit{start,
                    start,
                    std::format("{}{}// \\ref{{{}}}, {}\n", apart ? "\n" : "", indent, group.stable, group.title)};
    }

    std::string_view                  source_;
    const std::vector<DraftSynopsis>& drafts_;
    std::vector<Edit>                 edits_;
    std::vector<Refusal>              refusals_;
    unsigned                          moved_ = 0;
};

} // namespace

std::string_view member_declaration(std::string_view source, unsigned begin, unsigned end) {
    struct Scan {
        int         depth = 0;
        std::size_t stop  = std::string_view::npos;
    };
    const std::string_view text = source.substr(begin, end - begin);
    const Scan             scan =
        std::ranges::fold_left(std::views::iota(std::size_t{0}, text.size()), Scan{}, [&](Scan s, std::size_t i) {
            if (s.stop != std::string_view::npos)
                return s;
            const char c = text[i];
            s.depth += c == '(' ? 1 : c == ')' ? -1 : 0;
            if (s.depth == 0 && (c == ';' || c == '{'))
                s.stop = i;
            return s;
        });
    return text.substr(0, scan.stop);
}

DraftMembers draft_members(std::string_view source, const ClassBody& body, const DraftSynopsis& draft) {
    // The class's member functions as one listing, a statement each, so that
    // the synopsis check reads and pairs them as it does a synopsis.
    std::string              listing;
    std::vector<std::size_t> starts;
    std::ranges::for_each(body.functions, [&](unsigned begin) {
        starts.push_back(listing.size());
        listing += member_declaration(source, begin, body.end);
        listing += ";\n";
    });
    DraftMembers members{synopsis_check::pair_members(draft.code, {listing, {}}),
                         std::vector<std::optional<std::size_t>>(body.functions.size()),
                         std::vector<std::string>(body.functions.size())};
    const auto   function_of = [&](const synopsis_check::Member& declared) {
        return static_cast<std::size_t>(std::ranges::upper_bound(starts, declared.begin) - starts.begin()) - 1;
    };
    std::ranges::for_each(members.paired.declared, [&](const synopsis_check::Member& declared) {
        members.shown[function_of(declared)] = declared.shown;
    });
    std::ranges::for_each(members.paired.pairs, [&](const auto& pair) {
        members.draft_of[function_of(members.paired.declared[pair.second])] = pair.first;
    });
    return members;
}

Rewrite
head_groups(std::string_view source, const std::vector<ClassBody>& classes, const std::vector<DraftSynopsis>& drafts) {
    Header header(source, drafts);
    std::ranges::for_each(classes, [&](const ClassBody& body) { header.head(body); });
    return std::move(header).result();
}

} // namespace beman::specgen::split_inline
