// src/beman/specgen/split_inline/insert_members.cpp      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/insert_members.hpp>

#include <beman/specgen/docblock.hpp>
#include <beman/specgen/docblock_writer.hpp>

#include <beman/specgen/ir.hpp>
#include <beman/specgen/markers.hpp>
#include <beman/specgen/split_inline/definition_order.hpp>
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
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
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
    ir::SpanKind::Caret,
    ir::SpanKind::Reflexpr,
};

// What in a declaration of the draft's is not C++, as the report says it;
// nothing when it is all C++ as written.
std::optional<std::string> not_cxx(const ir::CodeText& synopsis, std::size_t begin, std::size_t end) {
    const auto span = std::ranges::find_if(synopsis.spans, [&](const ir::Span& s) {
        return s.begin < end && s.end > begin && !std::ranges::contains(kPlain, s.kind);
    });
    // What the draft leaves to the implementation and says what of, which
    // the code keeps as the draft's source has it.
    if (span == synopsis.spans.end() &&
        std::string_view(synopsis.text).substr(begin, end - begin).contains("@\\impdefx{"))
        return "holds `implementation-defined` in the draft";
    if (span == synopsis.spans.end())
        return std::nullopt;
    const std::string_view text = std::string_view(synopsis.text).substr(span->begin, span->end - span->begin);
    if (span->kind == ir::SpanKind::ExposId || span->kind == ir::SpanKind::ExposConcept)
        return std::format("names the exposition-only `{}` in the draft", text);
    if (span->kind == ir::SpanKind::SeeBelow || span->kind == ir::SpanKind::ImplDefined)
        return std::format("holds `{}` in the draft", text);
    return std::format("holds the placeholder `{}` in the draft", text);
}

// The same of a declaration that is C++ and does not parse where it would
// be written (`DraftSynopsis::unparsed`).
std::optional<std::string> unparsed(const DraftSynopsis& draft, std::string_view shown) {
    const auto found = std::ranges::find(draft.unparsed, shown, &Unparsed::shown);
    if (found == draft.unparsed.end())
        return std::nullopt;
    return std::format("does not parse in the class as it is written here ({})", found->why);
}

std::optional<std::string> not_cxx(const DraftSynopsis& draft, const Member& member) {
    if (auto what = not_cxx(draft.code, member.begin, member.end))
        return what;
    return unparsed(draft, member.shown);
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

// The `// \rSec` sections of a header's text.
class Sections {
  public:
    explicit Sections(std::string_view text)
        : text_(text), lines_(line_starts(text, 0, static_cast<unsigned>(text.size()))) {}

    // Where the header line of the section of `stable` is, where the text has
    // one.
    std::optional<unsigned> header(std::string_view stable) const {
        const std::string name  = std::format("[{}]", stable);
        const auto        found = std::ranges::find_if(lines_, [&](std::size_t at) {
            return opens(at, "// \\rSec") && text_.substr(at, text_.find('\n', at) - at).contains(name);
        });
        return stable.empty() || found == lines_.end() ? std::nullopt : std::optional<unsigned>(*found);
    }

    // Where the section of `stable` ends: at the next section's header, or at
    // what closes the namespace or the header's guard.
    std::optional<unsigned> end(std::string_view stable) const {
        const std::optional<unsigned> at = header(stable);
        if (!at)
            return std::nullopt;
        // The brace that closes what the header is in: the first one after
        // it that none after it opens.
        int               depth  = 0;
        const auto        after  = std::views::iota(std::size_t{*at}, text_.size());
        const auto        closer = std::ranges::find_if(after, [&](std::size_t i) {
            depth += text_[i] == '{' ? 1 : text_[i] == '}' ? -1 : 0;
            return depth < 0;
        });
        const std::size_t closed = closer == after.end() ? text_.size() : *closer;
        const auto next = std::find_if(std::ranges::upper_bound(lines_, *at), lines_.end(), [&](std::size_t line) {
            return line > closed || opens(line, "// \\rSec") || opens(line, "#endif");
        });
        // The line the closing brace is on, when that comes first.
        const std::size_t stop = next == lines_.end() ? text_.size() : *next;
        return static_cast<unsigned>(stop > closed ? *std::prev(std::ranges::upper_bound(lines_, closed)) : stop);
    }

  private:
    bool opens(std::size_t at, std::string_view with) const { return text_.substr(at).starts_with(with); }

    std::string_view      text_;
    std::vector<unsigned> lines_;
};

class Inserter {
  public:
    Inserter(std::string_view source, const std::vector<DraftSynopsis>& drafts, bool stubs, bool fill_empty)
        : source_(source), drafts_(drafts), stubs_(stubs), fill_empty_(fill_empty) {}

    void insert(const ClassBody& body) {
        // substrate generic algorithm: tree walk: inserts into the classes nested in this one first.
        std::ranges::for_each(body.nested, [&](const ClassBody& inner) { insert(inner); });
        const DraftSynopsis* draft = draft_of(drafts_, source_, body);
        if (draft == nullptr || body.functions.size() != body.function_ends.size())
            return;
        const std::string_view text   = draft->code.text;
        const Braces           braces = class_braces(text, body.name);
        if (braces.close == std::string_view::npos)
            return;
        const DraftMembers             members   = draft_members(source_, body, *draft);
        const std::vector<std::size_t> described = described_members(*draft);
        // Those a detached item describes, which get no stub of their own.
        const std::vector<std::size_t> detached =
            stubs_ ? detached_members(*draft, members) : std::vector<std::size_t>{};
        // The class's member for each of the draft's, where it has one.
        std::vector<std::optional<std::size_t>> has(members.paired.synopsis.size());
        // substrate generic algorithm: scatter: notes, at each member of the draft, the function of the class that is
        // it.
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
        // A class with no member function takes the draft's from the top:
        // each before its closing brace, and the first with no line above.
        bool fresh = false;
        if (fill_empty_ && body.functions.empty()) {
            // With no line above the first when the class has nothing yet
            // but an access specifier.
            const std::string_view has = trimmed(source_.substr(body.begin, body.end - body.begin));
            fresh                      = has.empty() || has.ends_with(':');
            const std::size_t before   = source_.rfind('\n', body.end);
            after = After{static_cast<unsigned>(before == std::string_view::npos ? 0 : before + 1),
                          std::format("{}    ", indent_of(body.end)),
                          std::nullopt};
        }
        // substrate generic algorithm: effect walk: writes each member the class lacks after the one before it in the
        // draft.
        std::ranges::for_each(std::views::iota(std::size_t{0}, theirs.size()), [&](std::size_t place) {
            const std::size_t          k     = theirs[place];
            const std::optional<Group> group = group_of(k);
            if (const auto& function = has[k]) {
                const unsigned begin = body.functions[*function];
                after = After{next_line(body.function_ends[*function]), std::string(indent_of(begin)), group};
                return;
            }
            const Member& member = members.paired.synopsis[k];
            if (const auto what = not_cxx(*draft, member)) {
                // With stubs, a described one is the caller's to write
                // after the class (`verbatim_items`).
                if (!stubs_ || !std::ranges::contains(described, k))
                    refuse(body, member, std::format("{}, so it is not inserted", *what));
                return;
            }
            // A defaulted or deleted member the draft describes is written
            // with its marker, as the marking pass would write it next time.
            const auto declared = [&](std::string_view indent) {
                const bool is_described = std::ranges::contains(described, k) && !std::ranges::contains(detached, k);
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
                fresh = false;
            } else if (own_group_later) {
                const unsigned begin = body.functions[*has[*later]];
                write(member_block_begin(source_, begin, body.begin), declared(indent_of(begin)));
            } else if (after && group && later == theirs.end()) {
                write(after->at,
                      std::format("{}{}// \\ref{{{}}}, {}\n{}",
                                  std::exchange(fresh, false) ? "" : "\n",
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
        // substrate generic algorithm: effect walk: joins the edits at one place into one.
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
    bool                              stubs_      = false;
    bool                              fill_empty_ = false;
    std::vector<Edit>                 edits_;
    std::vector<Refusal>              refusals_;
    unsigned                          moved_ = 0;
};

} // namespace

Rewrite insert_members(std::string_view                  source,
                       const std::vector<ClassBody>&     classes,
                       const std::vector<DraftSynopsis>& drafts,
                       bool                              stubs,
                       bool                              fill_empty) {
    Inserter inserter(source, drafts, stubs, fill_empty);
    // substrate generic algorithm: effect walk: inserts into each class.
    std::ranges::for_each(classes, [&](const ClassBody& body) { inserter.insert(body); });
    return std::move(inserter).result();
}

Shell class_shell(const DraftSynopsis& draft) {
    const std::string_view text   = draft.code.text;
    const Braces           braces = class_braces(text, draft.name);
    if (braces.close == std::string_view::npos)
        return {{}, {std::format("{}: the draft's synopsis has no class of this name", draft.name)}};
    // The head opens after what ends the declaration before it, and after
    // the comment lines between.
    const std::size_t brace = braces.open - 1;
    const std::size_t ended = text.find_last_of(";{}", brace - 1);
    std::size_t       begin = ended == std::string_view::npos ? 0 : ended + 1;
    // substrate generic algorithm: cursor scan: a blank or a comment line a step.
    while (begin < brace) {
        const std::size_t      end  = std::min(text.find('\n', begin), brace);
        const std::string_view line = trimmed(text.substr(begin, end - begin));
        if (!line.empty() && !line.starts_with("//"))
            break;
        begin = end + 1;
    }
    if (begin >= brace)
        return {{}, {std::format("{}: the draft's synopsis has no head for the class", draft.name)}};
    if (const auto what = not_cxx(draft.code, begin, brace))
        return {{}, {std::format("{}: the head of the class {}, so the class is not written", draft.name, *what)}};
    // On one line each, with one space where the draft has more.
    const auto one_line = [](std::string_view s) {
        return std::ranges::fold_left(s, std::string(), [](std::string out, char c) {
            const bool blank = kBlank.contains(c);
            if (!blank || (!out.empty() && out.back() != ' '))
                out += blank ? ' ' : c;
            return out;
        });
    };
    Shell       shell;
    std::string members;
    // The members that are not functions and that a function may name: the
    // alias declarations of the public parts, each a statement that ends at
    // a semicolon. A template's head may stand on the line above its alias.
    std::size_t at = braces.open;
    // substrate generic algorithm: cursor scan: a line or a statement a step.
    while (at < braces.close) {
        const std::size_t      line_end = std::min(text.find('\n', at), braces.close);
        const std::string_view line     = trimmed(text.substr(at, line_end - at));
        const std::string_view below    = trimmed(
            text.substr(std::min(line_end + 1, braces.close),
                        std::min(text.find('\n', line_end + 1), braces.close) - std::min(line_end + 1, braces.close)));
        const bool alias = line.starts_with("using ") || line.starts_with("typedef ") ||
                           (line.starts_with("template") &&
                            (line.contains(" using ") || (line.ends_with('>') && below.starts_with("using "))));
        if (!alias || !is_public(text, draft.name, braces.open, at)) {
            at = line_end + 1;
            continue;
        }
        const std::size_t first = text.find_first_not_of(kBlank, at);
        const std::size_t semi  = text.find(';', first);
        if (semi == std::string_view::npos || semi > braces.close)
            break;
        const std::string whole = one_line(text.substr(first, semi - first));
        const std::string shown(trimmed(whole));
        const auto        what = not_cxx(draft.code, first, semi).or_else([&] { return unparsed(draft, shown); });
        if (what)
            shell.reports.push_back(std::format("{}: `{}` {}, so it is not written", draft.name, shown, *what));
        else
            members += std::format("    {};\n", shown);
        at = std::min(text.find('\n', semi), braces.close) + 1;
    }
    const bool is_struct = text.find(std::format("struct {}", draft.name)) < brace;
    shell.text           = std::format("{} {{\n{}{}}};\n",
                                       trimmed(one_line(text.substr(begin, brace - begin))),
                                       is_struct ? "" : "  public:\n",
                                       members);
    return shell;
}

std::vector<Detached> verbatim_items(std::string_view                  source,
                                     const std::vector<ClassBody>&     classes,
                                     const std::vector<DraftSynopsis>& drafts) {
    std::vector<Detached> out;
    const auto            of_class = [&](this const auto& self, const ClassBody& body) -> void {
        std::ranges::for_each(body.nested, self);
        const DraftSynopsis* draft = draft_of(drafts, source, body);
        if (draft == nullptr)
            return;
        const std::string_view text   = draft->code.text;
        const Braces           braces = class_braces(text, body.name);
        if (braces.close == std::string_view::npos)
            return;
        const DraftMembers             members  = draft_members(source, body, *draft);
        const std::vector<std::size_t> detached = detached_members(*draft, members);
        struct Written {
            std::size_t item = 0;
            std::string listing;
            std::string stable;
            std::string shown;
        };
        const auto           index = static_cast<std::size_t>(draft - drafts.data());
        std::vector<Written> written;
        std::ranges::for_each(describing_items(*draft), [&](const std::pair<std::size_t, std::size_t>& described) {
            const auto [k, item] = described;
            const Member& member = members.paired.synopsis[k];
            const bool    theirs = member.begin > braces.open && member.begin < braces.close &&
                                   is_public(text, body.name, braces.open, member.begin);
            const auto    what   = not_cxx(*draft, member);
            if (!theirs || !std::ranges::contains(detached, k) ||
                std::ranges::contains(members.draft_of, std::optional(k)))
                return;
            const auto        group   = draft_group_at(text, member.begin);
            const std::string listing = std::string(trimmed(docblock_writer::write_listing(draft->items[item])));
            // The draft's item of several declarations is one item here.
            const std::size_t number = draft_item(*draft, item);
            // The report names the first of its declarations that is not C++.
            const std::string shown =
                what ? std::format("{}: `{}` {}", body.name, member.shown, *what) : std::string();
            if (const auto same = std::ranges::find(written, number, &Written::item); same != written.end()) {
                same->listing += std::format("\n{}", listing);
                if (same->shown.empty())
                    same->shown = shown;
                return;
            }
            written.push_back({number, listing, group ? group->stable : draft->within, shown});
        });
        std::ranges::transform(written, std::back_inserter(out), [&](const Written& item) {
            const auto start = std::ranges::find(draft->starts, item.stable, &DraftStart::stable);
            return Detached{item.stable,
                            docblock_writer::decorate(std::format("\\asdraft\n\\verbatim-itemdecl\n{}", item.listing)),
                            body.line,
                            item.shown,
                            index,
                            item.item,
                            start == draft->starts.end() ? std::size_t{0} : start->item};
        });
    };
    // substrate generic algorithm: effect walk: collects each class's items that are not C++.
    std::ranges::for_each(classes, of_class);
    return out;
}

std::vector<std::size_t> detached_members(const DraftSynopsis& draft, const DraftMembers& members) {
    const std::vector<std::pair<std::size_t, std::size_t>> describing = describing_items(draft);
    const std::vector<std::size_t> items = describing |
                                           std::views::filter([&](const std::pair<std::size_t, std::size_t>& one) {
                                               return not_cxx(draft, members.paired.synopsis[one.first]).has_value();
                                           }) |
                                           std::views::transform([&](const std::pair<std::size_t, std::size_t>& one) {
                                               return draft_item(draft, one.second);
                                           }) |
                                           std::ranges::to<std::vector>();
    return describing | std::views::filter([&](const std::pair<std::size_t, std::size_t>& one) {
               return std::ranges::contains(items, draft_item(draft, one.second));
           }) |
           std::views::keys | std::ranges::to<std::vector>();
}

namespace {

// A detached docblock that is a description with no declaration: a section's
// running prose, or an `\itemdescr` item.
struct Undeclared {
    unsigned begin = 0;
    unsigned end   = 0; // past its last line
    bool     prose = false;
};

// Whether the docblock `markup` is a section's running prose, as `generate`
// reads it: `\asdraft` alone, or paragraphs with no element and no marker.
bool is_prose(std::string_view markup) {
    const grammar::ParseResult parsed = grammar::parse_docblock(markup);
    grammar::Markers           only_asdraft;
    only_asdraft.asdraft = true;
    if (!parsed.block.elements.empty() || parsed.block.verbatim_itemdecl)
        return false;
    if (parsed.block.markers == only_asdraft)
        return parsed.block.leading.empty() && parsed.block.kind_covers.empty();
    return !parsed.block.leading.empty() && parsed.block.markers == grammar::Markers{};
}

// The descriptions with no declaration among the lines of `text` from `from`
// to `to`, in order. A run of `//!` lines is one docblock; one that is prose
// stands alone when no line of code is directly under it.
std::vector<Undeclared> undeclared_in(std::string_view text, unsigned from, unsigned to) {
    const auto line = [&](unsigned at) {
        return at >= text.size() ? std::string_view{} : trimmed(text.substr(at, text.find('\n', at) - at));
    };
    const auto doc       = [&](unsigned at) { return line(at).starts_with("//!"); };
    const auto next_line = [&](unsigned at) {
        const std::size_t end = text.find('\n', at);
        return static_cast<unsigned>(end == std::string_view::npos ? text.size() : end + 1);
    };
    const std::vector<unsigned> starts = line_starts(text, from, to);
    std::vector<Undeclared>     out;
    // substrate generic algorithm: effect walk: notes each run of `//!` lines that is such a description.
    std::ranges::for_each(starts | std::views::chunk_by([&](unsigned a, unsigned b) { return doc(a) && doc(b); }),
                          [&](auto&& run) {
                              const unsigned begin = run.front();
                              if (!doc(begin))
                                  return;
                              const unsigned end = next_line(run.back());
                              if (line(begin) == "//! \\itemdescr") {
                                  out.push_back({begin, end, false});
                                  return;
                              }
                              const std::string_view below  = line(end);
                              const bool             alone  = below.empty() || below.starts_with('}') ||
                                                              (below.starts_with("//") && !below.starts_with("//!"));
                              const std::size_t      markup = text.find("//!", begin);
                              if (alone && is_prose(text.substr(markup, end - markup)))
                                  out.push_back({begin, end, true});
                          });
    return out;
}

// A block to write at `at`, ended by a newline.
struct Placement {
    unsigned    at = 0;
    std::string block;
};

// The edits that write `placements` into `text`, those at one place in the
// order given, with a blank line between two and on each side.
std::vector<Edit> written_at(std::string_view text, std::vector<Placement> placements) {
    std::ranges::stable_sort(placements, {}, &Placement::at);
    return placements | std::views::chunk_by([](const Placement& a, const Placement& b) { return a.at == b.at; }) |
           std::views::transform([&](auto&& run) {
               const unsigned    at     = run.front().at;
               const std::string blocks = run | std::views::transform(&Placement::block) |
                                          std::views::join_with('\n') | std::ranges::to<std::string>();
               return Edit{at,
                           at,
                           std::format("{}{}{}",
                                       text.substr(0, at).ends_with("\n\n") ? "" : "\n",
                                       blocks,
                                       text.substr(at).starts_with("\n") ? "" : "\n")};
           }) |
           std::ranges::to<std::vector>();
}

} // namespace

Rewrite place_undeclared(std::string_view                     source,
                         const std::vector<ClassBody>&        classes,
                         const std::vector<MemberDefinition>& definitions,
                         const std::vector<DraftSynopsis>&    drafts,
                         const std::vector<Detached>&         items,
                         bool                                 sections_follow) {
    Rewrite                plan;
    std::vector<Placement> placements;
    const Sections         sections(source);
    // The descriptions looked at: a section is described once, however many
    // classes the draft describes in it.
    std::vector<std::tuple<std::string, bool, std::size_t>> seen;
    // A definition of a class's member: where its block begins, and the item
    // of the draft's it is of.
    struct Of {
        unsigned    at   = 0;
        std::size_t item = 0;
    };
    const auto items_of = [&](const ClassBody& body, const DraftSynopsis& draft) {
        const DraftMembers members = draft_members(source, body, draft);
        std::vector<Of>    found;
        // substrate generic algorithm: effect walk: notes the definitions of each described member.
        std::ranges::for_each(describing_items(draft), [&](const std::pair<std::size_t, std::size_t>& described) {
            const auto of_member = [&](const MemberDefinition& definition) {
                const std::optional<std::size_t> function = member_of(body, definition);
                return function && members.draft_of[*function] == described.first;
            };
            std::ranges::transform(definitions | std::views::filter(of_member),
                                   std::back_inserter(found),
                                   [&](const MemberDefinition& definition) {
                                       return Of{definition_block(source, definition).begin,
                                                 draft_item(draft, described.second)};
                                   });
        });
        return found;
    };
    // One thing to write, of the draft's: a description with no declaration,
    // or an item that is not C++. `number` is where it stands among the
    // draft's items: a description ahead of that item, and an item as it.
    struct Entry {
        std::string stable;
        std::size_t number   = 0;
        bool        verbatim = false;
        bool        first    = false; // the draft has nothing before it in its subclause
        std::size_t from     = 0;     // the first item the draft has after it
        std::size_t to       = 0;     // past the last of its subclause
        std::string block;
        std::size_t ordinal = 0;
        bool        prose   = false;
        unsigned    line    = 0;
        std::string shown; // of an item, for a report
    };
    const auto entries_of = [&](const ClassBody& body, const DraftSynopsis& draft) {
        const auto         index = static_cast<std::size_t>(&draft - drafts.data());
        std::vector<Entry> entries;
        std::ranges::transform(draft.bare, std::back_inserter(entries), [&](const DraftBare& bare) {
            return Entry{bare.stable,
                         bare.next,
                         false,
                         bare.next == bare.begin,
                         bare.next,
                         bare.end,
                         docblock_writer::decorate(bare.prose ? "\\asdraft" : "\\itemdescr\n\\asdraft"),
                         bare.ordinal,
                         bare.prose,
                         body.line,
                         std::string()};
        });
        const auto own = [&](const Detached& item) { return item.draft == index; };
        std::ranges::transform(items | std::views::filter(own), std::back_inserter(entries), [](const Detached& item) {
            return Entry{item.stable,
                         item.item,
                         true,
                         item.item == item.begin,
                         item.item + 1,
                         std::string::npos,
                         item.block,
                         0,
                         false,
                         item.line,
                         item.shown};
        });
        std::ranges::stable_sort(entries, {}, [](const Entry& e) { return std::pair(e.number, e.verbatim); });
        return entries;
    };
    // What a section has of a description: the header has the first of the
    // draft's of each kind, as many as there are. An item is had where its
    // lines are.
    const auto there = [&](const Entry& entry) -> std::optional<Undeclared> {
        if (entry.verbatim) {
            const std::size_t at = source.find(entry.block);
            if (at == std::string_view::npos)
                return std::nullopt;
            return Undeclared{static_cast<unsigned>(at), static_cast<unsigned>(at + entry.block.size()), false};
        }
        const std::optional<unsigned> header = sections.header(entry.stable);
        const std::optional<unsigned> end    = sections.end(entry.stable);
        if (!header || !end)
            return std::nullopt;
        const std::vector<Undeclared> written = undeclared_in(source, *header, *end);
        auto same = written | std::views::filter([&](const Undeclared& u) { return u.prose == entry.prose; }) |
                    std::views::drop(entry.ordinal);
        return same.begin() == same.end() ? std::nullopt : std::optional<Undeclared>(*same.begin());
    };
    const auto refuse = [&](const ClassBody& body, const Entry& entry) {
        std::string reason;
        if (!entry.verbatim)
            reason = std::format("{}: {}, and the header has no section [{}] to write it in, so it is not written",
                                 body.name,
                                 entry.prose ? "a section's running prose" : "a description with no declaration",
                                 entry.stable);
        else if (entry.stable.empty())
            reason = std::format("{}, and is in no group of the draft for a section to be named by, so it is not "
                                 "written",
                                 entry.shown);
        else
            reason = std::format("{}, and the header has no section [{}] to write it in, so it is not written",
                                 entry.shown,
                                 entry.stable);
        // Prose once a section, however many runs of it there are.
        if (!entry.prose ||
            std::ranges::none_of(plan.refusals, [&](const Refusal& said) { return said.reason == reason; }))
            plan.refusals.push_back({entry.line, std::move(reason)});
    };
    const auto place = [&](const ClassBody&          body,
                           const std::vector<Of>&    definitions_of,
                           const std::vector<Entry>& all,
                           std::size_t               index) {
        const Entry& entry = all[index];
        if (!entry.verbatim) {
            const std::tuple<std::string, bool, std::size_t> which{entry.stable, entry.prose, entry.ordinal};
            if (std::ranges::contains(seen, which))
                return;
            seen.push_back(which);
        }
        if (there(entry))
            return;
        const std::optional<unsigned> header = sections.header(entry.stable);
        const std::optional<unsigned> end    = sections.end(entry.stable);
        if (!header || !end) {
            if (entry.verbatim || !sections_follow)
                refuse(body, entry);
            return;
        }
        const std::size_t below = source.find('\n', *header);
        unsigned          at    = *end;
        if (entry.first && below != std::string_view::npos) {
            at = static_cast<unsigned>(below + 1);
        } else {
            const auto follows = [&](const Of& one) {
                return one.at > *header && one.at < *end && one.item >= entry.from && one.item < entry.to;
            };
            at = std::ranges::fold_left(definitions_of | std::views::filter(follows) | std::views::transform(&Of::at),
                                        *end,
                                        [](unsigned a, unsigned b) { return std::min(a, b); });
        }
        // Never ahead of one the draft has before this one, nor after one it
        // has after.
        const auto same_section = [&](const Entry& one) { return one.stable == entry.stable; };
        // substrate generic algorithm: effect walk: moves past each the section has of those before this one.
        std::ranges::for_each(all | std::views::take(index) | std::views::filter(same_section), [&](const Entry& one) {
            if (const auto found = there(one))
                at = std::max(at, found->end);
        });
        // substrate generic algorithm: effect walk: stops short of each the section has of those after this one.
        std::ranges::for_each(all | std::views::drop(index + 1) | std::views::filter(same_section),
                              [&](const Entry& one) {
                                  if (const auto found = there(one))
                                      at = std::min(at, found->begin);
                              });
        ++plan.moved;
        placements.push_back({at, entry.block});
    };
    const auto of_class = [&](this const auto& self, const ClassBody& body) -> void {
        std::ranges::for_each(body.nested, self);
        const DraftSynopsis* draft = draft_of(drafts, source, body);
        if (draft == nullptr)
            return;
        const std::vector<Entry> entries = entries_of(body, *draft);
        if (entries.empty())
            return;
        const std::vector<Of> definitions_of = items_of(body, *draft);
        // substrate generic algorithm: effect walk: places each the header has not.
        std::ranges::for_each(std::views::iota(std::size_t{0}, entries.size()),
                              [&](std::size_t index) { place(body, definitions_of, entries, index); });
    };
    // substrate generic algorithm: effect walk: places what each class's draft has.
    std::ranges::for_each(classes, of_class);
    plan.edits = written_at(source, std::move(placements));
    return plan;
}

Rewrite place_sections(std::string_view text, const std::vector<DescribedSection>& all) {
    Rewrite                  plan;
    const Sections           sections(text);
    std::vector<Placement>   placements;
    std::vector<std::string> seen;
    const auto has       = [&](const DescribedSection& one) { return sections.header(one.stable).has_value(); };
    const auto blocks_of = [](const DescribedSection& one) {
        return one.prose | std::views::transform([](bool prose) {
                   return docblock_writer::decorate(prose ? "\\asdraft" : "\\itemdescr\n\\asdraft");
               }) |
               std::views::join_with('\n') | std::ranges::to<std::string>();
    };
    // Where a section the text lacks goes: ahead of the first after it that
    // the text has, else where the last before it that the text has ends, else
    // ahead of what closes the namespace.
    const auto place_of = [&](std::size_t index) -> unsigned {
        const auto later = std::ranges::find_if(all | std::views::drop(index + 1), has);
        if (later != all.end())
            return *sections.header(later->stable);
        auto       earlier = all | std::views::take(index) | std::views::reverse;
        const auto before  = std::ranges::find_if(earlier, has);
        if (before != earlier.end())
            return *sections.end(before->stable);
        const std::size_t closed = text.rfind("\n} // namespace");
        return static_cast<unsigned>(closed == std::string_view::npos ? text.size() : closed + 1);
    };
    const auto place = [&](std::size_t index) {
        const DescribedSection& one = all[index];
        if (!one.describes || std::ranges::contains(seen, one.stable))
            return;
        seen.push_back(one.stable);
        const bool                    own    = std::ranges::contains(one.prose, false);
        const std::optional<unsigned> header = sections.header(one.stable);
        if (!header) {
            const std::string heading = std::format("// \\rSec{}[{}]{{{}}}\n", one.depth, one.stable, one.title);
            placements.push_back({place_of(index), own ? std::format("{}\n{}", heading, blocks_of(one)) : heading});
            ++plan.moved;
            return;
        }
        const std::size_t below = text.find('\n', *header);
        if (!own || below == std::string_view::npos ||
            !undeclared_in(text, *header, *sections.end(one.stable)).empty())
            return;
        placements.push_back({static_cast<unsigned>(below + 1), blocks_of(one)});
        ++plan.moved;
    };
    // substrate generic algorithm: effect walk: writes each section the text has nothing of.
    std::ranges::for_each(std::views::iota(std::size_t{0}, all.size()), place);
    plan.edits = written_at(text, std::move(placements));
    return plan;
}

} // namespace beman::specgen::split_inline
