// src/beman/specgen/backend/org.cpp                                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The org-mode backend, written as a direct algebra over
// backend::backend::RenderF -- the third file in this directory with that
// shape, after latex.cpp and mpark.cpp. Decision backend-direct-algebra's
// claim that `RenderF` / `RenderedSectionF` / `render_fmap` are a substrate
// holds across all three backends; nothing here needs to change them either.
//
// Design §8 puts this backend in a different position from the other two:
// "escape convention negotiated with the orgwg21 exporter ... correctness is
// defined by the exporter". The exporter is `wg21org` (ox-wg21latex.el for the
// authoritative PDF path, ox-wg21html.el beside it), and the four conventions
// below are settled against it rather than chosen here.
//
//   1. Code goes in **special blocks, not src blocks**. `#+begin_codeblock`
//      and `#+begin_itemdecl` are exported by org's stock
//      `org-latex-special-block` as `\begin{codeblock}` / `\begin{itemdecl}`,
//      which are the draft's own `lstnewenvironment`s -- they reach a wg21org
//      paper through `common.tex`'s `\input{stdtex/macros}`. Using
//      `#+begin_src c++` instead would have bought keyword fontification and
//      cost all parsing freedom, since a src block's text is the exporter's
//      to route rather than to read.
//
//   2. Which means the span escape *is* the draft's, `@\exposid{value}@`,
//      because inside those environments `escapechar=@` and `texcl=true` are
//      genuinely in force. This backend and the LaTeX one therefore emit the
//      same bytes for a code block's spans, and share the one function that
//      produces them (`backend::draft_span_codeblock`) rather than each
//      spelling the convention out.
//
//   3. Prose is org, not LaTeX: `/Effects/: ` for a description element,
//      `~code~` for a code inline, `([optional.general])` for a
//      cross-reference. `@...@` is a listings option and is inert out here, so
//      a code inline that carries a *span* -- and only such an inline --
//      leaves org for an `@@latex:...@@` export snippet.
//
//   4. Normative paragraphs go in `#+begin_pnum` special blocks, whose wg21org
//      exporters supply the target-specific counter. The top-level generated
//      sections are `:UNNUMBERED:` like mpark's `{-}` headings. Top-level
//      sections also carry `:WG21_WORDING: t`; wg21org uses that property to
//      apply wording paragraph numbering and presentation to exactly the
//      generated subtree, while the including paper still owns its framing.

#include <beman/specgen/backend/org.hpp>

#include <beman/specgen/backend/code_spans.hpp>
#include <beman/specgen/backend/draft_spans.hpp>
#include <beman/specgen/backend/element_label.hpp>
#include <beman/specgen/backend/equation_refs.hpp>
#include <beman/specgen/backend/indent_lines.hpp>
#include <beman/specgen/backend/iref_spacing.hpp>
#include <beman/specgen/backend/render_fold.hpp>
#include <beman/specgen/backend/section_title.hpp>
#include <beman/specgen/backend/tied_text.hpp>
#include <beman/specgen/foundation/enumeration.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/ir.hpp>

#include <beman/tree_algorithms/recursion_schemes.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <format>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::backend::org {

namespace {

using beman::specgen::foundation::overloaded;

// --- code -------------------------------------------------------------------

// The span escape is `backend::draft_span_codeblock` -- the draft's own, not
// one of this backend's -- for the reason in note 2 at the top of this file.
// It is passed to the same `render_code_spans` extension point every backend
// plugs into (decision backend-direct-algebra).
std::string escape_span(const ir::Span& span, std::string_view spelling) {
    // Paper fragments do not build an index, and wg21org reads neither concept
    // macro, nor \libmacro, in code: its HTML export stops at an escape it
    // does not model.
    if (span.kind == ir::SpanKind::LibraryIndex || span.kind == ir::SpanKind::ConceptName ||
        span.kind == ir::SpanKind::ConceptDefinition || span.kind == ir::SpanKind::Macro ||
        span.kind == ir::SpanKind::Keyword || span.kind == ir::SpanKind::Mname ||
        span.kind == ir::SpanKind::Verbatim || span.kind == ir::SpanKind::Caret || span.kind == ir::SpanKind::Reflexpr)
        return std::string(spelling);
    return backend::draft_span_codeblock(span, spelling);
}

// A span inside a changed run of code. The run has opened the `@...@`
// escape already, and wg21org reads a macro nested in it only with `@`
// delimiters of its own (its AUTHORING.md, "Wording code"):
// `@\removed{@\exposid{val}@}@`. Without them it prints `\exposid{val}` as
// text (issue #413). So the span takes the same form it takes outside a
// run, where the LaTeX backend, already in LaTeX, writes the bare macro.
std::string escape_span_in_run(const ir::Span& span, std::string_view spelling) { return escape_span(span, spelling); }

std::string render_code(const ir::CodeText& code) {
    // The block's bytes are the draft's, so a line-break hint inside a span is
    // written as the LaTeX backend writes it.
    return backend::render_code_spans(code,
                                      escape_span,
                                      escape_span_in_run,
                                      backend::draft_change_codeblock,
                                      std::identity{},
                                      backend::draft_layout_hint_listing);
}

// One special block. `env` is the draft environment name org will export to,
// which is also the org block name -- that identity is the whole point of
// using a special block, and is why this takes the name rather than deciding
// it.
std::string render_block(std::string_view env, const ir::CodeText& code) {
    return std::format("#+begin_{}\n{}\n#+end_{}\n", env, render_code(code), env);
}

std::string wrap_pnum(std::string text) {
    return "#+begin_pnum\n" + text + (text.ends_with('\n') ? "" : "\n") + "#+end_pnum\n";
}

// A marked node or element in the special block of the draft environment's
// name, `addedblock` / `removedblock`, which org's stock export turns into
// that environment (docs/plans/wording-diff.md); an unmarked one as it is.
std::string wrap_block(ir::Change change, std::string text) {
    const std::optional<std::string_view> environment = backend::draft_change_environment(change);
    if (!environment)
        return text;
    return std::format(
        "#+begin_{}\n{}{}#+end_{}\n", *environment, text, text.ends_with('\n') ? "" : "\n", *environment);
}

// Under the wording diff only an *added* paragraph takes the `x`, `x+1`
// literal label: a retained or removed one keeps the counter wg21org gives
// it. Which paragraphs are added is read back off the rendered text, as the
// mpark backend reads its divs: a `#+begin_pnum` is added while an
// `addedblock` is open, or under a heading whose properties say
// `:WG21_CHANGE: add` -- until the next heading at that level or shallower.
// One ascending run over the whole document.
std::string number_added_pnums(const std::string& text) {
    unsigned    count        = 0;
    int         block_depth  = 0;
    std::size_t added_level  = 0; // the level of the open added heading, 0 for none
    std::size_t last_heading = 0;
    std::string out;
    out.reserve(text.size());
    const bool             trailing_newline = text.ends_with('\n');
    const std::string_view body = std::string_view(text).substr(0, text.size() - (trailing_newline ? 1 : 0));
    // substrate generic algorithm: effect walk: a line walk whose state is the open blocks,
    // the open heading and the paragraph count together -- a fold with
    // several accumulators, written as the loop it is.
    for (auto&& piece : body | std::views::split('\n')) {
        const std::string_view line(piece.begin(), piece.end());
        const std::size_t      stars = line.find_first_not_of('*');
        if (line.starts_with("#+begin_addedblock")) {
            ++block_depth;
        } else if (line.starts_with("#+end_addedblock")) {
            block_depth = std::max(0, block_depth - 1);
        } else if (stars != 0 && stars != std::string_view::npos && line[stars] == ' ') {
            last_heading = stars;
            if (added_level != 0 && stars <= added_level)
                added_level = 0;
        } else if (line == ":WG21_CHANGE: add" && added_level == 0) {
            added_level = last_heading;
        }
        const bool added = block_depth > 0 || added_level != 0;
        if (added && line == "#+begin_pnum") {
            out += std::format("#+begin_pnum {}", count == 0 ? std::string{"x"} : std::format("x+{}", count));
            ++count;
        } else {
            out += line;
        }
        out += '\n';
    }
    if (!trailing_newline && !out.empty())
        out.pop_back();
    return out;
}

// --- prose ------------------------------------------------------------------

// Org's code markup is `~x~`, and org has no escape for a literal `~` inside
// it: `~~optional()~` closes the run at the second character. C++ spells two
// real things with that character (a destructor name, bitwise complement), so
// this is a shape that reaches wording rather than a theoretical one. There is
// no org spelling that survives it, so such an inline takes the same route a
// spanned one takes -- an export snippet -- which costs nothing, since the
// branch already exists.
bool needs_latex_snippet(const ir::CodeInline& v) {
    return !v.code.spans.empty() || v.code.text.contains('~') || v.code.text.empty() || v.mathematics;
}

std::string html_escape(std::string_view text) {
    return text | std::views::transform([](const char ch) {
               switch (ch) {
               case '&':
                   return std::string{"&amp;"};
               case '<':
                   return std::string{"&lt;"};
               case '>':
                   return std::string{"&gt;"};
               default:
                   return std::string(1, ch);
               }
           }) |
           std::views::join | std::ranges::to<std::string>();
}

std::string html_span(const ir::Span& span, std::string_view spelling) {
    return foundation::match(
        span.kind,
        foundation::when<ir::SpanKind::ExposId>([&] { return "<var>" + html_escape(span.payload) + "</var>"; }),
        foundation::when<ir::SpanKind::ExposConcept>([&] { return "<var>" + html_escape(span.payload) + "</var>"; }),
        foundation::when<ir::SpanKind::SeeBelow>([&] { return "<var>see below</var>"; }),
        foundation::when<ir::SpanKind::ImplDefined>([&] { return "<var>implementation-defined</var>"; }),
        foundation::when<ir::SpanKind::Placeholder>([&] { return "<var>" + html_escape(span.payload) + "</var>"; }),
        foundation::when<ir::SpanKind::Ref>([&] { return "[" + html_escape(span.payload) + "]"; }),
        foundation::when<ir::SpanKind::LibraryIndex>([&] { return html_escape(spelling); }),
        foundation::when<ir::SpanKind::CvQualifier>([&] { return "<var>" + html_escape(span.payload) + "</var>"; }),
        foundation::when<ir::SpanKind::Optional>([&] { return html_escape(spelling) + "<sub><var>opt</var></sub>"; }),
        foundation::when<ir::SpanKind::MathVariable>([&] { return "<var>" + html_escape(span.payload) + "</var>"; }),
        // Letters are italic and digits and operators upright, as
        // mathematics sets them (`$p_{i-1}$`, issue #339).
        foundation::when<ir::SpanKind::Subscript>([&] {
            const auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
            return "<sub>" +
                   (span.payload | std::views::chunk_by([&](char a, char b) { return letter(a) == letter(b); }) |
                    std::views::transform([&](auto&& run) {
                        const std::string text(run.begin(), run.end());
                        return letter(text.front()) ? "<var>" + html_escape(text) + "</var>" : html_escape(text);
                    }) |
                    std::views::join | std::ranges::to<std::string>()) +
                   "</sub>";
        }),
        foundation::when<ir::SpanKind::Ellipsis>([&] { return html_escape(spelling); }),
        // Code as a subscript is upright, as code is (issue #339).
        foundation::when<ir::SpanKind::CodeSubscript>([&] { return "<sub>" + html_escape(span.payload) + "</sub>"; }),
        // Mathematics with no other kind is TeX, which org's HTML export
        // hands to MathJax between `\(` and `\)` (issue #339).
        // MathJax does not look inside `<code>`, so the code around it is
        // closed and opened again.
        foundation::when<ir::SpanKind::Math>([&] { return "</code>\\(" + html_escape(span.payload) + "\\)<code>"; }),
        foundation::when<ir::SpanKind::Ordinal>([&] { return "<sup>" + html_escape(span.payload) + "</sup>"; }),
        foundation::when<ir::SpanKind::ConceptName>([&] { return html_escape(spelling); }),
        foundation::when<ir::SpanKind::ConceptDefinition>([&] { return html_escape(spelling); }),
        foundation::when<ir::SpanKind::Macro>([&] { return html_escape(spelling); }),
        foundation::when<ir::SpanKind::Keyword>([&] { return html_escape(spelling); }),
        foundation::when<ir::SpanKind::Mname>([&] { return html_escape(spelling); }),
        foundation::when<ir::SpanKind::Verbatim>([&] { return html_escape(spelling); }),
        foundation::when<ir::SpanKind::Italic>([&] { return "<var>" + html_escape(span.payload) + "</var>"; }),
        foundation::when<ir::SpanKind::Caret>([&] { return html_escape(spelling); }),
        foundation::when<ir::SpanKind::Reflexpr>([&] { return html_escape(spelling); }));
}

std::string html_code_inline(const ir::CodeInline& v) {
    struct State {
        std::string out;
        std::size_t pos = 0;
    };
    const std::string_view text = v.code.text;
    State state = std::ranges::fold_left(v.code.spans, State{}, [text](State state, const ir::Span& span) {
        if (span.begin <= text.size() && span.end <= text.size() && span.begin >= state.pos &&
            span.end >= span.begin) {
            state.out += html_escape(text.substr(state.pos, span.begin - state.pos));
            state.out += html_span(span, text.substr(span.begin, span.end - span.begin));
            state.pos = span.end;
        }
        return state;
    });
    state.out += html_escape(text.substr(state.pos));
    return "<code>" + state.out + "</code>";
}

// Mathematics in running text (issue #339): the code in it is in the code
// font and the rest is not, so each run of code takes its own `<code>`.
std::string html_mathematics(const ir::CodeInline& v) {
    const std::string_view text = v.code.text;
    const auto             code = [](std::string_view run) {
        return run.empty() ? std::string{} : "<code>" + html_escape(run) + "</code>";
    };
    struct State {
        std::string out;
        std::size_t pos = 0;
    };
    State state = std::ranges::fold_left(v.code.spans, State{}, [&](State state, const ir::Span& span) {
        if (span.begin <= text.size() && span.end <= text.size() && span.begin >= state.pos &&
            span.end >= span.begin) {
            state.out += code(text.substr(state.pos, span.begin - state.pos));
            state.out += html_span(span, text.substr(span.begin, span.end - span.begin));
            state.pos = span.end;
        }
        return state;
    });
    return state.out + code(text.substr(state.pos));
}

// --- grammars and program output ----------------------------------------------
//
// Written twice, as a formula is: the draft's environment for the LaTeX export,
// and HTML for the HTML one, an export block of each. Org markup, a verse or an
// example block, cannot be confined to one export.

// The block's lines in the LaTeX export block, where a line opening as a
// headline does would end it: such a line takes a prefix that prints nothing,
// the empty escape in a listing and the empty group in a grammar.
std::string org_latex_lines(const ir::EnvironmentBlock& block) {
    const std::string_view guard = ir::is_grammar_environment(block.environment) ? "{}" : "@@";
    return block.text | std::views::split('\n') | std::views::transform([guard](auto&& part) {
               const std::string_view line(part.begin(), part.end());
               const std::size_t      stars    = line.find_first_not_of('*');
               const bool             headline = stars != 0 && stars != std::string_view::npos && line[stars] == ' ';
               return std::format("{}{}", headline ? guard : "", line);
           }) |
           std::views::join_with('\n') | std::ranges::to<std::string>();
}

// Preformatted text in the HTML export block. A line opening as a headline or
// a keyword does is written with its first character as a reference.
std::string html_preformatted(std::string_view text) {
    const std::string lines = text | std::views::split('\n') | std::views::transform([](auto&& part) {
                                  const std::string_view line(part.begin(), part.end());
                                  if (line.starts_with('*'))
                                      return "&#42;" + html_escape(line.substr(1));
                                  if (line.starts_with("#+"))
                                      return "&#35;" + html_escape(line.substr(1));
                                  return html_escape(line);
                              }) |
                              std::views::join_with('\n') | std::ranges::to<std::string>();
    return "<pre class=\"example\">\n" + lines + "\n</pre>";
}

// Small capitals, of words in lower case.
std::string html_small_capitals(std::string_view words) {
    return "<span style=\"font-variant: small-caps\">" + html_escape(words) + "</span>";
}

std::string html_piece(const ir::GrammarPiece& piece) {
    const std::string words = html_escape(piece.text);
    const std::string body  = foundation::match(
        piece.kind,
        foundation::when<ir::GrammarKind::Nonterminal>([&] { return "<i>" + words + "</i>"; }),
        foundation::when<ir::GrammarKind::Terminal>([&] { return "<code>" + words + "</code>"; }),
        foundation::when<ir::GrammarKind::Prose>([&] { return words; }),
        foundation::when<ir::GrammarKind::Strong>([&] { return "<b>" + words + "</b>"; }),
        foundation::when<ir::GrammarKind::SmallCaps>([&] { return html_small_capitals(piece.text); }));
    return std::format("{}{}{}", piece.spaced ? " " : "", body, piece.optional ? "<sub><i>opt</i></sub>" : "");
}

// A typeset grammar: a paragraph, a line break after each line but the last,
// and no-break spaces for the indentation.
std::string html_grammar(const std::vector<ir::GrammarLine>& lines) {
    const std::string set = lines | std::views::transform([](const ir::GrammarLine& line) {
                                const std::string indent =
                                    std::views::iota(std::size_t{0}, 4 * line.indent) |
                                    std::views::transform([](std::size_t) { return std::string_view{"&nbsp;"}; }) |
                                    std::views::join | std::ranges::to<std::string>();
                                return indent + (line.pieces | std::views::transform(html_piece) | std::views::join |
                                                 std::ranges::to<std::string>());
                            }) |
                            std::views::join_with(std::string_view{"<br>\n"}) | std::ranges::to<std::string>();
    return "<p class=\"grammar\">\n" + set + "\n</p>";
}

bool under_new_root(std::string_view name, std::span<const std::string> new_roots) {
    return std::ranges::any_of(new_roots, [name](std::string_view root) {
        return name == root || (name.starts_with(root) && name.size() > root.size() && name[root.size()] == '.');
    });
}

// A formula's anchor in the HTML export, under the draft's own label for the
// equation, `eq:` and the formula's label, which the draft's environment
// defines for LaTeX; and a reference to it. An org target would be exported
// under an identifier of the exporter's choosing.
std::string equation_anchor(std::string_view label) { return std::format("<a id=\"eq:{}\"></a>", label); }
std::string equation_link(std::string_view label, std::string_view shown) {
    return std::format("@@latex:\\eqref{{{0}}}@@@@html:<a href=\"#eq:{0}\">({1})</a>@@", label, shown);
}

// Dispatches one Inline (a Paragraph's Piece) to its org rendering. Four
// alternatives (decision visitation-rules' >3 rule), so a named visitor
// struct, mirroring the PieceRenderer in each of the other two backends.
struct PieceRenderer {
    std::span<const std::string> new_roots;

    // Plain prose text, verbatim -- the same treatment the other two backends
    // give it, and with the same justification: the author's prose is the
    // author's. Note that org is the most active of the three targets here
    // (`_` and `^` are subscript/superscript under `#+options: ^:t`, `*` and
    // `/` are emphasis), so prose that needs escaping fails more visibly than
    // it would elsewhere. Left as pass-through deliberately: identifiers reach
    // wording inside a code inline, where they are protected, and an escaper
    // guessing at authored prose would corrupt more than it saved. The
    // draft's tie is written as org's entity for a no-break space, which
    // exports to `~` in LaTeX and to `&nbsp;` in HTML. Its quotation marks are
    // export snippets, the draft's own pair for LaTeX, which sets them as
    // opening and closing marks, and `"` for HTML.
    std::string operator()(const ir::TextInline& v) const {
        return backend::tied_text(v, "\\nbsp{}", "@@latex:``@@@@html:\"@@", "@@latex:''@@@@html:\"@@");
    }

    // A code inline. Org-native when org can express it, and a LaTeX export
    // snippet when it cannot -- which is a span (org's code markup is
    // verbatim, so `~x.$val$~` has no meaning) or a literal `~`. The snippet's
    // payload is the draft's own rendering, shared with the LaTeX backend, so
    // a whole-span inline is the bare `\exposid{value}` there too rather than
    // a doubled-up `\tcode{\exposid{value}}`.
    std::string operator()(const ir::CodeInline& v) const {
        if (needs_latex_snippet(v))
            return "@@latex:" + backend::draft_code_inline(v) +
                   "@@@@html:" + (v.mathematics ? html_mathematics(v) : html_code_inline(v)) + "@@";
        return '~' + v.code.text + '~';
    }

    // A cross-reference to another stable name.  Build the link here, while
    // the IR still distinguishes it from authored prose and C++ punctuation.
    // A bare reference, the draft's `\ref{x}`, is the same link without the
    // parentheses around it.
    //
    // The draft's `\eqref` is written per export: the macro for LaTeX, and for
    // HTML a link to the formula's anchor printing its number
    // (`resolve_equation_refs` puts the number in, and sees to one whose
    // formula is elsewhere).
    std::string operator()(const ir::RefInline& v) const {
        if (v.equation)
            return equation_link(v.stable_name, v.stable_name);
        return reference(v);
    }

    // A reference as a link to a subclause.
    std::string reference(const ir::RefInline& v) const {
        const std::string target =
            (under_new_root(v.stable_name, new_roots) ? "#" : "https://eel.is/c++draft/") + v.stable_name;
        const std::string link =
            "[[" + target + "][@@html:[" + v.stable_name + "]@@@@latex:{[}" + v.stable_name + "{]}@@]]";
        return v.bare || v.equation ? link : '(' + link + ')';
    }

    // A library concept name. The draft's \libconcept sets the code font and
    // links; org has only the code font to offer, which is what `~...~` gives
    // -- the same trade the mpark backend makes with backticks. An
    // exposition-only concept is italic in the code font, which org's
    // verbatim `~...~` cannot say, so it is an export snippet the way a code
    // inline holding an exposition-only identifier is.
    std::string operator()(const ir::ConceptRef& v) const {
        if (v.exposition)
            return "@@latex:" + backend::draft_concept(v) + "@@@@html:<code><var>" + html_escape(v.name) +
                   "</var></code>@@";
        return '~' + v.name + '~';
    }

    // A placeholder name and a C++17 named requirement, italic in the draft.
    // Org's `/x/` is italic too, but only between whitespace or punctuation,
    // and these sit against `&`, `~` and `-` often enough that the marks
    // would show as text. An export snippet has no such limit, and is the
    // form the exposition-only names in prose already use.
    std::string operator()(const ir::PlaceholderInline& v) const {
        return "@@latex:" + backend::draft_placeholder(v) + "@@@@html:<i>" + v.text + "</i>@@";
    }
    std::string operator()(const ir::OldConceptRef& v) const {
        const std::string words = ir::old_concept_text(v);
        return "@@latex:" + backend::draft_old_concept(v) +
               "@@@@html:" + (ir::old_concept_is_italic(v) ? "<i>" + words + "</i>" : words) + "@@";
    }

    // A reference to a table: a link to its `#+name`, the bracketed stable name
    // where the draft prints "Table N", spelled as RefInline spells its brackets.
    std::string operator()(const ir::TableRef& v) const {
        return "[[" + v.stable_name + "][Table @@html:[" + v.stable_name + "]@@@@latex:{[}" + v.stable_name +
               "{]}@@]]";
    }

    // Draft LaTeX kept as written, as an export snippet.
    std::string operator()(const ir::RawInline& v) const { return "@@latex:" + v.latex + "@@"; }

    // A term and a fixed phrase (issue #355): the draft's macro in an export
    // snippet, for the reason a placeholder is one, and italic words and code
    // in HTML.
    std::string operator()(const ir::TermInline& v) const {
        const std::string      html = v.content | std::views::transform([](const ir::TermPiece& piece) {
                                     if (const auto* text = std::get_if<ir::TextInline>(&piece))
                                         return html_escape(backend::quotation_marks(text->text));
                                     if (const auto* concept_ref = std::get_if<ir::OldConceptRef>(&piece))
                                         return ir::old_concept_text(*concept_ref);
                                     return html_code_inline(std::get<ir::CodeInline>(piece));
                                      }) |
                                      std::views::join | std::ranges::to<std::string>();
        const std::string_view tag  = v.role == ir::TermRole::Bold ? "b" : v.role == ir::TermRole::Box ? "" : "i";
        const std::string      set  = tag.empty() ? html : std::format("<{0}>{1}</{0}>", tag, html);
        return "@@latex:" + backend::draft_term(v) + "@@@@html:" + set + "@@";
    }
    std::string operator()(const ir::PhraseInline& v) const {
        const auto        capitals = ir::small_capitals(v);
        const std::string words =
            capitals ? capitals->before + html_small_capitals(capitals->words) : ir::phrase_text(v);
        const std::string html = v.phrase == ir::Phrase::State ? "<code>" + html_escape(v.index) + "</code><sub>" +
                                                                     html_escape(v.name) + "</sub>"
                                                               : words;
        return "@@latex:" + backend::draft_phrase(v) + "@@@@html:" + html + "@@";
    }

    // An element's name is its label, as the draft's macro prints it.
    // An index entry prints nothing (`render_paragraph` takes it out).
    std::string operator()(const ir::IndexInline&) const { return {}; }
    std::string operator()(const ir::ElementNameInline& v) const {
        return std::format("/{}/:", backend::element_label(v.element));
    }

    // A header is its name in the code font, and the reference the draft
    // prints after it for the forms that link to the header's synopsis.
    std::string operator()(const ir::HeaderInline& v) const {
        const std::string code = (*this)(ir::CodeInline{ir::header_code(v)});
        return v.ref.empty() ? code : code + ' ' + (*this)(ir::RefInline{v.ref});
    }

    // Mathematics: as the draft wrote it in the LaTeX export, and MathJax's,
    // the draft's own macros rewritten, in the HTML one.
    std::string operator()(const ir::MathInline& v) const {
        const auto        display = ir::display_math(v);
        const std::string mathjax = html_escape(ir::portable_math(display.value_or(v.tex)));
        return "@@latex:" + backend::draft_math(v) +
               "@@@@html:" + (display ? "\\[" + mathjax + "\\]" : "\\(" + mathjax + "\\)") + "@@";
    }

    // A range: the draft's macro in the LaTeX export, and the code it prints
    // as in the HTML one.
    std::string operator()(const ir::RangeInline& v) const {
        return "@@latex:" + backend::draft_range(v) +
               "@@@@html:" + html_code_inline(ir::CodeInline{ir::range_code(v)}) + "@@";
    }

    // A footnote (issue #401): org's inline footnote, `[fn::...]`, where the
    // draft's environment stood.
    std::string operator()(const ir::FootnoteInline& v) const {
        return "[fn::" +
               (v.content | std::views::transform([this](const ir::FootnotePiece& piece) {
                    return std::visit(overloaded{*this}, ir::plain_inline(piece));
                }) |
                std::views::join | std::ranges::to<std::string>()) +
               ']';
    }

    // A changed run of prose (the wording diff's mark): wg21org's
    // `[[insert:][...]]` / `[[delete:][...]]` links around the run. Defined
    // after `RunPieceRenderer` below, which renders the run's contents.
    std::string operator()(const ir::ChangedInline& run) const;
};

// The contents of a changed run, which is a link's description, where org
// allows every inline but another link. A cross-reference inside a run is
// therefore the `{{{sref(name)}}}` macro rather than the link PieceRenderer
// writes, and wg21org expands the macro to the same target the link resolves
// to (docs/plans/wording-diff.md, org-forms). The other three cases are
// PieceRenderer's own: an export snippet and `~code~` are both allowed in a
// description. Four alternatives of the non-recursive `PlainInline`, so a
// named visitor of its own.
struct RunPieceRenderer {
    std::string operator()(const ir::TextInline& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::CodeInline& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::RefInline& v) const { return "{{{sref(" + v.stable_name + ")}}}"; }
    std::string operator()(const ir::ConceptRef& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::PlaceholderInline& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::OldConceptRef& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::TableRef& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::RawInline& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::TermInline& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::PhraseInline& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::ElementNameInline& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::IndexInline& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::RangeInline& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::MathInline& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::HeaderInline& v) const { return PieceRenderer{}(v); }
    std::string operator()(const ir::FootnoteInline& v) const { return PieceRenderer{}(v); }
};

// A parenthesized cross-reference takes the space the draft's `\iref` prints
// before it (issue #408), here and in a paragraph.
std::string render_run(const std::vector<ir::PlainInline>& inlines) {
    return backend::join_with_iref_spacing(
        inlines, [](const ir::PlainInline& piece) { return std::visit(overloaded{RunPieceRenderer{}}, piece); });
}

std::string PieceRenderer::operator()(const ir::ChangedInline& run) const {
    const std::string inner = render_run(run.inlines);
    return foundation::match(run.change,
                             foundation::when<ir::Change::Same>([&] { return inner; }),
                             foundation::when<ir::Change::Added>([&] { return "[[insert:][" + inner + "]]"; }),
                             foundation::when<ir::Change::Removed>([&] { return "[[delete:][" + inner + "]]"; }),
                             foundation::when<ir::Change::Elided>([&] { return inner; }));
}

std::string render_paragraph(const ir::Paragraph& para, std::span<const std::string> new_roots) {
    return backend::join_with_iref_spacing(ir::without_index(para), [new_roots](const ir::Inline& piece) {
        return std::visit(overloaded{PieceRenderer{new_roots}}, piece);
    });
}

std::string render_table_cell(const ir::Paragraph& paragraph, std::span<const std::string> new_roots) {
    return render_paragraph(paragraph, new_roots) | std::views::transform([](const char ch) {
               return ch == '|' ? std::string{"\\vert{}"} : std::string(1, ch);
           }) |
           std::views::join | std::ranges::to<std::string>();
}

std::string render_table(const ir::Table2D& table, std::span<const std::string> new_roots) {
    std::string out = std::format("#+name: {}\n#+caption: {}\n"
                                  "#+ATTR_WG21: :columns 18 36 36\n"
                                  "| | {} | {} |\n|-\n",
                                  table.stable_name,
                                  render_paragraph(table.caption, new_roots),
                                  render_table_cell(table.column1, new_roots),
                                  render_table_cell(table.column2, new_roots));
    out += table.rows | std::views::transform([new_roots](const ir::Table2DRow& row) {
               return std::format("| {} | {} | {} |\n",
                                  render_table_cell(row.header, new_roots),
                                  render_table_cell(row.cell1, new_roots),
                                  render_table_cell(row.cell2, new_roots));
           }) |
           std::views::join | std::ranges::to<std::string>();
    return out;
}

// \libtab2's flat two-column table (issue #74): a named, captioned org table
// with no row-heading column to spare.
std::string render_flat_table(const ir::Table1D& table, std::span<const std::string> new_roots) {
    std::string out = std::format("#+name: {}\n#+caption: {}\n"
                                  "#+ATTR_WG21: :columns 25 67\n"
                                  "| {} | {} |\n|-\n",
                                  table.stable_name,
                                  render_paragraph(table.caption, new_roots),
                                  render_table_cell(table.column1, new_roots),
                                  render_table_cell(table.column2, new_roots));
    out += table.rows | std::views::transform([new_roots](const ir::Table1DRow& row) {
               return std::format(
                   "| {} | {} |\n", render_table_cell(row.cell1, new_roots), render_table_cell(row.cell2, new_roots));
           }) |
           std::views::join | std::ranges::to<std::string>();
    return out;
}

// Any other table of the draft, a named and captioned org table of as many
// columns, under one row of headings if it has any. The widths are left to
// the exporter: the draft's layout is in LaTeX's own units.
// A list item's blocks, or a table cell's.
std::string render_item_blocks(const ir::DescriptionBody& blocks, std::span<const std::string> new_roots);

// A table with a block in a cell, which org's tables cannot hold, one line to
// a row: a list, an item to a row, and in it each cell under its heading.
std::string render_listed_table(const ir::Table& table, std::span<const std::string> new_roots) {
    const std::vector<ir::Paragraph> headings = ir::table_headings(table);
    const auto                       cell     = [&](std::size_t column, const ir::TableCell& given) {
        const std::string heading = column < headings.size() && !headings[column].empty()
                                        ? std::format("/{}/: ", render_paragraph(headings[column], new_roots))
                                        : std::string{};
        const std::string words   = heading + render_paragraph(given.text, new_roots);
        const std::string text    = words.substr(0, words.find_last_not_of(' ') + 1) + '\n';
        return given.blocks.empty() ? text : text + '\n' + render_item_blocks(given.blocks, new_roots);
    };
    const std::string rows =
        table.rows | std::views::transform([&](const ir::TableRow& row) {
            const std::string cells = row.cells | std::views::enumerate |
                                      std::views::transform([&](const auto& entry) {
                                          const auto& [column, given] = entry;
                                          return cell(static_cast<std::size_t>(column), given);
                                      }) |
                                      std::views::join_with('\n') | std::ranges::to<std::string>();
            // The first line is the item's own, and the rest are under it.
            const std::size_t first = cells.find('\n') + 1;
            return "- " + cells.substr(0, first) + backend::indent_lines(cells.substr(first), "  ");
        }) |
        std::views::join | std::ranges::to<std::string>();
    return std::format("<<{}>>Table: {}\n\n{}", table.stable_name, render_paragraph(table.caption, new_roots), rows);
}

std::string render_general_table(const ir::Table& table, std::span<const std::string> new_roots) {
    if (std::ranges::any_of(table.rows, [](const ir::TableRow& row) {
            return std::ranges::any_of(row.cells, [](const ir::TableCell& cell) { return !cell.blocks.empty(); });
        }))
        return render_listed_table(table, new_roots);
    const auto row = [new_roots](const std::vector<ir::Paragraph>& cells) {
        return std::format("| {} |\n",
                           cells | std::views::transform([new_roots](const ir::Paragraph& cell) {
                               return render_table_cell(cell, new_roots);
                           }) | std::views::join_with(std::string_view{" | "}) |
                               std::ranges::to<std::string>());
    };
    const std::vector<ir::Paragraph> headings = ir::table_headings(table);
    return std::format("#+name: {}\n#+caption: {}\n{}{}",
                       table.stable_name,
                       render_paragraph(table.caption, new_roots),
                       headings.empty() ? std::string{} : row(headings) + "|-\n",
                       table.rows | std::views::transform([&](const ir::TableRow& body_row) {
                           return row(body_row.cells | std::views::transform(&ir::TableCell::text) |
                                      std::ranges::to<std::vector>());
                       }) | std::views::join |
                           std::ranges::to<std::string>());
}

// --- items --------------------------------------------------------------

// One DescriptionElement's paragraphs, in emission order -- the counterpart of
// the same function in each of the other two backends, block for block. The
// caller joins these, and every other element's, with a blank-line separator.
//
// The element's label ("/Effects/: ") comes from backend::element_label and
// appears exactly once, on whichever block is emitted first. Italic rather
// than bold because that is what the draft's `\Fundesc` sets and what
// `view-maybe.org` writes by hand; there is no paragraph number in front of it
// (note 4 at the top of this file).
// One block's rendering and paragraph-boundary policy. Lists and tables
// belong to the preceding numbered paragraph; an extracted body starts one.
struct RenderedBodyBlock {
    std::string text;
    bool        starts_paragraph = false;
    bool        inline_label     = false;
};

struct LeafBodyRenderer {
    std::span<const std::string> new_roots;
    // Authored prose retains its paragraph boundary or explicit continuation.
    RenderedBodyBlock operator()(const ir::BodyParagraph& p) const;
    // Itemizations stay in the paragraph they enumerate.
    RenderedBodyBlock operator()(const ir::Itemize& list) const;
    // Every authored table remains in its source position.
    RenderedBodyBlock operator()(const ir::Table2D& t) const;
    RenderedBodyBlock operator()(const ir::Table1D& t) const;
    // Extraction retains its semantic introduction and its own paragraph.
    RenderedBodyBlock operator()(const ir::EquivalentTo& e) const;
    RenderedBodyBlock operator()(const ir::AuthoredCode& code) const;
    // A grammar or a program's output: the draft's environment in the LaTeX
    // export; in the HTML one the grammar typeset, and output, or a grammar
    // `ir::grammar_lines` does not read, preformatted.
    RenderedBodyBlock operator()(const ir::EnvironmentBlock& block) const {
        const auto lines = ir::grammar_lines(block);
        return {std::format("#+begin_export latex\n\\begin{{{0}}}\n{1}\n\\end{{{0}}}\n#+end_export\n"
                            "#+begin_export html\n{2}\n#+end_export\n",
                            block.environment,
                            org_latex_lines(block),
                            lines ? html_grammar(*lines) : html_preformatted(ir::preformatted_text(block))),
                block.opens_paragraph,
                false};
    }
    // A formula: the draft's environment in the LaTeX export, and MathJax's
    // display mathematics, the draft's own macros rewritten, in the HTML one,
    // tagged with its number. The LaTeX export numbers its own. One with no
    // label is numbered too, as the draft's environment numbers it; one the
    // wording diff removes is not.
    RenderedBodyBlock operator()(const ir::Formula& formula) const {
        const std::string anchor = formula.label.empty() || formula.change == ir::Change::Removed
                                       ? std::string{}
                                       : equation_anchor(formula.label) + '\n';
        const std::string tex    = html_escape(ir::portable_math(formula.tex));
        return {std::format("#+begin_export latex\n\\begin{{formula}}{{{}}}\n{}\n\\end{{formula}}\n#+end_export\n"
                            "#+begin_export html\n{}\\[{}\\]\n#+end_export\n",
                            formula.label,
                            formula.tex,
                            anchor,
                            formula.change == ir::Change::Removed ? tex : backend::tagged_formula(tex)),
                formula.opens_paragraph,
                false};
    }
    RenderedBodyBlock operator()(const ir::Table& t) const {
        return {render_general_table(t, new_roots), t.opens_paragraph, false};
    }
};

RenderedBodyBlock LeafBodyRenderer::operator()(const ir::BodyParagraph& p) const {
    if (p.change == ir::Change::Elided)
        return {"[…]\n", false, false};
    return {render_paragraph(p.text, new_roots) + '\n', !p.continuation, true};
}

std::string render_informative_body(const ir::InformativeBody& body, std::span<const std::string> new_roots);
// A list item's blocks, a note or an example among them (issue #389).
std::string render_item_blocks(const ir::DescriptionBody& blocks, std::span<const std::string> new_roots);

// An item's blocks (issue #367) are indented under it, which is how org puts
// a block inside a list item.
RenderedBodyBlock LeafBodyRenderer::operator()(const ir::Itemize& list) const {
    const std::string items =
        list.items | std::views::transform([this](const ir::ListItem& item) {
            // A paragraph directly after the item's text would run on
            // from it.
            const bool apart = !item.blocks.empty() && std::holds_alternative<ir::BodyParagraph>(item.blocks.front());
            return "- " + render_paragraph(item.text, new_roots) + '\n' + (apart ? "\n" : "") +
                   backend::indent_lines(render_item_blocks(item.blocks, new_roots), "  ");
        }) |
        std::views::join | std::ranges::to<std::string>();
    return {items, list.opens_paragraph, false};
}

RenderedBodyBlock LeafBodyRenderer::operator()(const ir::Table2D& t) const {
    return {render_table(t, new_roots), t.opens_paragraph, false};
}

RenderedBodyBlock LeafBodyRenderer::operator()(const ir::Table1D& t) const {
    return {render_flat_table(t, new_roots), t.opens_paragraph, false};
}

RenderedBodyBlock LeafBodyRenderer::operator()(const ir::EquivalentTo& e) const {
    return {"Equivalent to:\n\n" + render_block("codeblock", e.code), true, true};
}

RenderedBodyBlock LeafBodyRenderer::operator()(const ir::AuthoredCode& code) const {
    return {render_block("codeblock", code.code), code.opens_paragraph, false};
}

std::string render_informative_body(const ir::InformativeBody& body, std::span<const std::string> new_roots) {
    return body | std::views::filter(ir::prints<ir::InformativeBlock>) |
           std::views::transform([new_roots](const ir::InformativeBlock& block) {
               return wrap_block(ir::block_change(block),
                                 std::visit(overloaded{LeafBodyRenderer{new_roots}}, block).text);
           }) |
           std::views::join_with('\n') | std::ranges::to<std::string>();
}

struct BodyRenderer : LeafBodyRenderer {
    using LeafBodyRenderer::operator();
    RenderedBodyBlock operator()(const ir::Note& note) const;
    RenderedBodyBlock operator()(const ir::Example& example) const;
};

RenderedBodyBlock BodyRenderer::operator()(const ir::Note& note) const {
    return {std::format("#+begin_note\n{}#+end_note\n", render_informative_body(note.body, new_roots)),
            note.opens_paragraph,
            false};
}

RenderedBodyBlock BodyRenderer::operator()(const ir::Example& example) const {
    return {std::format("#+begin_wgexample\n{}#+end_wgexample\n", render_informative_body(example.body, new_roots)),
            example.opens_paragraph,
            false};
}

std::string render_item_blocks(const ir::DescriptionBody& blocks, std::span<const std::string> new_roots) {
    return blocks | std::views::filter(ir::prints<ir::BodyBlock>) |
           std::views::transform([new_roots](const ir::BodyBlock& block) {
               return wrap_block(ir::block_change(block),
                                 std::visit(overloaded{BodyRenderer{{new_roots}}}, block).text);
           }) |
           std::views::join_with('\n') | std::ranges::to<std::string>();
}

std::vector<std::string> body_blocks(const ir::DescriptionBody&     body,
                                     std::optional<ir::ElementKind> kind,
                                     std::span<const std::string>   new_roots);

std::vector<std::string> body_blocks(const ir::DescriptionBody&     body,
                                     std::optional<ir::ElementKind> kind,
                                     std::span<const std::string>   new_roots) {
    const std::string label = kind ? std::format("/{}/", backend::element_label(*kind)) : std::string{};
    // One numbered paragraph's text and the mark of the block that opened it:
    // a marked opening block closes its whole `pnum` in its special block, so
    // the exporter's numbering sees the mark first (number_added_pnums reads
    // it that way too), while a marked continuation block closes just itself
    // inside the paragraph it continues.
    struct Numbered {
        std::string text;
        ir::Change  change;
        bool        numbered = true;
    };
    auto blocks = std::ranges::fold_left(
        body | std::views::filter(ir::prints<ir::BodyBlock>),
        std::vector<Numbered>{},
        [&](std::vector<Numbered> out, const ir::BodyBlock& block) {
            auto             rendered = std::visit(overloaded{BodyRenderer{{new_roots}}}, block);
            const bool       first    = out.empty();
            const ir::Change change   = ir::block_change(block);
            if (change == ir::Change::Elided) {
                out.push_back(Numbered{rendered.text, change});
            } else if (first || rendered.starts_paragraph) {
                const std::string prefix =
                    first && kind ? label + (rendered.inline_label ? ": " : ":\n\n") : std::string{};
                out.push_back(
                    Numbered{prefix + rendered.text, change, !(first && kind && ir::is_continuation(block))});
            } else {
                out.back().text += '\n' + wrap_block(change, rendered.text);
            }
            return out;
        });
    return blocks | std::views::transform([](Numbered& b) {
               if (b.change == ir::Change::Elided)
                   return std::move(b.text);
               return wrap_block(b.change, b.numbered ? wrap_pnum(std::move(b.text)) : std::move(b.text));
           }) |
           std::ranges::to<std::vector>();
}

std::vector<std::string> element_blocks(const ir::DescriptionElement& element, std::span<const std::string> new_roots);
std::vector<std::string> element_blocks(const ir::DescriptionElement& element,
                                        std::span<const std::string>  new_roots) {
    return body_blocks(element.body, element.kind, new_roots);
}

// Canonicalization orders derived evidence before authored wording. Merge
// complete bodies so a list, continuation, or table never crosses its prose.
ir::DescriptionElement merge_element_group(std::ranges::range auto&& group) {
    ir::DescriptionElement out;
    out.kind = std::ranges::begin(group)->kind;
    out.body = ir::coalesce_itemizations(
        group |
        std::views::transform([](const ir::DescriptionElement& e) -> const ir::DescriptionBody& { return e.body; }) |
        std::views::join | std::ranges::to<ir::DescriptionBody>());
    return out;
}

std::vector<std::string> element_group_blocks(std::ranges::range auto&&    group,
                                              std::span<const std::string> new_roots) {
    return element_blocks(merge_element_group(group), new_roots);
}

std::string render_item(const ir::SpecItem& item, std::span<const std::string> new_roots) {
    // Index entries are dropped (design §8: "draft backend expands, others
    // drop"). `\indexlibrarymember` builds the draft's own index; a paper
    // fragment has none to build. Note this is a *policy* about papers rather
    // than about the target: unlike mpark, this backend could emit the macro
    // and have it work, since the draft's index machinery is loaded.
    // No signatures means a description with no itemdecl -- a class's own
    // wording (design §6), which the draft writes as bare paragraphs in a
    // general subclause. An empty itemdecl block would be the same blank box
    // design §9 rejects on a synopsis.
    std::string out;
    if (!item.decl.signatures.empty()) {
        out = "#+begin_itemdecl\n";
        out += item.decl.signatures |
               std::views::transform([](const ir::CodeText& sig) { return render_code(sig) + '\n'; }) |
               std::views::join | std::ranges::to<std::string>();
        out += "#+end_itemdecl\n";
    }

    if (!beman::specgen::ir::has_description(item.descr))
        return wrap_block(item.change, std::move(out));

    // Grouped by mark as well as kind, each group in its own block when
    // marked -- the same rule, for the same reason, as latex.cpp's render_item.
    std::vector<std::string> groups = body_blocks(item.descr.leading, std::nullopt, new_roots);
    groups.append_range(item.descr.elements |
                        std::views::chunk_by([](const ir::DescriptionElement& a, const ir::DescriptionElement& b) {
                            return a.kind == b.kind && a.change == b.change;
                        }) |
                        std::views::transform([new_roots](auto&& group) {
                            return wrap_block(std::ranges::begin(group)->change,
                                              element_group_blocks(group, new_roots) | std::views::join_with('\n') |
                                                  std::ranges::to<std::string>());
                        }) |
                        // An element with no body, the stand-in that an empty `\constraints` or a
                        // `\covers` leaves (issue #386), writes nothing, and no separator either.
                        std::views::filter([](const std::string& group) { return !group.empty(); }));

    if (!out.empty())
        out += '\n';
    out += groups | std::views::join_with('\n') | std::ranges::to<std::string>();
    return wrap_block(item.change, std::move(out));
}

// --- the direct algebra over backend::backend::RenderF ---------------------

// Inherited attribute carrier, handed down through `project` below. Only the
// outline level travels. Paragraph numbering is delegated to wg21org's pnum
// special block and therefore needs no counter in this rendering context.
struct RenderCtx {
    int  level;
    bool wording_root;
};

// The fold's seed/handle type: a node paired with the RenderCtx its parent
// assigned it, so a Section's own outline level is resolved before the node is
// visited rather than threaded through the algebra's result type.
struct Seeded {
    const ir::Node* node;
    RenderCtx       ctx;
};

// `Seeded`'s std::visit dispatch (decision visitation-rules: named struct,
// ir::Node has four alternatives), member state rather than a capture.
struct SeededProjector {
    RenderCtx ctx;

    // A subsection. The heading depends on *this* node's level, which is known
    // only here during descent, so it is rendered now into
    // `RenderedSectionF::header` -- the field named for exactly this.
    //
    // The stable name rides the heading as bracketed text and as its export
    // target.  The wg21org exporters preserve CUSTOM_ID verbatim for both
    // HTML anchors and LaTeX labels, so no target-specific markup is needed.
    backend::RenderF<Seeded> operator()(const ir::Section& s) const {
        const std::string stars(static_cast<std::size_t>(std::max(ctx.level, 1)), '*');
        // A hand-written Section may carry no title; emitting the empty one
        // would leave a double space before the stable name.
        std::string header =
            s.title.empty()
                ? std::format("{} [{}]\n", stars, s.stable_name)
                : std::format("{} {} [{}]\n", stars, backend::render_section_title(s.title, '~'), s.stable_name);
        // A marked section (the wording diff's) says so in its properties,
        // `:WG21_CHANGE: add` or `rm`, rather than in a block around it: the
        // exporter applies the change to the subtree it owns.
        header += std::format(
            ":PROPERTIES:\n:CUSTOM_ID: {}\n:UNNUMBERED: t\n{}{}:END:\n",
            s.stable_name,
            ctx.wording_root ? ":WG21_WORDING: t\n" : "",
            foundation::match(
                s.change,
                foundation::when<ir::Change::Same>([] { return std::string_view{}; }),
                foundation::when<ir::Change::Added>([] { return std::string_view{":WG21_CHANGE: add\n"}; }),
                foundation::when<ir::Change::Removed>([] { return std::string_view{":WG21_CHANGE: rm\n"}; }),
                foundation::when<ir::Change::Elided>([] { return std::string_view{}; })));

        const RenderCtx     child_ctx{ctx.level + 1, false};
        std::vector<Seeded> children =
            s.children |
            std::views::transform([&child_ctx](const ir::Node& child) { return Seeded{&child, child_ctx}; }) |
            std::ranges::to<std::vector>();
        return backend::RenderedSectionF<Seeded>{std::move(header), std::move(children), s.change};
    }

    // The three leaves render independently of outline level, so they pass
    // through unchanged.
    backend::RenderF<Seeded> operator()(const ir::Synopsis& v) const { return v; }
    backend::RenderF<Seeded> operator()(const ir::SpecItem& v) const { return v; }
    backend::RenderF<Seeded> operator()(const ir::FreeParagraph& v) const { return v; }
};

backend::RenderF<Seeded> project(const Seeded& seeded) {
    return std::visit(overloaded{SeededProjector{seeded.ctx}}, *seeded.node);
}

// Dispatches one already-rendered RenderF layer to its org text. Four
// alternatives (decision visitation-rules' >3 rule), so a named visitor
// struct. The heading has
// already been resolved by `project`, so every case is a plain
// RenderF<std::string> -> std::string mapping.
struct OrgAlgebra {
    std::span<const std::string> new_roots;

    std::string operator()(const backend::RenderedSectionF<std::string>& s) const {
        if (s.children.empty())
            return s.header;
        return s.header + "\n" + (s.children | std::views::join_with('\n') | std::ranges::to<std::string>());
    }

    // A synopsis is a `codeblock`, an itemdecl's signatures are an `itemdecl`
    // -- the same two environments the LaTeX backend picks, because they are
    // the same two environments.
    // A marked leaf (the wording diff's) closes in its block; a marked
    // section carried its mark on its heading's properties instead.
    std::string operator()(const ir::Synopsis& v) const {
        return wrap_block(v.change, render_block("codeblock", v.code));
    }
    std::string operator()(const ir::SpecItem& v) const { return render_item(v, new_roots); }
    // An elided free paragraph (the wording diff's `items` context) is the
    // ellipsis a paper writes for wording left out, outside any `pnum`.
    std::string operator()(const ir::FreeParagraph& v) const {
        if (v.change == ir::Change::Elided)
            return "[…]\n";
        return wrap_block(v.change, wrap_pnum(render_paragraph(v.text, new_roots) + '\n'));
    }
};

std::string render_layer(const backend::RenderF<std::string>& layer, std::span<const std::string> new_roots) {
    return std::visit(overloaded{OrgAlgebra{new_roots}}, layer);
}

std::string render_node_to_string(const ir::Node& node, const RenderCtx& ctx, std::span<const std::string> new_roots) {
    return beman::tree_algorithms::fold_with<std::string>(
        [new_roots](const backend::RenderF<std::string>& layer) { return render_layer(layer, new_roots); },
        backend::render_fmap,
        project,
        Seeded{&node, ctx});
}

// A rendered fragment with its formulas numbered and its references to them
// completed; one to a formula it does not hold is written as a reference to a
// subclause is.
std::string resolve_equation_refs(std::string text, std::span<const std::string> new_roots) {
    return backend::resolve_formulas(
        std::move(text), "@@latex:\\eqref{", '}', equation_anchor, equation_link, [new_roots](std::string_view label) {
            return PieceRenderer{new_roots}.reference(
                ir::RefInline{.stable_name = std::string(label), .equation = true});
        });
}

} // namespace

std::string render_to_string(const ir::Document& doc, const Options& options) {
    const RenderCtx ctx{options.base_heading_level, true};
    // Paper mode is the wording diff with an empty baseline
    // (docs/plans/wording-diff.md): every top-level node marked added, and
    // the marks then render exactly as a diff's would. A marked top-level
    // section carries its mark on its heading, through the projector; a
    // marked top-level leaf is rendered unmarked and closed in its block here,
    // one block per node, which is where paper mode has always put it.
    const std::optional<std::vector<ir::Node>> marked =
        options.paper_mode ? std::optional{ir::all_marked(doc.nodes, ir::Change::Added)} : std::nullopt;
    const std::vector<ir::Node>&   nodes = marked ? *marked : doc.nodes;
    const std::vector<std::string> rendered =
        nodes | std::views::transform([&](const ir::Node& node) {
            if (std::holds_alternative<ir::Section>(node))
                return render_node_to_string(node, ctx, options.new_roots);
            return wrap_block(
                ir::change_of(node),
                render_node_to_string(
                    ir::with_change(node,
                                    ir::change_of(node) == ir::Change::Elided ? ir::Change::Elided : ir::Change::Same),
                    ctx,
                    options.new_roots));
        }) |
        std::ranges::to<std::vector>();
    return number_added_pnums(resolve_equation_refs(
        rendered | std::views::join_with('\n') | std::ranges::to<std::string>(), options.new_roots));
}

std::string render_to_string(const ir::SpecItem& item, const Options& options) {
    const ir::Change change = options.paper_mode ? ir::Change::Added : item.change;
    ir::SpecItem     copy   = item;
    copy.change             = ir::Change::Same;
    return number_added_pnums(
        wrap_block(change, resolve_equation_refs(render_item(copy, options.new_roots), options.new_roots)));
}

} // namespace beman::specgen::backend::org
