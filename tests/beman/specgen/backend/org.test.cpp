// tests/beman/specgen/backend/org.test.cpp                         -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// Like `mpark.test.cpp`, these shadow `latex.test.cpp` case for case:
// the same hand-built IR, asserted against the third target's conventions.
// Where a case here asserts the *same* text its LaTeX twin does, that is not
// duplication -- it is this backend's central claim, that the bytes inside an
// org code block and inside the draft's own environment are the same bytes,
// because org exports the one to the other.

#include <beman/specgen/backend/org.hpp>
#include <beman/specgen/backend/org.hpp> // Re-inclusion verification

#include <beman/specgen/backend/draft_spans.hpp>
#include <beman/specgen/backend/element_label.hpp>

#include <beman/specgen/body_test.hpp>
#include <beman/specgen/draft_import.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace org = beman::specgen::backend::org;

std::string framed(std::string body) { return body; }

std::string pnum(std::string body) { return "#+begin_pnum\n" + body + "#+end_pnum\n"; }
namespace backend = beman::specgen::backend;
using namespace beman::specgen::ir;

TEST_CASE("org - HeaderIsIdempotent") {
    // Placeholder: verifies header re-inclusion safety and build coherency.
    // This test always passes if the file compiles.
    REQUIRE(true);
}

// The same [optional.observe]/value_or shape both sibling files open with, so
// the three expected strings can be read side by side.
TEST_CASE("org - a term and a fixed phrase are the draft's macros, and italic words in HTML") {
    SpecItem item;
    item.descr.leading    = {BodyParagraph{{TextInline{"An "},
                                            PhraseInline{Phrase::ImplementationDefined, "what"},
                                            TextInline{" "},
                                            PhraseInline{Phrase::Ntbs},
                                            TextInline{" is a "},
                                            TermInline{{TextInline{"valid "}, CodeInline{{"T", {}}}}},
                                            TextInline{" in the "},
                                            TermInline{{TextInline{"Effects"}}, TermRole::ElementName},
                                            TextInline{" of "},
                                            PhraseInline{Phrase::Cpp},
                                            PhraseInline{Phrase::Citation, "blas1"},
                                            TextInline{". "},
                                            PhraseInline{Phrase::IsoC, "7.24.6"}}}};
    const std::string out = org::render_to_string(item);
    CHECK(out.contains("@@latex:\\Cpp{}@@@@html:C++@@@@latex:\\supercite{blas1}@@@@html:[blas1]@@. "
                       "@@latex:\\xrefc{7.24.6}@@@@html:See also: ISO C, 7.24.6@@"));
    CHECK(out.contains("An @@latex:\\impldef{what}@@@@html:implementation-defined@@ "));
    CHECK(out.contains("@@latex:\\ntbs{}@@@@html:<span style=\"font-variant: small-caps\">ntbs</span>@@"));
    CHECK(out.contains("@@latex:\\term{valid \\tcode{T}}@@@@html:<i>valid <code>T</code></i>@@"));
    CHECK(out.contains("@@latex:\\Fundescx{Effects}@@@@html:<i>Effects</i>@@"));
}

TEST_CASE("org - value_or golden") {
    SpecItem item;
    // Dropped, per design §8 — asserted below by the absence of any index text.
    item.decl.index.push_back({IndexKind::Member, "value_or", "optional"});
    item.decl.signatures.push_back(
        {"template<class U = remove_cv_t<T>> constexpr remove_cv_t<T> value_or(U&& v) const &;", {}});

    DescriptionElement mandates;
    mandates.kind = ElementKind::Mandates;
    mandates.body.push_back(
        beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{CodeInline{{"is_copy_constructible_v<T>", {}}},
                                                                        TextInline{" is "},
                                                                        CodeInline{{"true", {}}},
                                                                        TextInline{" and "},
                                                                        CodeInline{{"is_convertible_v<U, T>", {}}},
                                                                        TextInline{" is "},
                                                                        CodeInline{{"true", {}}},
                                                                        TextInline{"."}}});
    item.descr.elements.push_back(std::move(mandates));

    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(
        EquivalentTo{{"return has_value() ? **this : static_cast<remove_cv_t<T>>(std::forward<U>(v));", {}}});
    item.descr.elements.push_back(std::move(effects));

    const std::string expected = framed(
        R"(#+begin_itemdecl
template<class U = remove_cv_t<T>> constexpr remove_cv_t<T> value_or(U&& v) const &;
#+end_itemdecl

#+begin_pnum
/Mandates/: ~is_copy_constructible_v<T>~ is ~true~ and ~is_convertible_v<U, T>~ is ~true~.
#+end_pnum

#+begin_pnum
/Effects/: Equivalent to:

#+begin_codeblock
return has_value() ? **this : static_cast<remove_cv_t<T>>(std::forward<U>(v));
#+end_codeblock
#+end_pnum
)");

    CHECK(org::render_to_string(item) == expected);
}

// --- the shared-convention claim -------------------------------------------

// The reason `draft_span_*` lives in backend/draft_spans.hpp. An
// org code block is exported to the draft's `\begin{itemdecl}`, where
// `escapechar=@` is in force, so the escape is not "org's" at all.
TEST_CASE("org - a span in a code block uses the draft's own @...@ escape") {
    SpecItem item;
    // "VAL" is the sentinel occupying the exposition-only name's byte range.
    item.decl.signatures.push_back({"T VAL;", {{2, 5, SpanKind::ExposId, "val"}}});

    const std::string out = org::render_to_string(item);
    CHECK(out.find("T @\\exposid{val}@;") != std::string::npos);
    // And the escape is literally the shared function's output, not a
    // lookalike -- if latex.cpp's convention ever changes, this moves with it.
    CHECK(out.find(backend::draft_span_codeblock({2, 5, SpanKind::ExposId, "val"}, "VAL")) != std::string::npos);
}

TEST_CASE("org - a see-below span in a code block") {
    SpecItem item;
    item.decl.signatures.push_back({"SEEBELOW f();", {{0, 8, SpanKind::SeeBelow, ""}}});

    CHECK(org::render_to_string(item).find("@\\seebelow@ f();") != std::string::npos);
}

TEST_CASE("org - an implementation-defined span in a code block") {
    SpecItem item;
    item.decl.signatures.push_back(
        {"using iterator = implementation-defined;", {{17, 39, SpanKind::ImplDefined, ""}}});

    CHECK(org::render_to_string(item).find("using iterator = @\\impdef@;") != std::string::npos);
}

TEST_CASE("org - a placeholder span in a code block") {
    SpecItem item;
    item.decl.signatures.push_back({"void f(PH);", {}});
    item.decl.signatures.back().spans.push_back({7, 9, SpanKind::Placeholder, "unspecified"});

    CHECK(org::render_to_string(item).find("void f(@\\placeholder{unspecified}@);") != std::string::npos);
}

// In a code block the bytes are the draft's, so these are the LaTeX backend's
// own escapes; in prose the export snippet carries the draft's macros to LaTeX
// and their look to HTML.
TEST_CASE("org - a cv-qualifier span and an optional span, in a code block and in prose") {
    const beman::specgen::ir::CodeText code{
        "R(G::*)(A...) cv2 & noexcept(E)", {{14, 17, SpanKind::CvQualifier, "cv2"}, {18, 19, SpanKind::Optional, ""}}};
    SpecItem item;
    item.decl.signatures.push_back(code);
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"Of the form "}, CodeInline{code}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = org::render_to_string(item);
    CHECK(out.contains("R(G::*)(A...) @\\cvqual{cv2}@ @\\opt{\\&}@ noexcept(E)\n"));
    CHECK(out.contains(
        "Of the form @@latex:\\tcode{R(G::*)(A...) \\cvqual{cv2} \\opt{\\&} noexcept(E)}@@"
        "@@html:<code>R(G::*)(A...) <var>cv2</var> &amp;<sub><var>opt</var></sub> noexcept(E)</code>@@."));
}

// Mathematics inside code (issue #311): the draft's own bytes in a block and in
// the LaTeX snippet; in HTML a variable is italic and a subscript is a
// subscript, a name in italics and a number upright.
TEST_CASE("org - code as a subscript is the draft's mathematics, and upright in HTML") {
    SpecItem item;
    item.descr.leading    = {BodyParagraph{
        {CodeInline{{"i_x", {{0, 1, SpanKind::MathVariable, "i"}, {1, 3, SpanKind::CodeSubscript, "x"}}}}}}};
    const std::string out = org::render_to_string(item);
    CHECK(out.contains("@@latex:\\tcode{$i_\\tcode{x}$}@@"));
    CHECK(out.contains("<var>i</var><sub>x</sub>"));
}

TEST_CASE("org - a math variable and a subscript in code") {
    const beman::specgen::ir::CodeText code{
        "get<i>(T_i, T_1)",
        {{4, 5, SpanKind::MathVariable, "i"}, {8, 10, SpanKind::Subscript, "i"}, {13, 15, SpanKind::Subscript, "1"}}};
    SpecItem item;
    item.decl.signatures.push_back(code);
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"The element "}, CodeInline{code}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = org::render_to_string(item);
    CHECK(out.contains("get<@$i$@>(T@$_i$@, T@$_1$@)\n"));
    CHECK(out.contains("The element @@latex:\\tcode{get<$i$>(T$_i$, T$_1$)}@@"
                       "@@html:<code>get&lt;<var>i</var>&gt;(T<sub><var>i</var></sub>, T<sub>1</sub>)</code>@@."));
}

// The rest of the mathematics the importer reads in code (issue #327): the
// LaTeX snippet is the draft's own text, one run of mathematics for a subscript
// and what it is on, and the HTML has the dots and the subscripts.
TEST_CASE("org - an ellipsis, and a subscript on code the draft put inside the mathematics") {
    using beman::specgen::ir::LayoutHint;
    using beman::specgen::ir::LayoutHintKind;
    const beman::specgen::ir::CodeText code{"T_i, ..., r_K",
                                            {{1, 3, SpanKind::Subscript, "i"},
                                             {5, 8, SpanKind::Ellipsis, ""},
                                             {10, 11, SpanKind::MathVariable, "r"},
                                             {11, 13, SpanKind::Subscript, "K"}},
                                            {},
                                            {LayoutHint{0, LayoutHintKind::MathOpen, false}}};
    SpecItem                           item;
    DescriptionElement                 remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"See "}, CodeInline{code}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    CHECK(org::render_to_string(item).contains(
        "See @@latex:\\tcode{$\\tcode{T}_i$, $\\dotsc$, $r_K$}@@"
        "@@html:<code>T<sub><var>i</var></sub>, ..., <var>r</var><sub><var>K</var></sub></code>@@."));
}

// The draft's tie (issue #312): org's entity for a no-break space in running
// text, which exports to `~` and to `&nbsp;`; in a code inline's LaTeX snippet
// the draft's own `~`, and in its HTML a space.
TEST_CASE("org - a tie in running text is the no-break space entity") {
    using beman::specgen::ir::LayoutHintKind;
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{
        TextInline{"Within subclause ", {{16, LayoutHintKind::Tie}}},
        CodeInline{{"x", {{0, 1, SpanKind::ExposId, "x"}}}},
        TextInline{", "},
        CodeInline{{"R(*)(G) noexcept", {{8, 16, SpanKind::Optional, ""}}, {}, {{7, LayoutHintKind::Tie}}}},
        TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = org::render_to_string(item);
    CHECK(out.contains("Within subclause\\nbsp{}@@latex:\\exposid{x}@@"));
    CHECK(out.contains("@@latex:\\tcode{R(*)(G)~\\opt{noexcept}}@@"
                       "@@html:<code>R(*)(G) noexcept<sub><var>opt</var></sub></code>@@."));
}

// The LaTeX backend's Ref exception, inherited rather than re-decided:
// `texcl=true` is set in
// the shared `\lstset`, so it holds inside `codeblock` and `itemdecl` alike and
// a `//` comment in either is already in TeX mode. This is the one span kind
// the draft writes bare -- and where the mpark backend wraps unconditionally,
// this backend must not, because it really is emitting into that environment.
TEST_CASE("org - a ref span in a synopsis group comment is bare, not @-escaped") {
    Document doc;
    doc.nodes.push_back(Synopsis{
        .name   = "optional",
        .code   = {"class optional {\n  // [optional.ctor], constructors\n  optional();\n};",
                   {{22, 37, SpanKind::Ref, "optional.ctor"}}},
        .roster = {},
    });

    const std::string out = org::render_to_string(doc);
    CHECK(out.find("// \\ref{optional.ctor}, constructors") != std::string::npos);
    CHECK(out.find("@\\ref{") == std::string::npos);
    // The parenthesized form belongs to RefInline, in prose, and must not
    // leak into a comment.
    CHECK(out.find("\\iref{") == std::string::npos);
}

// --- prose: org, except where org cannot say it ----------------------------

TEST_CASE("org - a span-free code inline is org's own code markup") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"Returns "}, CodeInline{{"has_value()", {}}}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = org::render_to_string(item);
    CHECK(out.find("Returns ~has_value()~.") != std::string::npos);
    // No LaTeX at all for the ordinary case -- that is what makes this an org
    // backend rather than a LaTeX one wearing org headings.
    CHECK(out.find("@@latex:") == std::string::npos);
}

// `@...@` is a *listings* option and is inert out in prose, so a span there
// cannot use the code-block spelling. It leaves org instead. The payload is
// the draft's own prose rendering, shared with the LaTeX backend.
TEST_CASE("org - a whole-span code inline becomes a latex export snippet") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{CodeInline{{"VAL", {{0, 3, SpanKind::ExposId, "val"}}}}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = org::render_to_string(item);
    // Bare `\exposid`, not `\tcode{\exposid{...}}`: the macro already sets the
    // code font. This is the whole-span rule the LaTeX backend applies, and it
    // applies here because the snippet's contents *are* draft LaTeX -- the
    // opposite of the mpark backend, whose twin case asserts no such shortcut.
    CHECK(out.find("@@latex:\\exposid{val}@@@@html:<code><var>val</var></code>@@") != std::string::npos);
    CHECK(out.find("\\tcode{") == std::string::npos);
}

TEST_CASE("org - a partially-spanned code inline keeps its tcode wrapper") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{
        TextInline{"Equivalent to "}, CodeInline{{"x.VAL", {{2, 5, SpanKind::ExposId, "val"}}}}}});
    item.descr.elements.push_back(std::move(remarks));

    CHECK(org::render_to_string(item).find(
              "Equivalent to @@latex:\\tcode{x.\\exposid{val}}@@@@html:<code>x.<var>val</var></code>@@") !=
          std::string::npos);
}

// Org has no escape for a literal `~` inside `~...~`, and C++ spells two real
// things with it. Such an inline takes the export-snippet route the spanned
// ones take, which is why this costs no extra branch.
TEST_CASE("org - a code inline containing a tilde falls back to a snippet") {
    SpecItem           item;
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"Calls "}, CodeInline{{"~optional()", {}}}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(effects));

    const std::string out = org::render_to_string(item);
    CHECK(out.find("Calls @@latex:\\tcode{\\textasciitilde{}optional()}@@@@html:<code>~optional()</code>@@.") !=
          std::string::npos);
    // The naive rendering would have closed org's code run at the second
    // character and spilled the rest into prose.
    CHECK(out.find("~~optional()~") == std::string::npos);
}

TEST_CASE("org - inline LaTeX snippets escape literals around semantic spans") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{CodeInline{{"&VAL_", {{1, 4, SpanKind::ExposId, "value-name"}}}}}}};
    const auto out     = org::render_to_string(item);
    CHECK(out.find(R"(@@latex:\tcode{\&\exposid{value-name}_}@@@@html:<code>&amp;<var>value-name</var>_</code>@@)") !=
          std::string::npos);
}

TEST_CASE("org - a RefInline links to the draft or a proposed clause") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"See "}, RefInline{"optional.general"}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    CHECK(org::render_to_string(item).find(
              "See "
              "([[https://eel.is/c++draft/"
              "optional.general][@@html:[optional.general]@@@@latex:{[}optional.general{]}@@]]).") !=
          std::string::npos);
    CHECK(org::render_to_string(item, {.new_roots = {"optional"}})
              .find("See ([[#optional.general][@@html:[optional.general]@@@@latex:{[}optional.general{]}@@]]).") !=
          std::string::npos);
}

TEST_CASE("org - stable references do not rewrite code or authored text") {
    SpecItem           item;
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(EquivalentTo{{"std::apply([](auto... xs) { return (... + xs); }, t[0]);", {}}});
    item.descr.elements.push_back(std::move(effects));

    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{
        TextInline{"Authored ([[https://example.com][link]]) stays; unmatched ([ stays too."}}});
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"See "}, RefInline{"optional.general"}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = org::render_to_string(item);
    CHECK(out.find("std::apply([](auto... xs) { return (... + xs); }, t[0]);") != std::string::npos);
    CHECK(out.find("Authored ([[https://example.com][link]]) stays; unmatched ([ stays too.") != std::string::npos);
    CHECK(out.find("#+end_codeblock") != std::string::npos);
    CHECK(out.find("([[https://eel.is/c++draft/optional.general]") != std::string::npos);
}

TEST_CASE("org - a concept reference is code font") {
    SpecItem           item;
    DescriptionElement constraints;
    constraints.kind = ElementKind::Constraints;
    constraints.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{
        CodeInline{{"T", {}}}, TextInline{" models "}, ConceptRef{"copy_constructible"}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(constraints));

    CHECK(org::render_to_string(item).find("~T~ models ~copy_constructible~.") != std::string::npos);
}

// --- elements ---------------------------------------------------------------

TEST_CASE("org - every element kind renders as its draft label, in italics") {
    for (int i = 0; i <= static_cast<int>(ElementKind::Default); ++i) {
        const auto         kind = static_cast<ElementKind>(i);
        SpecItem           item;
        DescriptionElement element;
        element.kind = kind;
        element.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"x."}}});
        item.descr.elements.push_back(std::move(element));

        const std::string label = '/' + std::string(backend::element_label(kind)) + "/: x.";
        CHECK(org::render_to_string(item).find(label) != std::string::npos);
    }
}

// The three kinds where the draft's label is not the macro spelling -- the
// reason `element_label` exists rather than `ir::element_name` being reused.
TEST_CASE("org - the labels that differ from the macro name") {
    SpecItem           item;
    DescriptionElement expects;
    expects.kind = ElementKind::Expects;
    expects.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"x."}}});
    item.descr.elements.push_back(std::move(expects));

    const std::string out = org::render_to_string(item);
    CHECK(out.find("/Preconditions/: x.") != std::string::npos);
    CHECK(out.find("/expects/") == std::string::npos);
}

TEST_CASE("org - a multi-paragraph element repeats the number but not the label") {
    SpecItem           item;
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"First."}}});
    effects.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"Second."}}});
    item.decl.signatures.push_back({"int f();", {}});
    item.descr.elements.push_back(std::move(effects));

    const std::string expected = framed(R"(#+begin_itemdecl
int f();
#+end_itemdecl

#+begin_pnum
/Effects/: First.
#+end_pnum

#+begin_pnum
Second.
#+end_pnum
)");
    CHECK(org::render_to_string(item) == expected);
}

TEST_CASE("org - an itemize with no lead-in prose carries the label") {
    SpecItem           item;
    DescriptionElement constraints;
    constraints.kind = ElementKind::Constraints;
    constraints.body.push_back(Itemize{{{TextInline{"one,"}}, {TextInline{"two."}}}});
    item.decl.signatures.push_back({"int f();", {}});
    item.descr.elements.push_back(std::move(constraints));

    const std::string expected = framed(R"(#+begin_itemdecl
int f();
#+end_itemdecl

#+begin_pnum
/Constraints/:

- one,
- two.
#+end_pnum
)");
    CHECK(org::render_to_string(item) == expected);
}

TEST_CASE("org - an itemize with lead-in prose stays in that paragraph") {
    SpecItem           item;
    DescriptionElement constraints;
    constraints.kind = ElementKind::Constraints;
    constraints.body.push_back(
        beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"All of:"}}});
    constraints.body.push_back(Itemize{{{TextInline{"one."}}}});
    item.descr.elements.push_back(std::move(constraints));

    CHECK(org::render_to_string(item).find("/Constraints/: All of:\n\n- one.\n") != std::string::npos);
}

TEST_CASE("org - a further paragraph directly after an item's text stands apart from it") {
    SpecItem           item;
    DescriptionElement constraints;
    constraints.kind = ElementKind::Constraints;
    constraints.body.push_back(Itemize{{beman::specgen::ir::ListItem{
        {TextInline{"one."}}, {beman::specgen::ir::BodyParagraph{{TextInline{"two."}}}}}}});
    item.descr.elements.push_back(std::move(constraints));

    CHECK(org::render_to_string(item).contains("- one.\n\n  two.\n"));
}

TEST_CASE("org - same-kind authored itemizes concatenate") {
    SpecItem           item;
    DescriptionElement first;
    first.kind = ElementKind::Constraints;
    first.body.push_back(Itemize{{{TextInline{"one,"}}}});
    DescriptionElement second;
    second.kind = ElementKind::Constraints;
    second.body.push_back(Itemize{{{TextInline{"two."}}}});
    item.descr.elements = {std::move(first), std::move(second)};

    const std::string out = org::render_to_string(item);
    CHECK(out.find("- one,\n- two.\n") != std::string::npos);
}

TEST_CASE("org - an authored two-dimensional table is a named native table") {
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(Table2D{
        .stable_name = "optional.assign.copy",
        .caption     = {CodeInline{{"operator=", {}}}, TextInline{" effects"}},
        .column1     = {TextInline{"has | value"}},
        .column2     = {TextInline{"has no value"}},
        .rows        = {Table2DRow{.header = {CodeInline{{"rhs", {}}}},
                                   .cell1  = {TextInline{"assigns"}},
                                   .cell2  = {TextInline{"initializes"}}},
                        Table2DRow{.header = {TextInline{"empty"}},
                                   .cell1  = {TextInline{"destroys"}},
                                   .cell2  = {TextInline{"no effect"}}}},
    });
    SpecItem item;
    item.decl.signatures.push_back({"void f();", {}});
    DescriptionElement second                                          = effects;
    body_test::first<beman::specgen::ir::Table2D>(second)->stable_name = "optional.assign.second";
    item.descr.elements.push_back(std::move(effects));
    item.descr.elements.push_back(std::move(second));

    const std::string out = org::render_to_string(item);
    CHECK(out.find("/Effects/:\n\n"
                   "#+name: optional.assign.copy\n"
                   "#+caption: ~operator=~ effects\n"
                   "#+ATTR_WG21: :columns 18 36 36\n"
                   "| | has \\vert{} value | has no value |\n"
                   "|-\n"
                   "| ~rhs~ | assigns | initializes |\n"
                   "| empty | destroys | no effect |\n") != std::string::npos);
    const auto first_table  = out.find("#+name: optional.assign.copy\n");
    const auto second_table = out.find("#+name: optional.assign.second\n");
    REQUIRE(first_table != std::string::npos);
    REQUIRE(second_table != std::string::npos);
    CHECK(first_table < second_table);
    CHECK(out.find("#+ATTR_WG21: :columns 18 36 36", first_table) != std::string::npos);
}

TEST_CASE("org - an authored flat two-column table is a named native table") {
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(Table1D{
        .stable_name = "demo.errors.tab",
        .caption     = {CodeInline{{"whatwg_error", {}}}, TextInline{" meanings"}},
        .column1     = {TextInline{"Constant | ish"}},
        .column2     = {TextInline{"Meaning"}},
        .rows = {Table1DRow{.cell1 = {CodeInline{{"invalid_byte", {}}}}, .cell2 = {TextInline{"bad byte"}}},
                 Table1DRow{.cell1 = {CodeInline{{"truncated_sequence", {}}}}, .cell2 = {TextInline{"short read"}}}},
    });
    SpecItem item;
    item.decl.signatures.push_back({"enum class whatwg_error { invalid_byte, truncated_sequence };", {}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = org::render_to_string(item);
    CHECK(out.find("/Remarks/:\n\n"
                   "#+name: demo.errors.tab\n"
                   "#+caption: ~whatwg_error~ meanings\n"
                   "#+ATTR_WG21: :columns 25 67\n"
                   "| Constant \\vert{} ish | Meaning |\n"
                   "|-\n"
                   "| ~invalid_byte~ | bad byte |\n"
                   "| ~truncated_sequence~ | short read |\n") != std::string::npos);
}

// A derived element and its authored twin are one description, so the
// label is emitted once -- the third backend to implement that fold.
TEST_CASE("org - adjacent same-kind elements share one label") {
    SpecItem           item;
    DescriptionElement derived;
    derived.kind    = ElementKind::Mandates;
    derived.derived = true;
    derived.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"Derived."}}});
    DescriptionElement authored;
    authored.kind = ElementKind::Mandates;
    authored.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"Authored."}}});
    item.descr.elements.push_back(std::move(derived));
    item.descr.elements.push_back(std::move(authored));

    const std::string out = org::render_to_string(item);
    CHECK(out.find(pnum("/Mandates/: Derived.\n") + "\n" + pnum("Authored.\n")) != std::string::npos);
    // Once, not twice.
    CHECK(out.find("/Mandates/", out.find("/Mandates/") + 1) == std::string::npos);
}

TEST_CASE("org - grouped overloads share one itemdecl block") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    item.decl.signatures.push_back({"int f(int);", {}});

    CHECK(org::render_to_string(item) == framed("#+begin_itemdecl\nint f();\nint f(int);\n#+end_itemdecl\n"));
}

TEST_CASE("org - a decl with no description emits only its itemdecl") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});

    CHECK(org::render_to_string(item) == framed("#+begin_itemdecl\nint f();\n#+end_itemdecl\n"));
}

TEST_CASE("org - a description with no declaration emits no itemdecl block") {
    // A class's own wording (design §6): an itemdescr with no itemdecl. An
    // empty itemdecl block would be the blank box design §9 rejects on a
    // synopsis.
    SpecItem item;
    item.descr.elements.push_back(
        body_test::element(ElementKind::Remarks, {{TextInline{"A defined class's own description."}}}, {}));

    const std::string out = org::render_to_string(item);
    CHECK(out.find("itemdecl") == std::string::npos);
    CHECK(out == framed(pnum("/Remarks/: A defined class's own description.\n")));
}

TEST_CASE("org - index entries are dropped") {
    SpecItem item;
    item.decl.signatures.push_back(
        {"optional value;", {{0, 8, SpanKind::LibraryIndex, ""}, {9, 14, SpanKind::LibraryIndex, "optional"}}});
    item.decl.index.push_back({IndexKind::Global, "optional", ""});
    item.decl.index.push_back({IndexKind::Member, "value", "optional"});

    // Unlike the mpark backend this one *could* emit `\indexlibrary` and have
    // it work, since the draft's index machinery is loaded -- so this is a
    // policy about paper fragments, and worth pinning as one.
    const std::string out = org::render_to_string(item);
    CHECK(out.find("index") == std::string::npos);
    CHECK(out.find("optional value;") != std::string::npos);
}

// --- documents --------------------------------------------------------------

TEST_CASE("org - document with sections, synopsis, and free prose") {
    Document doc;
    Section  sec;
    sec.stable_name = "optional.observe";
    sec.title       = "Observers";
    sec.children.push_back(
        Synopsis{.name = {}, .code = {"constexpr bool has_value() const noexcept;", {}}, .roster = {}});
    sec.children.push_back(FreeParagraph{{TextInline{"A program that instantiates it is ill-formed."}}});

    Section nested;
    nested.stable_name = "optional.observe.deep";
    nested.title       = "Deeper";
    sec.children.push_back(std::move(nested));
    doc.nodes.push_back(std::move(sec));

    // A nested section descends one outline level.  The fragment carries its
    // wording range and the free paragraph carries its paragraph marker.
    const std::string expected = framed(
        R"(** Observers [optional.observe]
:PROPERTIES:
:CUSTOM_ID: optional.observe
:UNNUMBERED: t
:WG21_WORDING: t
:END:

#+begin_codeblock
constexpr bool has_value() const noexcept;
#+end_codeblock

#+begin_pnum
A program that instantiates it is ill-formed.
#+end_pnum

*** Deeper [optional.observe.deep]
:PROPERTIES:
:CUSTOM_ID: optional.observe.deep
:UNNUMBERED: t
:END:
)");
    CHECK(org::render_to_string(doc) == expected);
}

TEST_CASE("org - base heading level is an option") {
    Document doc;
    Section  sec;
    sec.stable_name = "optional.ctor";
    sec.title       = "Constructors";
    doc.nodes.push_back(std::move(sec));

    CHECK(org::render_to_string(doc, {.base_heading_level = 4}) ==
          framed("**** Constructors [optional.ctor]\n:PROPERTIES:\n:CUSTOM_ID: optional.ctor\n:UNNUMBERED: "
                 "t\n:WG21_WORDING: t\n:END:\n"));
}

TEST_CASE("org - code names in section titles use org markup") {
    Document doc;
    Section  sec;
    sec.stable_name = "optional.ctor";
    sec.title       = "Class `optional` constructors";
    doc.nodes.push_back(std::move(sec));

    CHECK(org::render_to_string(doc) ==
          framed("** Class ~optional~ constructors [optional.ctor]\n:PROPERTIES:\n:CUSTOM_ID: "
                 "optional.ctor\n:UNNUMBERED: t\n:WG21_WORDING: t\n:END:\n"));
}

// Unlike the mpark backend there is no cap: markdown stops at six heading
// levels and org does not, so a deep document keeps descending.
TEST_CASE("org - outline level is not capped at six") {
    Document doc;
    Section  sec;
    sec.stable_name = "deep";
    doc.nodes.push_back(std::move(sec));

    CHECK(org::render_to_string(doc, {.base_heading_level = 8}) ==
          framed("******** [deep]\n:PROPERTIES:\n:CUSTOM_ID: deep\n:UNNUMBERED: t\n:WG21_WORDING: t\n:END:\n"));
}

// The base moves the *origin*, not the descent: at any base a nested section
// is still one star deeper than its parent. Issue #97 is what happens when the
// origin cannot be moved -- a paper's generated clauses come out as siblings
// of its own prose sections rather than as children of the heading that
// introduces them.
TEST_CASE("org - a nested section descends from a non-default base") {
    Document doc;
    Section  outer;
    outer.stable_name = "transcode";
    outer.title       = "Transcoding";
    Section inner;
    inner.stable_name = "transcode.errors";
    inner.title       = "Error types";
    Section deepest;
    deepest.stable_name = "transcode.errors.enum";
    deepest.title       = "Enumerators";
    inner.children.push_back(std::move(deepest));
    outer.children.push_back(std::move(inner));
    doc.nodes.push_back(std::move(outer));

    const std::string expected = framed(
        R"(*** Transcoding [transcode]
:PROPERTIES:
:CUSTOM_ID: transcode
:UNNUMBERED: t
:WG21_WORDING: t
:END:

**** Error types [transcode.errors]
:PROPERTIES:
:CUSTOM_ID: transcode.errors
:UNNUMBERED: t
:END:

***** Enumerators [transcode.errors.enum]
:PROPERTIES:
:CUSTOM_ID: transcode.errors.enum
:UNNUMBERED: t
:END:
)");
    CHECK(org::render_to_string(doc, {.base_heading_level = 3}) == expected);
}

TEST_CASE("org - a titleless section emits no double space") {
    Document doc;
    Section  sec;
    sec.stable_name = "optional.ctor";
    doc.nodes.push_back(std::move(sec));

    CHECK(
        org::render_to_string(doc) ==
        framed(
            "** [optional.ctor]\n:PROPERTIES:\n:CUSTOM_ID: optional.ctor\n:UNNUMBERED: t\n:WG21_WORDING: t\n:END:\n"));
}

// Keywords, rather than a greater block, can span Org headlines.  The
// exporters translate this range to the target's wording container.
TEST_CASE("org - rootless nodes need no wording wrapper") {
    Document doc;
    SpecItem first;
    first.decl.signatures.push_back({"int f();", {}});
    SpecItem second;
    second.decl.signatures.push_back({"int g();", {}});
    doc.nodes.push_back(std::move(first));
    doc.nodes.push_back(std::move(second));

    const std::string out = org::render_to_string(doc);
    CHECK(out == framed("#+begin_itemdecl\nint f();\n#+end_itemdecl\n\n#+begin_itemdecl\nint g();\n#+end_itemdecl\n"));
}

TEST_CASE("org - a synopsis is a codeblock, an itemdecl is an itemdecl") {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "optional", .code = {"template<class T> class optional;", {}}, .roster = {}});

    CHECK(org::render_to_string(doc) ==
          framed("#+begin_codeblock\ntemplate<class T> class optional;\n#+end_codeblock\n"));
}

TEST_CASE("org - paper mode marks additions and numbers one item") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    item.descr.elements.push_back(body_test::element(ElementKind::Effects, {{TextInline{"Does a thing."}}}, {}));

    const std::string out = org::render_to_string(item, {.paper_mode = true});
    CHECK(out.starts_with("#+begin_addedblock\n"));
    CHECK(out.find("#+begin_pnum x\n/Effects/: Does a thing.") != std::string::npos);
    CHECK(out.ends_with("#+end_addedblock\n"));
}

TEST_CASE("org - paper mode numbers across added section roots") {
    Document doc;
    for (const char* name : {"first", "second"}) {
        Section sec;
        sec.stable_name = name;
        sec.title       = name;
        SpecItem item;
        item.descr.elements.push_back(
            body_test::element(ElementKind::Effects, {{TextInline{"One."}}, {TextInline{"Two."}}}, {}));
        sec.children.push_back(std::move(item));
        doc.nodes.push_back(std::move(sec));
    }

    const std::string out = org::render_to_string(doc, {.paper_mode = true});
    CHECK(out.find(":WG21_CHANGE: add") != std::string::npos);
    for (const char* label : {"x", "x+1", "x+2", "x+3"}) {
        const std::string marker = std::string("#+begin_pnum ") + label + "\n";
        CHECK(out.find(marker) != std::string::npos);
        CHECK(out.find(marker) == out.rfind(marker));
    }
}

TEST_CASE("org - paper mode wraps a bare synopsis") {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "gadget", .code = {"class gadget;", {}}, .roster = {}});
    CHECK(org::render_to_string(doc, {.paper_mode = true}) ==
          "#+begin_addedblock\n#+begin_codeblock\nclass gadget;\n#+end_codeblock\n#+end_addedblock\n");
}

// --- the wording diff's marks (docs/plans/wording-diff.md) -----------------

TEST_CASE("org - a changed prose run is an insert or delete link, a reference inside it the sref macro") {
    SpecItem item;
    item.decl.signatures.push_back({"void f();", {}});
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(
        BodyParagraph{{TextInline{"Sets "},
                       ChangedInline{Change::Removed, {CodeInline{{"x", {}}}}},
                       ChangedInline{Change::Added,
                                     {CodeInline{{"y", {}}}, TextInline{" (see "}, RefInline{"a.b"}, TextInline{")"}}},
                       TextInline{"."}}});
    item.descr.elements.push_back(std::move(effects));
    const std::string out = org::render_to_string(item);
    CHECK(out.find("/Effects/: Sets [[delete:][~x~]][[insert:][~y~ (see {{{sref(a.b)}}})]].\n") != std::string::npos);
}

// A span inside the run has its own `@` delimiters, the nested escape wg21org
// reads (issue #413); the LaTeX backend writes the bare macro there.
TEST_CASE("org - a changed run of code is the draft's escape, with a span in it nested in its own") {
    Synopsis synopsis;
    synopsis.code = CodeText{
        "T VAL;\nU w;", {{2, 5, SpanKind::ExposId, "val"}}, {{0, 6, Change::Added}, {7, 11, Change::Removed}}};
    Document doc;
    doc.nodes.push_back(synopsis);
    CHECK(org::render_to_string(doc) ==
          "#+begin_codeblock\n@\\added{T @\\exposid{val}@;}@\n@\\removed{U w;}@\n#+end_codeblock\n");
}

TEST_CASE("org - a marked section says so in its properties, a marked leaf in a block, added pnums take labels") {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "g", .code = {"class g;", {}}, .roster = {}, .change = Change::Added});
    doc.nodes.push_back(Section{"g.r", "R", {FreeParagraph{{TextInline{"Gone."}}}}, Change::Removed});
    doc.nodes.push_back(Section{
        "g.s", "S", {FreeParagraph{{TextInline{"Kept."}}}, FreeParagraph{{TextInline{"New."}}, Change::Added}}});
    CHECK(org::render_to_string(doc) ==
          "#+begin_addedblock\n#+begin_codeblock\nclass g;\n#+end_codeblock\n#+end_addedblock\n"
          "\n"
          "** R [g.r]\n:PROPERTIES:\n:CUSTOM_ID: g.r\n:UNNUMBERED: t\n:WG21_WORDING: t\n:WG21_CHANGE: rm\n:END:\n\n"
          "#+begin_pnum\nGone.\n#+end_pnum\n"
          "\n"
          "** S [g.s]\n:PROPERTIES:\n:CUSTOM_ID: g.s\n:UNNUMBERED: t\n:WG21_WORDING: t\n:END:\n\n"
          "#+begin_pnum\nKept.\n#+end_pnum\n\n"
          "#+begin_addedblock\n#+begin_pnum x\nNew.\n#+end_pnum\n#+end_addedblock\n");
}

TEST_CASE("org - paper mode is every top-level node marked added") {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "g", .code = {"class g;", {}}, .roster = {}});
    doc.nodes.push_back(Section{"g.s", "S", {FreeParagraph{{TextInline{"P."}}}}});
    Document marked;
    marked.nodes            = all_marked(doc.nodes, Change::Added);
    const std::string paper = org::render_to_string(doc, {.paper_mode = true});
    CHECK(org::render_to_string(marked) == paper);
    CHECK(paper ==
          "#+begin_addedblock\n#+begin_codeblock\nclass g;\n#+end_codeblock\n#+end_addedblock\n"
          "\n"
          "** S [g.s]\n:PROPERTIES:\n:CUSTOM_ID: g.s\n:UNNUMBERED: t\n:WG21_WORDING: t\n:WG21_CHANGE: add\n:END:\n\n"
          "#+begin_pnum x\nP.\n#+end_pnum\n");
}

TEST_CASE("org - merged bodies preserve list continuations and table positions") {
    SpecItem           item;
    DescriptionElement first;
    first.kind = ElementKind::Effects;
    first.body = {
        BodyParagraph{{TextInline{"Before the list."}}},
        Itemize{{{TextInline{"List entry."}}}},
        BodyParagraph{{TextInline{"After the list."}}, true},
        Table1D{.stable_name = "first.table",
                .caption     = {TextInline{"First table."}},
                .column1     = {TextInline{"Key"}},
                .column2     = {TextInline{"Value"}},
                .rows        = {Table1DRow{{TextInline{"one"}}, {TextInline{"two"}}}}},
    };
    DescriptionElement second;
    second.kind = ElementKind::Effects;
    second.body = {
        BodyParagraph{{TextInline{"Before the second table."}}},
        Table1D{.stable_name = "second.table",
                .caption     = {TextInline{"Second table."}},
                .column1     = {TextInline{"Key"}},
                .column2     = {TextInline{"Value"}},
                .rows        = {Table1DRow{{TextInline{"three"}}, {TextInline{"four"}}}}},
    };
    item.descr.elements     = {std::move(first), std::move(second)};
    const auto out          = org::render_to_string(item);
    const auto lead         = out.find("Before the list.");
    const auto entry        = out.find("List entry.");
    const auto continuation = out.find("After the list.");
    const auto table        = out.find("First table.");
    const auto next         = out.find("Before the second table.");
    const auto last         = out.find("Second table.");
    REQUIRE(last != std::string::npos);
    CHECK(lead < entry);
    CHECK(entry < continuation);
    CHECK(continuation < table);
    CHECK(table < next);
    CHECK(next < last);
    CHECK(out.find("List entry.\n\nAfter the list.") != std::string::npos);
}

TEST_CASE("org - a braced title macro renders as heading code") {
    Document doc;
    doc.nodes.push_back(Section{"gadget.class", R"(Class \tcode{gadget})", {}});
    const auto out = org::render_to_string(doc);
    CHECK(out.find(R"(Class ~gadget~)") != std::string::npos);
}

TEST_CASE("org - a marked opening block closes its whole pnum, a continuation just itself") {
    SpecItem item;
    item.decl.signatures.push_back({"void f();", {}});
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body = {
        BodyParagraph{{TextInline{"Kept."}}},
        Itemize{{{TextInline{"new item"}}}, Change::Added},
        BodyParagraph{{TextInline{"New."}}, false, Change::Added},
    };
    item.descr.elements.push_back(std::move(effects));
    CHECK(org::render_to_string(item) == "#+begin_itemdecl\nvoid f();\n#+end_itemdecl\n\n"
                                         "#+begin_pnum\n/Effects/: Kept.\n\n"
                                         "#+begin_addedblock\n- new item\n#+end_addedblock\n#+end_pnum\n\n"
                                         "#+begin_addedblock\n#+begin_pnum x\nNew.\n#+end_pnum\n#+end_addedblock\n");
}

TEST_CASE("org - an elided paragraph is the ellipsis outside any pnum") {
    Document doc;
    doc.nodes.push_back(Section{
        "g.s", "S", {FreeParagraph{{TextInline{"hidden"}}, Change::Elided}, FreeParagraph{{TextInline{"Kept."}}}}});
    CHECK(org::render_to_string(doc) ==
          "** S [g.s]\n:PROPERTIES:\n:CUSTOM_ID: g.s\n:UNNUMBERED: t\n:WG21_WORDING: t\n:END:\n\n"
          "[…]\n\n#+begin_pnum\nKept.\n#+end_pnum\n");
}

// Issue #339: in HTML a math span is MathJax's, outside the `<code>`, an
// ordinal is a superscript, a subscript has its letters italic, and
// mathematics in running text puts only its code in `<code>`.
TEST_CASE("org - a math span, an ordinal, an expression subscript, and mathematics in running text") {
    using beman::specgen::ir::LayoutHint;
    using beman::specgen::ir::LayoutHintKind;
    beman::specgen::ir::CodeText math{"a[\\rho] + p_i-1",
                                      {{2, 6, SpanKind::Math, "\\rho"},
                                       {10, 11, SpanKind::MathVariable, "p"},
                                       {11, 15, SpanKind::Subscript, "i-1"}}};
    beman::specgen::ir::CodeText ordinal{"ith",
                                         {{0, 1, SpanKind::MathVariable, "i"}, {1, 3, SpanKind::Ordinal, "th"}}};
    beman::specgen::ir::CodeText coded{"T_i", {{1, 3, SpanKind::Subscript, "i"}}};
    coded.hints = {LayoutHint{0, LayoutHintKind::MathOpen, false}};
    SpecItem item;
    item.descr.leading    = {BodyParagraph{{CodeInline{math},
                                            TextInline{", the "},
                                            CodeInline{ordinal, true},
                                            TextInline{" of "},
                                            CodeInline{coded, true},
                                            TextInline{"."}}}};
    const std::string out = org::render_to_string(item);
    CHECK(out.contains("@@html:<code>a[</code>\\(\\rho\\)<code>] + <var>p</var><sub><var>i</var>-1</sub></code>@@"));
    CHECK(out.contains("the @@latex:$i^\\text{th}$@@@@html:<var>i</var><sup>th</sup>@@ of "
                       "@@latex:$\\tcode{T}_i$@@@@html:<code>T</code><sub><var>i</var></sub>@@."));
}

TEST_CASE("org - a range is the draft's macro in LaTeX and the code it prints as in HTML") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"In "},
                                         RangeInline{RangeKind::Closed, CodeText{"first", {}}, CodeText{"last", {}}},
                                         TextInline{"."}}}};
    CHECK(org::render_to_string(item).contains(
        "In @@latex:\\crange{first}{last}@@@@html:<code>[first, last]</code>@@."));
}

TEST_CASE("org - a grammar term and an adjective definition are the draft's macros, and italic words in HTML") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TermInline{{TextInline{"type-id"}}, TermRole::Grammar},
                                         TextInline{" "},
                                         adjective_definition(TextInline{"contiguous"}, {TextInline{"container"}})}}};
    const std::string out = org::render_to_string(item);
    CHECK(out.contains("@@latex:\\grammarterm{type-id}@@@@html:<i>type-id</i>@@"));
    CHECK(out.contains("@@latex:\\defnadj{contiguous}{container}@@@@html:<i>contiguous container</i>@@"));
}

TEST_CASE("org - mathematics is the draft's in LaTeX and MathJax's in HTML") {
    SpecItem item;
    item.descr.leading    = {BodyParagraph{{TextInline{"At most "},
                                            MathInline{"E(\\tcode{i}) \\le N \\log N"},
                                            TextInline{" steps, or "},
                                            MathInline{.tex = "\\bigoh{N}", .bare = true},
                                            TextInline{"."}}}};
    const std::string out = org::render_to_string(item);
    CHECK(out.contains("@@latex:$E(\\tcode{i}) \\le N \\log N$@@@@html:\\(E(\\mathtt{i}) \\le N \\log N\\)@@"));
    CHECK(out.contains("@@latex:\\bigoh{N}@@@@html:\\(\\mathcal{O}(N)\\)@@"));
}

TEST_CASE("org - a header is code, and the reference the draft prints after it") {
    SpecItem item;
    item.descr.leading    = {BodyParagraph{{TextInline{"The header "},
                                            HeaderInline{"vector", HeaderRole::Named, "vector.syn"},
                                            TextInline{" and "},
                                            HeaderInline{"new", HeaderRole::Defined, ""},
                                            TextInline{"."}}}};
    const std::string out = org::render_to_string(item);
    CHECK(out.contains("~<vector>~ ([[https://eel.is/c++draft/vector.syn]"));
    CHECK(out.contains(" and ~<new>~."));
}

TEST_CASE("org - a formula is the draft's environment in LaTeX and display mathematics in HTML") {
    SpecItem item;
    item.descr.leading = {Formula{"x.sum", "S = \\sum_i \\tcode{g.min()} \\cdot R^i"}};
    const auto out     = org::render_to_string(item);
    CHECK(out.contains("#+begin_export latex\n\\begin{formula}{x.sum}\nS = \\sum_i \\tcode{g.min()} \\cdot R^i\n"
                       "\\end{formula}\n#+end_export\n"));
    CHECK(out.contains("#+begin_export html\n<a id=\"eq:x.sum\"></a>\n"
                       "\\[S = \\sum_i \\mathtt{g.min()} \\cdot R^i \\tag{1}\\]\n#+end_export\n"));
}

TEST_CASE("org - a reference to a formula is the draft's in LaTeX and a link to it in HTML") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"As "}, RefInline{.stable_name = "x.sum", .equation = true}}},
                          Formula{"x.sum", "S"}};
    CHECK(org::render_to_string(item).contains("As @@latex:\\eqref{x.sum}@@@@html:<a href=\"#eq:x.sum\">(1)</a>@@\n"));
    // With no such formula it is written as a subclause's reference is.
    item.descr.leading.pop_back();
    CHECK(org::render_to_string(item).contains(
        "As [[https://eel.is/c++draft/x.sum][@@html:[x.sum]@@@@latex:{[}x.sum{]}@@]]\n"));
}

TEST_CASE("org - formulas are numbered in the document's order") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"As "},
                                         RefInline{.stable_name = "x.two", .equation = true},
                                         TextInline{" and "},
                                         RefInline{.stable_name = "x.one", .equation = true}}},
                          Formula{"x.one", "a < b"},
                          Formula{"x.two", "d"}};
    const auto out     = org::render_to_string(item);
    CHECK(out.contains("href=\"#eq:x.two\">(2)</a>@@"));
    CHECK(out.contains("href=\"#eq:x.one\">(1)</a>@@"));
    CHECK(out.contains("\\[a &lt; b \\tag{1}\\]"));
    CHECK(out.contains("\\[d \\tag{2}\\]"));
    // The LaTeX export's environment numbers itself.
    CHECK(out.contains("\\begin{formula}{x.two}\nd\n\\end{formula}"));
    CHECK_FALSE(out.contains('\x1e'));
}

TEST_CASE("org - a table of any number of columns is an org table") {
    Table    table{.environment = "libreqtab3a",
                   .stable_name = "x.req",
                   .caption     = {TextInline{"The "}, CodeInline{{"X", {}}}, TextInline{" requirements"}},
                   .top         = TableRule::TopLine,
                   .continued   = TableRule::TopLine,
                   .header      = {{{{TextInline{"Expression"}}, {TextInline{"Operational"}}, {TextInline{"Note"}}}},
                                   {{{}, {TextInline{"semantics"}}, {}}, TableRule::CapSep}},
                   .rows        = {{{{CodeInline{{"a|b", {}}}}, {TextInline{"none"}}, {}}, TableRule::RowSep},
                                   {{{}, {TextInline{"R&D"}}, {TextInline{"last"}}}}}};
    SpecItem item;
    item.descr.leading = {table};
    CHECK(org::render_to_string(item).contains("#+name: x.req\n#+caption: The ~X~ requirements\n"
                                               "| Expression | Operational semantics | Note |\n"
                                               "|-\n"
                                               "| ~a\\vert{}b~ | none |  |\n"
                                               "|  | R&D | last |\n"));
    // The environment's own headings, and none at all.
    table.environment  = "libsumtab";
    item.descr.leading = {table};
    CHECK(org::render_to_string(item).contains("requirements\n|  | Subclause | Header |\n|-\n"));
    table.environment = "floattable";
    table.header.clear();
    item.descr.leading = {table};
    CHECK(org::render_to_string(item).contains("requirements\n| ~a\\vert{}b~ | none |  |\n"));
}

TEST_CASE("org - the draft's quotation marks and displayed mathematics") {
    SpecItem item;
    item.descr.leading = {beman::specgen::ir::BodyParagraph{
        {TextInline{"The ``as if'' rule, a ` and "},
         beman::specgen::ir::MathInline{.tex = "\\[ a \\cdot b \\]", .bare = true}}}};
    CHECK(org::render_to_string(item).contains("The @@latex:``@@@@html:\"@@as if@@latex:''@@@@html:\"@@ rule, a ` and "
                                               "@@latex:\\[ a \\cdot b \\]@@@@html:\\[ a \\cdot b \\]@@"));
}

TEST_CASE("org - the small inline forms are the draft's macros, and what they print in HTML") {
    SpecItem item;
    item.descr.leading    = {BodyParagraph{{PhraseInline{Phrase::CodePoint, "4dc0"},
                                            TextInline{" "},
                                            TermInline{{TextInline{"b"}}, TermRole::Bold},
                                            TextInline{" "},
                                            TermInline{{TextInline{"box"}}, TermRole::Box},
                                            TextInline{" "},
                                            OldConceptRef{"Erasable", {}, OldConceptForm::Name}}}};
    const std::string out = org::render_to_string(item);
    CHECK(
        out.contains("@@latex:\\ucode{4dc0}@@@@html:U+4DC0@@ @@latex:\\textbf{b}@@@@html:<b>b</b>@@ "
                     "@@latex:\\mbox{box}@@@@html:box@@ @@latex:\\oldconceptname{Erasable}@@@@html:Cpp17Erasable@@"));
}

TEST_CASE("org - logical operators and Unicode names are in small capitals in HTML") {
    using beman::specgen::ir::EnvironmentBlock;
    SpecItem item;
    item.descr.leading = {BodyParagraph{{PhraseInline{Phrase::LogicalOperator, "and"},
                                         TextInline{" "},
                                         PhraseInline{.phrase = Phrase::Unicode, .index = "1f921", .name = "CLOWN"}}},
                          EnvironmentBlock{"ncbnf", "\\nontermdef{x}\\br\n    \\unicode{005e}{circumflex accent}"}};
    const std::string out = org::render_to_string(item);
    CHECK(out.contains("@@latex:\\logop{and}@@@@html:<span style=\"font-variant: small-caps\">and</span>@@ "
                       "@@latex:\\unicode{1f921}{CLOWN}@@@@html:U+1F921 "
                       "<span style=\"font-variant: small-caps\">clown</span>@@"));
    CHECK(out.contains("<i>U+005E</i> <span style=\"font-variant: small-caps\">circumflex accent</span>\n</p>"));
}

TEST_CASE("org - italic words in code are a variable in HTML") {
    SpecItem item;
    item.descr.leading    = {BodyParagraph{{CodeInline{{"f(args)", {{2, 6, SpanKind::Italic, "args"}}}}}}};
    const std::string out = org::render_to_string(item);
    CHECK(out.contains("<code>f(<var>args</var>)</code>"));
}

TEST_CASE("org - a grammar is the draft's environment in LaTeX and typeset in HTML") {
    using beman::specgen::ir::EnvironmentBlock;
    SpecItem item;
    item.descr.leading = {EnvironmentBlock{
        "ncbnf", "\\nontermdef{x}\\br\n    \\opt{y} \\terminal{<} \\textnormal{or \\textbf{not} A\\&B}\\br\n    z"}};
    const auto out     = org::render_to_string(item);
    CHECK(out.contains("#+begin_export latex\n\\begin{ncbnf}\n\\nontermdef{x}\\br\n"
                       "    \\opt{y} \\terminal{<} \\textnormal{or \\textbf{not} A\\&B}\\br\n    z\n"
                       "\\end{ncbnf}\n#+end_export\n"));
    CHECK(out.contains("#+begin_export html\n<p class=\"grammar\">\n"
                       "<i>x</i>:<br>\n"
                       "&nbsp;&nbsp;&nbsp;&nbsp;<i>y</i><sub><i>opt</i></sub> <code>&lt;</code> or <b>not</b> "
                       "A&amp;B<br>\n"));
}

TEST_CASE("org - output, and a grammar with an unknown macro, are preformatted in HTML") {
    using beman::specgen::ir::EnvironmentBlock;
    SpecItem item;
    item.descr.leading = {EnvironmentBlock{"ncbnf", "\\nontermdef{r}\\br\n* \\unknown{z}"},
                          EnvironmentBlock{"outputblock", "* not a headline\n#+end_export\n  a<b"}};
    const auto out     = org::render_to_string(item);
    CHECK(out.contains("#+begin_export latex\n\\begin{ncbnf}\n\\nontermdef{r}\\br\n{}* \\unknown{z}\n"
                       "\\end{ncbnf}\n#+end_export\n"
                       "#+begin_export html\n<pre class=\"example\">\nr:\n&#42; \\unknown{z}\n</pre>\n"
                       "#+end_export\n"));
    CHECK(out.contains("\\begin{outputblock}\n@@* not a headline\n"));
    CHECK(out.contains("<pre class=\"example\">\n&#42; not a headline\n&#35;+end_export\n  a&lt;b\n</pre>\n"));
}

TEST_CASE("org - a table with a block in a cell is a list, a row to an item") {
    TableCell cell{{TextInline{"Equivalent to"}}};
    cell.blocks = {AuthoredCode{{"f();", {}}}};
    Table    table{.environment = "libefftab",
                   .stable_name = "x.eff",
                   .caption     = {TextInline{"Cap"}},
                   .rows        = {{{{TextInline{"a"}}, cell}, TableRule::RowSep}, {{{TextInline{"b"}}, {}}}}};
    SpecItem item;
    item.descr.leading = {table};
    CHECK(org::render_to_string(item).contains("<<x.eff>>Table: Cap\n\n"
                                               "- /Element/: a\n"
                                               "\n"
                                               "  /Effect(s) if set/: Equivalent to\n"
                                               "\n"
                                               "  #+begin_codeblock\n"
                                               "  f();\n"
                                               "  #+end_codeblock\n"
                                               "- /Element/: b\n"
                                               "\n"
                                               "  /Effect(s) if set/:\n"));
}

TEST_CASE("org - an element with no paragraph number of its own takes none") {
    beman::specgen::ir::SpecItem item;
    item.descr.elements = {{beman::specgen::ir::ElementKind::Mandates,
                            {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"One."}}}}},
                           {beman::specgen::ir::ElementKind::Returns,
                            {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"Two."}}, true}}}};
    const auto out      = org::render_to_string(item);
    CHECK(out.contains("\n\n/Returns/: Two."));
}

TEST_CASE("org - an element's name is its macro's words") {
    beman::specgen::ir::SpecItem item;
    item.descr.leading = {beman::specgen::ir::BodyParagraph{
        {beman::specgen::ir::TextInline{"The "},
         beman::specgen::ir::ElementNameInline{beman::specgen::ir::ElementKind::Returns},
         beman::specgen::ir::TextInline{" element."}}}};
    CHECK(org::render_to_string(item).contains("The /Returns/: element."));
}

TEST_CASE("org - an index entry prints nothing") {
    beman::specgen::ir::SpecItem item;
    item.descr.leading    = {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"Blocks on "},
                                                                beman::specgen::ir::IndexInline{"\\indextext{block}"},
                                                                beman::specgen::ir::TextInline{"the object. "},
                                                                beman::specgen::ir::IndexInline{"\\indextext{end}"}}}};
    const std::string out = org::render_to_string(item);
    CHECK(out.contains("Blocks on the object.\n"));
    CHECK_FALSE(out.contains("indextext"));
    // A paragraph that is entries alone is not one.
    item.descr.leading = {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"Text."}}},
                          beman::specgen::ir::BodyParagraph{{beman::specgen::ir::IndexInline{"\\indextext{x}"}}}};
    beman::specgen::ir::SpecItem plain = item;
    plain.descr.leading.pop_back();
    CHECK(org::render_to_string(item) == org::render_to_string(plain));
}

TEST_CASE("org - a caret and a reflection print their characters") {
    namespace ir = beman::specgen::ir;
    const ir::CodeText code{"^^int ^ x",
                            {ir::Span{0, 5, ir::SpanKind::Reflexpr, ""}, ir::Span{6, 7, ir::SpanKind::Caret, ""}}};
    const auto         rendered = [](const ir::CodeText& text) {
        ir::Document document;
        ir::Synopsis synopsis;
        synopsis.code = text;
        document.nodes.push_back(synopsis);
        return beman::specgen::backend::org::render_to_string(document);
    };

    CHECK(rendered(code).contains("^^int ^ x"));
}

TEST_CASE("org - a reflection around spans is the draft's macro in LaTeX and carets elsewhere") {
    const auto code = beman::specgen::draft_import::parse_code_argument("\\reflexpr{$T$}");
    REQUIRE(code);
    beman::specgen::ir::SpecItem item;
    item.descr.leading    = {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::CodeInline{*code}}}};
    const std::string out = org::render_to_string(item);
    CHECK(out.contains("\\reflexpr{$T$}"));
    CHECK(out.contains("^^"));
}

TEST_CASE("org - a description with no declaration is its elements and no declaration block") {
    beman::specgen::ir::SpecItem item;
    item.bare_itemdescr = true;
    beman::specgen::ir::DescriptionElement throws;
    throws.kind         = beman::specgen::ir::ElementKind::Throws;
    throws.body         = {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"Nothing."}}}};
    item.descr.elements = {throws};
    CHECK(org::render_to_string(item) == "#+begin_pnum\n/Throws/: Nothing.\n#+end_pnum\n");
}

TEST_CASE("org - an NTMBS is in small capitals in HTML and the draft's macro in LaTeX") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{PhraseInline{Phrase::Ntmbs}}}};
    CHECK(org::render_to_string(item).contains(
        "@@latex:\\ntmbs{}@@@@html:<span style=\"font-variant: small-caps\">ntmbs</span>@@"));
}
