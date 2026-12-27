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
#include <cctype>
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

unsigned line_start(std::string_view source, unsigned at) {
    const std::size_t before = at == 0 ? std::string_view::npos : source.rfind('\n', at - 1);
    return before == std::string_view::npos ? 0 : static_cast<unsigned>(before + 1);
}

bool ends_groups(std::string_view line) {
    const std::string_view t = trimmed(line);
    return t == "public:" || t == "protected:" || t == "private:" || t.starts_with("}");
}

class Header {
  public:
    Header(std::string_view source, const std::vector<DraftSynopsis>& drafts) : source_(source), drafts_(drafts) {}

    void head(const ClassBody& body) {
        // substrate generic algorithm: tree walk: heads the classes nested in this one first.
        std::ranges::for_each(body.nested, [&](const ClassBody& inner) { head(inner); });
        const DraftSynopsis* draft = draft_of(drafts_, source_, body);
        if (draft == nullptr || body.functions.empty())
            return;

        // The draft's group of each member function, by its place in the class.
        const DraftMembers                members = draft_members(source_, body, *draft);
        std::vector<std::optional<Group>> groups(body.functions.size());
        std::ranges::transform(members.draft_of, groups.begin(), [&](const std::optional<std::size_t>& of) {
            return of ? draft_group_at(draft->code.text, members.paired.synopsis[*of].begin) : std::optional<Group>{};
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
        // substrate generic algorithm: effect walk: heads each group where it begins, or reports a member away from
        // its group.
        std::ranges::for_each(std::views::zip(groups, body.functions, members.shown), [&](const auto& member) {
            const auto& [group, at, shown] = member;
            if (!group || group->stable == open)
                return;
            if (std::ranges::contains(headed, group->stable)) {
                // Its group began above, and another has begun since.
                refusals_.push_back({line_of(at),
                                     std::format("`{}` is in the draft's group `{}` ([{}]), and is not with it",
                                                 shown,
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

    std::string_view line_at(unsigned start) const { return source_.substr(start, source_.find('\n', start) - start); }

    Edit heading_above(unsigned at, const Group& group, unsigned floor) const {
        const unsigned         start  = member_block_begin(source_, at, floor);
        const std::string_view first  = line_at(start);
        const std::string_view indent = first.substr(0, first.find_first_not_of(" \t"));
        const std::string_view above =
            start == 0 ? std::string_view() : trimmed(line_at(line_start(source_, start - 1)));
        const bool apart = !above.empty() && !above.ends_with('{') && !above.ends_with(':');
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

unsigned member_block_begin(std::string_view source, unsigned at, unsigned floor) {
    const unsigned start = line_start(source, at);
    if (start == 0 || start <= floor)
        return start;
    const unsigned         above = line_start(source, start - 1);
    const std::string_view line  = source.substr(above, source.find('\n', above) - above);
    if (above < floor || !trimmed(line).starts_with("//") || synopsis_order::group_heading(line))
        return start;
    return member_block_begin(source, above, floor);
}

std::optional<Group> draft_group_at(std::string_view synopsis, std::size_t at) {
    return std::ranges::fold_left(synopsis.substr(0, at) | std::views::split('\n'),
                                  std::optional<Group>{},
                                  [](std::optional<Group> group, auto&& part) {
                                      const std::string_view line(part.begin(), part.end());
                                      if (auto heading = synopsis_order::group_heading(line))
                                          return heading;
                                      return ends_groups(line) ? std::nullopt : group;
                                  });
}

namespace {

// The head of a definition of `name` in `text`: where the name begins and
// where its `{` is. The first one, or with `last` the last.
struct Head {
    std::size_t name = 0;
    std::size_t open = 0;
};
std::optional<Head> class_head(std::string_view text, std::string_view name, bool last) {
    const auto word    = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
    const auto of_head = [&](std::size_t at) -> std::optional<Head> {
        const std::string_view before = text.substr(0, at);
        const std::size_t      key    = before.find_last_not_of(" \t\n");
        const bool        named = key != std::string_view::npos && (before.substr(0, key + 1).ends_with("class") ||
                                                                    before.substr(0, key + 1).ends_with("struct"));
        const std::size_t after = at + name.size();
        if (!named || (at > 0 && word(text[at - 1])) || (after < text.size() && word(text[after])))
            return std::nullopt;
        const std::size_t stop = text.find_first_of("{;", after);
        if (stop == std::string_view::npos || text[stop] == ';')
            return std::nullopt;
        return Head{at, stop};
    };
    auto places = std::views::iota(std::size_t{0}, text.size()) |
                  std::views::filter([&](std::size_t at) { return text.substr(at).starts_with(name); }) |
                  std::views::transform(of_head) |
                  std::views::filter([](const std::optional<Head>& head) { return head.has_value(); });
    return std::ranges::fold_left(
        places, std::optional<Head>(), [&](std::optional<Head> found, std::optional<Head> head) {
            return found && !last ? found : head;
        });
}

} // namespace

std::string class_arguments(std::string_view text, std::string_view name, bool last) {
    const std::optional<Head> head = class_head(text, name, last);
    if (!head)
        return {};
    const std::size_t open = text.find_first_not_of(" \t\n", head->name + name.size());
    if (open == std::string_view::npos || text[open] != '<')
        return {};
    int               depth = 0;
    const auto        rest  = std::views::iota(open, head->open);
    const auto        close = std::ranges::find_if(rest, [&](std::size_t i) {
        depth += text[i] == '<' ? 1 : text[i] == '>' ? -1 : 0;
        return depth == 0;
    });
    const std::size_t end   = close == rest.end() ? head->open : *close + 1;
    return text.substr(open, end - open) |
           std::views::filter([](char c) { return c != ' ' && c != '\t' && c != '\n'; }) |
           std::ranges::to<std::string>();
}

bool head_is_pattern(const ir::CodeText& code, std::string_view name) {
    const std::optional<Head> head = class_head(code.text, name, /*last=*/false);
    return head && std::ranges::any_of(code.spans, [&](const ir::Span& span) {
               return span.begin >= head->name && span.end <= head->open &&
                      (span.kind == ir::SpanKind::Placeholder || span.kind == ir::SpanKind::SeeBelow ||
                       span.kind == ir::SpanKind::ImplDefined);
           });
}

const DraftSynopsis*
draft_of(const std::vector<DraftSynopsis>& drafts, std::string_view source, const ClassBody& body) {
    const std::string arguments = class_arguments(source.substr(0, body.begin), body.name, /*last=*/true);
    const auto        same      = std::ranges::find_if(drafts, [&](const DraftSynopsis& draft) {
        return draft.name == body.name && class_arguments(draft.code.text, draft.name) == arguments;
    });
    if (same != drafts.end())
        return &*same;
    const auto pattern = std::ranges::find_if(drafts, [&](const DraftSynopsis& draft) {
        return !arguments.empty() && draft.name == body.name && head_is_pattern(draft.code, draft.name);
    });
    return pattern == drafts.end() ? nullptr : &*pattern;
}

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
    // substrate generic algorithm: effect walk: appends each member to the listing, noting where it starts.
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
    // substrate generic algorithm: scatter: writes each declared member's text at its function's place.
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
    // substrate generic algorithm: effect walk: heads the groups of each class.
    std::ranges::for_each(classes, [&](const ClassBody& body) { header.head(body); });
    return std::move(header).result();
}

} // namespace beman::specgen::split_inline
