// src/beman/specgen/split_inline/draft_sections.cpp      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/draft_sections.hpp>

#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/draft_marks.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>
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

constexpr std::string_view kBlank = " \t\r\n";

std::string_view trimmed(std::string_view s) {
    const std::size_t first = s.find_first_not_of(kBlank);
    if (first == std::string_view::npos)
        return {};
    return s.substr(first, s.find_last_not_of(kBlank) - first + 1);
}

// Whether `source` has a `// \rSec<n>[stable]` header.
bool has_section(std::string_view source, std::string_view stable) {
    const std::string name = std::format("[{}]", stable);
    return std::ranges::any_of(source | std::views::split('\n'), [&](auto&& part) {
        const std::string_view line = trimmed(std::string_view(part.begin(), part.end()));
        return line.starts_with("// \\rSec") && line.find(name) != std::string_view::npos;
    });
}

std::string header_of(const DraftSection& section) {
    return std::format("// \\rSec{}[{}]{{{}}}", section.depth, section.stable, section.title);
}

// A header to write: where, and its place among those written there. The
// enclosing subclauses' first, then the empty sections that end what is
// above, then the header of the group whose definitions start here.
struct Header {
    unsigned    at   = 0;
    int         rank = 0;
    bool        end  = false; // after what is above, and not before a definition
    std::string text;
};

class Sections {
  public:
    Sections(std::string_view                     source,
             const std::vector<MemberDefinition>& definitions,
             const std::vector<DraftSynopsis>&    drafts)
        : source_(source), definitions_(definitions), drafts_(drafts) {}

    void write(const ClassBody& body) {
        // substrate generic algorithm: tree walk: writes the sections of the classes nested in this one first.
        std::ranges::for_each(body.nested, [&](const ClassBody& inner) { write(inner); });
        const DraftSynopsis* draft = draft_of(drafts_, source_, body);
        // A class that has any of its sections is the author's to section.
        // One whose synopsis has no groups has the one, in a subclause that
        // other classes' sections are in too.
        if (draft == nullptr || draft->outline.empty() ||
            (draft->within.empty()
                 ? std::ranges::any_of(draft->outline,
                                       [&](const DraftSection& s) { return has_section(source_, s.stable); })
                 : has_section(source_, draft->within)))
            return;

        // The class's definitions, as they stand, each with the group of
        // its member in the draft.
        struct Placed {
            unsigned    begin = 0; // of its block
            unsigned    end   = 0;
            std::string group; // empty: of no group
        };
        const DraftMembers  members = draft_members(source_, body, *draft);
        std::vector<Placed> placed;
        // substrate generic algorithm: effect walk: places each definition of the class's members, with its group.
        std::ranges::for_each(definitions_, [&](const MemberDefinition& definition) {
            const std::optional<std::size_t> function = member_of(body, definition);
            if (!function)
                return;
            const Span                       block = definition_block(source_, definition);
            const std::optional<std::size_t> of    = members.draft_of[*function];
            const auto                       group =
                of ? draft_group_at(draft->code.text, members.paired.synopsis[*of].begin) : std::nullopt;
            placed.push_back({block.begin, block.end, group ? group->stable : of ? draft->within : std::string()});
        });
        std::ranges::sort(placed, {}, &Placed::begin);

        // Where each group's definitions start, in the order they stand.
        struct Start {
            std::string group;
            unsigned    at = 0;
        };
        std::vector<Start> starts;
        // substrate generic algorithm: effect walk: notes where each run of a group's definitions starts.
        std::ranges::for_each(placed, [&](const Placed& p) {
            if (!p.group.empty() && (starts.empty() || starts.back().group != p.group))
                starts.push_back({p.group, p.begin});
        });
        const bool together = std::ranges::all_of(
            starts, [&](const Start& s) { return std::ranges::count(starts, s.group, &Start::group) == 1; });
        if (!together) {
            refusals_.push_back({body.line,
                                 std::format("{}: its definitions outside the class are not together by the draft's "
                                             "groups, so its sections are not written",
                                             body.name)});
            return;
        }

        // Where the class's definitions begin and end, or the line after
        // its closing brace when it has none.
        const std::size_t closed = source_.find('\n', body.end);
        const unsigned after   = static_cast<unsigned>(closed == std::string_view::npos ? source_.size() : closed + 1);
        const unsigned first   = placed.empty() ? after : placed.front().begin;
        const unsigned last    = placed.empty() ? after : placed.back().end;
        const auto     ends_at = [&](const std::string& group) {
            const auto start = std::ranges::find(starts, group, &Start::group);
            return start + 1 == starts.end() ? last : (start + 1)->at;
        };
        const auto has_definitions = [&](const std::string& group) {
            return std::ranges::contains(starts, group, &Start::group);
        };

        // An empty section stands where the group before it in the draft ends.
        std::optional<std::pair<unsigned, bool>> before; // where the last group written ends
        // substrate generic algorithm: effect walk: writes each section's header where its group's definitions start.
        std::ranges::for_each(draft->outline, [&](const DraftSection& section) {
            if (!section.group) {
                // A subclause that encloses several classes' is headed once:
                // not where the header has it above this class, nor where
                // a class before this one was given it.
                if (!has_section(source_.substr(0, first), section.stable) &&
                    !std::ranges::contains(enclosing_, section.stable)) {
                    enclosing_.push_back(section.stable);
                    add({first, 0, placed.empty(), header_of(section)});
                }
                return;
            }
            if (has_definitions(section.stable)) {
                const unsigned at = std::ranges::find(starts, section.stable, &Start::group)->at;
                add({at, 2, false, header_of(section)});
                const unsigned end = ends_at(section.stable);
                before             = std::pair(end, end == last);
                return;
            }
            const std::pair<unsigned, bool> here = before.value_or(std::pair(first, placed.empty()));
            add({here.first, 1, here.second, header_of(section)});
        });
    }

    Rewrite result() && {
        std::ranges::stable_sort(headers_, [](const Header& a, const Header& b) {
            return std::pair(a.at, a.rank) < std::pair(b.at, b.rank);
        });
        // One edit a place. Before a definition a header has a blank line
        // after it; after the last one, a blank line before it.
        std::vector<Edit> edits;
        // substrate generic algorithm: effect walk: joins the headers written at one place into one edit.
        std::ranges::for_each(headers_, [&](const Header& header) {
            const std::string text =
                header.end ? std::format("\n{}\n", header.text) : std::format("{}\n\n", header.text);
            if (!edits.empty() && edits.back().begin == header.at)
                edits.back().text += text;
            else
                edits.push_back({header.at, header.at, text});
        });
        const unsigned moved = static_cast<unsigned>(headers_.size());
        return Rewrite{std::move(edits), std::move(refusals_), moved};
    }

  private:
    void add(Header header) { headers_.push_back(std::move(header)); }

    std::string_view                     source_;
    const std::vector<MemberDefinition>& definitions_;
    const std::vector<DraftSynopsis>&    drafts_;
    std::vector<Header>                  headers_;
    std::vector<Refusal>                 refusals_;
    std::vector<std::string>             enclosing_; // the enclosing subclauses headed so far
};

} // namespace

Rewrite write_sections(std::string_view                     source,
                       const std::vector<ClassBody>&        classes,
                       const std::vector<MemberDefinition>& definitions,
                       const std::vector<DraftSynopsis>&    drafts) {
    Sections sections(source, definitions, drafts);
    // substrate generic algorithm: effect walk: writes the sections of each class.
    std::ranges::for_each(classes, [&](const ClassBody& body) { sections.write(body); });
    return std::move(sections).result();
}

} // namespace beman::specgen::split_inline
