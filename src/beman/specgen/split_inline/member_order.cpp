// src/beman/specgen/split_inline/member_order.cpp        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/member_order.hpp>

#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>
#include <beman/specgen/synopsis_order.hpp>

#include <algorithm>
#include <array>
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

constexpr std::string_view kBlank = " \t\r\n";

std::string_view trimmed(std::string_view s) {
    const std::size_t first = s.find_first_not_of(kBlank);
    if (first == std::string_view::npos)
        return {};
    return s.substr(first, s.find_last_not_of(kBlank) - first + 1);
}

bool is_access_specifier(std::string_view line) {
    const std::string_view t = trimmed(line);
    return t == "public:" || t == "protected:" || t == "private:";
}

// The access a `public:`, `protected:` or `private:` line gives what follows
// it; empty for any other line.
std::string_view access_named(std::string_view line) {
    constexpr std::string_view kAccess[]{"public", "protected", "private"};
    const std::string_view     t     = trimmed(line);
    const auto                 named = std::ranges::find_if(kAccess, [&](std::string_view access) {
        return t.starts_with(access) && trimmed(t.substr(access.size())).starts_with(':') &&
               !trimmed(t.substr(access.size())).starts_with("::");
    });
    return named == std::end(kAccess) ? std::string_view() : *named;
}

// The access of the members of a class with no specifier above them, by the
// key in `head`, the text before its opening brace.
std::string_view default_access(std::string_view head) {
    const std::size_t as_class  = head.rfind("class");
    const std::size_t as_struct = head.rfind("struct");
    const bool        is_struct =
        as_struct != std::string_view::npos && (as_class == std::string_view::npos || as_struct > as_class);
    return is_struct ? "public" : "private";
}

// The access the draft's synopsis gives the member that begins at `at`: of
// the last access specifier above it, or of the class's key.
std::string_view draft_access(std::string_view synopsis, std::size_t at) {
    const std::vector<std::string_view> named =
        synopsis.substr(0, at) | std::views::split('\n') |
        std::views::transform([](auto&& part) { return access_named(std::string_view(part.begin(), part.end())); }) |
        std::views::filter([](std::string_view access) { return !access.empty(); }) | std::ranges::to<std::vector>();
    return named.empty() ? default_access(synopsis.substr(0, synopsis.find('{'))) : named.back();
}

// The stable name a `// \ref{stable}, title` heading line names, or nothing.
std::optional<std::string_view> heading_of(std::string_view line) {
    constexpr std::string_view kOpen = "// \\ref{";
    const std::string_view     t     = trimmed(line);
    const std::size_t          close = t.find('}');
    if (!t.starts_with(kOpen) || close == std::string_view::npos)
        return std::nullopt;
    return t.substr(kOpen.size(), close - kOpen.size());
}

// A member the draft has, with what travels with it.
struct Unit {
    std::size_t draft = 0; // its place in the draft's synopsis
    std::string group;     // the subclause of its group there; empty in none
    std::string text;      // its lines, without the blank ones
};

class Orderer {
  public:
    Orderer(std::string_view source, const std::vector<DraftSynopsis>& drafts) : source_(source), drafts_(drafts) {}

    void order(const ClassBody& body) {
        // substrate generic algorithm: tree walk: orders the classes nested in this one first.
        std::ranges::for_each(body.nested, [&](const ClassBody& inner) { order(inner); });
        const DraftSynopsis* draft = draft_of(drafts_, source_, body);
        if (draft == nullptr)
            return;
        const DraftMembers members = draft_members(source_, body, *draft);
        const auto         nested  = [&](unsigned at) {
            return std::ranges::any_of(body.nested,
                                       [&](const ClassBody& inner) { return at > inner.begin && at <= inner.end; });
        };
        // The lines of the body, and the runs of them between access
        // specifiers; a line of a nested class ends none.
        const std::size_t opened = source_.find('\n', body.begin);
        const unsigned    first  = static_cast<unsigned>(opened == std::string_view::npos ? body.end : opened + 1);
        const unsigned    last   = line_start(body.end);
        if (first >= last)
            return;
        std::vector<unsigned> bounds{first};
        bounds.append_range(line_starts(source_, first, last) | std::views::filter([&](unsigned at) {
                                return !nested(at) && is_access_specifier(line_at(at));
                            }));
        bounds.push_back(last);
        std::ranges::for_each(bounds | std::views::adjacent<2>, [&](const auto& run) {
            const auto [from, to] = run;
            // A run after the first begins with its access specifier's line.
            const unsigned begin = from == first ? from : std::min(to, next_line(from));
            order_run(body, *draft, members, begin, to);
        });
    }

    // The members the draft gives another access than the part of the class
    // they stand in: each to the end of the first part of that access.
    void move(const ClassBody& body) {
        // substrate generic algorithm: tree walk: moves the members of the classes nested in this one first.
        std::ranges::for_each(body.nested, [&](const ClassBody& inner) { move(inner); });
        const DraftSynopsis* draft = draft_of(drafts_, source_, body);
        if (draft == nullptr || body.functions.size() != body.function_ends.size())
            return;
        const DraftMembers members = draft_members(source_, body, *draft);
        const auto         nested  = [&](unsigned at) {
            return std::ranges::any_of(body.nested,
                                       [&](const ClassBody& inner) { return at > inner.begin && at <= inner.end; });
        };
        const std::size_t opened = source_.find('\n', body.begin);
        const unsigned    first  = static_cast<unsigned>(opened == std::string_view::npos ? body.end : opened + 1);
        const unsigned    last   = line_start(body.end);
        if (first >= last)
            return;
        // The parts of the class: from its opening, and from each access
        // specifier, to the next.
        struct Part {
            unsigned         begin = 0;
            unsigned         end   = 0;
            std::string_view access;
        };
        // A class that opens with a specifier has no part before it.
        std::vector<unsigned> bounds;
        if (access_named(line_at(first)).empty())
            bounds.push_back(first);
        bounds.append_range(line_starts(source_, first, last) | std::views::filter([&](unsigned at) {
                                return !nested(at) && !access_named(line_at(at)).empty();
                            }));
        bounds.push_back(last);
        const std::string_view  unnamed = default_access(source_.substr(0, body.begin));
        const std::vector<Part> parts =
            bounds | std::views::adjacent<2> | std::views::transform([&](const auto& run) {
                const auto [from, to]         = run;
                const std::string_view access = access_named(line_at(from));
                return access.empty() ? Part{from, to, unnamed} : Part{std::min(to, next_line(from)), to, access};
            }) |
            std::ranges::to<std::vector>();
        // The accesses of the draft's synopsis, in its order, and the lines
        // that go to a part the class has not got, by its access.
        constexpr std::array<std::string_view, 3> kAccesses{"public", "protected", "private"};
        std::vector<std::string_view>             order;
        // substrate generic algorithm: scatter: each access once, where the synopsis first has a member of it.
        std::ranges::for_each(members.paired.synopsis, [&](const auto& declared) {
            const std::string_view access = draft_access(draft->code.text, declared.begin);
            if (!std::ranges::contains(order, access))
                order.push_back(access);
        });
        std::array<std::string, 3> fresh;
        const auto                 slot = [&](std::string_view access) -> std::string& {
            return fresh[static_cast<std::size_t>(std::ranges::find(kAccesses, access) - kAccesses.begin())];
        };
        // Under the last line of a part that is not blank.
        const auto under_of = [&](const Part& part) {
            const std::string_view text  = source_.substr(part.begin, part.end - part.begin);
            const std::size_t      solid = text.find_last_not_of(kBlank);
            return solid == std::string_view::npos ? part.begin : next_line(part.begin + static_cast<unsigned>(solid));
        };
        // substrate generic algorithm: effect walk: moves each member whose access is not the draft's, to the part
        // of that access or to the lines of one to be written.
        std::ranges::for_each(
            std::views::zip(body.functions, body.function_ends, members.draft_of, members.shown),
            [&](const auto& member) {
                const auto& [at, ends, of, shown] = member;
                const auto in =
                    std::ranges::find_if(parts, [&](const Part& p) { return at >= p.begin && at < p.end; });
                if (!of || in == parts.end())
                    return;
                const std::string_view access = draft_access(draft->code.text, members.paired.synopsis[*of].begin);
                if (access == in->access)
                    return;
                const auto to = std::ranges::find(parts, access, &Part::access);
                // With its comment; the heading of its group stays where it is.
                const unsigned above = member_block_begin(source_, at, in->begin);
                const unsigned begin = heading_of(line_at(above)) ? next_line(above) : above;
                const unsigned end   = next_line(ends);
                edits_.push_back({begin, end, ""});
                if (to == parts.end())
                    slot(access) += source_.substr(begin, end - begin);
                else
                    edits_.push_back({under_of(*to), under_of(*to), std::string(source_.substr(begin, end - begin))});
                ++moved_;
            });
        // A part the class has not got is written where the draft has it:
        // under the first part of the nearest access before it there that the
        // class has, or above them all. A specifier is indented as the
        // class's own are.
        const std::vector<unsigned> starts    = line_starts(source_, first, last);
        const auto                  specifier = std::ranges::find_if(
            starts, [&](unsigned at) { return !nested(at) && !access_named(line_at(at)).empty(); });
        const std::string indent =
            specifier == starts.end()
                ? std::string("  ")
                : std::string(line_at(*specifier).substr(0, line_at(*specifier).find_first_not_of(" \t")));
        // substrate generic algorithm: effect walk: writes each such part, in the draft's order.
        std::ranges::for_each(order, [&](std::string_view access) {
            if (slot(access).empty())
                return;
            const auto before = std::ranges::find_last_if(
                order.begin(), std::ranges::find(order, access), [&](std::string_view earlier) {
                    return std::ranges::contains(parts, earlier, &Part::access);
                });
            if (!before.empty()) {
                const Part&    after = *std::ranges::find(parts, before.front(), &Part::access);
                const unsigned under = under_of(after);
                edits_.push_back({under, under, std::format("\n{}{}:\n{}", indent, access, slot(access))});
                return;
            }
            // Above the members with no specifier over them, which keep
            // their access by one written for them.
            const bool bare = !parts.empty() && parts.front().begin == first && access_named(line_at(first)).empty() &&
                              !trimmed(source_.substr(first, parts.front().end - first)).empty();
            edits_.push_back({first,
                              first,
                              std::format("{}{}:\n{}\n{}",
                                          indent,
                                          access,
                                          slot(access),
                                          bare ? std::format("{}{}:\n", indent, unnamed) : std::string())});
        });
    }

    Rewrite result() && { return Rewrite{std::move(edits_), std::move(refusals_), moved_}; }

  private:
    void order_run(
        const ClassBody& body, const DraftSynopsis& draft, const DraftMembers& members, unsigned begin, unsigned end) {
        // The members of the run the draft has, each where its block begins.
        struct Placed {
            unsigned    at    = 0;
            std::size_t draft = 0;
        };
        std::vector<Placed> placed = std::views::zip(body.functions, members.draft_of) |
                                     std::views::filter([&](const auto& member) {
                                         const auto& [at, of] = member;
                                         return of && at >= begin && at < end;
                                     }) |
                                     std::views::transform([&](const auto& member) {
                                         const auto& [at, of] = member;
                                         return Placed{member_block_begin(source_, at, begin), *of};
                                     }) |
                                     std::ranges::to<std::vector>();
        std::ranges::sort(placed, {}, &Placed::at);
        if (placed.size() < 2 || std::ranges::is_sorted(placed, {}, &Placed::draft))
            return;
        // The headings of the run, taken out of the lines they stand in: each
        // goes above the first member of its group. The one above the first
        // member is of the run too.
        std::vector<std::pair<std::string, std::string>> headings; // stable, line
        unsigned                                         start = placed.front().at;
        if (start > begin) {
            const unsigned         above = line_start(start - 1);
            const std::string_view line  = line_at(above);
            if (const auto stable = heading_of(line)) {
                headings.emplace_back(std::string(*stable), std::string(line.substr(0, line.find('\n'))));
                start = above;
            }
        }
        const auto among = [&](unsigned at) { return at >= start && at < end; };
        if (const auto field = std::ranges::find_if(body.fields, among); field != body.fields.end()) {
            refuse(body,
                   std::format("the data member `{}` stands among the members the draft orders", field_name(*field)));
            return;
        }
        const std::string_view run = source_.substr(start, end - start);
        if (std::ranges::any_of(run | std::views::split('\n'), [](auto&& part) {
                return trimmed(std::string_view(part.begin(), part.end())).starts_with('#');
            })) {
            refuse(body, "a preprocessor directive stands among the members the draft orders");
            return;
        }

        const auto group_of = [&](std::size_t k) {
            const auto group = draft_group_at(draft.code.text, members.paired.synopsis[k].begin);
            return group ? group->stable : std::string();
        };
        // The lines of a stretch, without its blank ones: a blank line
        // stands between groups, and nowhere else, as in the draft.
        const auto lines_of = [&](unsigned from, unsigned to, bool keep_headings) {
            std::string out;
            std::ranges::for_each(source_.substr(from, to - from) | std::views::split('\n'), [&](auto&& part) {
                const std::string_view line(part.begin(), part.end());
                const auto             stable = heading_of(line);
                if (trimmed(line).empty())
                    return;
                if (stable && !keep_headings)
                    headings.emplace_back(std::string(*stable), std::string(line));
                else
                    out += std::format("{}\n", line);
            });
            return out;
        };
        // Each member's lines run to the next one's, the last one's to the end.
        std::vector<unsigned> ends =
            placed | std::views::drop(1) | std::views::transform(&Placed::at) | std::ranges::to<std::vector>();
        ends.push_back(end);
        std::vector<Unit> units = std::views::zip(placed, ends) | std::views::transform([&](const auto& member) {
                                      const auto& [p, to] = member;
                                      return Unit{p.draft, group_of(p.draft), lines_of(p.at, to, false)};
                                  }) |
                                  std::ranges::to<std::vector>();
        // What the run ended with stays its end.
        const bool                     spaced_end = run.ends_with("\n\n");
        const std::vector<std::size_t> before =
            units | std::views::transform(&Unit::draft) | std::ranges::to<std::vector>();
        std::ranges::stable_sort(units, {}, &Unit::draft);
        moved_ +=
            static_cast<unsigned>(std::ranges::count_if(std::views::iota(std::size_t{0}, units.size()),
                                                        [&](std::size_t i) { return units[i].draft != before[i]; }));

        // Above the first member: what stood there, its headings among it
        // when their groups have no member here.
        std::string out;
        const auto  write_headings = [&](std::string_view group) {
            std::ranges::for_each(headings, [&](const auto& heading) {
                if (heading.first == group)
                    out += std::format("{}\n", heading.second);
            });
        };
        // substrate generic algorithm: effect walk: writes each group's members under its headings, a blank line
        // between two groups.
        const auto same_group = [](const Unit& a, const Unit& b) { return a.group == b.group; };
        std::ranges::for_each(units | std::views::chunk_by(same_group), [&](const auto& members) {
            if (!out.empty())
                out += "\n";
            write_headings(members.front().group);
            out.append_range(members | std::views::transform(&Unit::text) | std::views::join);
        });
        if (spaced_end)
            out += "\n";
        // A heading of a group with no member in the run stays above them all.
        std::string orphans;
        std::ranges::for_each(headings, [&](const auto& heading) {
            if (!std::ranges::contains(units, heading.first, &Unit::group))
                orphans += std::format("{}\n", heading.second);
        });
        edits_.push_back({start, end, orphans + out});
    }

    void refuse(const ClassBody& body, std::string_view reason) {
        refusals_.push_back({body.line, std::format("{}: {}, so they are not reordered", body.name, reason)});
    }

    // The name of the data member whose declaration begins at `at`: the
    // last identifier before its initializer, bit-field width or semicolon.
    std::string_view field_name(unsigned at) const {
        constexpr std::string_view kName = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";
        const std::size_t          stop  = source_.find_first_of(";={", at);
        std::string_view           head  = source_.substr(at, stop == std::string_view::npos ? stop : stop - at);
        if (const std::size_t width = head.find(" : "); width != std::string_view::npos)
            head = head.substr(0, width);
        const std::size_t last = head.find_last_of(kName);
        if (last == std::string_view::npos)
            return {};
        const std::size_t before = head.find_last_not_of(kName, last);
        return head.substr(before == std::string_view::npos ? 0 : before + 1, last - before);
    }

    unsigned line_start(unsigned at) const {
        const std::size_t before = at == 0 ? std::string_view::npos : source_.rfind('\n', at - 1);
        return static_cast<unsigned>(before == std::string_view::npos ? 0 : before + 1);
    }
    unsigned next_line(unsigned at) const {
        const std::size_t end = source_.find('\n', at);
        return static_cast<unsigned>(end == std::string_view::npos ? source_.size() : end + 1);
    }
    std::string_view line_at(unsigned at) const { return source_.substr(at, next_line(at) - at); }

    std::string_view                  source_;
    const std::vector<DraftSynopsis>& drafts_;
    std::vector<Edit>                 edits_;
    std::vector<Refusal>              refusals_;
    unsigned                          moved_ = 0;
};

} // namespace

Rewrite move_to_access(std::string_view                  source,
                       const std::vector<ClassBody>&     classes,
                       const std::vector<DraftSynopsis>& drafts) {
    Orderer orderer(source, drafts);
    // substrate generic algorithm: effect walk: moves the members of each class.
    std::ranges::for_each(classes, [&](const ClassBody& body) { orderer.move(body); });
    Rewrite plan = std::move(orderer).result();
    std::ranges::stable_sort(plan.edits, {}, &Edit::begin);
    return plan;
}

Rewrite order_members(std::string_view                  source,
                      const std::vector<ClassBody>&     classes,
                      const std::vector<DraftSynopsis>& drafts) {
    Orderer orderer(source, drafts);
    // substrate generic algorithm: effect walk: orders the members of each class.
    std::ranges::for_each(classes, [&](const ClassBody& body) { orderer.order(body); });
    Rewrite plan = std::move(orderer).result();
    std::ranges::sort(plan.edits, {}, &Edit::begin);
    return plan;
}

} // namespace beman::specgen::split_inline
