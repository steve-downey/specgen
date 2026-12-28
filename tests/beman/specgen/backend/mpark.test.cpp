// tests/beman/specgen/backend/mpark.test.cpp                       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// These deliberately shadow `latex.test.cpp` case for case: the same
// hand-built IR, asserted against the other target's conventions. Where a case
// here has no twin there, or asserts the *opposite* of its twin, that is a
// real difference between the two backends and the comment says which.

#include <beman/specgen/backend/mpark.hpp>
#include <beman/specgen/backend/mpark.hpp> // Re-inclusion verification

#include <beman/specgen/backend/element_label.hpp>

#include <beman/specgen/body_test.hpp>
#include <beman/specgen/draft_import.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

namespace mpark   = beman::specgen::backend::mpark;
namespace backend = beman::specgen::backend;
using namespace beman::specgen::ir;

TEST_CASE("mpark - HeaderIsIdempotent") {
    // Placeholder: verifies header re-inclusion safety and build coherency.
    // This test always passes if the file compiles.
    REQUIRE(true);
}

// The same [optional.observe]/value_or shape latex.test.cpp opens with, so the
// two expected strings can be read side by side.
TEST_CASE("mpark - value_or golden") {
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

    const std::string expected =
        R"(::: wording

```cpp
template<class U = remove_cv_t<T>> constexpr remove_cv_t<T> value_or(U&& v) const &;
```

[#]{.pnum} *Mandates*: `is_copy_constructible_v<T>` is `true` and `is_convertible_v<U, T>` is `true`.

[#]{.pnum} *Effects*: Equivalent to:

```cpp
return has_value() ? **this : static_cast<remove_cv_t<T>>(std::forward<U>(v));
```

:::
)";

    CHECK(mpark::render_to_string(item) == expected);
}

TEST_CASE("mpark - a term is italic and a fixed phrase is its words") {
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
    CHECK(mpark::render_to_string(item).contains(
        "An implementation-defined [ntbs]{.smallcaps} is a *valid `T`* in the *Effects* of "
        "C++[blas1]. See also: ISO C, 7.24.6"));
}

TEST_CASE("mpark - spans use the framework's embedded-Markdown convention") {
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

    const std::string out = mpark::render_to_string(item);
    // `$x$` is the framework's shorthand for `@*x*@`, and it works the same
    // inside a fence and inside inline code — which is why, unlike the LaTeX
    // backend, there is only one escape function and no `@...@`-in-codeblock
    // counterpart to assert.
    CHECK(out.find("T $val$;") != std::string::npos);
    CHECK(out.find("`$see below$`") != std::string::npos);
    CHECK(out.find("see ([optional.general](){.sref}).") != std::string::npos);
}

TEST_CASE("mpark - implementation-defined spans use the framework's italic shorthand") {
    SpecItem item;
    item.decl.signatures.push_back(
        {"using iterator = implementation-defined;", {{17, 39, SpanKind::ImplDefined, ""}}});
    CHECK(mpark::render_to_string(item).find("using iterator = $implementation-defined$;") != std::string::npos);
}

// The opposite assertion to its latex.test.cpp twin, on purpose: there, a
// CodeInline that is entirely one span drops the \tcode wrapper because
// \exposid/\seebelow already set the code font. Here the backticks *are* the
// code font, so dropping them would lose it.
TEST_CASE("mpark - a whole-span code inline keeps its backticks") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{CodeInline{{"VAL", {{0, 3, SpanKind::ExposId, "val"}}}}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = mpark::render_to_string(item);
    CHECK(out.find("`$val$`") != std::string::npos);
}

TEST_CASE("mpark - a partially-spanned code inline is one backticked run") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{
        TextInline{"Equivalent to "}, CodeInline{{"x.VAL", {{2, 5, SpanKind::ExposId, "val"}}}}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = mpark::render_to_string(item);
    CHECK(out.find("`x.$val$`") != std::string::npos);
}

TEST_CASE("mpark - a placeholder span") {
    SpecItem item;
    item.decl.signatures.push_back({"void f(PH);", {}});
    item.decl.signatures.back().spans.push_back({7, 9, SpanKind::Placeholder, "unspecified"});

    CHECK(mpark::render_to_string(item).find("void f($unspecified$);") != std::string::npos);
}

// A placeholder for cv-qualifiers is italic, as any placeholder is. The draft's
// \opt prints its argument and an italic subscript "opt"; the framework's manual
// writes that after code as `~_opt_~`, which is Markdown and so needs the `@...@`
// that a changed run has already opened.
TEST_CASE("mpark - a cv-qualifier span is italic and an optional span takes a subscript opt") {
    beman::specgen::ir::CodeText code{"R(G::*)(A...) cv2 & noexcept(E)",
                                      {{14, 17, SpanKind::CvQualifier, "cv2"}, {18, 19, SpanKind::Optional, ""}}};
    SpecItem                     item;
    item.decl.signatures.push_back(code);
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"Of the form "}, CodeInline{code}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = mpark::render_to_string(item);
    CHECK(out.contains("\nR(G::*)(A...) $cv2$ &@~_opt_~@ noexcept(E)\n"));
    CHECK(out.contains("Of the form `R(G::*)(A...) $cv2$ &@~_opt_~@ noexcept(E)`."));

    code.changes.push_back({0, code.text.size(), beman::specgen::ir::Change::Added});
    SpecItem changed;
    changed.decl.signatures.push_back(code);
    CHECK(mpark::render_to_string(changed).contains("@[R(G::*)(A...) *cv2* &~_opt_~ noexcept(E)]{.add}@"));
}

// Mathematics inside code (issue #311). A variable is italic, which is the
// `$x$` shorthand. A subscript is Markdown's `~x~`, in an `@...@` unless a
// changed run has opened one; a name in it is italic and a number upright.
TEST_CASE("mpark - code as a subscript is upright") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{
        {CodeInline{{"i_x", {{0, 1, SpanKind::MathVariable, "i"}, {1, 3, SpanKind::CodeSubscript, "x"}}}}}}};
    CHECK(mpark::render_to_string(item).contains("`$i$@~x~@`"));
}

TEST_CASE("mpark - a math variable is italic and a subscript is a subscript") {
    beman::specgen::ir::CodeText code{
        "get<i>(T_i, T_1)",
        {{4, 5, SpanKind::MathVariable, "i"}, {8, 10, SpanKind::Subscript, "i"}, {13, 15, SpanKind::Subscript, "1"}}};
    SpecItem item;
    item.decl.signatures.push_back(code);
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"The element "}, CodeInline{code}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = mpark::render_to_string(item);
    CHECK(out.contains("\nget<$i$>(T@~_i_~@, T@~1~@)\n"));
    CHECK(out.contains("The element `get<$i$>(T@~_i_~@, T@~1~@)`."));

    code.changes.push_back({0, code.text.size(), beman::specgen::ir::Change::Added});
    SpecItem changed;
    changed.decl.signatures.push_back(code);
    CHECK(mpark::render_to_string(changed).contains("@[get<*i*>(T~_i_~, T~1~)]{.add}@"));
}

// The rest of the mathematics the importer reads in code (issue #327). The
// ellipsis is the three dots. Where the draft opened the mathematics is
// LaTeX's business, so the hint is not written and the subscript is as ever.
TEST_CASE("mpark - an ellipsis span is its dots, and a subscript does not care where the mathematics opened") {
    using beman::specgen::ir::LayoutHint;
    using beman::specgen::ir::LayoutHintKind;
    const beman::specgen::ir::CodeText code{"tuple<T_i...>, T_0, ..., r_K",
                                            {{7, 9, SpanKind::Subscript, "i"},
                                             {16, 18, SpanKind::Subscript, "0"},
                                             {20, 23, SpanKind::Ellipsis, ""},
                                             {25, 26, SpanKind::MathVariable, "r"},
                                             {26, 28, SpanKind::Subscript, "K"}},
                                            {},
                                            {LayoutHint{6, LayoutHintKind::MathOpen, false}}};
    SpecItem                           item;
    DescriptionElement                 remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"See "}, CodeInline{code}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    CHECK(mpark::render_to_string(item).contains("See `tuple<T@~_i_~@...>, T@~0~@, ..., $r$@~_K_~@`."));
}

// The draft's tie (issue #312) is the one hint with a meaning outside LaTeX. In
// running text it is Markdown's no-break space; inside code the backticks are
// verbatim, so the space stays a space.
TEST_CASE("mpark - a tie in running text is a no-break space, and the other hints are not written") {
    using beman::specgen::ir::LayoutHintKind;
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{
        TextInline{"Within subclause ", {{7, LayoutHintKind::Hyphen}, {16, LayoutHintKind::Tie}}},
        beman::specgen::ir::RefInline{.stable_name = "gadget", .bare = true},
        TextInline{", "},
        CodeInline{{"R(*)(G) noexcept", {}, {}, {{7, LayoutHintKind::Tie}}}},
        TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = mpark::render_to_string(item);
    CHECK(out.contains("Within subclause&nbsp;[gadget](){.sref}, `R(*)(G) noexcept`."));
}

// The draft's line-break hints are LaTeX typesetting. They are beside the code,
// not in it, so this backend writes the code and never sees them.
TEST_CASE("mpark - a line-break hint is not written") {
    using beman::specgen::ir::LayoutHintKind;
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{
        CodeInline{{"std::forward<Args>(args)...", {}, {}, {{18, LayoutHintKind::Break, true}}}},
        TextInline{" and "},
        CodeInline{{"bound-entity", {{0, 12, SpanKind::ExposId, "bound-entity"}}, {}, {{8, LayoutHintKind::Hyphen}}}},
        TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));
    CHECK(mpark::render_to_string(item).contains("`std::forward<Args>(args)...` and `$bound-entity$`."));
}

// A Ref span is a cross-reference in a synopsis group comment, where
// the draft's `\ref` sets a bare "[optional.ctor]" -- so no parentheses, unlike
// the RefInline case above, which is `\iref`'s parenthesized prose form. The
// display text in CodeText::text is already the rendered shape.
TEST_CASE("mpark - a ref span in a synopsis group comment") {
    Document doc;
    doc.nodes.push_back(Synopsis{
        .name   = "optional",
        .code   = {"class optional {\n  // [optional.ctor], constructors\n  optional();\n};",
                   {{22, 37, SpanKind::Ref, "optional.ctor"}}},
        .roster = {},
    });

    const std::string out = mpark::render_to_string(doc);
    CHECK(out.find("// @[optional.ctor](){.sref}@, constructors") != std::string::npos);
    // The parenthesized form belongs to RefInline, in prose, and must not
    // leak into a comment.
    CHECK(out.find("([optional.ctor]") == std::string::npos);
    // And no LaTeX survives into markdown -- the whole point of this backend.
    CHECK(out.find("\\ref{") == std::string::npos);
}

TEST_CASE("mpark - a concept reference is code font") {
    SpecItem           item;
    DescriptionElement constraints;
    constraints.kind = ElementKind::Constraints;
    constraints.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{
        CodeInline{{"T", {}}}, TextInline{" models "}, ConceptRef{"copy_constructible"}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(constraints));

    CHECK(mpark::render_to_string(item).find("`T` models `copy_constructible`.") != std::string::npos);
}

TEST_CASE("mpark - every element kind renders as its draft label") {
    for (int i = 0; i <= static_cast<int>(ElementKind::Default); ++i) {
        const auto kind = static_cast<ElementKind>(i);
        SpecItem   item;
        item.decl.signatures.push_back({"int f();", {}});
        item.descr.elements.push_back(body_test::element(kind, {{TextInline{"Prose."}}}, {}));

        const std::string out      = mpark::render_to_string(item);
        const std::string expected = "[#]{.pnum} *" + std::string(backend::element_label(kind)) + "*: Prose.";
        INFO("kind: " << element_name(kind));
        CHECK(out.find(expected) != std::string::npos);
    }
}

TEST_CASE("mpark - multi-paragraph element repeats the pnum but not the label") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    item.descr.elements.push_back(
        body_test::element(ElementKind::Effects, {{TextInline{"First."}}, {TextInline{"Second."}}}, {}));

    const std::string expected =
        R"(::: wording

```cpp
int f();
```

[#]{.pnum} *Effects*: First.

[#]{.pnum} Second.

:::
)";
    CHECK(mpark::render_to_string(item) == expected);
}

TEST_CASE("mpark - an itemize is a nested auto-numbered sublist") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    DescriptionElement constraints;
    constraints.kind = ElementKind::Constraints;
    constraints.body.push_back(
        Itemize{{{CodeInline{{"A", {}}}, TextInline{" is "}, CodeInline{{"true", {}}}, TextInline{","}},
                 {CodeInline{{"B", {}}}, TextInline{" is "}, CodeInline{{"false", {}}}, TextInline{"."}}}});
    item.descr.elements.push_back(std::move(constraints));

    // No lead-in prose, so the list is the element's whole content and opens
    // its own numbered paragraph, carrying the label.
    const std::string expected =
        R"(::: wording

```cpp
int f();
```

[#]{.pnum} *Constraints*:

- [#.#]{.pnum} `A` is `true`,
- [#.#]{.pnum} `B` is `false`.

:::
)";
    CHECK(mpark::render_to_string(item) == expected);
}

TEST_CASE("mpark - an itemize with lead-in prose stays in that paragraph") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(
        beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"Equivalent to:"}}});
    effects.body.push_back(Itemize{{{TextInline{"one,"}}, {TextInline{"two."}}}});
    item.descr.elements.push_back(std::move(effects));

    const std::string out = mpark::render_to_string(item);
    // A blank line between the lead-in and the list, without which pandoc
    // reads the first bullet as a lazy continuation of the paragraph.
    CHECK(out.find("[#]{.pnum} *Effects*: Equivalent to:\n\n- [#.#]{.pnum} one,\n- [#.#]{.pnum} two.\n") !=
          std::string::npos);
}

TEST_CASE("mpark - same-kind authored itemizes concatenate") {
    SpecItem           item;
    DescriptionElement first;
    first.kind = ElementKind::Constraints;
    first.body.push_back(Itemize{{{TextInline{"one,"}}}});
    DescriptionElement second;
    second.kind = ElementKind::Constraints;
    second.body.push_back(Itemize{{{TextInline{"two."}}}});
    item.descr.elements = {std::move(first), std::move(second)};

    const std::string out = mpark::render_to_string(item);
    CHECK(out.find("- [#.#]{.pnum} one,\n- [#.#]{.pnum} two.\n") != std::string::npos);
}

TEST_CASE("mpark - an authored two-dimensional table is a native pipe table") {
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

    const std::string out = mpark::render_to_string(item);
    CHECK(out.find("[#]{.pnum} *Effects*:\n\n"
                   "| | has \\| value | has no value |\n"
                   "|---|---|---|\n"
                   "| **`rhs`** | assigns | initializes |\n"
                   "| **empty** | destroys | no effect |\n"
                   ": [`operator=` effects]{#optional.assign.copy}\n") != std::string::npos);
    const auto first_table  = out.find("{#optional.assign.copy}\n");
    const auto second_table = out.find("{#optional.assign.second}\n");
    REQUIRE(first_table != std::string::npos);
    REQUIRE(second_table != std::string::npos);
    CHECK(first_table < second_table);
}

TEST_CASE("mpark - an authored flat two-column table is a native pipe table") {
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

    const std::string out = mpark::render_to_string(item);
    CHECK(out.find("[#]{.pnum} *Remarks*:\n\n"
                   "| Constant \\| ish | Meaning |\n"
                   "|---|---|\n"
                   "| `invalid_byte` | bad byte |\n"
                   "| `truncated_sequence` | short read |\n"
                   ": [`whatwg_error` meanings]{#demo.errors.tab}\n") != std::string::npos);
}

// An authored element and its derived twin are one description, so the
// label is emitted once for the run — the same fold latex.cpp performs.
TEST_CASE("mpark - adjacent same-kind elements share one label") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    DescriptionElement derived;
    derived.kind    = ElementKind::Mandates;
    derived.derived = true;
    derived.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"Derived."}}});
    DescriptionElement authored;
    authored.kind = ElementKind::Mandates;
    authored.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"Authored."}}});
    item.descr.elements.push_back(std::move(derived));
    item.descr.elements.push_back(std::move(authored));

    const std::string out = mpark::render_to_string(item);
    CHECK(out.find("[#]{.pnum} *Mandates*: Derived.\n\n[#]{.pnum} Authored.\n") != std::string::npos);
    CHECK(out.find("*Mandates*: Authored.") == std::string::npos);
}

TEST_CASE("mpark - grouped overloads share one code fence") {
    SpecItem item;
    item.decl.signatures.push_back({"constexpr optional() noexcept;", {}});
    item.decl.signatures.push_back({"constexpr optional(nullopt_t) noexcept;", {}});
    item.descr.elements.push_back(
        body_test::element(ElementKind::Ensures, {{TextInline{"*this does not contain a value."}}}, {}));

    CHECK(mpark::render_to_string(item).find(
              "```cpp\nconstexpr optional() noexcept;\nconstexpr optional(nullopt_t) noexcept;\n```") !=
          std::string::npos);
}

TEST_CASE("mpark - a decl with no description emits only its fence") {
    SpecItem item;
    item.decl.signatures.push_back({"optional(const optional&) = default;", {}});
    CHECK(mpark::render_to_string(item) ==
          "::: wording\n\n```cpp\noptional(const optional&) = default;\n```\n\n:::\n");
}

TEST_CASE("mpark - a description with no declaration emits no fence") {
    // A class's own wording (design §6): an itemdescr with no itemdecl. The
    // fence would be the empty code block design §9 rejects on a synopsis.
    SpecItem item;
    item.descr.elements.push_back(
        body_test::element(ElementKind::Remarks, {{TextInline{"A defined class's own description."}}}, {}));

    CHECK(mpark::render_to_string(item) ==
          "::: wording\n\n[#]{.pnum} *Remarks*: A defined class's own description.\n\n:::\n");
}

TEST_CASE("mpark - index entries are dropped") {
    SpecItem item;
    item.decl.signatures.push_back(
        {"optional value;", {{0, 8, SpanKind::LibraryIndex, ""}, {9, 14, SpanKind::LibraryIndex, "optional"}}});
    item.decl.index.push_back({IndexKind::Global, "optional", ""});
    item.decl.index.push_back({IndexKind::Member, "value", "optional"});

    // A paper fragment builds no index; the entries leave no trace at all.
    const std::string out = mpark::render_to_string(item);
    CHECK(out.find("index") == std::string::npos);
    CHECK(out.find("optional value;") != std::string::npos);
}

TEST_CASE("mpark - document with sections, synopsis, and free prose") {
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

    // A nested section descends one heading level. The whole root is one
    // `::: wording` div, which is where `[#]{.pnum}` numbering restarts.
    const std::string expected =
        R"(::: wording

## Observers [optional.observe](){.sref} {-}

```cpp
constexpr bool has_value() const noexcept;
```

[#]{.pnum} A program that instantiates it is ill-formed.

### Deeper [optional.observe.deep](){.sref} {-}

:::
)";
    CHECK(mpark::render_to_string(doc) == expected);
}

TEST_CASE("mpark - base heading level is an option") {
    Document doc;
    Section  sec;
    sec.stable_name = "optional.ctor";
    sec.title       = "Constructors";
    doc.nodes.push_back(std::move(sec));

    CHECK(mpark::render_to_string(doc, {.base_heading_level = 4}).find("#### Constructors [optional.ctor]") !=
          std::string::npos);
}

// The base moves the *origin*, not the descent: at any base a nested section
// is still one `#` deeper than its parent. Issue #97 is what happens when the
// origin cannot be moved -- a paper writing its own sections at `##` gets its
// generated clauses at `##` too, as siblings of "Abstract" rather than as
// children of the "Wording" heading that introduces them.
TEST_CASE("mpark - a nested section descends from a non-default base") {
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

    const std::string expected =
        R"(::: wording

### Transcoding [transcode](){.sref} {-}

#### Error types [transcode.errors](){.sref} {-}

##### Enumerators [transcode.errors.enum](){.sref} {-}

:::
)";
    CHECK(mpark::render_to_string(doc, {.base_heading_level = 3}) == expected);
}

// The cap is on the *descent*, which is the document's business, not on the
// base, which is the author's: the driver refuses a base past six outright
// (issue #97), so what saturates here is a document that nests below whatever
// base it was given.
TEST_CASE("mpark - heading level saturates at six on the way down") {
    Document doc;
    Section  outer;
    outer.stable_name = "deep";
    Section inner;
    inner.stable_name = "deep.deeper";
    outer.children.push_back(std::move(inner));
    doc.nodes.push_back(std::move(outer));

    const std::string expected =
        R"(::: wording

###### [deep](){.sref} {-}

###### [deep.deeper](){.sref} {-}

:::
)";
    CHECK(mpark::render_to_string(doc, {.base_heading_level = 6}) == expected);
}

TEST_CASE("mpark - a titleless section emits no double space") {
    Document doc;
    Section  sec;
    sec.stable_name = "optional.ctor";
    doc.nodes.push_back(std::move(sec));

    CHECK(mpark::render_to_string(doc) == "::: wording\n\n## [optional.ctor](){.sref} {-}\n\n:::\n");
}

// --- --new-root (issues #89, #94): a paper's own proposed clause is not yet
// in the srefs database `.sref` looks up, so its class is dropped everywhere a
// stable name is rendered; a citation of a name outside every root keeps it.
// A root covers its whole subtree, and the option accumulates, because one
// paper may propose several headers.

TEST_CASE("new-root - a Section heading under the root drops .sref, one outside it does not") {
    Document doc;
    Section  root;
    root.stable_name = "transcode";
    root.title       = "Header <transcode> synopsis";
    Section under;
    under.stable_name = "transcode.errors";
    under.title       = "Errors";
    root.children.push_back(std::move(under));
    doc.nodes.push_back(std::move(root));
    Section outside;
    outside.stable_name = "range.utility";
    outside.title       = "General utilities";
    doc.nodes.push_back(std::move(outside));

    const std::string out = mpark::render_to_string(doc, {.new_roots = {"transcode"}});
    CHECK(out.find("## Header <transcode> synopsis [transcode] {-}") != std::string::npos);
    CHECK(out.find("### Errors [transcode.errors] {-}") != std::string::npos);
    CHECK(out.find("## General utilities [range.utility](){.sref} {-}") != std::string::npos);
}

TEST_CASE("new-root - a Ref span under the root drops .sref, in the synopsis comment") {
    Document doc;
    doc.nodes.push_back(Synopsis{
        .name   = "widget",
        .code   = {"class widget {\n  // [transcode.ctor], constructors\n  widget();\n};",
                   {{20, 36, SpanKind::Ref, "transcode.ctor"}}},
        .roster = {},
    });

    const std::string out = mpark::render_to_string(doc, {.new_roots = {"transcode"}});
    CHECK(out.find("// @[transcode.ctor]@, constructors") != std::string::npos);
    CHECK(out.find(".sref") == std::string::npos);
}

TEST_CASE("new-root - a RefInline citation outside the root keeps .sref, one under it does not") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(
        beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"See "},
                                                                        RefInline{"transcode.errors"},
                                                                        TextInline{" and "},
                                                                        RefInline{"range.utility"},
                                                                        TextInline{"."}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = mpark::render_to_string(item, {.new_roots = {"transcode"}});
    CHECK(out.find("([transcode.errors])") != std::string::npos);
    CHECK(out.find("([range.utility](){.sref})") != std::string::npos);
}

TEST_CASE("new-root - an exact match and a name at any depth are under the root; a longer prefix is not") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(
        beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{RefInline{"transcode"},
                                                                        TextInline{" "},
                                                                        RefInline{"transcode.errors"},
                                                                        TextInline{" "},
                                                                        RefInline{"transcode.whatwg.decode.iterator"},
                                                                        TextInline{" "},
                                                                        RefInline{"transcoded.other"}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = mpark::render_to_string(item, {.new_roots = {"transcode"}});
    CHECK(out.find("([transcode])") != std::string::npos);
    CHECK(out.find("([transcode.errors])") != std::string::npos);
    // The whole subtree, not one segment: three levels down is still the
    // paper's own clause, which is what the help text now says (issue #94).
    CHECK(out.find("([transcode.whatwg.decode.iterator])") != std::string::npos);
    CHECK(out.find("([transcoded.other](){.sref})") != std::string::npos);
}

// A paper proposing two headers gives a root for each, and both subtrees are
// its own (issue #94): `beman.transcode`'s `<transcode>` and `<null_term>`
// are the case that asked for it.
TEST_CASE("new-root - two roots both apply, and a name under neither keeps .sref") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(
        beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{RefInline{"transcode.reqs"},
                                                                        TextInline{" "},
                                                                        RefInline{"null.term.adaptor"},
                                                                        TextInline{" "},
                                                                        RefInline{"range.utility"}}});
    item.descr.elements.push_back(std::move(remarks));

    const std::string out = mpark::render_to_string(item, {.new_roots = {"transcode", "null.term"}});
    CHECK(out.find("([transcode.reqs])") != std::string::npos);
    CHECK(out.find("([null.term.adaptor])") != std::string::npos);
    CHECK(out.find("([range.utility](){.sref})") != std::string::npos);
}

// The first root survives the second: the defect issue #94 reports is that
// passing the flag twice used to drop everything but the last name given.
TEST_CASE("new-root - a Section heading under either of two roots drops .sref") {
    Document doc;
    Section  transcode;
    transcode.stable_name = "transcode";
    transcode.title       = "Header <transcode> synopsis";
    doc.nodes.push_back(std::move(transcode));
    Section null_term;
    null_term.stable_name = "null.term.adaptor";
    null_term.title       = "Adaptor";
    doc.nodes.push_back(std::move(null_term));
    Section outside;
    outside.stable_name = "range.utility";
    outside.title       = "General utilities";
    doc.nodes.push_back(std::move(outside));

    const std::string out = mpark::render_to_string(doc, {.new_roots = {"transcode", "null.term"}});
    CHECK(out.find("## Header <transcode> synopsis [transcode] {-}") != std::string::npos);
    CHECK(out.find("## Adaptor [null.term.adaptor] {-}") != std::string::npos);
    CHECK(out.find("## General utilities [range.utility](){.sref} {-}") != std::string::npos);
}

TEST_CASE("new-root - empty (the default) changes nothing") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(
        beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{RefInline{"transcode.errors"}}});
    item.descr.elements.push_back(std::move(remarks));

    CHECK(mpark::render_to_string(item).find("([transcode.errors](){.sref})") != std::string::npos);
    CHECK(mpark::render_to_string(item, {.new_roots = {}}).find("([transcode.errors](){.sref})") != std::string::npos);
}

// A synopsis holds no numbered paragraph, so wrapping one would leave an empty
// wording div around a code fence.
TEST_CASE("mpark - a top-level synopsis takes no wording div") {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "optional", .code = {"template<class T> class optional;", {}}, .roster = {}});

    CHECK(mpark::render_to_string(doc) == "```cpp\ntemplate<class T> class optional;\n```\n");
}

TEST_CASE("mpark - each top-level node gets its own wording div") {
    Document doc;
    SpecItem first;
    first.decl.signatures.push_back({"int f();", {}});
    SpecItem second;
    second.decl.signatures.push_back({"int g();", {}});
    doc.nodes.push_back(std::move(first));
    doc.nodes.push_back(std::move(second));

    const std::string out = mpark::render_to_string(doc);
    // Numbering restarts per div, which is what puts a restart at each root.
    CHECK(out == "::: wording\n\n```cpp\nint f();\n```\n\n:::\n\n::: wording\n\n```cpp\nint g();\n```\n\n:::\n");
}

// --- paper mode ------------------------------------------------------------

TEST_CASE("mpark - paper mode wraps the fragment in an add div") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    item.descr.elements.push_back(body_test::element(ElementKind::Effects, {{TextInline{"Does a thing."}}}, {}));

    const std::string expected =
        R"(::: add

::: wording

```cpp
int f();
```

[x]{.pnum} *Effects*: Does a thing.

:::

:::
)";
    CHECK(mpark::render_to_string(item, {.paper_mode = true}) == expected);
    // Off by default: the existing rendering is untouched.
    CHECK(mpark::render_to_string(item).find("::: add") == std::string::npos);
}

// The literal has to advance. `[x]{.pnum}` five times renders five paragraphs
// all numbered "x", because the filter treats a non-`#`, non-decimal part as a
// literal and copies it through -- so the sequence is x, x+1, x+2, which is
// what P4307R0 writes by hand.
TEST_CASE("mpark - added paragraph numbers run x, x+1, x+2") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    item.descr.elements.push_back(body_test::element(
        ElementKind::Effects, {{TextInline{"First."}}, {TextInline{"Second."}}, {TextInline{"Third."}}}));

    const std::string out = mpark::render_to_string(item, {.paper_mode = true});
    CHECK(out.find("[x]{.pnum} *Effects*: First.") != std::string::npos);
    CHECK(out.find("[x+1]{.pnum} Second.") != std::string::npos);
    CHECK(out.find("[x+2]{.pnum} Third.") != std::string::npos);
    CHECK(out.find("[#]{.pnum}") == std::string::npos);
}

// A sublist item takes its lead-in paragraph's literal with `.#` after it: the
// filter *does* auto-number a `#` part under a literal parent, so these render
// x.1, x.2 -- and not "x.x", which would number every item alike.
TEST_CASE("mpark - an added sublist hangs off its lead-in paragraph's literal") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    DescriptionElement constraints;
    constraints.kind = ElementKind::Constraints;
    constraints.body.push_back(Itemize{{{TextInline{"one,"}}, {TextInline{"two."}}}});
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"Then this."}}});
    item.descr.elements.push_back(std::move(constraints));
    item.descr.elements.push_back(std::move(effects));

    const std::string out = mpark::render_to_string(item, {.paper_mode = true});
    CHECK(out.find("[x]{.pnum} *Constraints*:") != std::string::npos);
    CHECK(out.find("- [x.#]{.pnum} one,") != std::string::npos);
    CHECK(out.find("- [x.#]{.pnum} two.") != std::string::npos);
    // The sublist does not consume a paragraph number of its own.
    CHECK(out.find("[x+1]{.pnum} *Effects*: Then this.") != std::string::npos);
}

// One ascending run over the whole fragment, across every `::: wording` div in
// it, under one `::: add`. It used to restart per div, on the reasoning that
// this matched `[#]` -- but the filter counts `#` across divs and does not
// count literals at all, so restarting emitted `x` again at the top of each
// one and a multi-div subclause showed every paragraph as "x" (issue #57).
TEST_CASE("mpark - added numbering runs across wording divs, under one add div") {
    Document doc;
    for (const char* name : {"first", "second"}) {
        Section sec;
        sec.stable_name = name;
        sec.title       = name;
        SpecItem item;
        item.decl.signatures.push_back({"int f();", {}});
        item.descr.elements.push_back(
            body_test::element(ElementKind::Effects, {{TextInline{"One."}}, {TextInline{"Two."}}}, {}));
        sec.children.push_back(std::move(item));
        doc.nodes.push_back(std::move(sec));
    }

    const std::string out = mpark::render_to_string(doc, {.paper_mode = true});
    // Exactly one editing instruction for the fragment, not one per section.
    CHECK(out.find("::: add") == out.rfind("::: add"));
    // Four paragraphs over two divs, numbered once through: each literal
    // appears exactly once, and none repeats.
    for (const char* literal : {"[x]{.pnum}", "[x+1]{.pnum}", "[x+2]{.pnum}", "[x+3]{.pnum}"}) {
        CHECK(out.find(literal) != std::string::npos);
        CHECK(out.find(literal) == out.rfind(literal));
    }
    CHECK(out.find("[x+4]{.pnum}") == std::string::npos);
}

TEST_CASE("mpark - paper mode leaves a bare synopsis alone") {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "gadget", .code = {"class gadget;", {}}, .roster = {}});

    // No wording div means no numbering to change; the add div still wraps it,
    // since the declaration is as much a part of the addition as the wording.
    CHECK(mpark::render_to_string(doc, {.paper_mode = true}) == "::: add\n\n```cpp\nclass gadget;\n```\n\n:::\n");
}

// Neither `@` nor `$` is a C++ token, so no corpus header holds one and no
// golden can see this: a unit test is the only guard. The behaviour under test
// is that code text passes through *unaltered* — mpark's scanner has no
// backslash handling, so an escape here would emit a literal backslash, and a
// same-line pair is fixed with the framework's ```cpp {md=none} override
// instead.
TEST_CASE("mpark - a literal @ or $ in code text passes through unescaped") {
    SpecItem item;
    item.decl.signatures.push_back({"int a$b, c@d;", {}});
    const std::string out = mpark::render_to_string(item);
    CHECK(out.find("int a$b, c@d;") != std::string::npos);
    CHECK(out.find('\\') == std::string::npos);
}

// --- the wording diff's marks (docs/plans/wording-diff.md) -----------------

TEST_CASE("mpark - a changed prose run is the framework's add or rm span around the run") {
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
    const std::string out = mpark::render_to_string(item);
    CHECK(out.find("*Effects*: Sets [`x`]{.rm}[`y` (see ([a.b](){.sref}))]{.add}.\n") != std::string::npos);
}

TEST_CASE("mpark - a changed run of code is the embedded-Markdown span, its spans unabbreviated inside it") {
    Synopsis synopsis;
    synopsis.code = CodeText{
        "T VAL;\nU w;", {{2, 5, SpanKind::ExposId, "val"}}, {{0, 6, Change::Added}, {7, 11, Change::Removed}}};
    Document doc;
    doc.nodes.push_back(synopsis);
    CHECK(mpark::render_to_string(doc) == "```cpp\n@[T *val*;]{.add}@\n@[U w;]{.rm}@\n```\n");
}

TEST_CASE("mpark - marked nodes take editing-instruction divs, and only added paragraphs take the literal") {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "g", .code = {"class g;", {}}, .roster = {}, .change = Change::Added});
    doc.nodes.push_back(FreeParagraph{{TextInline{"Gone."}}, Change::Removed});
    doc.nodes.push_back(Section{
        "g.s", "S", {FreeParagraph{{TextInline{"Kept."}}}, FreeParagraph{{TextInline{"New."}}, Change::Added}}});
    CHECK(mpark::render_to_string(doc) == "::: add\n\n```cpp\nclass g;\n```\n\n:::\n"
                                          "\n"
                                          "::: rm\n\n::: wording\n\n[#]{.pnum} Gone.\n\n:::\n\n:::\n"
                                          "\n"
                                          "::: wording\n\n## S [g.s](){.sref} {-}\n\n[#]{.pnum} Kept.\n\n"
                                          "::: add\n\n[x]{.pnum} New.\n\n:::\n\n:::\n");
}

TEST_CASE("mpark - paper mode is every top-level node marked added") {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "g", .code = {"class g;", {}}, .roster = {}});
    doc.nodes.push_back(Section{"g.s", "S", {FreeParagraph{{TextInline{"P."}}}}});
    Document marked;
    marked.nodes            = all_marked(doc.nodes, Change::Added);
    const std::string paper = mpark::render_to_string(doc, {.paper_mode = true});
    CHECK(mpark::render_to_string(marked) == paper);
    CHECK(
        paper ==
        "::: add\n\n```cpp\nclass g;\n```\n\n::: wording\n\n## S [g.s](){.sref} {-}\n\n[x]{.pnum} P.\n\n:::\n\n:::\n");
}

TEST_CASE("mpark - a marked element takes its own div inside the wording div") {
    SpecItem item;
    item.decl.signatures.push_back({"void f();", {}});
    DescriptionElement kept;
    kept.kind = ElementKind::Effects;
    kept.body = {BodyParagraph{{TextInline{"Kept."}}}};
    DescriptionElement removed;
    removed.kind        = ElementKind::Remarks;
    removed.body        = {BodyParagraph{{TextInline{"Old."}}}};
    removed.change      = Change::Removed;
    item.descr.elements = {kept, removed};
    CHECK(mpark::render_to_string(item) == "::: wording\n\n```cpp\nvoid f();\n```\n\n"
                                           "[#]{.pnum} *Effects*: Kept.\n\n"
                                           "::: rm\n\n[#]{.pnum} *Remarks*: Old.\n\n:::\n"
                                           "\n:::\n");
}

TEST_CASE("mpark - merged bodies preserve list continuations and table positions") {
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
    const auto out          = mpark::render_to_string(item);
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

TEST_CASE("mpark - a braced title macro renders as heading code") {
    Document doc;
    doc.nodes.push_back(Section{"gadget.class", R"(Class \tcode{gadget})", {}});
    const auto out = mpark::render_to_string(doc);
    CHECK(out.find(R"(Class `gadget`)") != std::string::npos);
}

TEST_CASE("mpark - a marked block closes in its div, and an added paragraph takes the literal") {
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
    CHECK(mpark::render_to_string(item) == "::: wording\n\n```cpp\nvoid f();\n```\n\n"
                                           "[#]{.pnum} *Effects*: Kept.\n\n"
                                           "::: add\n\n- [#.x]{.pnum} new item\n\n:::\n\n"
                                           "::: add\n\n[x]{.pnum} New.\n\n:::\n"
                                           "\n:::\n");
}

TEST_CASE("mpark - an elided paragraph is the unnumbered ellipsis") {
    Document doc;
    doc.nodes.push_back(Section{
        "g.s", "S", {FreeParagraph{{TextInline{"hidden"}}, Change::Elided}, FreeParagraph{{TextInline{"Kept."}}}}});
    CHECK(mpark::render_to_string(doc) ==
          "::: wording\n\n## S [g.s](){.sref} {-}\n\n[…]\n\n[#]{.pnum} Kept.\n\n:::\n");
}

// Issue #339: a math span is TeX, an ordinal a superscript, a subscript has
// its letters italic and the rest upright, and mathematics in running text
// puts only its code in the code font.
TEST_CASE("mpark - a math span, an ordinal, an expression subscript, and mathematics in running text") {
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
    item.descr.leading = {BodyParagraph{{CodeInline{math},
                                         TextInline{", the "},
                                         CodeInline{ordinal, true},
                                         TextInline{" of "},
                                         CodeInline{coded, true},
                                         TextInline{"."}}}};
    item.decl.signatures.push_back(math);
    const std::string out = mpark::render_to_string(item);
    CHECK(out.contains("\na[@$\\rho$@] + $p$@~_i_-1~@\n"));
    CHECK(out.contains("`a[@$\\rho$@] + $p$@~_i_-1~@`, the *i*^th^ of `T`~_i_~."));
}

namespace {

// The raw-LaTeX blocks a fragment with a wide code block opens and closes with.
const std::string kSmallCodeOpens =
    "```{=latex}\n"
    "\\begingroup\\RecustomVerbatimEnvironment{Highlighting}{Verbatim}{commandchars=\\\\\\{\\},fontsize=\\small}\n"
    "```\n\n";
const std::string kSmallCodeCloses = "\n```{=latex}\n\\endgroup\n```\n";

// A declaration `columns` wide.
std::string declaration_of(std::size_t columns) { return "int " + std::string(columns - 5, 'x') + ";"; }

Document synopsis_of(std::string code) {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = {}, .code = {std::move(code), {}}, .roster = {}});
    return doc;
}

} // namespace

// Issue #446: the front end wraps code at the draft's 97 columns, and the
// framework's PDF holds 89 at its own code size. A fragment whose blocks fit is
// left at that size.
TEST_CASE("mpark - a fragment whose code fits the framework's page asks for nothing") {
    const std::string out = mpark::render_to_string(synopsis_of(declaration_of(mpark::kStockCodeColumns)));
    CHECK(out == "```cpp\n" + declaration_of(mpark::kStockCodeColumns) + "\n```\n");
}

// One column more and the fragment asks for the draft's size, for itself alone:
// the group it opens it closes.
TEST_CASE("mpark - a fragment with a wider code block asks for the draft's code size") {
    const std::string wide = declaration_of(mpark::kStockCodeColumns + 1);
    const std::string out  = mpark::render_to_string(synopsis_of("namespace std {\n" + wide + "\n}"));
    CHECK(out == kSmallCodeOpens + "```cpp\nnamespace std {\n" + wide + "\n}\n```\n" + kSmallCodeCloses);
}

// Every block counts, wherever it sits: an item declaration, an *Equivalent
// to* body, a code block in a note inside a section.
TEST_CASE("mpark - an item declaration and a description's code blocks are measured") {
    const std::string wide = declaration_of(mpark::kStockCodeColumns + 1);

    SpecItem declared;
    declared.decl.signatures.push_back({wide, {}});
    CHECK(mpark::render_to_string(declared).starts_with(kSmallCodeOpens));
    CHECK(mpark::render_to_string(declared).ends_with(kSmallCodeCloses));

    SpecItem           equivalent;
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(EquivalentTo{{wide, {}}});
    equivalent.decl.signatures.push_back({"void f();", {}});
    equivalent.descr.elements.push_back(effects);
    CHECK(mpark::render_to_string(equivalent).starts_with(kSmallCodeOpens));

    SpecItem noted;
    noted.decl.signatures.push_back({"void g();", {}});
    noted.descr.leading.push_back(Note{.body = {AuthoredCode{{wide, {}}}}});
    Document doc;
    doc.nodes.push_back(Section{.stable_name = "demo.wide", .title = "Wide", .children = {noted}});
    CHECK(mpark::render_to_string(doc).starts_with(kSmallCodeOpens));
    CHECK(mpark::render_to_string(doc).ends_with(kSmallCodeCloses));
}

// Code in running text flows with the prose and has no width of its own, and a
// column is a character: 89 of them fit however many bytes they take.
TEST_CASE("mpark - code in running text and multi-byte characters do not ask for a smaller size") {
    SpecItem item;
    item.decl.signatures.push_back({"void f();", {}});
    item.descr.leading = {
        BodyParagraph{{TextInline{"Calls "}, CodeInline{{std::string(200, 'x'), {}}}, TextInline{"."}}}};
    CHECK_FALSE(mpark::render_to_string(item).contains("=latex"));

    std::string line = "// ";
    line.append_range(std::views::repeat(std::string_view{"\xC3\xA9"}, mpark::kStockCodeColumns - 3) |
                      std::views::join);
    CHECK(line.size() > mpark::kStockCodeColumns);
    CHECK_FALSE(mpark::render_to_string(synopsis_of(line)).contains("=latex"));
    CHECK(mpark::render_to_string(synopsis_of(line + "\xC3\xA9")).contains("=latex"));
}

TEST_CASE("mpark - a range is the code it prints as") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"In "},
                                         RangeInline{RangeKind::HalfOpen, CodeText{"first", {}}, CodeText{"last", {}}},
                                         TextInline{" and "},
                                         RangeInline{RangeKind::Counted, CodeText{"p", {}}, CodeText{"n", {}}},
                                         TextInline{"."}}}};
    CHECK(mpark::render_to_string(item).contains("In `[first, last)` and `p + [0, n)`."));
}

TEST_CASE("mpark - a grammar term and an adjective definition are italic words") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"A "},
                                         TermInline{{TextInline{"type-id"}}, TermRole::Grammar},
                                         TextInline{" and a "},
                                         adjective_definition(TextInline{"contiguous"}, {TextInline{"container"}}),
                                         TextInline{"."}}}};
    CHECK(mpark::render_to_string(item).contains("A *type-id* and a *contiguous container*."));
}

TEST_CASE("mpark - mathematics is pandoc's, the draft's macros rewritten") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"At most "},
                                         MathInline{"E(\\tcode{i}) \\le N \\log N"},
                                         TextInline{" steps, or "},
                                         MathInline{.tex = "\\bigoh{N}", .bare = true},
                                         TextInline{"."}}}};
    CHECK(mpark::render_to_string(item).contains(
        "At most $E(\\mathtt{i}) \\le N \\log N$ steps, or $\\mathcal{O}(N)$."));
}

TEST_CASE("mpark - a header is code, and the reference the draft prints after it") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"The header "},
                                         HeaderInline{"vector", HeaderRole::Named, "vector.syn"},
                                         TextInline{" and "},
                                         HeaderInline{"new", HeaderRole::Defined, ""},
                                         TextInline{"."}}}};
    CHECK(mpark::render_to_string(item).contains("The header `<vector>` ([vector.syn](){.sref}) and `<new>`."));
}

TEST_CASE("mpark - italics inside a term take an underscore outside") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TermInline{
        .content = {OldConceptRef{.name = "DefaultInsertable"}, TextInline{" into "}, CodeInline{{"X", {}}}},
        .role    = TermRole::Term}}}};
    CHECK(mpark::render_to_string(item).contains("_*Cpp17DefaultInsertable* into `X`_"));
}

TEST_CASE("mpark - mathematics has no space inside its dollars") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"to "}, MathInline{.tex = " 2^{w-1} "}, TextInline{"."}}}};
    CHECK(mpark::render_to_string(item).contains("to $2^{w-1}$."));
}

TEST_CASE("mpark - raw LaTeX of several lines is a raw block") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{RawInline{"\\begin{tabbing}\n\n\\kill%\n\\end{tabbing}"}}}};
    CHECK(
        mpark::render_to_string(item).contains("\n\n```{=latex}\n\\begin{tabbing}\n\n\\kill%\n\\end{tabbing}\n```\n"));
}

TEST_CASE("mpark - a formula is display mathematics") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"As "}, RefInline{.stable_name = "x.sum", .equation = true}}},
                          Formula{"x.sum", "S = \\sum_i \\tcode{g.min()} \\cdot R^i"}};
    const auto out     = mpark::render_to_string(item);
    CHECK(out.contains("As [(1)](#eq:x.sum)\n"));
    CHECK(out.contains("[]{#eq:x.sum}$$S = \\sum_i \\mathtt{g.min()} \\cdot R^i \\tag{1}$$\n"));
}

TEST_CASE("mpark - formulas are numbered in the document's order") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"As "},
                                         RefInline{.stable_name = "x.two", .equation = true},
                                         TextInline{" and "},
                                         RefInline{.stable_name = "x.one", .equation = true},
                                         TextInline{" say, not "},
                                         RefInline{.stable_name = "x.none", .equation = true}}},
                          Formula{"x.one", "a"},
                          Formula{"", "b % c"},
                          Formula{"x.two", "d"}};
    const auto out     = mpark::render_to_string(item);
    CHECK(out.contains("As [(3)](#eq:x.two) and [(1)](#eq:x.one) say, not [x.none](){.sref}\n"));
    CHECK(out.contains("[]{#eq:x.one}$$a \\tag{1}$$\n"));
    // One with no label is numbered and has no anchor; a `%` does not take the
    // tag with it.
    CHECK(out.contains("$$b % c\n\\tag{2}$$\n"));
    CHECK(out.contains("[]{#eq:x.two}$$d \\tag{3}$$\n"));
    CHECK_FALSE(out.contains('\x1e'));
}

TEST_CASE("mpark - a reference to a formula the document does not hold is a subclause's") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TextInline{"As "}, RefInline{.stable_name = "x.sum", .equation = true}}},
                          Formula{"x.other", "S"}};
    const auto out     = mpark::render_to_string(item);
    CHECK(out.contains("As [x.sum](){.sref}\n"));
    CHECK(out.contains("[]{#eq:x.other}$$S \\tag{1}$$\n"));
}

TEST_CASE("mpark - a table of any number of columns is a pipe table") {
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
    CHECK(mpark::render_to_string(item).contains("| Expression | Operational semantics | Note |\n"
                                                 "|---|---|---|\n"
                                                 "| `a\\|b` | none |  |\n"
                                                 "|  | R&D | last |\n"
                                                 ": [The `X` requirements]{#x.req}\n"));
    // The environment's own headings, and none at all.
    table.environment  = "libsumtab";
    item.descr.leading = {table};
    CHECK(mpark::render_to_string(item).contains("|  | Subclause | Header |\n|---|---|---|\n"));
    table.environment = "floattable";
    table.header.clear();
    item.descr.leading = {table};
    CHECK(mpark::render_to_string(item).contains("|  |  |  |\n|---|---|---|\n"));
}

TEST_CASE("mpark - the draft's quotation marks and displayed mathematics") {
    SpecItem item;
    item.descr.leading = {beman::specgen::ir::BodyParagraph{
        {TextInline{"The ``as if'' rule, a ` and "},
         beman::specgen::ir::MathInline{.tex = "\\[ a \\cdot b \\]", .bare = true}}}};
    CHECK(mpark::render_to_string(item).contains("The \"as if\" rule, a \\` and $$ a \\cdot b $$"));
}

TEST_CASE("mpark - the small inline forms are what they print") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{PhraseInline{.phrase = Phrase::State, .index = "e", .name = "i"},
                                         TextInline{" "},
                                         PhraseInline{.phrase = Phrase::Unicode, .index = "1f921", .name = "clown"},
                                         TextInline{" "},
                                         PhraseInline{Phrase::LogicalOperator, "or"},
                                         TextInline{" "},
                                         TermInline{{TextInline{"b"}}, TermRole::Bold},
                                         TextInline{" "},
                                         TermInline{{TextInline{"box"}}, TermRole::Box},
                                         TextInline{" "},
                                         CodeInline{{"__LINE__", {{0, 8, SpanKind::Mname, "LINE"}}}},
                                         TextInline{" "},
                                         OldConceptRef{"Formatter", {}, OldConceptForm::New},
                                         TextInline{" "},
                                         OldConceptRef{"Erasable", {}, OldConceptForm::Name}}}};
    CHECK(mpark::render_to_string(item).contains(
        "`e`~_i_~ U+1F921 [clown]{.smallcaps} [or]{.smallcaps} **b** box `__LINE__` *Formatter* Cpp17Erasable"));
}

TEST_CASE("mpark - italic words in code are the framework's italic shorthand") {
    const beman::specgen::ir::CodeText code{"f(args)", {{2, 6, SpanKind::Italic, "args"}}};
    SpecItem                           item;
    item.decl.signatures.push_back(code);
    item.descr.leading    = {BodyParagraph{{CodeInline{code}}}};
    const std::string out = mpark::render_to_string(item);
    CHECK(out.contains("\nf($args$)\n"));
    CHECK(out.contains("`f($args$)`"));
}

TEST_CASE("mpark - a grammar is typeset, a line to an alternative") {
    using beman::specgen::ir::EnvironmentBlock;
    SpecItem item;
    item.descr.leading = {
        EnvironmentBlock{"ncbnf",
                         "\\fmtnontermdef{x-spec} \\textnormal{one of}\\br\n"
                         "    \\opt{fill-and-align} \\opt{\\terminal{\\{}} \\grammarterm{digit}{s} \\br\n"
                         "    \\bnfindent more_words\\br % a comment\n"
                         "    \\textnormal{any but \\tcode{\\}} or \\terminal{\\%}} \\terminal{\\caret `}"},
        EnvironmentBlock{"ncrebnf", "\\renontermdef{ClassName}\\br\n  \\textbf{but not} \\unicode{4a}{a*b}"}};
    const auto out = mpark::render_to_string(item);
    CHECK(out.contains("| *x-spec*: one of\n"
                       "|     *fill-and-align*~_opt_~ `{`~_opt_~ *digits*\n"
                       "|         *more\\_words*\n"
                       "|     any but `}` or `%` `` ^ ` ``\n"));
    CHECK(out.contains("| *ClassName*::\n"
                       "|     **but not** *U+4A* [a\\*b]{.smallcaps}\n"));
}

TEST_CASE("mpark - a grammar with an unknown macro stays preformatted, as output does") {
    using beman::specgen::ir::EnvironmentBlock;
    SpecItem item;
    item.descr.leading = {EnvironmentBlock{"ncbnf", "\\nontermdef{r}\\br\n    \\impldefrootname{} \\unknown{z} \\#"},
                          EnvironmentBlock{"outputblock", "\\opt{kept} {as} is"}};
    const auto out     = mpark::render_to_string(item);
    CHECK(out.contains("```text\nr:\n    implementation-defined \\unknown{z} #\n```\n"));
    CHECK(out.contains("```text\n\\opt{kept} {as} is\n```\n"));
}

TEST_CASE("mpark - a table with a block in a cell is a grid table") {
    TableCell cell{{TextInline{"Équivalent to"}}};
    cell.blocks = {AuthoredCode{{"f(a | b);", {}}}};
    Table    table{.environment = "libefftab",
                   .stable_name = "x.eff",
                   .caption     = {TextInline{"Cap"}},
                   .rows        = {{{{TextInline{"a"}}, cell}, TableRule::RowSep}}};
    SpecItem item;
    item.descr.leading = {table};
    CHECK(mpark::render_to_string(item).contains("+---------+------------------+\n"
                                                 "| Element | Effect(s) if set |\n"
                                                 "+=========+==================+\n"
                                                 "| a       | Équivalent to    |\n"
                                                 "|         |                  |\n"
                                                 "|         | ```cpp           |\n"
                                                 "|         | f(a | b);        |\n"
                                                 "|         | ```              |\n"
                                                 "+---------+------------------+\n"
                                                 "\n: [Cap]{#x.eff}\n"));
}

TEST_CASE("mpark - an element with no paragraph number of its own takes none") {
    beman::specgen::ir::SpecItem item;
    item.descr.elements = {{beman::specgen::ir::ElementKind::Mandates,
                            {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"One."}}}}},
                           {beman::specgen::ir::ElementKind::Returns,
                            {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"Two."}}, true}}}};
    const auto out      = mpark::render_to_string(item);
    CHECK(out.contains("*Mandates*: One."));
    CHECK(out.contains("\n\n*Returns*: Two."));
    CHECK_FALSE(out.contains("[#]{.pnum} *Returns*"));
}

TEST_CASE("mpark - an element's name is its macro's words") {
    beman::specgen::ir::SpecItem item;
    item.descr.leading = {beman::specgen::ir::BodyParagraph{
        {beman::specgen::ir::TextInline{"The "},
         beman::specgen::ir::ElementNameInline{beman::specgen::ir::ElementKind::Returns},
         beman::specgen::ir::TextInline{" element."}}}};
    CHECK(mpark::render_to_string(item).contains("The *Returns*: element."));
}

TEST_CASE("mpark - an index entry prints nothing") {
    beman::specgen::ir::SpecItem item;
    item.descr.leading    = {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"Blocks on "},
                                                                beman::specgen::ir::IndexInline{"\\indextext{block}"},
                                                                beman::specgen::ir::TextInline{"the object. "},
                                                                beman::specgen::ir::IndexInline{"\\indextext{end}"}}}};
    const std::string out = mpark::render_to_string(item);
    CHECK(out.contains("Blocks on the object.\n"));
    CHECK_FALSE(out.contains("indextext"));
    // A paragraph that is entries alone is not one.
    item.descr.leading = {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"Text."}}},
                          beman::specgen::ir::BodyParagraph{{beman::specgen::ir::IndexInline{"\\indextext{x}"}}}};
    beman::specgen::ir::SpecItem plain = item;
    plain.descr.leading.pop_back();
    CHECK(mpark::render_to_string(item) == mpark::render_to_string(plain));
}

TEST_CASE("mpark - a caret and a reflection print their characters") {
    namespace ir = beman::specgen::ir;
    const ir::CodeText code{"^^int ^ x",
                            {ir::Span{0, 5, ir::SpanKind::Reflexpr, ""}, ir::Span{6, 7, ir::SpanKind::Caret, ""}}};
    const auto         rendered = [](const ir::CodeText& text) {
        ir::Document document;
        ir::Synopsis synopsis;
        synopsis.code = text;
        document.nodes.push_back(synopsis);
        return beman::specgen::backend::mpark::render_to_string(document);
    };

    CHECK(rendered(code).contains("^^int ^ x"));
}

TEST_CASE("mpark - a reflection around spans prints its carets and its spans") {
    const auto code = beman::specgen::draft_import::parse_code_argument("\\reflexpr{$T$}");
    REQUIRE(code);
    beman::specgen::ir::CodeText characters = *code;
    characters.hints.clear();
    const auto rendered = [](const beman::specgen::ir::CodeText& text) {
        beman::specgen::ir::SpecItem item;
        item.descr.leading = {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::CodeInline{text}}}};
        return beman::specgen::backend::mpark::render_to_string(item);
    };
    CHECK(rendered(*code) == rendered(characters));
    CHECK(rendered(*code).contains("^^"));
}

TEST_CASE("mpark - a description with no declaration is its elements and no declaration block") {
    beman::specgen::ir::SpecItem item;
    item.bare_itemdescr = true;
    beman::specgen::ir::DescriptionElement throws;
    throws.kind         = beman::specgen::ir::ElementKind::Throws;
    throws.body         = {beman::specgen::ir::BodyParagraph{{beman::specgen::ir::TextInline{"Nothing."}}}};
    item.descr.elements = {throws};
    CHECK(mpark::render_to_string(item) == "::: wording\n\n[#]{.pnum} *Throws*: Nothing.\n\n:::\n");
}

TEST_CASE("mpark - an NTMBS is in small capitals") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{PhraseInline{Phrase::Ntmbs}}}};
    CHECK(mpark::render_to_string(item).contains("[ntmbs]{.smallcaps}"));
}
