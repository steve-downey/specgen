// src/beman/specgen/diff.cpp                                       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/diff.hpp>

#include <beman/specgen/code_tokens.hpp>
#include <beman/specgen/diff/matching.hpp>
#include <beman/specgen/diff/sequence.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/enumeration.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/pairing.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <format>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::diff {

namespace {

using beman::specgen::foundation::overloaded;
using namespace std::string_view_literals;

inline constexpr auto kContextNames = foundation::table<Context>(foundation::is<Context::Changed>("changed"sv),
                                                                 foundation::is<Context::All>("all"sv),
                                                                 foundation::is<Context::Items>("items"sv),
                                                                 foundation::is<Context::Decls>("decls"sv));

// --- similarity -------------------------------------------------------------

// Jaccard over two token-key sets: the share of the words (or code tokens)
// two pieces of text have in common, out of all the words either has. Two
// empty pieces are the same piece.
double similarity(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    if (a.empty() && b.empty())
        return 1.0;
    const std::set<std::string> sa(a.begin(), a.end());
    const std::set<std::string> sb(b.begin(), b.end());
    const auto                  common =
        static_cast<double>(std::ranges::count_if(sa, [&](const std::string& k) { return sb.contains(k); }));
    return common / (static_cast<double>(sa.size() + sb.size()) - common);
}

// --- prose tokens -------------------------------------------------------------

using code_tokens::is_space;

// The words of a text, each carrying the whitespace after it, the way `wdiff`
// and `git diff --word-diff` cut: a leading run of whitespace is a word of
// its own, so that no byte of the text is lost to the cut.
std::vector<std::pair<std::size_t, std::size_t>> word_bounds(std::string_view text) {
    std::vector<std::pair<std::size_t, std::size_t>> out;
    std::size_t                                      pos = 0;
    // substrate generic algorithm: cursor scan: a position-tracking scan cutting the text
    // at word boundaries is the tokenizer itself, with nothing smaller to
    // fold over.
    while (pos < text.size()) {
        std::size_t end = pos;
        if (!is_space(text[pos]))
            // substrate generic algorithm: cursor scan: the scan's inner step, to the end
            // of the word.
            while (end < text.size() && !is_space(text[end]))
                ++end;
        // substrate generic algorithm: cursor scan: the scan's inner step, over the
        // whitespace the word carries.
        while (end < text.size() && is_space(text[end]))
            ++end;
        out.emplace_back(pos, end);
        pos = end;
    }
    return out;
}

std::string_view rstripped(std::string_view text) {
    // substrate generic algorithm: cursor scan: a scan back over trailing whitespace is
    // the trim itself.
    while (!text.empty() && is_space(text.back()))
        text.remove_suffix(1);
    return text;
}

// A prose token is one plain inline: a single word of a TextInline, or an
// inline the diff never splits (a code inline, a cross-reference, a concept
// name). Two words are the same word whatever whitespace follows them, so a
// change of spacing alone is no change; a kept token takes the current
// revision's spacing.
using ProseToken = ir::PlainInline;

bool same_prose(const ProseToken& a, const ProseToken& b) {
    const auto* ta = std::get_if<ir::TextInline>(&a);
    const auto* tb = std::get_if<ir::TextInline>(&b);
    if (ta != nullptr && tb != nullptr)
        return rstripped(ta->text) == rstripped(tb->text);
    // Which of a macro's two forms the draft's source wrote is typesetting, so
    // two tokens that differ only there are the same token, and the kept one
    // is the current revision's.
    return a == b || ir::without_typesetting(a) == ir::without_typesetting(b);
}

// `prose_tokens`' dispatch over the plain inline kinds; the last, a
// changed run in an input that should carry none, flattens to its contents.
struct PlainTokenizer {
    // Each word takes the line-break hints that sit in it, so a kept word
    // keeps them. A text inline that is a hint and no text is no word, and
    // gives no token: marked as a change it would be a mark around nothing.
    std::vector<ProseToken> operator()(const ir::TextInline& v) const {
        return word_bounds(v.text) | std::views::transform([&](const auto& bounds) -> ProseToken {
                   return ir::text_piece(v, bounds.first, bounds.second);
               }) |
               std::ranges::to<std::vector>();
    }
    std::vector<ProseToken> operator()(const ir::CodeInline& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::RefInline& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::ConceptRef& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::PlaceholderInline& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::OldConceptRef& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::TableRef& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::RawInline& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::TermInline& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::PhraseInline& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::ElementNameInline& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::IndexInline& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::RangeInline& v) const { return {v}; }
    std::vector<ProseToken> operator()(const ir::MathInline& v) const { return {v}; }
    // A header is the code it prints as, and the reference after it.
    std::vector<ProseToken> operator()(const ir::HeaderInline& v) const {
        std::vector<ProseToken> tokens = (*this)(ir::CodeInline{ir::header_code(v)});
        if (!v.ref.empty())
            tokens.append_range((*this)(ir::RefInline{v.ref}));
        return tokens;
    }
    std::vector<ProseToken> operator()(const ir::FootnoteInline& v) const { return {v}; }
};

struct Tokenizer : PlainTokenizer {
    using PlainTokenizer::operator();
    std::vector<ProseToken> operator()(const ir::ChangedInline& run) const {
        return run.inlines | std::views::transform([](const ir::PlainInline& piece) {
                   return std::visit(overloaded{PlainTokenizer{}}, piece);
               }) |
               std::views::join | std::ranges::to<std::vector>();
    }
};

std::vector<ProseToken> prose_tokens(const ir::Paragraph& paragraph) {
    return paragraph |
           std::views::transform([](const ir::Inline& piece) { return std::visit(overloaded{Tokenizer{}}, piece); }) |
           std::views::join | std::ranges::to<std::vector>();
}

// Whether a token is an index entry, which is not wording: the comparison
// leaves it out, and a paragraph built from a comparison takes the current
// revision's entries where they stood, unmarked.
bool is_index_token(const ProseToken& token) { return std::holds_alternative<ir::IndexInline>(token); }

// A paragraph's tokens apart from its index entries, each entry beside the
// number of tokens that stand before it.
struct Indexed {
    std::vector<ProseToken>                         words;
    std::vector<std::pair<std::size_t, ProseToken>> entries;
};

Indexed without_index_tokens(const std::vector<ProseToken>& tokens) {
    return std::ranges::fold_left(tokens, Indexed{}, [](Indexed out, const ProseToken& token) {
        if (is_index_token(token))
            out.entries.emplace_back(out.words.size(), token);
        else
            out.words.push_back(token);
        return out;
    });
}

// A token's key for the similarity measure: what it says (`ir::inline_text`),
// with its kind in front so a word and a code inline of the same spelling stay
// distinct. The kind is the token's alternative in its variant, so no two
// kinds can share a prefix (issue #453). A word's trailing space is no part
// of its key, as it is no part of the word (`same_prose`).
std::string token_key(const ProseToken& token) {
    const std::string said = ir::inline_text(token);
    return std::format("{}:{}",
                       token.index(),
                       std::holds_alternative<ir::TextInline>(token) ? rstripped(said) : std::string_view{said});
}

std::vector<std::string> token_keys(const std::vector<ProseToken>& tokens) {
    return tokens | std::views::filter([](const ProseToken& token) { return !is_index_token(token); }) |
           std::views::transform(token_key) | std::ranges::to<std::vector>();
}

bool similar_paragraphs(const ir::Paragraph& a, const ir::Paragraph& b, const Options& options) {
    return similarity(token_keys(prose_tokens(a)), token_keys(prose_tokens(b))) >= options.pairing_threshold;
}

// Appends one plain inline to a run, joining two adjacent text inlines back
// into one: the words were cut apart only for the diff.
void append_plain(std::vector<ir::PlainInline>& run, ir::PlainInline piece) {
    auto* text = std::get_if<ir::TextInline>(&piece);
    auto* last = run.empty() ? nullptr : std::get_if<ir::TextInline>(&run.back());
    if (text != nullptr && last != nullptr)
        ir::append_text(*last, *text);
    else
        run.push_back(std::move(piece));
}

// A plain inline as an inline of a paragraph.
ir::Inline widen(ir::PlainInline piece) {
    return std::visit([](auto&& v) -> ir::Inline { return std::forward<decltype(v)>(v); }, std::move(piece));
}

// Appends one inline of a paragraph, joining two adjacent text inlines.
void append_widened(ir::Paragraph& out, ir::Inline piece) {
    auto* text = std::get_if<ir::TextInline>(&piece);
    auto* last = out.empty() ? nullptr : std::get_if<ir::TextInline>(&out.back());
    if (text != nullptr && last != nullptr)
        ir::append_text(*last, *text);
    else
        out.push_back(std::move(piece));
}

void append_inline(ir::Paragraph& out, ir::PlainInline piece) { append_widened(out, widen(std::move(piece))); }

// The paragraph a token script spells: kept tokens as plain inlines, each
// change run as one marked run -- deletions first, then insertions, which is
// the order `join_islands` leaves a change run in. `b`'s index entries go
// before the token of `b`'s they stood before.
ir::Paragraph
assemble_paragraph(const std::vector<ProseToken>& a, const Indexed& current, const std::vector<Edit>& script) {
    const std::vector<ProseToken>& b = current.words;
    struct State {
        ir::Paragraph                out;
        std::optional<ir::Change>    open;
        std::vector<ir::PlainInline> run;
        std::size_t                  entry = 0; // the next of `current.entries` to place
    };
    const auto flush = [](State& s) {
        if (s.open && !s.run.empty())
            s.out.push_back(ir::ChangedInline{*s.open, std::move(s.run)});
        s.run.clear();
        s.open.reset();
    };
    // The entries that stand before the `upto`th token, each outside any mark.
    const auto place = [&](State& s, std::size_t upto) {
        // substrate generic algorithm: effect walk: each entry due, after the run it would interrupt.
        for (const auto& [before, entry] : current.entries | std::views::drop(s.entry)) {
            if (before > upto)
                break;
            flush(s);
            append_inline(s.out, entry);
            ++s.entry;
        }
    };
    State state = std::ranges::fold_left(script, State{}, [&](State s, const Edit& e) {
        if (e.op != Op::Delete)
            place(s, e.b);
        const ir::Change change = e.op == Op::Keep     ? ir::Change::Same
                                  : e.op == Op::Delete ? ir::Change::Removed
                                                       : ir::Change::Added;
        if (change == ir::Change::Same) {
            flush(s);
            append_inline(s.out, b[e.b]);
            return s;
        }
        if (s.open != change)
            flush(s);
        s.open = change;
        append_plain(s.run, e.op == Op::Delete ? a[e.a] : b[e.b]);
        return s;
    });
    place(state, b.size());
    flush(state);
    return std::move(state.out);
}

// The whitespace at one end of a run's text, cut off it with the hints that
// sit in it; an inline emptied by the cut leaves the run.
ir::TextInline take_leading_space(std::vector<ir::PlainInline>& run) {
    auto* text = run.empty() ? nullptr : std::get_if<ir::TextInline>(&run.front());
    if (text == nullptr)
        return {};
    const std::size_t cut   = std::min(text->text.size(), text->text.find_first_not_of(" \t\n\r"));
    ir::TextInline    space = ir::text_piece(*text, 0, cut);
    *text                   = ir::text_piece(*text, cut, text->text.size());
    if (text->text.empty())
        run.erase(run.begin());
    return space;
}

ir::TextInline take_trailing_space(std::vector<ir::PlainInline>& run) {
    auto* text = run.empty() ? nullptr : std::get_if<ir::TextInline>(&run.back());
    if (text == nullptr)
        return {};
    const std::size_t keep = rstripped(text->text).size();
    if (keep == text->text.size())
        return {};
    ir::TextInline space = ir::text_piece(*text, keep, text->text.size());
    *text                = ir::text_piece(*text, 0, keep);
    if (text->text.empty())
        run.pop_back();
    return space;
}

// A paragraph's changed runs with the whitespace at their ends moved outside
// them: a mark spans the changed words and not the space separating them
// from their neighbours (issue #258). A removed run directly followed by an
// added one is a replacement, and the two marks abut, as
// `[a]{.rm}[b]{.add}` is written: the removal's trailing whitespace is
// dropped, and the addition's separates the pair from what follows.
ir::Paragraph settle_whitespace(ir::Paragraph in) {
    const auto change_of = [](const ir::Inline& piece) {
        const auto* run = std::get_if<ir::ChangedInline>(&piece);
        return run == nullptr ? ir::Change::Same : run->change;
    };
    const auto replaces = [&](const ir::Inline& x, const ir::Inline& y) {
        return change_of(x) == ir::Change::Removed && change_of(y) == ir::Change::Added;
    };
    ir::Paragraph out;
    // substrate generic algorithm: effect walk: an effect per replacement, or per inline
    // that is no part of one.
    for (auto group : in | std::views::chunk_by(replaces)) {
        // substrate generic algorithm: effect walk: an effect per inline of the group.
        for (ir::Inline& piece : group) {
            auto* run = std::get_if<ir::ChangedInline>(&piece);
            if (run == nullptr) {
                append_widened(out, std::move(piece));
                continue;
            }
            const ir::TextInline lead     = take_leading_space(run->inlines);
            const ir::TextInline trail    = take_trailing_space(run->inlines);
            const bool           replaced = &piece != &group.back();
            if (!lead.text.empty())
                append_widened(out, lead);
            if (!run->inlines.empty())
                out.push_back(std::move(*run));
            if (!trail.text.empty() && !replaced)
                append_widened(out, trail);
        }
    }
    return out;
}

ir::Paragraph diff_paragraph(const ir::Paragraph& a, const ir::Paragraph& b, const Options& options) {
    if (a == b)
        return b;
    const Indexed ta = without_index_tokens(prose_tokens(a));
    const Indexed tb = without_index_tokens(prose_tokens(b));
    return settle_whitespace(
        assemble_paragraph(ta.words, tb, join_islands(edit_script(ta.words, tb.words, same_prose), options.island)));
}

// A whole paragraph marked, as one run holding everything it says.
ir::Paragraph marked_paragraph(const ir::Paragraph& paragraph, ir::Change change) {
    // An added paragraph keeps its index entries, ahead of the mark; a removed
    // one's go with it.
    const Indexed                      tokens = without_index_tokens(prose_tokens(paragraph));
    const std::vector<ir::PlainInline> run    = std::ranges::fold_left(
        tokens.words, std::vector<ir::PlainInline>{}, [](std::vector<ir::PlainInline> so_far, const ProseToken& t) {
            append_plain(so_far, t);
            return so_far;
        });
    ir::Paragraph out;
    if (change == ir::Change::Added)
        // substrate generic algorithm: effect walk: each entry of the added paragraph.
        for (const auto& entry : tokens.entries)
            append_inline(out, entry.second);
    if (run.empty())
        return out;
    out.append_range(settle_whitespace({ir::ChangedInline{change, std::move(run)}}));
    return out;
}

// --- code tokens --------------------------------------------------------------

// Two spans that say the same thing: the same range, kind and payload. Which
// form of its macro a span takes (`Span::no_correction`) is typesetting, and
// the diff compares wording.
bool same_span(const ir::Span& a, const ir::Span& b) {
    return a.begin == b.begin && a.end == b.end && a.kind == b.kind && a.payload == b.payload;
}

// The spans that are wording, of the ones given: an index entry is not
// (`ir::is_wording`).
auto wording_spans(const std::vector<ir::Span>& spans) { return spans | std::views::filter(ir::is_wording); }

// One line of a CodeText, its spans' offsets relative to the line.
struct Line {
    std::string           text;
    std::vector<ir::Span> spans;

    friend bool operator==(const Line& a, const Line& b) {
        return a.text == b.text && std::ranges::equal(wording_spans(a.spans), wording_spans(b.spans), same_span);
    }
};

std::vector<Line> lines_of(const ir::CodeText& code) {
    std::vector<Line> out;
    std::size_t       start = 0;
    // substrate generic algorithm: cursor scan: a position-tracking scan cutting the text
    // at line ends and assigning each span to the line holding it.
    while (start <= code.text.size()) {
        const std::size_t end  = code.text.find('\n', start);
        const std::size_t stop = end == std::string::npos ? code.text.size() : end;
        Line              line{code.text.substr(start, stop - start), {}};
        line.spans = code.spans |
                     std::views::filter([&](const ir::Span& s) { return s.begin >= start && s.end <= stop; }) |
                     std::views::transform([&](ir::Span s) {
                         s.begin -= start;
                         s.end -= start;
                         return s;
                     }) |
                     std::ranges::to<std::vector>();
        out.push_back(std::move(line));
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return out;
}

// One token of a code line (code_tokens.hpp): a span, whole, or a lexical
// token -- an identifier or number, or one punctuation character -- with the
// whitespace after it, which is what an edit script over tokens must carry to
// put a line back together.
struct CodeToken {
    std::string             text;
    std::optional<ir::Span> span; // relative to the token, covering [0, text.size()) less trailing space
};

// Two tokens are the same token whatever whitespace follows them, as two
// words are; the kept one takes the current revision's spacing.
bool same_code_token(const CodeToken& a, const CodeToken& b) {
    return code_tokens::same(
        rstripped(a.text), a.span ? &*a.span : nullptr, rstripped(b.text), b.span ? &*b.span : nullptr);
}

std::vector<CodeToken> code_tokens_of(const Line& line) {
    return code_tokens::tokens(line.text, line.spans) | std::views::transform([&](const code_tokens::Token& t) {
               CodeToken out{line.text.substr(t.begin, t.next - t.begin), std::nullopt};
               if (t.span != nullptr) {
                   ir::Span relative = *t.span;
                   relative.begin    = 0;
                   relative.end      = t.end - t.begin;
                   out.span          = relative;
               }
               return out;
           }) |
           std::ranges::to<std::vector>();
}

std::vector<std::string> code_keys(const std::vector<CodeToken>& tokens) {
    return tokens | std::views::transform([](const CodeToken& t) { return std::string(rstripped(t.text)); }) |
           std::ranges::to<std::vector>();
}

// A CodeText under construction: text, spans and change runs with absolute
// offsets, lines joined by '\n' as they come.
//
// A change run covers the changed tokens and not the whitespace around them:
// `@\added{constexpr}@ R`, the way a hand-written diff marks a keyword, and
// not `@\added{constexpr }@R`, whose underline runs on across the space
// (issue #258). Two changed tokens of one kind separated only by the first
// one's spacing are still one run.
struct BuiltCode {
    ir::CodeText code;

    void append(std::string_view text, std::optional<ir::Span> span, ir::Change change) {
        const std::size_t at = code.text.size();
        code.text += text;
        if (span) {
            span->begin += at;
            span->end += at;
            code.spans.push_back(*span);
        }
        const std::size_t marked = rstripped(text).size();
        if (change == ir::Change::Same || marked == 0)
            return;
        if (!code.changes.empty() && code.changes.back().change == change &&
            std::string_view(code.text)
                    .substr(code.changes.back().end, at - code.changes.back().end)
                    .find_first_not_of(" \t") == std::string_view::npos)
            code.changes.back().end = at + marked;
        else
            code.changes.push_back(ir::ChangeRun{at, at + marked, change});
    }
    // A whole line marked: the mark starts after the indentation and stops
    // before any trailing space, so a backend's escape wraps the line's text
    // and not the spaces around it.
    void append_line(const Line& line, ir::Change change) {
        const std::size_t at     = code.text.size();
        const std::size_t indent = std::min(line.text.size(), line.text.find_first_not_of(" \t"));
        const std::size_t stop   = rstripped(line.text).size();
        code.text += line.text;
        code.spans.append_range(line.spans | std::views::transform([at](ir::Span s) {
                                    s.begin += at;
                                    s.end += at;
                                    return s;
                                }));
        if (change != ir::Change::Same && indent < stop)
            code.changes.push_back(ir::ChangeRun{at + indent, at + stop, change});
    }
    void newline() { code.text += '\n'; }
};

// The text a kept token is written with. It takes the current revision's
// spacing, except before a removal that no addition replaces: the removed
// tokens are the baseline's and sit in the baseline's spacing, so the kept
// one before them takes the baseline's too. Otherwise a closing `>` the
// baseline had one more of is placed after the space the current revision
// puts before the next name, `>> @\removed{>}@ f`, where it belongs against
// the brackets it closes, `>>@\removed{>}@ f` (issue #409).
std::string kept_token_text(const CodeToken& a, const CodeToken& b, bool removal_follows) {
    if (!removal_follows)
        return b.text;
    const std::string_view kept = rstripped(b.text);
    return std::string(kept) + std::string(std::string_view(a.text).substr(rstripped(a.text).size()));
}

// A token script, written out. A removal directly followed by an addition is
// a replacement, and its two marks abut, as `[a]{.rm}[b]{.add}` is written:
// the removal's trailing whitespace is dropped, and the addition's separates
// the pair from what follows. `before_current` is called with the position of
// each of the current revision's tokens before it is written.
template <class BeforeCurrent>
void append_script(BuiltCode&                    out,
                   const std::vector<CodeToken>& ta,
                   const std::vector<CodeToken>& tb,
                   const std::vector<Edit>&      script,
                   BeforeCurrent                 before_current) {
    const auto keep = [&](const Edit& e, bool removal_follows) {
        before_current(e.b);
        out.append(kept_token_text(ta[e.a], tb[e.b], removal_follows), tb[e.b].span, ir::Change::Same);
    };
    const auto remove = [&](const Edit& e, bool replaced) {
        out.append(
            replaced ? rstripped(ta[e.a].text) : std::string_view(ta[e.a].text), ta[e.a].span, ir::Change::Removed);
    };
    // substrate generic algorithm: cursor scan: an effect per hunk; what a token's neighbours
    // decide about it is decided by the hunk it ends.
    for (const Hunk& hunk : hunks(script)) {
        const bool replaced     = !hunk.removed.empty() && !hunk.added.empty();
        const bool only_removed = !hunk.removed.empty() && hunk.added.empty();
        // substrate generic algorithm: cursor scan: an effect per kept token.
        for (const Edit& e : hunk.kept)
            keep(e, only_removed && &e == &hunk.kept.back());
        // substrate generic algorithm: cursor scan: an effect per removed token.
        for (const Edit& e : hunk.removed)
            remove(e, replaced && &e == &hunk.removed.back());
        // substrate generic algorithm: cursor scan: an effect per added token.
        for (const Edit& e : hunk.added) {
            before_current(e.b);
            out.append(tb[e.b].text, tb[e.b].span, ir::Change::Added);
        }
    }
}

// Two similar lines, token by token.
void append_merged_line(BuiltCode& out, const Line& a, const Line& b, const Options& options) {
    const std::vector<CodeToken> ta = code_tokens_of(a);
    const std::vector<CodeToken> tb = code_tokens_of(b);
    append_script(out, ta, tb, join_islands(edit_script(ta, tb, same_code_token), options.island), [](std::size_t) {});
}

// Several deleted lines against several inserted ones, as one run of tokens:
// the same code laid out over a different number of lines. The draft writes
// `template<class F> move_only_function(F&& f);` on one line where the header's
// declaration extracts as two, and a line break is not wording. Line breaks and
// indentation are layout that is always kept, from the current revision; the
// tokens are diffed as one sequence, so only what differs is marked.
void append_merged_group(BuiltCode&                      out,
                         const std::vector<Line>&        la,
                         const std::vector<std::size_t>& deleted,
                         const std::vector<Line>&        lb,
                         const std::vector<std::size_t>& inserted,
                         const Options&                  options) {
    const std::vector<CodeToken> ta =
        deleted | std::views::transform([&](std::size_t d) { return code_tokens_of(la[d]); }) | std::views::join |
        std::views::filter([](const CodeToken& t) { return !rstripped(t.text).empty(); }) |
        std::ranges::to<std::vector>();
    std::vector<CodeToken>   tb_all;
    std::vector<std::size_t> real; // where in tb_all each token that is not layout is
    std::vector<CodeToken>   tb;
    std::ranges::for_each(std::views::enumerate(inserted), [&](const auto& entry) {
        const auto& [n, j] = entry;
        if (n > 0)
            tb_all.push_back(CodeToken{"\n", std::nullopt});
        std::ranges::for_each(code_tokens_of(lb[j]), [&](const CodeToken& t) {
            if (!rstripped(t.text).empty()) {
                real.push_back(tb_all.size());
                tb.push_back(t);
            }
            tb_all.push_back(t);
        });
    });

    const std::vector<Edit> script       = join_islands(edit_script(ta, tb, same_code_token), options.island);
    std::size_t             cursor       = 0;
    const auto              flush_layout = [&](std::size_t upto) {
        // substrate generic algorithm: effect walk: emits the layout tokens before a kept or added one.
        while (cursor < upto)
            out.append(tb_all[cursor++].text, std::nullopt, ir::Change::Same);
    };
    append_script(out, ta, tb, script, [&](std::size_t b) {
        flush_layout(real[b]);
        cursor = real[b] + 1;
    });
    flush_layout(tb_all.size());
}

ir::CodeText diff_code(const ir::CodeText& a, const ir::CodeText& b, const Options& options) {
    // The same wording is the current revision's code as it stands, with its
    // typesetting. Code that did change is rebuilt below from tokens, and a
    // token carries no line-break hint: the rebuilt code has none, which costs
    // a listing nothing, since the draft's listings have them only inside a
    // name and break their lines in their own text.
    if (a == b || ir::without_typesetting(a) == ir::without_typesetting(b))
        return b;
    const std::vector<Line> la     = lines_of(a);
    const std::vector<Line> lb     = lines_of(b);
    const std::vector<Edit> script = join_islands(edit_script(la, lb), 0);

    BuiltCode  out;
    bool       first      = true;
    const auto line_break = [&] {
        if (!first)
            out.newline();
        first = false;
    };
    // Each change run of the script: its deleted lines paired in order with
    // its inserted ones while they are similar enough to diff token by token;
    // the rest whole, removed lines first.
    const auto emit_change_run = [&](std::span<const Edit> run) {
        const std::vector<std::size_t> deleted = run |
                                                 std::views::filter([](const Edit& e) { return e.op == Op::Delete; }) |
                                                 std::views::transform(&Edit::a) | std::ranges::to<std::vector>();
        const std::vector<std::size_t> inserted =
            run | std::views::filter([](const Edit& e) { return e.op == Op::Insert; }) |
            std::views::transform(&Edit::b) | std::ranges::to<std::vector>();
        // The same code over a different number of lines: diffed as one run of
        // tokens when it reads as nearly the same, so a line break is not a change.
        if (!deleted.empty() && !inserted.empty() && deleted.size() != inserted.size()) {
            const auto keys = [&](const std::vector<Line>& lines, const std::vector<std::size_t>& which) {
                return which |
                       std::views::transform([&](std::size_t n) { return code_keys(code_tokens_of(lines[n])); }) |
                       std::views::join | std::views::filter([](const std::string& k) { return !k.empty(); }) |
                       std::ranges::to<std::vector>();
            };
            if (similarity(keys(la, deleted), keys(lb, inserted)) >= std::max(options.pairing_threshold, 0.8)) {
                line_break();
                append_merged_group(out, la, deleted, lb, inserted, options);
                return;
            }
        }
        // Each deleted line against the inserted line in its place: one line
        // changed when the two read alike, and otherwise a line removed, whose
        // replacement is added after the run. What is left over on either side
        // is removed or added.
        const auto removed = [&](std::size_t d) {
            line_break();
            out.append_line(la[d], ir::Change::Removed);
        };
        std::vector<std::size_t> added_tail;
        // substrate generic algorithm: effect walk: writes each pair in step, as one line or as a removal.
        std::ranges::for_each(std::views::zip(deleted, inserted), [&](const auto& pair) {
            const auto [d, i] = pair;
            if (similarity(code_keys(code_tokens_of(la[d])), code_keys(code_tokens_of(lb[i]))) <
                options.pairing_threshold) {
                removed(d);
                added_tail.push_back(i);
                return;
            }
            line_break();
            append_merged_line(out, la[d], lb[i], options);
        });
        const std::size_t in_step = std::min(deleted.size(), inserted.size());
        // substrate generic algorithm: effect walk: writes each deleted line past the pairs as removed.
        std::ranges::for_each(deleted | std::views::drop(in_step), removed);
        added_tail.append_range(inserted | std::views::drop(in_step));
        // substrate generic algorithm: effect walk: writes each added line to the code being built.
        std::ranges::for_each(added_tail, [&](std::size_t j) {
            line_break();
            out.append_line(lb[j], ir::Change::Added);
        });
    };
    std::ranges::for_each(script | std::views::chunk_by([](const Edit& x, const Edit& y) {
                              return (x.op == Op::Keep) == (y.op == Op::Keep);
                          }),
                          [&](auto&& chunk) {
                              const std::span<const Edit> run(chunk.begin(), chunk.end());
                              if (run.front().op == Op::Keep) {
                                  std::ranges::for_each(run, [&](const Edit& e) {
                                      line_break();
                                      out.append_line(lb[e.b], ir::Change::Same);
                                  });
                              } else {
                                  emit_change_run(run);
                              }
                          });
    std::ranges::sort(out.code.spans, {}, &ir::Span::begin);
    return std::move(out.code);
}

// A whole CodeText marked, one run per line so no run crosses a line end.
ir::CodeText marked_code(const ir::CodeText& code, ir::Change change) {
    BuiltCode out;
    bool      first = true;
    // substrate generic algorithm: effect walk: writes each line to the code being built, a newline between.
    std::ranges::for_each(lines_of(code), [&](const Line& line) {
        if (!first)
            out.newline();
        first = false;
        out.append_line(line, change);
    });
    return std::move(out.code);
}

// Signatures: an overload set's blocks, paired exactly first and then by
// similarity, the rest whole.
std::vector<ir::CodeText>
diff_code_list(const std::vector<ir::CodeText>& a, const std::vector<ir::CodeText>& b, const Options& options) {
    if (a == b)
        return b;
    const auto similar = [&](const ir::CodeText& x, const ir::CodeText& y) {
        return x == y || similarity(code_keys(code_tokens_of(Line{x.text, x.spans})),
                                    code_keys(code_tokens_of(Line{y.text, y.spans}))) >= options.pairing_threshold;
    };
    const std::vector<Edit> script = edit_script(a, b, similar);
    return script | std::views::transform([&](const Edit& e) {
               if (e.op == Op::Keep)
                   return diff_code(a[e.a], b[e.b], options);
               if (e.op == Op::Delete)
                   return marked_code(a[e.a], ir::Change::Removed);
               return marked_code(b[e.b], ir::Change::Added);
           }) |
           std::ranges::to<std::vector>();
}

// --- bodies ----------------------------------------------------------------------

template <class Block>
std::vector<Block> diff_blocks(const std::vector<Block>& a, const std::vector<Block>& b, const Options& options);

template <class Block>
Block with_block_change(Block block, ir::Change change);

// A list's items pair as paragraphs do, by their own paragraph (issue #367):
// a paired item diffs its paragraph word by word and its blocks as a body
// does, and an unpaired one is marked whole, its blocks with it.
std::vector<ir::ListItem>
diff_list_items(const std::vector<ir::ListItem>& a, const std::vector<ir::ListItem>& b, const Options& options) {
    if (a == b)
        return b;
    const auto marked = [](const ir::ListItem& item, ir::Change change) {
        return ir::ListItem{marked_paragraph(item.text, change),
                            item.blocks | std::views::transform([&](const ir::BodyBlock& block) {
                                return with_block_change(block, change);
                            }) | std::ranges::to<std::vector>()};
    };
    const auto script = edit_script(a, b, [&](const ir::ListItem& x, const ir::ListItem& y) {
        return similar_paragraphs(x.text, y.text, options);
    });
    return script | std::views::transform([&](const Edit& e) {
               if (e.op == Op::Keep)
                   return ir::ListItem{diff_paragraph(a[e.a].text, b[e.b].text, options),
                                       diff_blocks(a[e.a].blocks, b[e.b].blocks, options)};
               if (e.op == Op::Delete)
                   return marked(a[e.a], ir::Change::Removed);
               return marked(b[e.b], ir::Change::Added);
           }) |
           std::ranges::to<std::vector>();
}

// Whether two blocks of one kind are the same block edited. A visitor over
// the first with the second in hand; a class template so that the five-kind
// informative variant instantiates only the cases it has.
template <class Block>
struct Pairable {
    const Block&   other;
    const Options& options;

    bool operator()(const ir::BodyParagraph& x) const {
        return similar_paragraphs(x.text, std::get<ir::BodyParagraph>(other).text, options);
    }
    bool operator()(const ir::Itemize&) const { return true; }
    bool operator()(const ir::Table2D& x) const { return x.stable_name == std::get<ir::Table2D>(other).stable_name; }
    bool operator()(const ir::Table1D& x) const { return x.stable_name == std::get<ir::Table1D>(other).stable_name; }
    bool operator()(const ir::EquivalentTo&) const { return true; }
    bool operator()(const ir::AuthoredCode&) const { return true; }
    bool operator()(const ir::Note&) const { return true; }
    bool operator()(const ir::Example&) const { return true; }
    // A formula is one piece: another is the same formula or a different one.
    bool operator()(const ir::Formula& x) const {
        const auto& y = std::get<ir::Formula>(other);
        return x.label == y.label && x.tex == y.tex;
    }
    bool operator()(const ir::EnvironmentBlock& x) const {
        const auto& y = std::get<ir::EnvironmentBlock>(other);
        return x.environment == y.environment && x.text == y.text;
    }
    // Cell by cell, so the two need the same rows and columns; a table that
    // gained or lost any is removed and added.
    bool operator()(const ir::Table& x) const {
        const auto& y       = std::get<ir::Table>(other);
        const auto  columns = [](const std::vector<ir::TableRow>& rows) {
            return rows | std::views::transform([](const ir::TableRow& row) { return row.cells.size(); });
        };
        return x.environment == y.environment && x.stable_name == y.stable_name &&
               std::ranges::equal(columns(x.header), columns(y.header)) &&
               std::ranges::equal(columns(x.rows), columns(y.rows));
    }
};

template <class Block>
bool pairable(const Block& x, const Block& y, const Options& options) {
    return x.index() == y.index() && std::visit(overloaded{Pairable<Block>{y, options}}, x);
}

// Two paired blocks, diffed inside. The result is the current block's shape
// with the baseline's text folded in as marks; its own mark stays `Same`.
template <class Block>
struct BlockDiffer {
    const Block&   other;
    const Options& options;

    Block operator()(const ir::BodyParagraph& x) const {
        const auto& y = std::get<ir::BodyParagraph>(other);
        return ir::BodyParagraph{diff_paragraph(x.text, y.text, options), y.continuation};
    }
    Block operator()(const ir::Itemize& x) const {
        const auto& y = std::get<ir::Itemize>(other);
        return ir::Itemize{diff_list_items(x.items, y.items, options), ir::Change::Same, y.opens_paragraph};
    }
    Block operator()(const ir::Table2D& x) const {
        const auto& y     = std::get<ir::Table2D>(other);
        ir::Table2D out   = y;
        out.caption       = diff_paragraph(x.caption, y.caption, options);
        out.column1       = diff_paragraph(x.column1, y.column1, options);
        out.column2       = diff_paragraph(x.column2, y.column2, options);
        const auto script = edit_script(x.rows, y.rows, [&](const ir::Table2DRow& r, const ir::Table2DRow& s) {
            return similar_paragraphs(r.header, s.header, options);
        });
        out.rows          = script | std::views::transform([&](const Edit& e) {
                       if (e.op == Op::Keep)
                           return ir::Table2DRow{diff_paragraph(x.rows[e.a].header, y.rows[e.b].header, options),
                                                 diff_paragraph(x.rows[e.a].cell1, y.rows[e.b].cell1, options),
                                                 diff_paragraph(x.rows[e.a].cell2, y.rows[e.b].cell2, options)};
                       const ir::Change change = e.op == Op::Delete ? ir::Change::Removed : ir::Change::Added;
                       const auto&      row    = e.op == Op::Delete ? x.rows[e.a] : y.rows[e.b];
                       return ir::Table2DRow{marked_paragraph(row.header, change),
                                             marked_paragraph(row.cell1, change),
                                             marked_paragraph(row.cell2, change)};
                            }) |
                            std::ranges::to<std::vector>();
        out.change        = ir::Change::Same;
        return out;
    }
    Block operator()(const ir::Table1D& x) const {
        const auto& y     = std::get<ir::Table1D>(other);
        ir::Table1D out   = y;
        out.caption       = diff_paragraph(x.caption, y.caption, options);
        out.column1       = diff_paragraph(x.column1, y.column1, options);
        out.column2       = diff_paragraph(x.column2, y.column2, options);
        const auto script = edit_script(x.rows, y.rows, [&](const ir::Table1DRow& r, const ir::Table1DRow& s) {
            return similar_paragraphs(r.cell1, s.cell1, options);
        });
        out.rows          = script | std::views::transform([&](const Edit& e) {
                       if (e.op == Op::Keep)
                           return ir::Table1DRow{diff_paragraph(x.rows[e.a].cell1, y.rows[e.b].cell1, options),
                                                 diff_paragraph(x.rows[e.a].cell2, y.rows[e.b].cell2, options)};
                       const ir::Change change = e.op == Op::Delete ? ir::Change::Removed : ir::Change::Added;
                       const auto&      row    = e.op == Op::Delete ? x.rows[e.a] : y.rows[e.b];
                       return ir::Table1DRow{marked_paragraph(row.cell1, change), marked_paragraph(row.cell2, change)};
                            }) |
                            std::ranges::to<std::vector>();
        out.change        = ir::Change::Same;
        return out;
    }
    Block operator()(const ir::EquivalentTo& x) const {
        return ir::EquivalentTo{diff_code(x.code, std::get<ir::EquivalentTo>(other).code, options)};
    }
    Block operator()(const ir::AuthoredCode& x) const {
        const auto& y = std::get<ir::AuthoredCode>(other);
        return ir::AuthoredCode{diff_code(x.code, y.code, options), ir::Change::Same, y.opens_paragraph};
    }
    Block operator()(const ir::Note& x) const {
        const auto& y = std::get<ir::Note>(other);
        return ir::Note{diff_blocks(x.body, y.body, options), ir::Change::Same, y.opens_paragraph};
    }
    Block operator()(const ir::Example& x) const {
        const auto& y = std::get<ir::Example>(other);
        return ir::Example{diff_blocks(x.body, y.body, options), ir::Change::Same, y.opens_paragraph};
    }
    // Paired only with the same one (`Pairable`), whole: the current block.
    Block operator()(const ir::Formula&) const {
        ir::Formula out = std::get<ir::Formula>(other);
        out.change      = ir::Change::Same;
        return out;
    }
    Block operator()(const ir::EnvironmentBlock&) const {
        ir::EnvironmentBlock out = std::get<ir::EnvironmentBlock>(other);
        out.change               = ir::Change::Same;
        return out;
    }
    Block operator()(const ir::Table& x) const {
        const auto& y    = std::get<ir::Table>(other);
        const auto  rows = [this](const std::vector<ir::TableRow>& before, const std::vector<ir::TableRow>& after) {
            return std::views::zip_transform(
                       [this](const ir::TableRow& r, const ir::TableRow& s) {
                           return ir::TableRow{std::views::zip_transform(
                                                   [this](const ir::TableCell& c, const ir::TableCell& d) {
                                                       return ir::TableCell{diff_paragraph(c.text, d.text, options),
                                                                            diff_blocks(c.blocks, d.blocks, options)};
                                                   },
                                                   r.cells,
                                                   s.cells) |
                                                   std::ranges::to<std::vector>(),
                                               s.rule};
                       },
                       before,
                       after) |
                   std::ranges::to<std::vector>();
        };
        ir::Table out = y;
        out.caption   = diff_paragraph(x.caption, y.caption, options);
        out.header    = rows(x.header, y.header);
        out.rows      = rows(x.rows, y.rows);
        out.change    = ir::Change::Same;
        return out;
    }
};

// A block with its mark replaced, whichever kind it is.
template <class Block>
struct WithBlockChange {
    ir::Change change;

    template <class T>
    Block operator()(T block) const {
        block.change = change;
        return block;
    }
};

template <class Block>
Block with_block_change(Block block, ir::Change change) {
    return std::visit(WithBlockChange<Block>{change}, std::move(block));
}

template <class Block>
std::vector<Block> diff_blocks(const std::vector<Block>& a, const std::vector<Block>& b, const Options& options) {
    if (a == b)
        return b;
    // A lone block replaced by a lone block of its kind is that block edited,
    // however thorough the edit: the alternative strands an element's label
    // on a struck paragraph and leaves the new one unlabelled.
    // Not so a block that is not edited in part: a table whose rows or columns
    // are not the other's, which has no cells to pair, and a formula, a
    // grammar or a program's output that differs.
    const auto whole = [](const Block& block) {
        return std::holds_alternative<ir::Table>(block) || std::holds_alternative<ir::Formula>(block) ||
               std::holds_alternative<ir::EnvironmentBlock>(block);
    };
    const bool lone_pair = a.size() == 1 && b.size() == 1 && a.front().index() == b.front().index() &&
                           (!whole(a.front()) || pairable(a.front(), b.front(), options));
    // In a description, a block that opens a numbered paragraph in one
    // revision and belongs to the paragraph before it in the other is not the
    // same block (issue #365): pairing it would mark nothing while every
    // paragraph number after it moved. Unpaired, it shows as removed and
    // added, which a reader sees as a change. The first block of a body opens
    // a paragraph whatever its flag says. Inside a note or an example there
    // are no numbered paragraphs, so the question does not arise.
    const auto opens = [](const std::vector<Block>& body, std::size_t index) {
        if constexpr (std::same_as<Block, ir::BodyBlock>)
            return index == 0 || ir::opens_paragraph(body[index]);
        else
            return false;
    };
    const std::vector<Edit> script =
        edit_script(std::views::iota(std::size_t{0}, a.size()),
                    std::views::iota(std::size_t{0}, b.size()),
                    [&](std::size_t i, std::size_t j) {
                        return lone_pair || (opens(a, i) == opens(b, j) && pairable(a[i], b[j], options));
                    });
    return script | std::views::transform([&](const Edit& e) {
               if (e.op == Op::Keep)
                   return std::visit(overloaded{BlockDiffer<Block>{b[e.b], options}}, a[e.a]);
               if (e.op == Op::Delete)
                   return with_block_change(a[e.a], ir::Change::Removed);
               return with_block_change(b[e.b], ir::Change::Added);
           }) |
           std::ranges::to<std::vector>();
}

// --- elements and items --------------------------------------------------------

std::vector<ir::DescriptionElement> diff_elements(const std::vector<ir::DescriptionElement>& a,
                                                  const std::vector<ir::DescriptionElement>& b,
                                                  const Options&                             options) {
    if (a == b)
        return b;
    // The k-th element of a kind pairs with the k-th: `canonicalize` is a
    // stable sort, so the order within a kind is the authored one.
    const std::vector<Edit> script = edit_script(
        a, b, [](const ir::DescriptionElement& x, const ir::DescriptionElement& y) { return x.kind == y.kind; });
    return script | std::views::transform([&](const Edit& e) {
               if (e.op == Op::Keep) {
                   ir::DescriptionElement out = b[e.b];
                   out.body                   = diff_blocks(a[e.a].body, b[e.b].body, options);
                   out.change                 = ir::Change::Same;
                   return out;
               }
               ir::DescriptionElement out = e.op == Op::Delete ? a[e.a] : b[e.b];
               out.change                 = e.op == Op::Delete ? ir::Change::Removed : ir::Change::Added;
               return out;
           }) |
           std::ranges::to<std::vector>();
}

ir::SpecItem diff_item(const ir::SpecItem& a, const ir::SpecItem& b, const Options& options) {
    ir::SpecItem out    = b;
    out.change          = ir::Change::Same;
    out.decl.signatures = diff_code_list(a.decl.signatures, b.decl.signatures, options);
    out.descr.leading   = diff_blocks(a.descr.leading, b.descr.leading, options);
    out.descr.elements  = diff_elements(a.descr.elements, b.descr.elements, options);
    return out;
}

// --- nodes -------------------------------------------------------------------------

std::vector<ir::Node>
diff_nodes(const std::vector<ir::Node>& a, const std::vector<ir::Node>& b, const Options& options);

// Two nodes of one kind paired, diffed inside.
struct NodeDiffer {
    const ir::Node& other;
    const Options&  options;

    ir::Node operator()(const ir::Section& x) const {
        const auto& y = std::get<ir::Section>(other);
        return ir::Section{y.stable_name, y.title, diff_nodes(x.children, y.children, options), ir::Change::Same};
    }
    ir::Node operator()(const ir::Synopsis& x) const {
        const auto&  y   = std::get<ir::Synopsis>(other);
        ir::Synopsis out = y;
        out.code         = diff_code(x.code, y.code, options);
        out.change       = ir::Change::Same;
        return out;
    }
    ir::Node operator()(const ir::SpecItem& x) const { return diff_item(x, std::get<ir::SpecItem>(other), options); }
    ir::Node operator()(const ir::FreeParagraph& x) const {
        return ir::FreeParagraph{diff_paragraph(x.text, std::get<ir::FreeParagraph>(other).text, options),
                                 ir::Change::Same};
    }
};

// What identifies a node among its siblings: an exact key (a section's
// stable name, a synopsis's class, an item's entities and signatures) and,
// for an item, the looser key of its entities alone, so an overload set
// whose signature changed is the same item with a code change.
struct NodeKey {
    std::string exact;
    std::string loose;
    bool        paragraph = false;
};

// A node's keys: `exact` pairs it outright; `loose`, an item's names, pairs
// it among the items that declare the same ones, and is empty for an item
// that names nothing.
struct NodeKeyOf {
    NodeKey operator()(const ir::Section& s) const { return {"S:" + s.stable_name, {}, false}; }
    // The class a synopsis is of: its name, or, for a typed synopsis that has
    // none, the class its code declares.
    NodeKey operator()(const ir::Synopsis& s) const {
        return {"Y:" + (s.name.empty()
                            ? draft_import::declared_class_name(draft_import::read_typed_listing(s.code).text)
                            : s.name),
                {},
                false};
    }
    NodeKey operator()(const ir::SpecItem& s) const {
        // A description with no declaration has no name to pair by: a header
        // cannot say what the draft indexes it as, so those of a section pair
        // by their order, the first with the first.
        if (s.bare_itemdescr)
            return {"D:", {}, false};
        const std::vector<std::string> entities = pairing::entity_names(s);
        const std::string              names = entities | std::views::join_with(',') | std::ranges::to<std::string>();
        const std::string              sigs  = s.decl.signatures | std::views::transform(&ir::CodeText::text) |
                                               std::views::join_with('|') | std::ranges::to<std::string>();
        // Running prose and a bare `itemdescr` are two kinds of description.
        return {std::format("I:E:{}|{}", names, sigs), entities.empty() ? std::string{} : "E:" + names, false};
    }
    NodeKey operator()(const ir::FreeParagraph&) const { return {{}, {}, true}; }
};

// How alike two items' declarations read: the best match over their
// signatures, so an overload set pairs with the one that reads most like it. A
// signature typed in a header keeps its escapes as written, and the draft's
// have them as spans, so each is read the way the importer reads a listing.
// A description with no declaration -- a class's own wording, or a section's
// detached prose -- pairs only with another.
std::optional<double> items_alike(const ir::SpecItem& x, const ir::SpecItem& y) {
    // A description in an `itemdescr` of its own is not running prose.
    if (x.bare_itemdescr != y.bare_itemdescr)
        return std::nullopt;
    if (x.decl.signatures.empty() || y.decl.signatures.empty())
        return x.decl.signatures.empty() && y.decl.signatures.empty() ? std::optional(1.0) : std::nullopt;
    return pairing::signatures_alike(x, y);
}

std::vector<ir::Node>
diff_nodes(const std::vector<ir::Node>& a, const std::vector<ir::Node>& b, const Options& options) {
    if (a == b)
        return b;
    const std::vector<std::optional<std::size_t>> pairs = pair_nodes(a, b, options);
    const auto              ia     = std::views::iota(std::size_t{0}, a.size()) | std::ranges::to<std::vector>();
    const auto              ib     = std::views::iota(std::size_t{0}, b.size()) | std::ranges::to<std::vector>();
    const std::vector<Edit> script = edit_script(ia, ib, [&](std::size_t i, std::size_t j) { return pairs[j] == i; });
    return script | std::views::transform([&](const Edit& e) {
               if (e.op == Op::Keep)
                   return std::visit(overloaded{NodeDiffer{b[e.b], options}}, a[e.a]);
               if (e.op == Op::Delete)
                   return ir::with_change(a[e.a], ir::Change::Removed);
               return ir::with_change(b[e.b], ir::Change::Added);
           }) |
           std::ranges::to<std::vector>();
}

// --- has a change anywhere -------------------------------------------------------

bool paragraph_changed(const ir::Paragraph& p) {
    return std::ranges::any_of(p, [](const ir::Inline& i) { return std::holds_alternative<ir::ChangedInline>(i); });
}
bool code_changed(const ir::CodeText& c) { return !c.changes.empty(); }

template <class Block>
bool blocks_changed(const std::vector<Block>& body);

struct BlockChanged {
    bool operator()(const ir::BodyParagraph& b) const {
        return b.change != ir::Change::Same || paragraph_changed(b.text);
    }
    bool operator()(const ir::Itemize& b) const {
        return b.change != ir::Change::Same || std::ranges::any_of(b.items, [](const ir::ListItem& item) {
                   return paragraph_changed(item.text) || blocks_changed(item.blocks);
               });
    }
    bool operator()(const ir::Table2D& b) const {
        return b.change != ir::Change::Same || paragraph_changed(b.caption) || paragraph_changed(b.column1) ||
               paragraph_changed(b.column2) || std::ranges::any_of(b.rows, [](const ir::Table2DRow& r) {
                   return paragraph_changed(r.header) || paragraph_changed(r.cell1) || paragraph_changed(r.cell2);
               });
    }
    bool operator()(const ir::Table1D& b) const {
        return b.change != ir::Change::Same || paragraph_changed(b.caption) || paragraph_changed(b.column1) ||
               paragraph_changed(b.column2) || std::ranges::any_of(b.rows, [](const ir::Table1DRow& r) {
                   return paragraph_changed(r.cell1) || paragraph_changed(r.cell2);
               });
    }
    bool operator()(const ir::EquivalentTo& b) const { return b.change != ir::Change::Same || code_changed(b.code); }
    bool operator()(const ir::AuthoredCode& b) const { return b.change != ir::Change::Same || code_changed(b.code); }
    bool operator()(const ir::Note& b) const { return b.change != ir::Change::Same || blocks_changed(b.body); }
    bool operator()(const ir::Example& b) const { return b.change != ir::Change::Same || blocks_changed(b.body); }
    bool operator()(const ir::Formula& b) const { return b.change != ir::Change::Same; }
    bool operator()(const ir::EnvironmentBlock& b) const { return b.change != ir::Change::Same; }
    bool operator()(const ir::Table& b) const {
        const auto row_changed = [](const ir::TableRow& row) {
            return std::ranges::any_of(row.cells, [](const ir::TableCell& cell) {
                return paragraph_changed(cell.text) || blocks_changed(cell.blocks);
            });
        };
        return b.change != ir::Change::Same || paragraph_changed(b.caption) ||
               std::ranges::any_of(b.header, row_changed) || std::ranges::any_of(b.rows, row_changed);
    }
};

template <class Block>
bool blocks_changed(const std::vector<Block>& body) {
    return std::ranges::any_of(body, [](const Block& b) { return std::visit(overloaded{BlockChanged{}}, b); });
}

bool description_changed(const ir::ItemDescr& descr) {
    return blocks_changed(descr.leading) || std::ranges::any_of(descr.elements, [](const ir::DescriptionElement& e) {
               return e.change != ir::Change::Same || blocks_changed(e.body);
           });
}

bool node_changed(const ir::Node& node);

struct NodeChanged {
    bool operator()(const ir::Section& s) const {
        return s.change != ir::Change::Same || std::ranges::any_of(s.children, node_changed);
    }
    bool operator()(const ir::Synopsis& s) const { return s.change != ir::Change::Same || code_changed(s.code); }
    bool operator()(const ir::SpecItem& s) const {
        return s.change != ir::Change::Same || std::ranges::any_of(s.decl.signatures, code_changed) ||
               description_changed(s.descr);
    }
    bool operator()(const ir::FreeParagraph& s) const {
        return s.change != ir::Change::Same || paragraph_changed(s.text);
    }
};

bool node_changed(const ir::Node& node) { return std::visit(overloaded{NodeChanged{}}, node); }

// --- context -----------------------------------------------------------------------

bool is_elision(const ir::Node& node) {
    const auto* paragraph = std::get_if<ir::FreeParagraph>(&node);
    return paragraph != nullptr && paragraph->change == ir::Change::Elided;
}

// Whether the last thing a node renders is an elision: the node itself, or
// the last descendant of a section, which renders after its heading and
// everything else in it.
bool ends_elided(const ir::Node& node) {
    if (const auto* section = std::get_if<ir::Section>(&node))
        return !section->children.empty() && ends_elided(section->children.back());
    return is_elision(node);
}

// A child that `elide_unchanged` keeps as a heading rather than folding it
// into a run of elided wording: an unchanged subsection.
bool keeps_heading(const ir::Node& node) { return std::holds_alternative<ir::Section>(node) && !node_changed(node); }

// Inside a changed section, each maximal run of unchanged children other
// than subsections collapses to one elided paragraph, and every child
// section, changed or not, is treated the same way inside. An unchanged
// subsection therefore keeps its heading, at any depth, over an ellipsis for
// its own wording (issue #263): a `\ref` to it from retained wording still
// resolves, the reader sees which subclause was left out, and the subclause
// counters step as they do in the draft. An elision that would render
// directly after another -- an unchanged run of a section's own paragraphs
// following a child section whose last children were elided -- is dropped:
// two ellipses in a row say no more than one (issue #259); between two
// subsections a heading always separates them.
ir::Node elide_unchanged(ir::Node node, Context context) {
    // Whole added/removed nodes carry their mark at the parent: their
    // descendants are intentionally unmarked and must remain complete.
    if (context == Context::Decls && ir::change_of(node) != ir::Change::Same)
        return node;
    if (auto* item = std::get_if<ir::SpecItem>(&node); context == Context::Decls && item != nullptr &&
                                                       ir::has_description(item->descr) &&
                                                       !description_changed(item->descr)) {
        item->descr = {.elements = {}, .leading = {ir::BodyParagraph{{}, false, ir::Change::Elided}}};
    }
    auto* section = std::get_if<ir::Section>(&node);
    if (section == nullptr)
        return node;
    section->children = std::ranges::fold_left(
        std::move(section->children) | std::views::as_rvalue |
            std::views::chunk_by([](const ir::Node& x, const ir::Node& y) {
                return !keeps_heading(x) && !keeps_heading(y) && node_changed(x) == node_changed(y);
            }) |
            std::views::transform([context](auto&& chunk) -> std::vector<ir::Node> {
                if (keeps_heading(*chunk.begin()))
                    return {elide_unchanged(std::move(*chunk.begin()), context)};
                if (!node_changed(*chunk.begin()))
                    return {ir::FreeParagraph{{}, ir::Change::Elided}};
                return chunk | std::views::transform([context](ir::Node child) {
                           return elide_unchanged(std::move(child), context);
                       }) |
                       std::ranges::to<std::vector>();
            }) |
            std::views::join,
        std::vector<ir::Node>{},
        [](std::vector<ir::Node> out, ir::Node child) {
            if (!(is_elision(child) && !out.empty() && ends_elided(out.back())))
                out.push_back(std::move(child));
            return out;
        });
    return node;
}

std::vector<ir::Node> apply_context(std::vector<ir::Node> nodes, Context context) {
    const auto elide = [&] {
        return std::move(nodes) | std::views::as_rvalue | std::views::filter(node_changed) |
               std::views::transform([context](ir::Node node) { return elide_unchanged(std::move(node), context); }) |
               std::ranges::to<std::vector>();
    };
    return foundation::match(context,
                             foundation::when<Context::All>([&] { return std::move(nodes); }),
                             foundation::when<Context::Changed>([&] {
                                 return std::move(nodes) | std::views::as_rvalue | std::views::filter(node_changed) |
                                        std::ranges::to<std::vector>();
                             }),
                             foundation::when<Context::Items>(elide),
                             foundation::when<Context::Decls>(elide));
}

} // namespace

double declaration_similarity(const ir::CodeText& x, const ir::CodeText& y) {
    return similarity(code_keys(code_tokens_of(Line{x.text, x.spans})),
                      code_keys(code_tokens_of(Line{y.text, y.spans})));
}

std::vector<std::optional<std::size_t>> pair_nodes(const std::vector<ir::Node>& baseline,
                                                   const std::vector<ir::Node>& current,
                                                   const Options&               options,
                                                   std::vector<bool>            takes_part,
                                                   std::vector<bool>            taken) {
    const auto                 key_of = [](const ir::Node& n) { return std::visit(overloaded{NodeKeyOf{}}, n); };
    const std::vector<NodeKey> ka     = baseline | std::views::transform(key_of) | std::ranges::to<std::vector>();
    const std::vector<NodeKey> kb     = current | std::views::transform(key_of) | std::ranges::to<std::vector>();
    if (takes_part.empty())
        takes_part.assign(current.size(), true);
    if (taken.empty())
        taken.assign(baseline.size(), false);
    std::vector<std::optional<std::size_t>> pairs(current.size());

    // One stage: the pairs `score` allows among the nodes still unpaired, best first.
    const auto stage = [&](auto score) {
        const std::vector<std::size_t> open_a = std::views::iota(std::size_t{0}, baseline.size()) |
                                                std::views::filter([&](std::size_t i) { return !taken[i]; }) |
                                                std::ranges::to<std::vector>();
        const std::vector<std::size_t> open_b =
            std::views::iota(std::size_t{0}, current.size()) |
            std::views::filter([&](std::size_t j) { return takes_part[j] && !pairs[j]; }) |
            std::ranges::to<std::vector>();
        const Matching matching = best_first_matching(open_a, open_b, score);
        // substrate generic algorithm: scatter: records each pair in both claim tables.
        std::ranges::for_each(matching.pairs, [&](const std::pair<std::size_t, std::size_t>& pair) {
            taken[open_a[pair.first]]  = true;
            pairs[open_b[pair.second]] = open_a[pair.first];
        });
    };
    const auto items = [&](std::size_t i, std::size_t j) {
        return std::pair{std::get_if<ir::SpecItem>(&baseline[i]), std::get_if<ir::SpecItem>(&current[j])};
    };
    stage([&](std::size_t i, std::size_t j) {
        return !ka[i].exact.empty() && ka[i].exact == kb[j].exact ? std::optional(1.0) : std::nullopt;
    });
    stage([&](std::size_t i, std::size_t j) -> std::optional<double> {
        const auto [x, y] = items(i, j);
        if (x == nullptr || y == nullptr || ka[i].loose != kb[j].loose ||
            (ka[i].loose.empty() && !(x->decl.signatures.empty() && y->decl.signatures.empty())))
            return std::nullopt;
        return items_alike(*x, *y);
    });
    stage([&](std::size_t i, std::size_t j) -> std::optional<double> {
        const auto [x, y] = items(i, j);
        if (x == nullptr || y == nullptr || x->decl.signatures.empty() || y->decl.signatures.empty() ||
            (!ka[i].loose.empty() && !kb[j].loose.empty()))
            return std::nullopt;
        return items_alike(*x, *y).and_then(
            [&](double score) { return score >= options.pairing_threshold ? std::optional(score) : std::nullopt; });
    });
    stage([&](std::size_t i, std::size_t j) {
        return ka[i].paragraph && kb[j].paragraph &&
                       similar_paragraphs(std::get<ir::FreeParagraph>(baseline[i]).text,
                                          std::get<ir::FreeParagraph>(current[j]).text,
                                          options)
                   ? std::optional(1.0)
                   : std::nullopt;
    });
    return pairs;
}

std::string_view context_name(Context c) { return kContextNames[c]; }

std::optional<Context> context_from_name(std::string_view name) {
    const auto found =
        std::ranges::find_if(foundation::enumerators<Context>, [&](Context c) { return kContextNames[c] == name; });
    return found != foundation::enumerators<Context>.end() ? std::optional<Context>{*found} : std::nullopt;
}

namespace {

// Authored listing text -- a `\verbatim-synopsis`, a `\verbatim-itemdecl`, an
// authored `\codeblock` -- keeps its `@\cv{}@` escapes as written, which is the
// contract of verbatim text. The draft's own listings, read by the importer,
// have the same escapes as spans. For the comparison the authored text is read
// the way the importer reads a listing, so the same wording is the same IR and
// a paper that retypes a placeholder is not shown as having changed it
// (draft_import::read_typed_listing).
void read_escapes(ir::CodeText& code) { code = draft_import::read_typed_listing(code); }

void read_escapes(ir::InformativeBody& body);

void read_escapes(ir::DescriptionBody& body) {
    // `Equivalent to:` and its code, typed as prose and a code block, is the
    // block the importer reads the draft's as, and the one `\effects-equiv`
    // extracts.
    const auto equivalent_to = [](ir::DescriptionBody blocks, ir::BodyBlock& block) {
        const auto* lead = blocks.empty() ? nullptr : std::get_if<ir::BodyParagraph>(&blocks.back());
        auto*       code = std::get_if<ir::AuthoredCode>(&block);
        if (lead != nullptr && code != nullptr && lead->text == ir::Paragraph{ir::TextInline{"Equivalent to:"}})
            blocks.back() = ir::EquivalentTo{std::move(code->code), code->change};
        else
            blocks.push_back(std::move(block));
        return blocks;
    };
    body = std::ranges::fold_left(body, ir::DescriptionBody{}, equivalent_to);
    // substrate generic algorithm: effect walk: a visit that rewrites each block's code in place.
    for (ir::BodyBlock& block : body) {
        if (auto* b = std::get_if<ir::EquivalentTo>(&block))
            read_escapes(b->code);
        else if (auto* b = std::get_if<ir::AuthoredCode>(&block))
            read_escapes(b->code);
        else if (auto* b = std::get_if<ir::Note>(&block))
            read_escapes(b->body);
        else if (auto* b = std::get_if<ir::Example>(&block))
            read_escapes(b->body);
        else if (auto* b = std::get_if<ir::Itemize>(&block))
            // substrate generic algorithm: tree walk: the blocks of each item are a body too.
            for (ir::ListItem& item : b->items)
                read_escapes(item.blocks);
        else if (auto* b = std::get_if<ir::Table>(&block))
            // substrate generic algorithm: tree walk: the blocks of each cell are a body too.
            for (ir::TableCell& cell : b->rows | std::views::transform(&ir::TableRow::cells) | std::views::join)
                read_escapes(cell.blocks);
    }
}

void read_escapes(ir::InformativeBody& body) {
    // substrate generic algorithm: effect walk: a visit that rewrites each block's code in place.
    for (ir::InformativeBlock& block : body)
        if (auto* b = std::get_if<ir::AuthoredCode>(&block))
            read_escapes(b->code);
}

void read_escapes(std::vector<ir::Node>& nodes) {
    // substrate generic algorithm: effect walk: a visit that rewrites each node's listings in place.
    for (ir::Node& node : nodes) {
        if (auto* section = std::get_if<ir::Section>(&node)) {
            read_escapes(section->children);
        } else if (auto* synopsis = std::get_if<ir::Synopsis>(&node)) {
            read_escapes(synopsis->code);
            // A synopsis typed in a header names no class; the draft's is named
            // for the one it declares, which is what pairs the two.
            if (synopsis->name.empty())
                synopsis->name = draft_import::declared_class_name(synopsis->code.text);
        } else if (auto* item = std::get_if<ir::SpecItem>(&node)) {
            // substrate generic algorithm: effect walk: a visit that rewrites each signature in place.
            for (ir::CodeText& signature : item->decl.signatures)
                read_escapes(signature);
            read_escapes(item->descr.leading);
            // substrate generic algorithm: effect walk: a visit that rewrites each element's body in place.
            for (ir::DescriptionElement& element : item->descr.elements)
                read_escapes(element.body);
        }
    }
}

} // namespace

ir::Document compare(const ir::Document& baseline, const ir::Document& current, const Options& options) {
    ir::Document a = baseline;
    ir::Document b = current;
    read_escapes(a.nodes);
    read_escapes(b.nodes);
    ir::Document out = b;
    out.nodes        = apply_context(diff_nodes(a.nodes, b.nodes, options), options.context);
    return out;
}

bool has_marks(const ir::Document& document) { return std::ranges::any_of(document.nodes, node_changed); }

} // namespace beman::specgen::diff
