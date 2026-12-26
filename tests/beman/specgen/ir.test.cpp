// tests/beman/specgen/ir.test.cpp                                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/ir.hpp>
#include <beman/specgen/ir.hpp> // Re-inclusion verification

#include <beman/specgen/body_test.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace beman::specgen::ir;

TEST_CASE("ir - HeaderIsIdempotent") {
    // Placeholder: verifies header re-inclusion safety and build coherency.
    // This test always passes if the file compiles.
    REQUIRE(true);
}

TEST_CASE("ir - element names round-trip") {
    for (int i = 0; i <= static_cast<int>(ElementKind::Recommended); ++i) {
        auto kind = static_cast<ElementKind>(i);
        auto name = element_name(kind);
        CHECK(name != "?");
        auto back = element_from_name(name);
        CHECK(back.has_value());
        CHECK(*back == kind);
    }
    CHECK(!element_from_name("bogus").has_value());
}

TEST_CASE("ir - disposition names round-trip") {
    for (int i = 0; i <= static_cast<int>(Disposition::Undocumented); ++i) {
        auto disposition = static_cast<Disposition>(i);
        auto name        = disposition_name(disposition);
        CHECK(name != "?");
        auto back = disposition_from_name(name);
        CHECK(back.has_value());
        CHECK(*back == disposition);
    }
    CHECK(!disposition_from_name("bogus").has_value());
}

TEST_CASE("ir - canonicalize sorts into structure.specifications order") {
    ItemDescr d;
    d.elements.push_back(body_test::element(ElementKind::Returns, {}, {}));
    d.elements.push_back(body_test::element(ElementKind::Mandates, {}, {}));
    d.elements.push_back(body_test::element(ElementKind::Effects, {}, {}));
    canonicalize(d);
    REQUIRE(d.elements.size() == 3);
    CHECK(d.elements[0].kind == ElementKind::Mandates);
    CHECK(d.elements[1].kind == ElementKind::Effects);
    CHECK(d.elements[2].kind == ElementKind::Returns);
}

TEST_CASE("ir - canonicalize sorts a derived element before an authored one of the same kind") {
    // Design §5.2: "derived conjuncts first, authored prose
    // appended". The authored element is pushed first here (the order
    // the front end builds them in -- the docblock is lowered before the
    // derivation runs), so this also confirms canonicalize actually
    // reorders rather than merely leaving a pre-sorted input alone.
    DescriptionElement authored;
    authored.kind = ElementKind::Mandates;

    DescriptionElement derived;
    derived.kind    = ElementKind::Mandates;
    derived.derived = true;

    ItemDescr d;
    d.elements.push_back(authored);
    d.elements.push_back(derived);
    canonicalize(d);

    REQUIRE(d.elements.size() == 2);
    CHECK(d.elements[0].derived);
    CHECK_FALSE(d.elements[1].derived);
}

TEST_CASE("ir - member kind names round-trip") {
    for (const MemberKind kind : {MemberKind::Function, MemberKind::Data, MemberKind::Alias}) {
        const auto name = member_kind_name(kind);
        CHECK(name != "?");
        const auto back = member_kind_from_name(name);
        REQUIRE(back.has_value());
        CHECK(*back == kind);
    }
    CHECK(!member_kind_from_name("bogus").has_value());
}

TEST_CASE("ir - change names round-trip") {
    for (const Change change : {Change::Same, Change::Added, Change::Removed}) {
        const auto name = change_name(change);
        CHECK(name != "?");
        const auto back = change_from_name(name);
        REQUIRE(back.has_value());
        CHECK(*back == change);
    }
    CHECK(change_name(Change::Same) == "same");
    CHECK(change_name(Change::Added) == "added");
    CHECK(change_name(Change::Removed) == "removed");
    CHECK(!change_from_name("modified").has_value());
}

TEST_CASE("ir - a piece of a text inline takes the hints that sit in it, and joining gives them back") {
    using beman::specgen::ir::LayoutHint;
    using beman::specgen::ir::LayoutHintKind;
    using beman::specgen::ir::TextInline;
    const TextInline text{"an implementation, ",
                          {{0, LayoutHintKind::Break},
                           {8, LayoutHintKind::Hyphen},
                           {17, LayoutHintKind::Break},
                           {19, LayoutHintKind::LineBreak}}};
    // A hint precedes the byte at its offset, so one at a cut belongs to the
    // piece after it -- except at the end of the text, where there is none.
    const TextInline first = beman::specgen::ir::text_piece(text, 0, 3);
    const TextInline word  = beman::specgen::ir::text_piece(text, 3, 17);
    const TextInline rest  = beman::specgen::ir::text_piece(text, 17, 19);
    CHECK(first == TextInline{"an ", {{0, LayoutHintKind::Break}}});
    CHECK(word == TextInline{"implementation", {{5, LayoutHintKind::Hyphen}}});
    CHECK(rest == TextInline{", ", {{0, LayoutHintKind::Break}, {2, LayoutHintKind::LineBreak}}});

    TextInline joined = first;
    beman::specgen::ir::append_text(joined, word);
    beman::specgen::ir::append_text(joined, rest);
    CHECK(joined == text);

    // Without its typesetting an inline is its wording alone.
    using beman::specgen::ir::PlainInline;
    CHECK(beman::specgen::ir::without_typesetting(PlainInline{text}) ==
          PlainInline{TextInline{"an implementation, "}});
    CHECK(beman::specgen::ir::without_typesetting(
              PlainInline{beman::specgen::ir::OldConceptRef{"UnaryTypeTrait", {{5, LayoutHintKind::Hyphen}}}}) ==
          PlainInline{beman::specgen::ir::OldConceptRef{"UnaryTypeTrait"}});
}

TEST_CASE("ir - every node and element is unmarked by default") {
    CHECK(Section{}.change == Change::Same);
    CHECK(Synopsis{}.change == Change::Same);
    CHECK(SpecItem{}.change == Change::Same);
    CHECK(FreeParagraph{}.change == Change::Same);
    CHECK(DescriptionElement{}.change == Change::Same);
    CHECK(CodeText{}.changes.empty());
}

TEST_CASE("ir - change_of, with_change and all_marked reach the mark on a node of any kind") {
    std::vector<Node> nodes = {Section{"s", "S", {}}, Synopsis{}, SpecItem{}, FreeParagraph{}};
    for (const Node& node : nodes)
        CHECK(change_of(node) == Change::Same);
    for (const Node& node : all_marked(nodes, Change::Removed))
        CHECK(change_of(node) == Change::Removed);
    CHECK(change_of(with_change(nodes[0], Change::Added)) == Change::Added);
    CHECK(std::get<Section>(with_change(nodes[0], Change::Added)).stable_name == "s");
}

TEST_CASE("ir - opens_paragraph says which blocks take a paragraph number of their own") {
    // Prose says it by not continuing, and an extracted body always does.
    CHECK(opens_paragraph(BodyBlock{BodyParagraph{{TextInline{"p"}}, false}}));
    CHECK_FALSE(opens_paragraph(BodyBlock{BodyParagraph{{TextInline{"p"}}, true}}));
    CHECK(opens_paragraph(BodyBlock{EquivalentTo{{"x;", {}}}}));
    // The rest belong to the paragraph before them unless they say otherwise.
    CHECK_FALSE(opens_paragraph(BodyBlock{Note{}}));
    CHECK_FALSE(opens_paragraph(BodyBlock{Example{}}));
    CHECK_FALSE(opens_paragraph(BodyBlock{Itemize{}}));
    CHECK_FALSE(opens_paragraph(BodyBlock{AuthoredCode{}}));
    CHECK_FALSE(opens_paragraph(BodyBlock{Table1D{}}));
    CHECK_FALSE(opens_paragraph(BodyBlock{Table2D{}}));
    CHECK(opens_paragraph(BodyBlock{Note{{}, Change::Same, true}}));
    CHECK(opens_paragraph(BodyBlock{Example{{}, Change::Same, true}}));
    CHECK(opens_paragraph(BodyBlock{Itemize{{}, Change::Same, true}}));
    CHECK(opens_paragraph(BodyBlock{AuthoredCode{{"x;", {}}, Change::Same, true}}));
    CHECK(opens_paragraph(BodyBlock{Table1D{.opens_paragraph = true}}));
    CHECK(opens_paragraph(BodyBlock{Table2D{.opens_paragraph = true}}));
}

TEST_CASE("ir - a list that opens a paragraph of its own is not joined to the list before it") {
    const DescriptionBody joined = coalesce_itemizations({Itemize{{{TextInline{"a"}}}}, Itemize{{{TextInline{"b"}}}}});
    REQUIRE(joined.size() == 1);
    CHECK(std::get<Itemize>(joined[0]).items.size() == 2);

    const DescriptionBody apart =
        coalesce_itemizations({Itemize{{{TextInline{"a"}}}}, Itemize{{{TextInline{"b"}}}, Change::Same, true}});
    REQUIRE(apart.size() == 2);
    CHECK(std::get<Itemize>(apart[1]).opens_paragraph);
}

TEST_CASE("ir - block_change reads the mark on a block of either body") {
    CHECK(block_change(BodyBlock{BodyParagraph{{TextInline{"p"}}, false, Change::Added}}) == Change::Added);
    CHECK(block_change(BodyBlock{Itemize{{}, Change::Removed}}) == Change::Removed);
    CHECK(block_change(BodyBlock{Note{{}, Change::Added}}) == Change::Added);
    CHECK(block_change(BodyBlock{EquivalentTo{{"x;", {}}}}) == Change::Same);
    CHECK(block_change(InformativeBlock{AuthoredCode{{"x;", {}}, Change::Removed}}) == Change::Removed);
    CHECK(change_name(Change::Elided) == "elided");
    CHECK(change_from_name("elided") == Change::Elided);
}

namespace {
Inline text(std::string value) { return TextInline{.text = std::move(value)}; }
Inline code(std::string value) { return CodeInline{.code = CodeText{.text = std::move(value), .spans = {}}}; }
} // namespace

TEST_CASE("ir - let_bindings reads only the exact \"Let `U` be `X`.\" shape") {
    const DescriptionBody leading = beman::specgen::test::prose({
        {text("Let "), code("U"), text(" be "), code("invoke_result_t<F>"), text(".")},
        {text("Let "), code("V"), text(" be the type "), code("T"), text(".")},
    });
    CHECK(let_bindings(leading) == std::map<std::string, std::string>{{"U", "invoke_result_t<F>"}});
}

TEST_CASE("ir - let_sentence reads one, two, and three bindings in the draft's joined sentence") {
    using Bindings = std::vector<std::pair<std::string, std::string>>;
    const Paragraph one{text("Let "), code("U"), text(" be "), code("X"), text(".")};
    const Paragraph two{text("Let "),
                        code("U"),
                        text(" be "),
                        code("X"),
                        text(" and "),
                        code("V"),
                        text(" be "),
                        code("Y"),
                        text(".")};
    const Paragraph three{text("Let "),
                          code("U"),
                          text(" be "),
                          code("X"),
                          text(", "),
                          code("V"),
                          text(" be "),
                          code("Y"),
                          text(", and "),
                          code("W"),
                          text(" be "),
                          code("Z"),
                          text(".")};
    CHECK(let_sentence(one) == Bindings{{"U", "X"}});
    CHECK(let_sentence(two) == Bindings{{"U", "X"}, {"V", "Y"}});
    CHECK(let_sentence(three) == Bindings{{"U", "X"}, {"V", "Y"}, {"W", "Z"}});

    // Two bindings take " and ", not ", and"; three take ", " then ", and ".
    const Paragraph comma_two{text("Let "),
                              code("U"),
                              text(" be "),
                              code("X"),
                              text(", and "),
                              code("V"),
                              text(" be "),
                              code("Y"),
                              text(".")};
    CHECK_FALSE(let_sentence(comma_two).has_value());
    const Paragraph loose{text("Let "), code("U"), text(" be the type "), code("X"), text(".")};
    CHECK_FALSE(let_sentence(loose).has_value());

    const DescriptionBody leading = beman::specgen::test::prose({two});
    CHECK(let_bindings(leading) == std::map<std::string, std::string>{{"U", "X"}, {"V", "Y"}});
    CHECK(let_names(leading) == std::set<std::string>{"U", "V"});
}

TEST_CASE("ir - let_names reads every paragraph that opens \"Let `U`\", in any shape") {
    const DescriptionBody leading = beman::specgen::test::prose({
        {text("Let "), code("U"), text(" be "), code("invoke_result_t<F>"), text(".")},
        {text("Let "), code("V"), text(" be the type "), code("T"), text(".")},
        {code("W"), text(" names the result.")},
        {text("Let the result be "), code("X"), text(".")},
    });
    CHECK(let_names(leading) == std::set<std::string>{"U", "V"});
}

TEST_CASE("ir - leaf_inlines takes a term, a footnote and a changed run apart, all the way down") {
    const TermInline     term{{TextInline{"valid "}, CodeInline{{"T", {}}}}};
    const FootnoteInline note{{TextInline{"See "}, term, RefInline{"expected"}}};
    const Paragraph      paragraph{TextInline{"A "},
                                   term,
                                   ChangedInline{Change::Added, {note, CodeInline{{"x", {}}}}},
                                   PhraseInline{Phrase::Ntbs}};

    CHECK(leaf_inlines(paragraph) == std::vector<LeafInline>{TextInline{"A "},
                                                             TextInline{"valid "},
                                                             CodeInline{{"T", {}}},
                                                             TextInline{"See "},
                                                             TextInline{"valid "},
                                                             CodeInline{{"T", {}}},
                                                             RefInline{"expected"},
                                                             CodeInline{{"x", {}}},
                                                             PhraseInline{Phrase::Ntbs}});
    // One inline's leaves, for a reader that holds a run's piece.
    CHECK(leaf_inlines(PlainInline{note}).size() == 4);
    CHECK(leaf_inlines(Inline{TextInline{"plain"}}) == std::vector<LeafInline>{TextInline{"plain"}});
    CHECK(leaf_inlines(Paragraph{}).empty());
}

TEST_CASE("ir - inline_text is what each kind says, and a paragraph's text is its leaves' in order") {
    CHECK(inline_text(LeafInline{TextInline{"words "}}) == "words ");
    CHECK(inline_text(LeafInline{CodeInline{{"f(x)", {}}}}) == "f(x)");
    CHECK(inline_text(LeafInline{RefInline{"expected.general"}}) == "expected.general");
    CHECK(inline_text(LeafInline{ConceptRef{"copyable"}}) == "copyable");
    CHECK(inline_text(LeafInline{PlaceholderInline{"noex"}}) == "noex");
    CHECK(inline_text(LeafInline{OldConceptRef{"Destructible"}}) == "Destructible");
    CHECK(inline_text(LeafInline{TableRef{"tab:x"}}) == "tab:x");
    CHECK(inline_text(LeafInline{RawInline{"\\frac{1}{2}"}}) == "\\frac{1}{2}");
    // A phrase says the words it prints, not the name the IR gives it.
    CHECK(inline_text(LeafInline{PhraseInline{Phrase::Ntbs}}) == "NTBS");

    const TermInline     term{{TextInline{"valid "}, CodeInline{{"T", {}}}}, TermRole::Definition};
    const FootnoteInline note{{TextInline{"See "}, term}};
    CHECK(inline_text(PlainInline{term}) == "valid T");
    CHECK(inline_text(PlainInline{note}) == "See valid T");
    CHECK(paragraph_text({TextInline{"A "}, ChangedInline{Change::Removed, {note}}, TextInline{"."}}) ==
          "A See valid T.");
    CHECK(paragraph_text({}).empty());
}

namespace {
// The text of each code block or paragraph a walker returns, in order.
std::vector<std::string> texts(const std::vector<const CodeText*>& found) {
    std::vector<std::string> out;
    std::ranges::transform(found, std::back_inserter(out), [](const CodeText* c) { return c->text; });
    return out;
}
std::vector<std::string> texts(const std::vector<const Paragraph*>& found) {
    std::vector<std::string> out;
    std::ranges::transform(found, std::back_inserter(out), [](const Paragraph* p) { return paragraph_text(*p); });
    return out;
}

// One list whose item holds, after its paragraph, prose, an authored code
// block, an Equivalent to, and a note with prose and code of its own.
DescriptionBody list_with_blocks() {
    const auto prose = [](std::string text) { return Paragraph{TextInline{std::move(text)}}; };
    const auto code  = [](std::string text) { return CodeText{.text = std::move(text), .spans = {}}; };
    ListItem   item{
        prose("item"),
        DescriptionBody{BodyParagraph{prose("after")},
                        AuthoredCode{code("authored();")},
                        EquivalentTo{code("return equivalent();")},
                        Note{InformativeBody{BodyParagraph{prose("noted")}, AuthoredCode{code("noted();")}}}}};
    return DescriptionBody{Itemize{{std::move(item)}}};
}
} // namespace

TEST_CASE("ir - body_code reads the code blocks after a list item's paragraph") {
    const DescriptionBody body = list_with_blocks();
    CHECK(texts(body_code(body)) == std::vector<std::string>{"authored();", "return equivalent();", "noted();"});
    CHECK(texts(body_code(body, false)) == std::vector<std::string>{"authored();", "return equivalent();"});
}

TEST_CASE("ir - body_paragraphs leaves a note inside a list item out when told to") {
    const DescriptionBody body = list_with_blocks();
    CHECK(texts(body_paragraphs(body)) == std::vector<std::string>{"item", "after", "noted"});
    CHECK(texts(body_paragraphs(body, false)) == std::vector<std::string>{"item", "after"});
}

TEST_CASE("ir - a range is the code it prints as, its bounds' spans moved along") {
    const RangeInline range{RangeKind::HalfOpen,
                            CodeText{"result - N", {Span{9, 10, SpanKind::MathVariable, "N"}}},
                            CodeText{"result", {}}};
    const CodeText    code = range_code(range);
    CHECK(code.text == "[result - N, result)");
    CHECK(code.spans == std::vector{Span{10, 11, SpanKind::MathVariable, "N"}});

    const auto printed = [](RangeKind kind) {
        return range_code(RangeInline{kind, CodeText{"a", {}}, CodeText{"b", {}}}).text;
    };
    CHECK(printed(RangeKind::Closed) == "[a, b]");
    CHECK(printed(RangeKind::OpenClosed) == "(a, b]");
    CHECK(printed(RangeKind::Open) == "(a, b)");
    CHECK(printed(RangeKind::Counted) == "a + [0, b)");

    // Its leaf is that code, so a reader of a paragraph's code and words sees it.
    const auto leaves = leaf_inlines(Inline{range});
    REQUIRE(leaves.size() == 1);
    CHECK(std::get<CodeInline>(leaves.front()).code == code);
    CHECK(range_from_macro("crange") == RangeKind::Closed);
    CHECK(range_macro(RangeKind::Counted) == "countedrange");
    CHECK_FALSE(range_from_macro("tcode").has_value());
}

TEST_CASE("ir - an adjective definition is its words, and says where the adjective ends") {
    const TermInline term = adjective_definition(TextInline{"contiguous"}, {TextInline{"container"}});
    CHECK(term.role == TermRole::AdjectiveDefinition);
    CHECK(term.content == std::vector<TermPiece>{TextInline{"contiguous container"}});
    CHECK(term.adjective == 10);
    const auto parts = adjective_parts(term);
    REQUIRE(parts.has_value());
    CHECK(parts->adjective == TextInline{"contiguous"});
    CHECK(parts->noun == std::vector<TermPiece>{TextInline{"container"}});

    // A noun that opens with code follows the adjective's piece.
    const TermInline coded = adjective_definition(TextInline{"valid"}, {CodeInline{{"T", {}}}});
    CHECK(coded.content == std::vector<TermPiece>{TextInline{"valid "}, CodeInline{{"T", {}}}});
    CHECK(adjective_parts(coded)->noun == std::vector<TermPiece>{CodeInline{{"T", {}}}});

    // Where the adjective ends is not wording, and a term without it has no parts.
    const auto plain = std::get<TermInline>(without_typesetting(PlainInline{term}));
    CHECK(plain.adjective == 0);
    CHECK_FALSE(adjective_parts(plain).has_value());

    CHECK(term_from_macro("defnx") == TermRole::Definition);
    CHECK(term_from_macro("grammarterm") == TermRole::Grammar);
    CHECK(term_macro(TermRole::FormatGrammar) == "fmtgrammarterm");
    CHECK_FALSE(term_from_macro("tcode").has_value());
}

TEST_CASE("ir - mathematics every backend can set, and the draft's own macros rewritten for the others") {
    CHECK_FALSE(unportable_math_macro("N \\log N").has_value());
    CHECK_FALSE(unportable_math_macro("\\left\\lfloor \\frac{i - 1}{2} \\right\\rfloor \\, \\{x\\}").has_value());
    CHECK_FALSE(unportable_math_macro("\\min(\\tcode{last - first}, \\bigoh{\\exposid{n}})").has_value());
    CHECK(unportable_math_macro("\\state{x}{i} \\cdot a") == "\\state");
    CHECK(unportable_math_macro("a \\xor b") == "\\xor");

    CHECK(portable_math("N \\log N") == "N \\log N");
    CHECK(portable_math("E(\\tcode{i})") == "E(\\mathtt{i})");
    CHECK(portable_math("\\bigoh{\\tcode{N} \\log N} + \\placeholder{k}") ==
          "\\mathcal{O}(\\mathtt{N} \\log N) + \\mathit{k}");
    CHECK(portable_math("\\exposid{n}_i") == "\\mathit{n}_i");
}

TEST_CASE("ir - a header is the draft's macro for its role and reference, read and written") {
    const std::string_view elsewhere = "support.c.headers";
    for (const auto& [macro, second, header] :
         std::vector<std::tuple<std::string_view, const std::string_view*, HeaderInline>>{
             {"libheader", nullptr, {"vector", HeaderRole::Named, ""}},
             {"libheaderdef", nullptr, {"vector", HeaderRole::Defined, ""}},
             {"libnoheader", nullptr, {"vector", HeaderRole::Absent, ""}},
             {"libheaderref", nullptr, {"vector", HeaderRole::Named, "vector.syn"}},
             {"libdeprheaderref", nullptr, {"vector", HeaderRole::Named, "depr.vector.syn"}},
             {"libheaderrefx", &elsewhere, {"vector", HeaderRole::Named, "support.c.headers"}}}) {
        CAPTURE(macro);
        CHECK(is_header_macro(macro));
        CHECK(header_from_macro(macro, "vector", second) == header);
        CHECK(header_macro_text(header).starts_with('\\' + std::string(macro) + "{vector}"));
    }
    CHECK(header_macro_text({"assert.h", HeaderRole::Named, "support.c.headers"}) ==
          "\\libheaderrefx{assert.h}{support.c.headers}");
    CHECK_FALSE(is_header_macro("libheaderx"));
    CHECK_FALSE(header_from_macro("libheaderrefx", "vector").has_value());
    // Which index entry the macro makes is typesetting; the reference is wording.
    CHECK(without_typesetting(PlainInline{HeaderInline{"vector", HeaderRole::Defined, "vector.syn"}}) ==
          PlainInline{HeaderInline{"vector", HeaderRole::Named, "vector.syn"}});
}
