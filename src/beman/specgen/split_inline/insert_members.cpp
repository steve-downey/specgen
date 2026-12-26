// src/beman/specgen/split_inline/insert_members.cpp      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/insert_members.hpp>

#include <beman/specgen/ir.hpp>
#include <beman/specgen/split_inline/draft_marks.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>
#include <beman/specgen/synopsis_check.hpp>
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

using synopsis_check::Member;
using synopsis_order::Group;

constexpr std::string_view kBlank = " \t\r\n";

std::string_view trimmed(std::string_view s) {
    const std::size_t first = s.find_first_not_of(kBlank);
    if (first == std::string_view::npos)
        return {};
    return s.substr(first, s.find_last_not_of(kBlank) - first + 1);
}

// The spans a declaration may hold and still be C++ as written: they mark
// what the text is, and do not stand for other text.
constexpr std::array kPlain{
    ir::SpanKind::Ref,
    ir::SpanKind::LibraryIndex,
    ir::SpanKind::ConceptName,
    ir::SpanKind::Keyword,
};

// What in a declaration of the draft's is not C++, as the report says it;
// nothing when it is all C++ as written.
std::optional<std::string> not_cxx(const ir::CodeText& synopsis, const Member& member) {
    const auto span = std::ranges::find_if(synopsis.spans, [&](const ir::Span& s) {
        return s.begin < member.end && s.end > member.begin && !std::ranges::contains(kPlain, s.kind);
    });
    if (span == synopsis.spans.end())
        return std::nullopt;
    const std::string_view text = std::string_view(synopsis.text).substr(span->begin, span->end - span->begin);
    if (span->kind == ir::SpanKind::ExposId)
        return std::format("names the exposition-only `{}`", text);
    if (span->kind == ir::SpanKind::SeeBelow || span->kind == ir::SpanKind::ImplDefined)
        return std::format("holds `{}`", text);
    return std::format("holds the placeholder `{}`", text);
}

// The body of the class `name` in the draft's synopsis: just past its
// opening brace, and its closing one.
struct Braces {
    std::size_t open  = std::string_view::npos;
    std::size_t close = std::string_view::npos;
};
Braces class_braces(std::string_view synopsis, std::string_view name) {
    const std::size_t head =
        std::min(synopsis.find(std::format("class {}", name)), synopsis.find(std::format("struct {}", name)));
    const std::size_t open = head == std::string_view::npos ? head : synopsis.find('{', head);
    if (open == std::string_view::npos)
        return {};
    struct Scan {
        int         depth = 0;
        std::size_t close = std::string_view::npos;
    };
    const Scan scan =
        std::ranges::fold_left(std::views::iota(open, synopsis.size()), Scan{}, [&](Scan s, std::size_t i) {
            if (s.close != std::string_view::npos)
                return s;
            s.depth += synopsis[i] == '{' ? 1 : synopsis[i] == '}' ? -1 : 0;
            if (s.depth == 0)
                s.close = i;
            return s;
        });
    return {open + 1, scan.close};
}

// Whether `at`, in the class body that opens at `open`, is in a public part.
bool is_public(std::string_view synopsis, std::string_view name, std::size_t open, std::size_t at) {
    const bool by_default = synopsis.find(std::format("struct {}", name)) < open;
    return std::ranges::fold_left(
        synopsis.substr(open, at - open) | std::views::split('\n'), by_default, [](bool is, auto&& part) {
            const std::string_view line = trimmed(std::string_view(part.begin(), part.end()));
            if (line == "public:")
                return true;
            return line == "private:" || line == "protected:" ? false : is;
        });
}

class Inserter {
  public:
    Inserter(std::string_view source, const std::vector<DraftSynopsis>& drafts, bool stubs)
        : source_(source), drafts_(drafts), stubs_(stubs) {}

    void insert(const ClassBody& body) {
        std::ranges::for_each(body.nested, [&](const ClassBody& inner) { insert(inner); });
        const auto draft = std::ranges::find(drafts_, body.name, &DraftSynopsis::name);
        if (draft == drafts_.end() || body.functions.size() != body.function_ends.size())
            return;
        const std::string_view text   = draft->code.text;
        const Braces           braces = class_braces(text, body.name);
        if (braces.close == std::string_view::npos)
            return;
        const DraftMembers             members   = draft_members(source_, body, *draft);
        const std::vector<std::size_t> described = described_members(*draft);
        // The class's member for each of the draft's, where it has one.
        std::vector<std::optional<std::size_t>> has(members.paired.synopsis.size());
        std::ranges::for_each(std::views::iota(std::size_t{0}, members.draft_of.size()), [&](std::size_t function) {
            if (const auto& of = members.draft_of[function])
                has[*of] = function;
        });
        const auto group_of = [&](std::size_t k) { return draft_group_at(text, members.paired.synopsis[k].begin); };
        const auto in_class = [&](std::size_t k) {
            const std::size_t at = members.paired.synopsis[k].begin;
            return at > braces.open && at < braces.close && is_public(text, body.name, braces.open, at);
        };
        const std::vector<std::size_t> theirs     = std::views::iota(std::size_t{0}, has.size()) |
                                                    std::views::filter(in_class) | std::ranges::to<std::vector>();
        const auto                     same_group = [](const std::optional<Group>& a, const std::optional<Group>& b) {
            return (a ? a->stable : std::string()) == (b ? b->stable : std::string());
        };

        // Where the last of the draft's members the class has ends, and the
        // group that what stands there is in.
        struct After {
            unsigned             at = 0;
            std::string          indent;
            std::optional<Group> group;
        };
        std::optional<After> after;
        std::ranges::for_each(std::views::iota(std::size_t{0}, theirs.size()), [&](std::size_t place) {
            const std::size_t          k     = theirs[place];
            const std::optional<Group> group = group_of(k);
            if (const auto& function = has[k]) {
                const unsigned begin = body.functions[*function];
                after = After{next_line(body.function_ends[*function]), std::string(indent_of(begin)), group};
                return;
            }
            const Member& member = members.paired.synopsis[k];
            if (const auto what = not_cxx(draft->code, member)) {
                refuse(body, member, std::format("{} in the draft, so it is not inserted", *what));
                return;
            }
            // A defaulted or deleted member the draft describes is written
            // with its marker, as the marking pass would write it next time.
            const auto declared = [&](std::string_view indent) {
                const bool is_described = std::ranges::contains(described, k);
                const bool settled      = is_defaulted_or_deleted(member.shown);
                const bool stub         = stubs_ && is_described && !settled;
                return std::format("{}{}{}{}\n",
                                   is_described && (settled || stub) ? std::format("{}//! \\asdraft\n", indent)
                                                                     : std::string(),
                                   indent,
                                   member.shown,
                                   stub ? std::format(" {}", kStubBody) : std::string(";"));
            };
            // The first member the class has of this one's group, after it.
            const auto later = std::ranges::find_if(theirs | std::views::drop(place + 1), [&](std::size_t next) {
                return has[next].has_value() && same_group(group_of(next), group);
            });
            const bool own_group_later =
                later != theirs.end() &&
                std::ranges::none_of(std::ranges::subrange(theirs.begin() + place + 1, later),
                                     [&](std::size_t between) { return has[between].has_value(); });
            if (after && same_group(after->group, group)) {
                write(after->at, declared(after->indent));
            } else if (own_group_later) {
                const unsigned begin = body.functions[*has[*later]];
                write(member_block_begin(source_, begin, body.begin), declared(indent_of(begin)));
            } else if (after && group && later == theirs.end()) {
                write(after->at,
                      std::format("\n{}// \\ref{{{}}}, {}\n{}",
                                  after->indent,
                                  group->stable,
                                  group->title,
                                  declared(after->indent)));
                after->group = group;
            } else {
                refuse(body, member, "has no member of its group in the class to be placed by, so it is not inserted");
            }
        });
    }

    Rewrite result() && {
        std::ranges::stable_sort(edits_, {}, &Edit::begin);
        // One edit a place: what is written at one offset, in the order written.
        std::vector<Edit> merged;
        std::ranges::for_each(edits_, [&](Edit& edit) {
            if (!merged.empty() && merged.back().begin == edit.begin)
                merged.back().text += edit.text;
            else
                merged.push_back(std::move(edit));
        });
        return Rewrite{std::move(merged), std::move(refusals_), moved_};
    }

  private:
    void write(unsigned at, std::string text) {
        edits_.push_back({at, at, std::move(text)});
        ++moved_;
    }

    void refuse(const ClassBody& body, const Member& member, std::string_view why) {
        refusals_.push_back({body.line, std::format("{}: `{}` {}", body.name, member.shown, why)});
    }

    // The white space the line of `at` opens with.
    std::string_view indent_of(unsigned at) const {
        const std::size_t before = at == 0 ? std::string_view::npos : source_.rfind('\n', at - 1);
        const std::size_t start  = before == std::string_view::npos ? 0 : before + 1;
        return source_.substr(start, source_.find_first_not_of(" \t", start) - start);
    }

    // The start of the line after the one `at` is on.
    unsigned next_line(unsigned at) const {
        const std::size_t end = source_.find('\n', at);
        return static_cast<unsigned>(end == std::string_view::npos ? source_.size() : end + 1);
    }

    std::string_view                  source_;
    const std::vector<DraftSynopsis>& drafts_;
    bool                              stubs_ = false;
    std::vector<Edit>                 edits_;
    std::vector<Refusal>              refusals_;
    unsigned                          moved_ = 0;
};

} // namespace

Rewrite insert_members(std::string_view                  source,
                       const std::vector<ClassBody>&     classes,
                       const std::vector<DraftSynopsis>& drafts,
                       bool                              stubs) {
    Inserter inserter(source, drafts, stubs);
    std::ranges::for_each(classes, [&](const ClassBody& body) { inserter.insert(body); });
    return std::move(inserter).result();
}

} // namespace beman::specgen::split_inline
