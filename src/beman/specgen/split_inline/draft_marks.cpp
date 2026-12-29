// src/beman/specgen/split_inline/draft_marks.cpp         -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/draft_marks.hpp>

#include <beman/specgen/ir.hpp>
#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/insert_members.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>
#include <beman/specgen/synopsis_check.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <map>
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

unsigned line_start(std::string_view source, unsigned at) {
    const std::size_t before = at == 0 ? std::string_view::npos : source.rfind('\n', at - 1);
    return before == std::string_view::npos ? 0 : static_cast<unsigned>(before + 1);
}

// Whether the comment lines directly above a definition hold a docblock.
bool has_docblock(std::string_view above) {
    return std::ranges::any_of(above | std::views::split('\n'), [](auto&& part) {
        const std::string_view line = trimmed(std::string_view(part.begin(), part.end()));
        return line.starts_with("//!") || line.starts_with("/*!");
    });
}

// Why a described member has no definition to mark, as the report says it.
std::string_view why_unmarked(std::string_view source, unsigned begin, unsigned end) {
    const std::size_t after = begin + member_declaration(source, begin, end).size();
    if (after < end && source[after] == '{')
        return "is defined in the class; `specgen header split` moves the definition out, where `\\asdraft` goes";
    return "has no definition in the header to write `\\asdraft` on";
}

class Marker {
  public:
    Marker(std::string_view                     source,
           const std::vector<MemberDefinition>& definitions,
           const std::vector<DraftSynopsis>&    drafts)
        : source_(source), definitions_(definitions), drafts_(drafts) {}

    void mark(const ClassBody& body) {
        // substrate generic algorithm: tree walk: marks the classes nested in this one first.
        std::ranges::for_each(body.nested, [&](const ClassBody& inner) { mark(inner); });
        const DraftSynopsis* draft = draft_of(drafts_, source_, body);
        if (draft == nullptr || body.functions.empty() || draft->items.empty())
            return;

        const std::vector<std::size_t> described = described_members(*draft);
        const DraftMembers             members   = draft_members(source_, body, *draft);
        const std::vector<std::size_t> detached  = detached_members(*draft, members);
        const bool has_detached                  = source_.find("//! \\verbatim-itemdecl") != std::string_view::npos;

        // substrate generic algorithm: effect walk: marks each described member's definition, or reports why not.
        std::ranges::for_each(std::views::iota(std::size_t{0}, body.functions.size()), [&](std::size_t function) {
            const std::optional<std::size_t>& of = members.draft_of[function];
            if (!of || !std::ranges::contains(described, *of))
                return;
            const unsigned at         = body.functions[function];
            const auto     definition = std::ranges::find_if(
                definitions_, [&](const MemberDefinition& d) { return member_of(body, d) == function; });
            // A declaration of an item that a detached item of the header's
            // describes has no marker of its own, and needs no definition.
            if (definition == definitions_.end() && has_detached && std::ranges::contains(detached, *of))
                return;
            if (definition == definitions_.end() &&
                is_defaulted_or_deleted(member_declaration(source_, at, body.end))) {
                // It can have no definition outside the class: the marker
                // goes on the declaration, the one thing written in a class.
                const unsigned block = member_block_begin(source_, at, body.begin);
                const unsigned start = line_start(source_, at);
                if (!has_docblock(source_.substr(block, start - block))) {
                    edits_.push_back(
                        {start, start, std::format("{}//! \\asdraft\n", source_.substr(start, at - start))});
                    ++moved_;
                }
                return;
            }
            if (definition == definitions_.end()) {
                refusals_.push_back({static_cast<unsigned>(std::ranges::count(source_.substr(0, at), '\n')) + 1,
                                     std::format("`{}` is described in the draft, and {}",
                                                 members.shown[function],
                                                 why_unmarked(source_, at, body.end))});
                return;
            }
            const unsigned block = definition_block(source_, *definition).begin;
            if (has_docblock(source_.substr(block, definition->begin - block)))
                return;
            const unsigned         start  = line_start(source_, definition->begin);
            const std::string_view indent = source_.substr(start, definition->begin - start);
            edits_.push_back({start, start, std::format("{}//! \\asdraft\n", indent)});
            ++moved_;
        });
    }

    Rewrite result() && {
        std::ranges::sort(edits_, {}, &Edit::begin);
        std::ranges::sort(refusals_, {}, &Refusal::line);
        return Rewrite{std::move(edits_), std::move(refusals_), moved_};
    }

  private:
    std::string_view                     source_;
    const std::vector<MemberDefinition>& definitions_;
    const std::vector<DraftSynopsis>&    drafts_;
    std::vector<Edit>                    edits_;
    std::vector<Refusal>                 refusals_;
    unsigned                             moved_ = 0;
};

} // namespace

std::vector<std::pair<std::size_t, std::size_t>> describing_items(const DraftSynopsis& draft) {
    // The items' declarations as one listing, and where each one's ends.
    std::string              items;
    std::vector<std::size_t> ends;
    // substrate generic algorithm: effect walk: appends each item to the listing, noting where it ends.
    std::ranges::for_each(draft.items, [&](const ir::CodeText& item) {
        items += item.text;
        items += trimmed(item.text).ends_with(';') ? "\n" : ";\n";
        ends.push_back(items.size());
    });
    const synopsis_check::MemberPairs paired = synopsis_check::pair_members(draft.code, {items, {}});
    return paired.pairs | std::views::transform([&](const std::pair<std::size_t, std::size_t>& pair) {
               const std::size_t item = static_cast<std::size_t>(
                   std::ranges::upper_bound(ends, paired.declared[pair.second].begin) - ends.begin());
               return std::pair(pair.first, item);
           }) |
           std::ranges::to<std::vector>();
}

std::vector<std::size_t> described_members(const DraftSynopsis& draft) {
    return describing_items(draft) | std::views::keys | std::ranges::to<std::vector>();
}

std::optional<std::size_t> member_of(const ClassBody& body, const MemberDefinition& definition) {
    const unsigned at = definition.declared;
    const bool     own =
        at > body.begin && at < body.end &&
        std::ranges::none_of(body.nested, [&](const ClassBody& inner) { return at > inner.begin && at <= inner.end; });
    const auto next = std::ranges::upper_bound(body.functions, at);
    if (!own || next == body.functions.begin())
        return std::nullopt;
    return static_cast<std::size_t>(next - body.functions.begin()) - 1;
}

bool is_defaulted_or_deleted(std::string_view declaration) {
    const std::string_view text = trimmed(declaration);
    return text.ends_with("default") || text.ends_with("delete");
}

namespace {

class Joiner {
  public:
    Joiner(std::string_view                     source,
           const std::vector<MemberDefinition>& definitions,
           const std::vector<DraftSynopsis>&    drafts)
        : source_(source), definitions_(definitions), drafts_(drafts) {}

    void join(const ClassBody& body) {
        // substrate generic algorithm: tree walk: joins the items of the classes nested in this one first.
        std::ranges::for_each(body.nested, [&](const ClassBody& inner) { join(inner); });
        const DraftSynopsis* draft = draft_of(drafts_, source_, body);
        if (draft == nullptr || body.functions.empty() || draft->items.empty())
            return;
        const std::vector<std::pair<std::size_t, std::size_t>> describing = describing_items(*draft);
        const DraftMembers                                     members    = draft_members(source_, body, *draft);

        // A definition that is marked and nothing more, by the draft's
        // declaration it is of.
        struct Part {
            std::size_t declaration = 0;
            Span        block;
            unsigned    own = 0; // where its own first line starts, under the marker
        };
        std::map<std::size_t, std::vector<Part>> items;
        // substrate generic algorithm: effect walk: files each definition of a described member under its item.
        std::ranges::for_each(definitions_, [&](const MemberDefinition& definition) {
            const std::optional<std::size_t> function = member_of(body, definition);
            if (!function || !members.draft_of[*function])
                return;
            const auto described = std::ranges::find(
                describing, *members.draft_of[*function], [](const auto& pair) { return pair.first; });
            const Span     block = definition_block(source_, definition);
            const unsigned own   = line_start(source_, definition.begin);
            if (described == describing.end() || trimmed(source_.substr(block.begin, own - block.begin)) != kMarker)
                return;
            items[draft_item(*draft, described->second)].push_back({described->second, block, own});
        });
        // substrate generic algorithm: effect walk: joins the definitions of each item that has several.
        std::ranges::for_each(items | std::views::values, [&](std::vector<Part>& parts) {
            if (parts.size() < 2)
                return;
            const unsigned at = std::ranges::min(parts, {}, [](const Part& p) { return p.block.begin; }).block.begin;
            std::ranges::stable_sort(parts, {}, &Part::declaration);
            const auto without_blank = [&](unsigned begin, unsigned end) {
                const std::string_view text = source_.substr(begin, end - begin);
                return std::string(text.substr(0, text.find_last_not_of(kBlank) + 1));
            };
            std::string text = without_blank(parts.front().block.begin, parts.front().block.end);
            text.append_range(parts | std::views::drop(1) | std::views::transform([&](const Part& part) {
                                  return std::format("\n\n{}", without_blank(part.own, part.block.end));
                              }) |
                              std::views::join);
            // substrate generic algorithm: effect walk: writes the joined text over the first part and takes the
            // others out.
            std::ranges::for_each(parts, [&](const Part& part) {
                if (part.block.begin == at) {
                    edits_.push_back({part.block.begin, part.block.end, text + "\n"});
                    return;
                }
                // With the blank line after it, which stood between two definitions.
                const bool spaced = part.block.end < source_.size() && source_[part.block.end] == '\n';
                edits_.push_back({part.block.begin, part.block.end + (spaced ? 1U : 0U), std::string()});
            });
            moved_ += static_cast<unsigned>(parts.size() - 1);
        });
    }

    Rewrite result() && {
        std::ranges::sort(edits_, {}, &Edit::begin);
        return Rewrite{std::move(edits_), {}, moved_};
    }

  private:
    static constexpr std::string_view kMarker = "//! \\asdraft";

    std::string_view                     source_;
    const std::vector<MemberDefinition>& definitions_;
    const std::vector<DraftSynopsis>&    drafts_;
    std::vector<Edit>                    edits_;
    unsigned                             moved_ = 0;
};

} // namespace

Rewrite join_items(std::string_view                     source,
                   const std::vector<ClassBody>&        classes,
                   const std::vector<MemberDefinition>& definitions,
                   const std::vector<DraftSynopsis>&    drafts) {
    Joiner joiner(source, definitions, drafts);
    // substrate generic algorithm: effect walk: joins the items of each class.
    std::ranges::for_each(classes, [&](const ClassBody& body) { joiner.join(body); });
    return std::move(joiner).result();
}

Rewrite mark_as_draft(std::string_view                     source,
                      const std::vector<ClassBody>&        classes,
                      const std::vector<MemberDefinition>& definitions,
                      const std::vector<DraftSynopsis>&    drafts) {
    Marker marker(source, definitions, drafts);
    // substrate generic algorithm: effect walk: marks the definitions of each class.
    std::ranges::for_each(classes, [&](const ClassBody& body) { marker.mark(body); });
    return std::move(marker).result();
}

} // namespace beman::specgen::split_inline
