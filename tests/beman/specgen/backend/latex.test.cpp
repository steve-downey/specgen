// tests/beman/specgen/backend/latex.test.cpp                       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/backend/latex.hpp>
#include <beman/specgen/backend/draft_spans.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/backend/latex.hpp> // Re-inclusion verification

#include <beman/specgen/body_test.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>

namespace latex = beman::specgen::backend::latex;
using namespace beman::specgen::ir;

TEST_CASE("latex - HeaderIsIdempotent") {
    // Placeholder: verifies header re-inclusion safety and build coherency.
    // This test always passes if the file compiles.
    REQUIRE(true);
}

TEST_CASE("latex - code inlines escape text-mode characters while listings remain literal") {
    SpecItem item;
    item.decl.signatures.push_back({"int& get(int& value);", {}});
    item.descr.leading = {
        BodyParagraph{{CodeInline{{"initializer_list<U>&", {}}}}},
        Itemize{{{CodeInline{{"&", {}}}}, {CodeInline{{"&&", {}}}}}},
        AuthoredCode{{R"(int& value = other; // @\tcode{\&}@)", {}}},
        BodyParagraph{{ChangedInline{Change::Added, {CodeInline{{"&", {}}}}}}},
    };
    const auto out = latex::render_to_string(item);
    CHECK(out.find("int& get(int& value);") != std::string::npos);
    CHECK(out.find(R"(\tcode{initializer_list<U>\&})") != std::string::npos);
    CHECK(out.find("\\item \\tcode{\\&}\n\\item \\tcode{\\&\\&}\n") != std::string::npos);
    CHECK(out.find(R"(int& value = other; // @\tcode{\&}@)") != std::string::npos);
    CHECK(out.find(R"(\tcode{\added{\&}})") != std::string::npos);
}

TEST_CASE("latex - a listing's exposition-only comment is the draft's macro") {
    SpecItem item;
    item.decl.signatures.push_back({"int value_; // exposition only", {}});
    item.descr.leading = {
        BodyParagraph{{TextInline{"Not code: // exposition only"}}},
        AuthoredCode{{"int other_; // exposition only, and more", {}}},
    };
    const auto out = latex::render_to_string(item);
    CHECK(out.find("int value_; // \\expos\n") != std::string::npos);
    CHECK(out.find("int other_; // \\expos, and more") != std::string::npos);
    CHECK(out.find("Not code: // exposition only") != std::string::npos);
}

TEST_CASE("latex - prose escapes the characters LaTeX reserves, and only those") {
    // Issue #352: `&` is an alignment tab, `%` a comment that drops the rest of
    // the paragraph's line, `#` an error. A brace or a backslash is the author's
    // LaTeX, which prose keeps.
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"R&D, 50% of it, item #1, and \\textit{x}."}}}};
    CHECK(latex::render_to_string(item).contains("R\\&D, 50\\% of it, item \\#1, and \\textit{x}.\n"));
}

TEST_CASE("latex - a term and a fixed phrase are the draft's macros") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"An "},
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
    CHECK(latex::render_to_string(item).contains(
        "An \\impldef{what} \\ntbs{} is a \\term{valid \\tcode{T}} in the \\Fundescx{Effects} of "
        "\\Cpp{}\\supercite{blas1}. \\xrefc{7.24.6}\n"));
}

TEST_CASE("latex - table cells escape code and prose ampersands once") {
    const Paragraph cell{CodeInline{{"&&", {}}},
                         TextInline{" prose_text & "},
                         ChangedInline{Change::Added, {CodeInline{{"value_&", {}}}, TextInline{" prose_text & "}}}};
    SpecItem        item;
    item.descr.leading = {
        Table1D{.stable_name = "demo.flat", .caption = cell, .column1 = cell, .column2 = cell, .rows = {{cell, cell}}},
        Table2D{.stable_name = "demo.grid",
                .caption     = cell,
                .column1     = cell,
                .column2     = cell,
                .rows        = {{cell, cell, cell}}},
    };
    const auto out = latex::render_to_string(item);
    CHECK(out.find(R"(\tcode{\&\&} prose_text \& \tcode{\added{value_\&}}\added{ prose_text \& })") !=
          std::string::npos);
    CHECK(out.find(R"(\\&)") == std::string::npos);
}

// The end-to-end acceptance shape: hand-built IR for [optional.observe]/value_or
// rendering to wording that would drop into the draft sources unchanged.
TEST_CASE("latex - value_or golden") {
    SpecItem item;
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

    const std::string expected =
        R"(\indexlibrarymember{value_or}{optional}%
\begin{itemdecl}
template<class U = remove_cv_t<T>> constexpr remove_cv_t<T> value_or(U&& v) const &;
\end{itemdecl}

\begin{itemdescr}
\pnum
\mandates
\tcode{is_copy_constructible_v<T>} is \tcode{true} and \tcode{is_convertible_v<U, T>} is \tcode{true}.

\pnum
\effects
Equivalent to:
\begin{codeblock}
return has_value() ? **this : static_cast<remove_cv_t<T>>(std::forward<U>(v));
\end{codeblock}
\end{itemdescr}
)";

    CHECK(latex::render_to_string(item) == expected);
}

TEST_CASE("latex - spans become macros, in codeblock and in tcode") {
    SpecItem item;
    // "VAL" is the sentinel occupying the exposition-only name's byte range.
    item.decl.signatures.push_back({"T VAL;", {{2, 5, SpanKind::ExposId, "val"}}});

    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"The type is "},
                                      CodeInline{{"SB", {{0, 2, SpanKind::SeeBelow, ""}}}},
                                      TextInline{", see "},
                                      RefInline{"optional.general"},
                                      TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = latex::render_to_string(item);
    // Inside a codeblock the draft escapes back into LaTeX with @...@.
    CHECK(out.find("T @\\exposid{val}@;") != std::string::npos);
    // In prose we are already in LaTeX, so no @ delimiters — and a code inline
    // that is *entirely* one span renders as the bare macro: \seebelow is
    // italic prose and \exposid already sets the code font, so a \tcode wrapper
    // would double up.
    CHECK(out.find("\\seebelow") != std::string::npos);
    CHECK(out.find("\\tcode{\\seebelow}") == std::string::npos);
    CHECK(out.find("\\iref{optional.general}") != std::string::npos);
}

TEST_CASE("latex - implementation-defined spans use impdef") {
    SpecItem item;
    item.decl.signatures.push_back(
        {"using iterator = implementation-defined;", {{17, 39, SpanKind::ImplDefined, ""}}});
    CHECK(latex::render_to_string(item).find("using iterator = @\\impdef@;") != std::string::npos);
}

// The two span kinds the draft importer needs for [func.wrap.ref] (issue #307):
// a placeholder for cv-qualifiers and a piece of code that may be absent. Each is
// the draft's macro, in an `@...@` inside a listing and bare in a \tcode. The
// argument of \opt is text mode in both places, so its `&` is escaped in both.
TEST_CASE("latex - a cv-qualifier span is \\cvqual and an optional span is \\opt around its code") {
    const beman::specgen::ir::CodeText code{
        "R(G::*)(A...) cv2 & noexcept(E)", {{14, 17, SpanKind::CvQualifier, "cv2"}, {18, 19, SpanKind::Optional, ""}}};
    SpecItem item;
    item.decl.signatures.push_back(code);
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"Of the form "},
                                      CodeInline{code},
                                      TextInline{", "},
                                      CodeInline{{"cv2", {{0, 3, SpanKind::CvQualifier, "cv2"}}}},
                                      TextInline{" and "},
                                      CodeInline{{"&", {{0, 1, SpanKind::Optional, ""}}}},
                                      TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = latex::render_to_string(item);
    CHECK(out.contains("R(G::*)(A...) @\\cvqual{cv2}@ @\\opt{\\&}@ noexcept(E)\n"));
    CHECK(out.contains("Of the form \\tcode{R(G::*)(A...) \\cvqual{cv2} \\opt{\\&} noexcept(E)}, "));
    // Neither macro sets the code font, so a code inline that is one of them
    // whole keeps its \tcode, as a placeholder does.
    CHECK(out.contains(", \\tcode{\\cvqual{cv2}} and \\tcode{\\opt{\\&}}."));
}

// Mathematics inside code (issue #311): a variable and a subscript, written as
// the draft writes them, in an `@...@` inside a listing and bare in a \tcode.
// A subscript of more than one character takes a group.
TEST_CASE("latex - a math variable and a subscript in code are mathematics") {
    const beman::specgen::ir::CodeText code{
        "get<i>(T_i, T_10)",
        {{4, 5, SpanKind::MathVariable, "i"}, {8, 10, SpanKind::Subscript, "i"}, {13, 16, SpanKind::Subscript, "10"}}};
    SpecItem item;
    item.decl.signatures.push_back(code);
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"The element "},
                                      CodeInline{code},
                                      TextInline{" and "},
                                      CodeInline{{"i", {{0, 1, SpanKind::MathVariable, "i"}}}},
                                      TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = latex::render_to_string(item);
    CHECK(out.contains("get<@$i$@>(T@$_i$@, T@$_{10}$@)\n"));
    CHECK(out.contains("The element \\tcode{get<$i$>(T$_i$, T$_{10}$)} and \\tcode{$i$}."));
}

// A subscript and what it is on are one run of mathematics (issue #327): a
// variable and its subscript, and code the draft put inside the mathematics,
// which a `MathOpen` hint marks. An ellipsis is the draft's \dotsc.
TEST_CASE("latex - a subscript joins the variable or the code it is on in one run of mathematics") {
    using beman::specgen::ir::LayoutHint;
    using beman::specgen::ir::LayoutHintKind;
    const auto in_prose = [](beman::specgen::ir::CodeText code) {
        SpecItem           item;
        DescriptionElement remarks;
        remarks.kind = ElementKind::Remarks;
        remarks.body.push_back(beman::specgen::ir::BodyParagraph{
            beman::specgen::ir::Paragraph{TextInline{"See "}, CodeInline{std::move(code)}, TextInline{"."}}});
        item.descr.elements.push_back(std::move(remarks));
        return latex::render_to_string(item);
    };

    // tuple<T_i...>, T_0, ..., r_K
    beman::specgen::ir::CodeText code{"tuple<T_i...>, T_0, ..., r_K",
                                      {{7, 9, SpanKind::Subscript, "i"},
                                       {16, 18, SpanKind::Subscript, "0"},
                                       {20, 23, SpanKind::Ellipsis, ""},
                                       {25, 26, SpanKind::MathVariable, "r"},
                                       {26, 28, SpanKind::Subscript, "K"}}};
    CHECK(in_prose(code).contains("See \\tcode{tuple<T$_i$...>, T$_0$, $\\dotsc$, $r_K$}."));

    // The same code, with the draft's `$\tcode{T}_i$` for the first subscript.
    code.hints = {LayoutHint{6, LayoutHintKind::MathOpen, false}};
    CHECK(in_prose(code).contains("See \\tcode{tuple<$\\tcode{T}_i$...>, T$_0$, $\\dotsc$, $r_K$}."));

    SECTION("a hint that says the subscript was in a group writes the group") {
        code.hints = {LayoutHint{6, LayoutHintKind::MathOpen, true}};
        CHECK(in_prose(code).contains("See \\tcode{tuple<$\\tcode{T}_{i}$...>, T$_0$, $\\dotsc$, $r_K$}."));
    }
    SECTION("the code inside the mathematics is escaped as code in a \\tcode is") {
        const beman::specgen::ir::CodeText amp{
            "a&b_i", {{3, 5, SpanKind::Subscript, "i"}}, {}, {LayoutHint{0, LayoutHintKind::MathOpen, false}}};
        CHECK(in_prose(amp).contains("See \\tcode{$\\tcode{a\\&b}_i$}."));
    }
    SECTION("a hint with no subscript at the end of the code after it is not written") {
        const beman::specgen::ir::CodeText none{"T, U", {}, {}, {LayoutHint{0, LayoutHintKind::MathOpen, false}}};
        CHECK(in_prose(none).contains("See \\tcode{T, U}."));
        const beman::specgen::ir::CodeText other{
            "T i", {{2, 3, SpanKind::MathVariable, "i"}}, {}, {LayoutHint{0, LayoutHintKind::MathOpen, false}}};
        CHECK(in_prose(other).contains("See \\tcode{T $i$}."));
    }
    SECTION("in a listing each span is its own escape, and the hint is not written") {
        SpecItem item;
        item.decl.signatures.push_back(code);
        CHECK(latex::render_to_string(item).contains("tuple<T@$_i$@...>, T@$_0$@, @$\\dotsc$@, @$r$@@$_K$@\n"));
    }
}

// The draft has a no-italic-correction twin of each italic macro. A span that
// does not say takes the plain macro, in a listing as in prose (issue #341), and
// one the draft importer read says which the draft wrote (issue #306).
TEST_CASE("latex - a span that says which form of its macro to write gets that form, in a listing and in prose") {
    const beman::specgen::ir::CodeText code{"A B C D E",
                                            {{0, 1, SpanKind::ExposId, "a"},
                                             {2, 3, SpanKind::ExposId, "b", false},
                                             {4, 5, SpanKind::Placeholder, "c", true},
                                             {6, 7, SpanKind::SeeBelow, "", true},
                                             {8, 9, SpanKind::ImplDefined, "", true}}};
    SpecItem                           item;
    item.decl.signatures.push_back(code);
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{CodeInline{code},
                                      TextInline{", "},
                                      CodeInline{{"B", {{0, 1, SpanKind::ExposId, "b", true}}}},
                                      TextInline{", "},
                                      PlaceholderInline{.text = "p", .no_correction = true},
                                      TextInline{" and "},
                                      ConceptRef{.name = "k", .exposition = true, .no_correction = true},
                                      TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = latex::render_to_string(item);
    CHECK(out.contains("@\\exposid{a}@ @\\exposid{b}@ @\\placeholdernc{c}@ @\\seebelownc@ @\\impdefnc@\n"));
    CHECK(out.contains("\\tcode{\\exposid{a} \\exposid{b} \\placeholdernc{c} \\seebelownc \\impdefnc}, "
                       "\\exposidnc{b}, \\placeholdernc{p} and \\exposconceptnc{k}."));
}

// The draft's line-break hints (issue #306): kept beside the code, and written
// back as the draft's macros. In a \tcode a hint goes where it sits, between
// the pieces of escaped text. In a listing only a hint inside a span's name is
// written, inside that span's escape.
TEST_CASE("latex - a line-break hint is the draft's macro, in a tcode and inside a span's name") {
    using beman::specgen::ir::LayoutHintKind;
    SpecItem item;
    item.decl.signatures.push_back(
        beman::specgen::ir::CodeText{"R (*thunk-ptr)(int);",
                                     {{4, 13, SpanKind::ExposId, "thunk-ptr", false}},
                                     {},
                                     {{0, LayoutHintKind::Break, true}, {10, LayoutHintKind::Break, true}}});
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{
        CodeInline{{"std::forward<Args>(args)...", {}, {}, {{18, LayoutHintKind::Break, true}}}},
        TextInline{", "},
        CodeInline{{"A&&::value", {}, {}, {{5, LayoutHintKind::NewLine}, {10, LayoutHintKind::LineBreak}}}},
        TextInline{", "},
        CodeInline{{"bound-entity", {{0, 12, SpanKind::ExposId, "bound-entity"}}, {}, {{8, LayoutHintKind::Hyphen}}}},
        TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = latex::render_to_string(item);
    // The hint in the listing's own text, at byte 0, is not written.
    CHECK(out.contains("\nR (*@\\exposid{thunk-\\brk{}ptr}@)(int);\n"));
    CHECK(out.contains("\\tcode{std::forward<Args>\\brk{}(args)...}, "));
    // A control word with no group takes a space before a letter, and none at the end.
    CHECK(out.contains("\\tcode{A\\&\\&::\\newline value\\linebreak}, "));
    CHECK(out.contains(", \\exposid{bound-en\\-tity}."));
}

// The hints in running text and in the name of a prose inline (issue #314):
// written back where they sat. Table text escapes its `&` between the hints
// and not across them, and a control word that ends a text takes the space the
// draft writes before the macro that follows.
TEST_CASE("latex - a line-break hint in running text and in a prose inline's name is the draft's macro") {
    using beman::specgen::ir::LayoutHintKind;
    using beman::specgen::ir::Paragraph;
    const Paragraph prose{
        TextInline{"An implementation, ", {{5, LayoutHintKind::Hyphen}, {19, LayoutHintKind::LineBreak}}},
        beman::specgen::ir::OldConceptRef{"UnaryTypeTrait",
                                          {{5, LayoutHintKind::Hyphen}, {9, LayoutHintKind::Hyphen}}},
        TextInline{" & ", {{3, LayoutHintKind::Break, true}}},
        beman::specgen::ir::ConceptRef{.name = "invocable", .hints = {{2, LayoutHintKind::Hyphen}}},
        TextInline{"", {{0, LayoutHintKind::NewLine}}},
        beman::specgen::ir::PlaceholderInline{.text = "long-name", .hints = {{5, LayoutHintKind::Break}}},
        TextInline{"."}};
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{prose});
    beman::specgen::ir::Table1D table;
    table.stable_name = "t";
    table.rows.push_back({prose, {}});
    remarks.body.push_back(std::move(table));
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = latex::render_to_string(item);
    CHECK(out.contains("An im\\-plementation, \\linebreak \\oldconcept{Unary\\-Type\\-Trait} \\& \\brk{}"
                       "\\libconcept{in\\-vocable}\\newline \\placeholder{long-\\brk name}.\n"));
    CHECK(out.contains("\\oldconcept{Unary\\-Type\\-Trait} \\& \\brk{}\\libconcept{in\\-vocable}"));
}

// The Ref *span* and the RefInline are two different cross-references
// and must not share one mapping.
// A span sits in a code comment, where the draft writes
// a bare `\ref` -- and writes it *without* @...@ delimiters, because
// `macros.tex` sets the listings option `texcl=true` and a comment is
// therefore already in TeX mode. Getting either half wrong typesets visible
// garbage in the draft, and no golden covers it: no generate-mode case renders
// to .tex, so this is the only thing watching.
TEST_CASE("latex - a ref span in a comment is bare, not @-escaped or \\iref") {
    Document doc;
    doc.nodes.push_back(Synopsis{
        .name   = "optional",
        .code   = {"class optional {\n  // [optional.ctor], constructors\n  optional();\n};",
                   {{22, 37, SpanKind::Ref, "optional.ctor"}}},
        .roster = {},
    });

    const std::string out = latex::render_to_string(doc);
    CHECK(out.find("// \\ref{optional.ctor}, constructors") != std::string::npos);
    CHECK(out.find("@\\ref{optional.ctor}@") == std::string::npos);
    CHECK(out.find("\\iref{optional.ctor}") == std::string::npos);
}

// The prose cross-reference keeps \iref -- the parenthesized form -- which is
// the other half of that split.
TEST_CASE("latex - a RefInline in prose is still iref") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"See "}, RefInline{"optional.general"}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    CHECK(latex::render_to_string(item).find("See \\iref{optional.general}.") != std::string::npos);
}

TEST_CASE("latex - a partially-spanned code inline keeps its tcode wrapper") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    // Only "VAL" is exposition-only; the surrounding member access is not, so
    // the inline still needs \tcode around the whole thing.
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{
        TextInline{"Equivalent to "}, CodeInline{{"x.VAL", {{2, 5, SpanKind::ExposId, "val"}}}}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = latex::render_to_string(item);
    CHECK(out.find("\\tcode{x.\\exposid{val}}") != std::string::npos);
}

TEST_CASE("latex - every element kind renders as the draft macro of that name") {
    for (int i = 0; i <= static_cast<int>(ElementKind::Default); ++i) {
        const auto kind = static_cast<ElementKind>(i);
        SpecItem   item;
        item.decl.signatures.push_back({"int f();", {}});
        item.descr.elements.push_back(body_test::element(kind, {{TextInline{"Prose."}}}, {}));

        const std::string out      = latex::render_to_string(item);
        const std::string expected = "\\" + std::string(element_name(kind)) + "\n";
        INFO("kind: " << element_name(kind));
        CHECK(out.find(expected) != std::string::npos);
    }
}

TEST_CASE("latex - multi-paragraph element repeats pnum but not the macro") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    item.descr.elements.push_back(
        body_test::element(ElementKind::Effects, {{TextInline{"First."}}, {TextInline{"Second."}}}, {}));

    const std::string expected =
        R"(\begin{itemdecl}
int f();
\end{itemdecl}

\begin{itemdescr}
\pnum
\effects
First.

\pnum
Second.
\end{itemdescr}
)";
    CHECK(latex::render_to_string(item) == expected);
}

TEST_CASE("latex - an itemize with no lead-in prose follows the label") {
    SpecItem           item;
    DescriptionElement mandates;
    mandates.kind = ElementKind::Mandates;
    mandates.body.push_back(Itemize{{{TextInline{"one,"}}, {TextInline{"two."}}}});
    item.decl.signatures.push_back({"int f();", {}});
    item.descr.elements.push_back(std::move(mandates));

    const std::string expected =
        R"(\begin{itemdescr}
\pnum
\mandates
\begin{itemize}
\item one,
\item two.
\end{itemize}
\end{itemdescr}
)";
    const std::string out = latex::render_to_string(item);
    INFO(out);
    CHECK(out.find(expected) != std::string::npos);
}

TEST_CASE("latex - an itemize with lead-in prose stays in that paragraph's pnum") {
    SpecItem           item;
    DescriptionElement constraints;
    constraints.kind = ElementKind::Constraints;
    constraints.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"All of the following are true:"}}});
    constraints.body.push_back(Itemize{{{TextInline{"one,"}}, {TextInline{"two."}}}});
    item.decl.signatures.push_back({"int f();", {}});
    item.descr.elements.push_back(std::move(constraints));

    const std::string expected =
        R"(\pnum
\constraints
All of the following are true:
\begin{itemize}
\item one,
\item two.
\end{itemize}
)";
    CHECK(latex::render_to_string(item).find(expected) != std::string::npos);
}

TEST_CASE("latex - same-kind authored itemizes concatenate") {
    SpecItem           item;
    DescriptionElement first;
    first.kind = ElementKind::Constraints;
    first.body.push_back(Itemize{{{TextInline{"one,"}}}});
    DescriptionElement second;
    second.kind = ElementKind::Constraints;
    second.body.push_back(Itemize{{{TextInline{"two."}}}});
    item.descr.elements = {std::move(first), std::move(second)};

    const std::string out = latex::render_to_string(item);
    CHECK(out.find("\\item one,\n\\item two.\n") != std::string::npos);
}

TEST_CASE("latex - an authored two-dimensional table uses lib2dtab2") {
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body = body_test::prose({{TextInline{"See the following table."}}});
    effects.body.push_back(Table2D{
        .stable_name = "optional.assign.copy",
        .caption     = {CodeInline{{"optional::operator=(const optional&)", {}}}, TextInline{" effects"}},
        .column1     = {CodeInline{{"*this", {}}}, TextInline{" has a value"}},
        .column2     = {CodeInline{{"*this", {}}}, TextInline{" has no value"}},
        .rows        = {Table2DRow{.header = {CodeInline{{"rhs", {}}}, TextInline{" has a value"}},
                                   .cell1  = {TextInline{"assigns "}, CodeInline{{"rhs.val", {}}}},
                                   .cell2  = {TextInline{"initializes "}, CodeInline{{"val", {}}}}},
                        Table2DRow{.header = {CodeInline{{"rhs", {}}}, TextInline{" has no value"}},
                                   .cell1  = {TextInline{"destroys the value"}},
                                   .cell2  = {TextInline{"no effect"}}}},
    });
    SpecItem item;
    item.decl.signatures.push_back({"optional& operator=(const optional& rhs);", {}});
    DescriptionElement second = effects;
    std::erase_if(second.body,
                  [](const auto& b) { return std::holds_alternative<beman::specgen::ir::BodyParagraph>(b); });
    body_test::first<beman::specgen::ir::Table2D>(second)->stable_name = "optional.assign.second";
    item.descr.elements.push_back(std::move(effects));
    item.descr.elements.push_back(std::move(second));

    const std::string out = latex::render_to_string(item);
    CHECK(out.find("\\begin{lib2dtab2}{\\tcode{optional::operator=(const optional\\&)} effects}"
                   "{optional.assign.copy}\n"
                   "{\\tcode{*this} has a value}\n"
                   "{\\tcode{*this} has no value}\n\n"
                   "\\rowhdr{\\tcode{rhs} has a value} &\n"
                   "assigns \\tcode{rhs.val} &\n"
                   "initializes \\tcode{val} \\\\\n"
                   "\\rowsep\n"
                   "\n"
                   "\\rowhdr{\\tcode{rhs} has no value} &\n"
                   "destroys the value &\n"
                   "no effect \\\\\n"
                   "\\end{lib2dtab2}\n") != std::string::npos);
    const auto first_table  = out.find("{optional.assign.copy}\n");
    const auto second_table = out.find("{optional.assign.second}\n");
    REQUIRE(first_table != std::string::npos);
    REQUIRE(second_table != std::string::npos);
    CHECK(first_table < second_table);
}

TEST_CASE("latex - an authored flat two-column table uses libtab2") {
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body = body_test::prose({{TextInline{"The enumerators have the meanings in the table."}}});
    remarks.body.push_back(Table1D{
        .stable_name = "demo.errors.tab",
        .caption     = {CodeInline{{"whatwg_error", {}}}, TextInline{" meanings"}},
        .column1     = {TextInline{"Constant"}},
        .column2     = {TextInline{"Meaning"}},
        .rows        = {Table1DRow{.cell1 = {CodeInline{{"invalid_byte", {}}}},
                                   .cell2 = {TextInline{"the input holds an invalid byte."}}},
                        Table1DRow{.cell1 = {CodeInline{{"truncated_sequence", {}}}},
                                   .cell2 = {TextInline{"the input ends mid-sequence."}}}},
    });
    SpecItem item;
    item.decl.signatures.push_back({"enum class whatwg_error { invalid_byte, truncated_sequence };", {}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = latex::render_to_string(item);
    CHECK(out.find("\\begin{libtab2}{\\tcode{whatwg_error} meanings}{demo.errors.tab}{lp{4.5in}}"
                   "{Constant}{Meaning}\n"
                   "\n"
                   "\\tcode{invalid_byte} &\n"
                   "the input holds an invalid byte. \\\\\n"
                   "\\rowsep\n"
                   "\n"
                   "\\tcode{truncated_sequence} &\n"
                   "the input ends mid-sequence. \\\\\n"
                   "\\end{libtab2}\n") != std::string::npos);
}

TEST_CASE("latex - grouped overloads share one itemdecl block") {
    SpecItem item;
    item.decl.signatures.push_back({"constexpr optional() noexcept;", {}});
    item.decl.signatures.push_back({"constexpr optional(nullopt_t) noexcept;", {}});
    item.descr.elements.push_back(
        body_test::element(ElementKind::Ensures, {{TextInline{"*this does not contain a value."}}}, {}));

    const std::string out = latex::render_to_string(item);
    CHECK(out.find("\\begin{itemdecl}\nconstexpr optional() noexcept;\nconstexpr "
                   "optional(nullopt_t) noexcept;\n\\end{itemdecl}") != std::string::npos);
}

TEST_CASE("latex - a decl with no description emits no itemdescr") {
    SpecItem item;
    item.decl.signatures.push_back({"optional(const optional&) = default;", {}});
    const std::string out = latex::render_to_string(item);
    CHECK(out.find("itemdescr") == std::string::npos);
    CHECK(out.find("\\end{itemdecl}") != std::string::npos);
}

TEST_CASE("latex - a description with no declaration emits no itemdecl") {
    // A class's own wording (design §6): an itemdescr with no itemdecl. An
    // empty `itemdecl` environment would be the blank box design §9 rejects
    // on a synopsis.
    SpecItem item;
    item.descr.elements.push_back(
        body_test::element(ElementKind::Remarks, {{TextInline{"A defined class's own description."}}}, {}));

    const std::string out = latex::render_to_string(item);
    CHECK(out.find("itemdecl") == std::string::npos);
    CHECK(out == "\\pnum\n\\remarks\nA defined class's own description.\n");
    CHECK(out.find("itemdescr") == std::string::npos);
}

TEST_CASE("latex - index entry kinds") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    item.decl.index.push_back({IndexKind::Global, "swap", ""});
    item.decl.index.push_back({IndexKind::Constructor, "optional", ""});
    item.decl.index.push_back({IndexKind::Destructor, "optional", ""});
    item.decl.index.push_back({IndexKind::Member, "value", "optional"});
    item.decl.index.push_back({IndexKind::MemberX, "value_type", "optional"});
    item.decl.index.push_back({IndexKind::MemberExpos, "val", "optional"});
    item.decl.index.push_back({IndexKind::Zombie, "auto_ptr", ""});
    item.decl.index.push_back({IndexKind::Misc, "optional", "class template"});

    const std::string out = latex::render_to_string(item);
    CHECK(out.find("\\indexlibraryglobal{swap}%\n") != std::string::npos);
    CHECK(out.find("\\indexlibraryctor{optional}%\n") != std::string::npos);
    CHECK(out.find("\\indexlibrarydtor{optional}%\n") != std::string::npos);
    CHECK(out.find("\\indexlibrarymember{value}{optional}%\n") != std::string::npos);
    CHECK(out.find("\\indexlibrarymemberx{value_type}{optional}%\n") != std::string::npos);
    CHECK(out.find("\\indexlibrarymemberexpos{val}{optional}%\n") != std::string::npos);
    CHECK(out.find("\\indexlibraryzombie{auto_ptr}%\n") != std::string::npos);
    CHECK(out.find("\\indexlibrarymisc{optional}{class template}%\n") != std::string::npos);

    Document doc;
    doc.nodes.push_back(Synopsis{
        .name = {},
        .code = {"optional value;", {{0, 8, SpanKind::LibraryIndex, ""}, {9, 14, SpanKind::LibraryIndex, "optional"}}},
        .roster = {}});
    const std::string synopsis = latex::render_to_string(doc);
    CHECK(synopsis.find("@\\libglobal{optional}@ @\\libmember{value}{optional}@;") != std::string::npos);
}

TEST_CASE("latex - document with sections, synopsis, and free prose") {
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

    const std::string expected =
        R"(\rSec3[optional.observe]{Observers}

\begin{codeblock}
constexpr bool has_value() const noexcept;
\end{codeblock}

\pnum
A program that instantiates it is ill-formed.

\rSec4[optional.observe.deep]{Deeper}
)";
    CHECK(latex::render_to_string(doc) == expected);
}

TEST_CASE("latex - base section depth is configurable") {
    Document doc;
    Section  sec;
    sec.stable_name = "optional";
    sec.title       = "Optional objects";
    doc.nodes.push_back(std::move(sec));

    latex::Options options;
    options.base_section_depth = 2;
    CHECK(latex::render_to_string(doc, options) == "\\rSec2[optional]{Optional objects}\n");
}

// The base moves the *origin*, not the descent: at any base a nested section
// is still one deeper than its parent. Issue #97 is what happens when the
// origin cannot be moved -- a paper whose own sections sit at one level gets
// its generated clauses at the same one, as siblings of its prose rather than
// as children of the heading that introduces them.
TEST_CASE("latex - a nested section descends from a non-default base") {
    Document doc;
    Section  outer;
    outer.stable_name = "optional.observe";
    outer.title       = "Observers";
    Section inner;
    inner.stable_name = "optional.observe.deep";
    inner.title       = "Deeper";
    Section deepest;
    deepest.stable_name = "optional.observe.deep.deeper";
    deepest.title       = "Deeper still";
    inner.children.push_back(std::move(deepest));
    outer.children.push_back(std::move(inner));
    doc.nodes.push_back(std::move(outer));

    const std::string expected =
        R"(\rSec2[optional.observe]{Observers}

\rSec3[optional.observe.deep]{Deeper}

\rSec4[optional.observe.deep.deeper]{Deeper still}
)";
    CHECK(latex::render_to_string(doc, {.base_section_depth = 2}) == expected);
}

// --- the wording diff's marks (docs/plans/wording-diff.md) -----------------

// Issue #411: wg21-latex's marks are ulem's, which lose a \tcode inside them,
// so a code inline in a run takes the mark inside its \tcode.
TEST_CASE("latex - a changed prose run is the draft's \\added or \\removed, inside each \\tcode") {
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
    const std::string out = latex::render_to_string(item);
    CHECK(out.find("\\effects\nSets \\tcode{\\removed{x}}\\tcode{\\added{y}}\\added{ (see \\iref{a.b})}.\n") !=
          std::string::npos);
}

TEST_CASE("latex - a changed run of code is one escape per line, its spans in their escaped form") {
    Synopsis synopsis;
    synopsis.code = CodeText{
        "T VAL;\nU w;", {{2, 5, SpanKind::ExposId, "val"}}, {{0, 6, Change::Added}, {7, 11, Change::Removed}}};
    Document doc;
    doc.nodes.push_back(synopsis);
    CHECK(latex::render_to_string(doc) ==
          "\\begin{codeblock}\n@\\added{T \\exposid{val};}@\n@\\removed{U w;}@\n\\end{codeblock}\n");
}

TEST_CASE("latex - a marked top-level node sits in the draft's block environment") {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "g", .code = {"class g;", {}}, .roster = {}, .change = Change::Added});
    doc.nodes.push_back(FreeParagraph{{TextInline{"Gone."}}, Change::Removed});
    doc.nodes.push_back(Section{"g.s", "S", {FreeParagraph{{TextInline{"Kept."}}}}});
    CHECK(latex::render_to_string(doc) ==
          "\\begin{addedblock}\n\\begin{codeblock}\nclass g;\n\\end{codeblock}\n\\end{addedblock}\n"
          "\n"
          "\\begin{removedblock}\n\\pnum\nGone.\n\\end{removedblock}\n"
          "\n"
          "\\rSec3[g.s]{S}\n\n\\pnum\nKept.\n");
}

TEST_CASE("latex - a marked section or nested node closes in its block where it is") {
    Document doc;
    doc.nodes.push_back(Section{
        "g.s", "S", {FreeParagraph{{TextInline{"Kept."}}}, FreeParagraph{{TextInline{"New."}}, Change::Added}}});
    doc.nodes.push_back(Section{"g.r", "R", {FreeParagraph{{TextInline{"Gone."}}}}, Change::Removed});
    CHECK(latex::render_to_string(doc) ==
          "\\rSec3[g.s]{S}\n\n\\pnum\nKept.\n\n\\begin{addedblock}\n\\pnum\nNew.\n\\end{addedblock}\n"
          "\n"
          "\\begin{removedblock}\n\\rSec3[g.r]{R}\n\n\\pnum\nGone.\n\\end{removedblock}\n");
}

TEST_CASE("latex - adjacent top-level nodes with one mark share a block, which is what paper mode renders") {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "g", .code = {"class g;", {}}, .roster = {}});
    doc.nodes.push_back(FreeParagraph{{TextInline{"P."}}});
    const std::string plain = latex::render_to_string(doc);
    CHECK(plain == "\\begin{codeblock}\nclass g;\n\\end{codeblock}\n\n\\pnum\nP.\n");
    const std::string paper = latex::render_to_string(doc, {.paper_mode = true});
    CHECK(paper == "\\begin{addedblock}\n" + plain + "\\end{addedblock}\n");
    Document marked;
    marked.nodes = all_marked(doc.nodes, Change::Added);
    CHECK(latex::render_to_string(marked) == paper);
}

TEST_CASE("latex - a marked element and a marked item take their own blocks") {
    SpecItem item;
    item.decl.signatures.push_back({"void f();", {}});
    DescriptionElement kept;
    kept.kind = ElementKind::Effects;
    kept.body = {BodyParagraph{{TextInline{"Kept."}}}};
    DescriptionElement added;
    added.kind          = ElementKind::Remarks;
    added.body          = {BodyParagraph{{TextInline{"New."}}}};
    added.change        = Change::Added;
    item.descr.elements = {kept, added};
    CHECK(latex::render_to_string(item) == "\\begin{itemdecl}\nvoid f();\n\\end{itemdecl}\n\n\\begin{itemdescr}\n"
                                           "\\pnum\n\\effects\nKept.\n\n"
                                           "\\begin{addedblock}\n\\pnum\n\\remarks\nNew.\n\\end{addedblock}\n"
                                           "\\end{itemdescr}\n");
    item.change = Change::Removed;
    CHECK(latex::render_to_string(item).starts_with("\\begin{removedblock}\n\\begin{itemdecl}\n"));
    CHECK(latex::render_to_string(item).ends_with("\\end{itemdescr}\n\\end{removedblock}\n"));
    CHECK(latex::render_to_string(item, {.paper_mode = true}).starts_with("\\begin{addedblock}\n"));
}

TEST_CASE("latex - merged bodies preserve list continuations and table positions") {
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
    const auto out          = latex::render_to_string(item);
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
    CHECK(out.find("\\end{itemize}\nAfter the list.") != std::string::npos);
}

TEST_CASE("latex - a braced title macro renders as heading code") {
    Document doc;
    doc.nodes.push_back(Section{"gadget.class", R"(Class \tcode{gadget})", {}});
    const auto out = latex::render_to_string(doc);
    CHECK(out.find(R"(Class \tcode{gadget})") != std::string::npos);
}

TEST_CASE("latex - leading class prose and a labelled paragraph have no item wrapper") {
    SpecItem item;
    item.descr.leading.push_back(BodyParagraph{{TextInline{"The class wraps a value."}}});
    item.descr.elements.push_back(
        body_test::element(ElementKind::Recommended, {{TextInline{"Avoid allocation."}}}, {}));
    const auto out = latex::render_to_string(item);
    CHECK(out == "\\pnum\nThe class wraps a value.\n\n\\pnum\n\\recommended\nAvoid allocation.\n");
    CHECK(out.find("itemdescr") == std::string::npos);

    item.change = Change::Added;
    CHECK(latex::render_to_string(item) == "\\begin{addedblock}\n" + out + "\\end{addedblock}\n");
    item.change = Change::Removed;
    CHECK(latex::render_to_string(item) == "\\begin{removedblock}\n" + out + "\\end{removedblock}\n");
}

TEST_CASE("latex - a marked block closes in its block: a whole numbered paragraph, or just a continuation") {
    SpecItem item;
    item.decl.signatures.push_back({"void f();", {}});
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body = {
        BodyParagraph{{TextInline{"Kept."}}},
        Itemize{{{TextInline{"new item"}}}, Change::Added},
        BodyParagraph{{TextInline{"New."}}, false, Change::Added},
        BodyParagraph{{TextInline{"Gone."}}, false, Change::Removed},
    };
    item.descr.elements.push_back(std::move(effects));
    CHECK(latex::render_to_string(item) ==
          "\\begin{itemdecl}\nvoid f();\n\\end{itemdecl}\n\n\\begin{itemdescr}\n"
          "\\pnum\n\\effects\nKept.\n"
          "\\begin{addedblock}\n\\begin{itemize}\n\\item new item\n\\end{itemize}\n\\end{addedblock}\n"
          "\n\\begin{addedblock}\n\\pnum\nNew.\n\\end{addedblock}\n"
          "\n\\begin{removedblock}\n\\pnum\nGone.\n\\end{removedblock}\n"
          "\\end{itemdescr}\n");
}

TEST_CASE("latex - an elided paragraph is the unnumbered ellipsis") {
    Document doc;
    doc.nodes.push_back(Section{
        "g.s", "S", {FreeParagraph{{TextInline{"hidden"}}, Change::Elided}, FreeParagraph{{TextInline{"Kept."}}}}});
    CHECK(latex::render_to_string(doc) == "\\rSec3[g.s]{S}\n\n[\\ldots]\n\n\\pnum\nKept.\n");
}

// A top-level section given its draft number (issue #265) is preceded by the
// guarded \clausenumber hook; a nested section is not, since the counters
// carry on from its parent, and a top-level section without a number is
// untouched. The number reaches each `--split` fragment the same way, because
// a fragment is rendered as a document of its own. Ported from the second
// implementation of #265, which never reached main (issue #287).
TEST_CASE("latex - a numbered top-level section is preceded by the guarded clausenumber hook") {
    Document doc;
    doc.nodes.push_back(
        Section{"func.wrap.move", "Move-only wrapper", {Section{"func.wrap.move.general", "General", {}}}});
    doc.nodes.push_back(Section{"func.wrap.copy", "Copyable wrapper", {}});
    const std::string expected = R"(\ifdefined\clausenumber\clausenumber{22.10.17.4}\fi
\rSec3[func.wrap.move]{Move-only wrapper}

\rSec4[func.wrap.move.general]{General}

\rSec3[func.wrap.copy]{Copyable wrapper}
)";
    CHECK(latex::render_to_string(
              doc, {.base_section_depth = 3, .section_numbers = {{"func.wrap.move", "22.10.17.4"}}}) == expected);
    // A number for a section nested under the top level numbers nothing.
    CHECK(latex::render_to_string(
              doc, {.base_section_depth = 3, .section_numbers = {{"func.wrap.move.general", "22.10.17.4.1"}}})
              .find("clausenumber") == std::string::npos);
}

// The rest of the mathematics the importer reads (issue #339): a math span
// is its LaTeX, an ordinal closes the mathematics the variable or code
// before it opened, a placeholder can carry a subscript, and a code inline
// marked as mathematics is running text and takes no `\tcode`.
TEST_CASE("latex - a math span, an ordinal, a subscripted placeholder, and mathematics in running text") {
    using beman::specgen::ir::LayoutHint;
    using beman::specgen::ir::LayoutHintKind;
    beman::specgen::ir::CodeText math{"a[\\rho]", {{2, 6, SpanKind::Math, "\\rho"}}};
    beman::specgen::ir::CodeText ordinal{"ith",
                                         {{0, 1, SpanKind::MathVariable, "i"}, {1, 3, SpanKind::Ordinal, "th"}}};
    beman::specgen::ir::CodeText coded{"Ith", {{1, 3, SpanKind::Ordinal, "th"}}, {}, {}, {}};
    coded.hints = {LayoutHint{0, LayoutHintKind::MathOpen, false}};
    beman::specgen::ir::CodeText placeholder{"it_i",
                                             {{0, 2, SpanKind::Placeholder, "it"}, {2, 4, SpanKind::Subscript, "i"}}};
    beman::specgen::ir::CodeText coded_placeholder = placeholder;
    coded_placeholder.hints                        = {LayoutHint{0, LayoutHintKind::MathOpen, false}};
    beman::specgen::ir::CodeText code_sub{"Ds_T", {{2, 4, SpanKind::CodeSubscript, "T"}}};
    code_sub.hints = {LayoutHint{0, LayoutHintKind::MathOpen, true}};

    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(
        beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{CodeInline{math},
                                                                        TextInline{", the "},
                                                                        CodeInline{ordinal, true},
                                                                        TextInline{" and "},
                                                                        CodeInline{coded, true},
                                                                        TextInline{", "},
                                                                        CodeInline{placeholder},
                                                                        TextInline{", "},
                                                                        CodeInline{coded_placeholder},
                                                                        TextInline{", "},
                                                                        CodeInline{code_sub},
                                                                        TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));
    item.decl.signatures.push_back(math);

    const std::string out = latex::render_to_string(item);
    CHECK(out.contains("a[@$\\rho$@]\n"));
    CHECK(out.contains(
        R"(\tcode{a[$\rho$]}, the $i^\text{th}$ and $\tcode{I}^\text{th}$, \tcode{$\placeholder{it}_i$}, )"
        R"(\tcode{$\tcode{\placeholder{it}}_i$}, \tcode{$\tcode{Ds}_{\tcode{T}}$}.)"));
}

TEST_CASE("latex - a range is the draft's macro for its kind, around its bounds") {
    SpecItem item;
    item.descr.leading = {
        BodyParagraph{{TextInline{"In "},
                       RangeInline{RangeKind::HalfOpen,
                                   CodeText{"result - N", {Span{9, 10, SpanKind::MathVariable, "N"}}},
                                   CodeText{"a & b", {}}},
                       TextInline{" and "},
                       RangeInline{RangeKind::Counted, CodeText{"p", {}}, CodeText{"n", {}}},
                       TextInline{"."}}}};
    CHECK(latex::render_to_string(item).contains("In \\range{result - $N$}{a \\& b} and \\countedrange{p}{n}.\n"));
}

TEST_CASE("latex - a grammar term, an indexed definition and an adjective definition are the draft's macros") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"A "},
                                         TermInline{{TextInline{"type-id"}}, TermRole::Grammar},
                                         TextInline{", a "},
                                         TermInline{{TextInline{"width"}}, TermRole::FormatGrammar},
                                         TextInline{", the "},
                                         TermInline{.content   = {TextInline{"contained value"}},
                                                    .role      = TermRole::Definition,
                                                    .index     = "contained value!\\idxcode{optional}",
                                                    .adjective = 0},
                                         TextInline{" and a "},
                                         adjective_definition(TextInline{"contiguous"}, {TextInline{"container"}}),
                                         TextInline{"."}}}};
    CHECK(latex::render_to_string(item).contains(
        "A \\grammarterm{type-id}, a \\fmtgrammarterm{width}, the \\defnx{contained value}{contained "
        "value!\\idxcode{optional}} and a \\defnadj{contiguous}{container}.\n"));
}

TEST_CASE("latex - mathematics is written as the draft wrote it") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"At most "},
                                         MathInline{"E(\\tcode{i}) \\le N \\log N"},
                                         TextInline{" steps, or "},
                                         MathInline{.tex = "\\bigoh{N}", .bare = true},
                                         TextInline{"."}}}};
    CHECK(latex::render_to_string(item).contains("At most $E(\\tcode{i}) \\le N \\log N$ steps, or \\bigoh{N}.\n"));
}

TEST_CASE("latex - a header is the draft's macro for it") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"The header "},
                                         HeaderInline{"vector", HeaderRole::Named, "vector.syn"},
                                         TextInline{" and "},
                                         HeaderInline{"new", HeaderRole::Defined, ""},
                                         TextInline{"."}}}};
    CHECK(latex::render_to_string(item).contains("The header \\libheaderref{vector} and \\libheaderdef{new}.\n"));
}

TEST_CASE("latex - a formula is the draft's environment, and its reference \\eqref") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"As "}, RefInline{.stable_name = "x.sum", .equation = true}}},
                          Formula{"x.sum", "S = \\sum_i \\tcode{g.min()}\n  \\cdot R^i"}};
    const auto out     = latex::render_to_string(item);
    CHECK(out.contains("As \\eqref{x.sum}\n"));
    CHECK(out.contains("\\begin{formula}{x.sum}\nS = \\sum_i \\tcode{g.min()}\n  \\cdot R^i\n\\end{formula}\n"));
}

TEST_CASE("latex - a table is the draft's environment, with its arguments, headings and rules") {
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
    CHECK(latex::render_to_string(item).contains(R"(\begin{libreqtab3a}{The \tcode{X} requirements}{x.req}
\\ \topline
\lhdr{Expression} & \chdr{Operational} & \rhdr{Note} \\
& \chdr{semantics} & \\ \capsep
\endfirsthead
\continuedcaption\\
\topline
\lhdr{Expression} & \chdr{Operational} & \rhdr{Note} \\
& \chdr{semantics} & \\ \capsep
\endhead
\tcode{a|b} &
  none &
  \\ \rowsep
&
  R\&D &
  last \\
\end{libreqtab3a}
)"));
    table.environment  = "concepttable";
    table.layout       = "p{1in}ll";
    item.descr.leading = {table};
    const auto plain   = latex::render_to_string(item);
    CHECK(plain.contains("{x.req}\n{p{1in}ll}\n\\topline\n\\hdstyle{Expression} & \\hdstyle{Operational}"));
    CHECK_FALSE(plain.contains("\\endhead"));
}

TEST_CASE("latex - further paragraphs of an item stand apart from its text and from each other") {
    SpecItem           item;
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(
        Itemize{{beman::specgen::ir::ListItem{{TextInline{"one."}},
                                              {beman::specgen::ir::BodyParagraph{{TextInline{"two."}}},
                                               beman::specgen::ir::BodyParagraph{{TextInline{"three."}}}}}}});
    item.descr.elements.push_back(std::move(effects));

    CHECK(latex::render_to_string(item).contains("\\item one.\n\ntwo.\n\nthree.\n\\end{itemize}\n"));
}

TEST_CASE("latex - the small inline forms are the draft's macros") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{PhraseInline{.phrase = Phrase::Unicode, .index = "0020", .name = "space"},
                                         TextInline{" "},
                                         PhraseInline{Phrase::LogicalOperator, "or"},
                                         TextInline{" "},
                                         TermInline{{TextInline{"b"}}, TermRole::Bold},
                                         CodeInline{{"__LINE__", {{0, 8, SpanKind::Mname, "LINE"}}}},
                                         CodeInline{{"{", {{0, 1, SpanKind::Verbatim, "|"}}}},
                                         OldConceptRef{"Formatter", {}, OldConceptForm::New}}}};
    CHECK(latex::render_to_string(item).contains(
        "\\unicode{0020}{space} \\logop{or} \\textbf{b}\\mname{LINE}\\verb|{|\\newoldconcept{Formatter}\n"));
}

TEST_CASE("latex - a grammar and an output block are the draft's environments") {
    SpecItem item;
    item.descr.leading = {beman::specgen::ir::EnvironmentBlock{"ncbnf", "\\nontermdef{x}\\br\n    \\opt{y}"},
                          beman::specgen::ir::EnvironmentBlock{"outputblock", "  a & b"}};
    const auto out     = latex::render_to_string(item);
    CHECK(out.contains("\\begin{ncbnf}\n\\nontermdef{x}\\br\n    \\opt{y}\n\\end{ncbnf}\n"));
    CHECK(out.contains("\\begin{outputblock}\n  a & b\n\\end{outputblock}\n"));
}

TEST_CASE("latex - a cell's blocks are written in it") {
    TableCell cell{{TextInline{"Equivalent to"}}};
    cell.blocks = {AuthoredCode{{"f();", {}}}, Note{.body = {}, .tail = true}};
    TableCell bare;
    bare.blocks = {Itemize{{ListItem{{TextInline{"one"}}}}}};
    Table    table{.environment = "libefftab",
                   .stable_name = "x.eff",
                   .caption     = {TextInline{"Cap"}},
                   .rows        = {{{cell, bare}, TableRule::RowSep}}};
    SpecItem item;
    item.descr.leading = {table};
    CHECK(latex::render_to_string(item).contains("Equivalent to\n\\begin{codeblock}\nf();\n\\end{codeblock}\n"
                                                 "\\begin{tailnote}\n\\end{tailnote}\n&\n"
                                                 "  \\begin{itemize}\n\\item one\n\\end{itemize}\n"
                                                 "\\\\ \\rowsep\n\\end{libefftab}\n"));
}

TEST_CASE("latex - an element with no paragraph number of its own takes none") {
    beman::specgen::ir::SpecItem item;
    item.descr.elements = {{beman::specgen::ir::ElementKind::Mandates,
                            {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"One."}}}}},
                           {beman::specgen::ir::ElementKind::Returns,
                            {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"Two."}}, true}}}};
    const auto out      = latex::render_to_string(item);
    CHECK(out.contains("\\pnum\n\\mandates\nOne.\n\n\\returns\nTwo.\n"));
}

TEST_CASE("latex - an element's name is its macro's words") {
    beman::specgen::ir::SpecItem item;
    item.descr.leading = {beman::specgen::ir::BodyParagraph{
        {beman::specgen::ir::TextInline{"The "},
         beman::specgen::ir::ElementNameInline{beman::specgen::ir::ElementKind::Returns},
         beman::specgen::ir::TextInline{" element."}}}};
    CHECK(latex::render_to_string(item).contains("The \\returns element.\n"));
}

TEST_CASE("latex - an index entry takes a line of its own") {
    beman::specgen::ir::SpecItem item;
    item.descr.leading    = {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"Blocks on "},
                                                                beman::specgen::ir::IndexInline{"\\indextext{block}"},
                                                                beman::specgen::ir::TextInline{"the object. "},
                                                                beman::specgen::ir::IndexInline{"\\indextext{end}"}}}};
    const std::string out = latex::render_to_string(item);
    CHECK(out.contains("Blocks on\n\\indextext{block}%\nthe object.\n\\indextext{end}%\n"));
    CHECK_FALSE(out.contains("\\indextext{end}%\n\n"));
}

TEST_CASE("latex - a caret and a reflection are the draft's macros") {
    using beman::specgen::ir::Span;
    using beman::specgen::ir::SpanKind;
    const auto written = [](std::string_view argument) {
        const auto code = beman::specgen::draft_import::parse_code_argument(argument);
        REQUIRE(code);
        return beman::specgen::backend::draft_code_inline({*code});
    };

    // As the draft writes them, the space and the empty group included.
    CHECK(written("\\caret\\caret E") == "\\tcode{\\caret\\caret E}");
    CHECK(written("\\caret{} y") == "\\tcode{\\caret{} y}");
    CHECK(written("operator\\caret=") == "\\tcode{operator\\caret=}");
    CHECK(written("\\caret") == "\\tcode{\\caret}");
    CHECK(written("\\reflexpr{x}") == "\\tcode{\\reflexpr{x}}");

    const beman::specgen::ir::CodeText listing{"^^int", {Span{0, 5, SpanKind::Reflexpr, ""}}};
    CHECK(beman::specgen::backend::draft_span_codeblock(listing.spans[0], listing.text) == "@\\reflexpr{int}@");
    CHECK(beman::specgen::backend::draft_span_codeblock(Span{0, 1, SpanKind::Caret, ""}, "^") == "@\\caret{}@");
}

TEST_CASE("latex - a reflection around spans is the draft's macro around them") {
    const auto written = [](std::string_view argument) {
        const auto code = beman::specgen::draft_import::parse_code_argument(argument);
        REQUIRE(code);
        return beman::specgen::backend::draft_code_inline({*code});
    };
    CHECK(written("\\reflexpr{$P$}") == "\\tcode{\\reflexpr{$P$}}");
    CHECK(written("parent_of(\\brk{}\\reflexpr{$E$}))") == "\\tcode{parent_of(\\brk{}\\reflexpr{$E$}))}");
    CHECK(written("\\reflexpr{Z<\\placeholder{TARG-SPLICE}(Args)...>}") ==
          "\\tcode{\\reflexpr{Z<\\placeholder{TARG-SPLICE}(Args)...>}}");
    CHECK(written("\\reflexpr{TCls<$V$>}[0]") == "\\tcode{\\reflexpr{TCls<$V$>}[0]}");
    CHECK(written("\\reflexpr{char}\\&") == "\\tcode{\\reflexpr{char}\\&}");
}

TEST_CASE("latex - a description with no declaration is its elements and no declaration block") {
    beman::specgen::ir::SpecItem item;
    item.bare_itemdescr = true;
    beman::specgen::ir::DescriptionElement throws;
    throws.kind         = beman::specgen::ir::ElementKind::Throws;
    throws.body         = {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"Nothing."}}}};
    item.descr.elements = {throws};
    CHECK(latex::render_to_string(item) == "\\begin{itemdescr}\n\\pnum\n\\throws\nNothing.\n\\end{itemdescr}\n");
}

TEST_CASE("latex - an index entry with no layout takes a line of its own with its percent sign") {
    namespace ir = beman::specgen::ir;
    ir::SpecItem item;
    item.descr.leading = {
        ir::BodyParagraph{{ir::TextInline{"a "}, ir::IndexInline{"\\indextext{x}"}, ir::TextInline{"b"}}}};
    const std::string out = latex::render_to_string(item);
    CHECK(out.contains("a\n\\indextext{x}%\nb"));
}
