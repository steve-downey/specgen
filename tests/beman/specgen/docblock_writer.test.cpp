// tests/beman/specgen/docblock_writer.test.cpp                     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/docblock_writer.hpp>
#include <beman/specgen/docblock_writer.hpp> // Re-inclusion verification

#include <beman/specgen/docblock.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/lower.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace beman::specgen;
using docblock_writer::Finding;
using docblock_writer::round_trip;
using docblock_writer::write_description;

namespace {

ir::Inline text(std::string_view words) { return ir::TextInline{std::string(words)}; }
ir::Inline code(std::string_view tokens) { return ir::CodeInline{ir::CodeText{std::string(tokens), {}}}; }

ir::DescriptionElement element(ir::ElementKind kind, ir::DescriptionBody body) {
    return ir::DescriptionElement{.kind = kind, .body = std::move(body)};
}

ir::ItemDescr described(std::vector<ir::DescriptionElement> elements, ir::DescriptionBody leading = {}) {
    return ir::ItemDescr{.elements = std::move(elements), .leading = std::move(leading)};
}

std::vector<std::string> constructs(const docblock_writer::Written& written) {
    std::vector<std::string> out;
    std::ranges::transform(written.findings, std::back_inserter(out), &Finding::construct);
    return out;
}

std::string slice(std::string_view name) {
    std::ifstream in(std::string(BEMAN_SPECGEN_CORPUS_DIR) + "/standard-slices/" + std::string(name),
                     std::ios::binary);
    REQUIRE(in);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void collect(const std::vector<ir::Node>& nodes, std::vector<ir::ItemDescr>& out) {
    for (const ir::Node& node : nodes)
        std::visit(foundation::overloaded{[&](const ir::Section& s) { collect(s.children, out); },
                                          [&](const ir::SpecItem& item) { out.push_back(item.descr); },
                                          [](const ir::Synopsis&) {},
                                          [](const ir::FreeParagraph&) {}},
                   node);
}

std::vector<ir::ItemDescr> descriptions_of(std::string_view file, std::string_view section) {
    const auto imported = draft_import::import_sections(slice(file), {.sections = {std::string(section)}});
    std::vector<ir::ItemDescr> out;
    collect(imported.document.nodes, out);
    return out;
}

} // namespace

TEST_CASE("docblock_writer - an element is its tag and its prose") {
    const auto written = write_description(described(
        {element(ir::ElementKind::Ensures, {ir::BodyParagraph{{code("*this"), text(" does not contain a value.")}}}),
         element(ir::ElementKind::Returns, {ir::BodyParagraph{{code("*this"), text(".")}}})}));
    CHECK(written.text == "\\ensures `*this` does not contain a value.\n"
                          "\\returns `*this`.");
    CHECK(written.findings.empty());
}

TEST_CASE("docblock_writer - a description that says nothing is no markup") {
    CHECK(write_description({}).text.empty());
    CHECK(docblock_writer::decorate({}).empty());
    CHECK(round_trip({}).same);
}

TEST_CASE("docblock_writer - decorate writes the lines of a header") {
    CHECK(docblock_writer::decorate("\\effects A.\n\nB.", "    ") == "    //! \\effects A.\n"
                                                                     "    //!\n"
                                                                     "    //! B.\n");
}

TEST_CASE("docblock_writer - leading paragraphs come before the first tag") {
    const auto descr = described({element(ir::ElementKind::Effects, {ir::BodyParagraph{{text("Does it.")}}})},
                                 {ir::BodyParagraph{{text("Let "), code("x"), text(" be a value.")}}});
    const auto trip  = round_trip(descr);
    CHECK(trip.written.text == "Let `x` be a value.\n"
                               "\\effects Does it.");
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - the prose macros the grammar reads are written as it reads them") {
    const ir::Paragraph prose{
        text("See "),
        ir::RefInline{.stable_name = "optional.ctor"},
        text(" and "),
        ir::RefInline{.stable_name = "res.on.arguments", .bare = true},
        text(", "),
        ir::TableRef{"tab:x"},
        text(", "),
        ir::ConceptRef{.name = "copyable"},
        text(", "),
        ir::ConceptRef{.name = "boolean-testable", .exposition = true},
        text(", "),
        ir::OldConceptRef{"Cpp17Destructible"},
        text(", "),
        ir::PlaceholderInline{.text = "cv"},
        text(" "),
        ir::PlaceholderInline{.text = "T"},
        text(", "),
        ir::PlaceholderInline{.text = "cv1", .cv_qualifier = true},
        text(", an "),
        ir::PhraseInline{ir::Phrase::Ntbs},
        text(", "),
        ir::PhraseInline{ir::Phrase::ImplementationDefined, "type of x"},
        text(", and a "),
        ir::TermInline{{ir::TextInline{"target object of "}, ir::CodeInline{{"f", {}}}}, ir::TermRole::Definition},
        text(" with "),
        ir::TermInline{{ir::TextInline{"p"}}, ir::TermRole::Italic},
        text(" of "),
        ir::PhraseInline{ir::Phrase::Cpp},
        ir::PhraseInline{ir::Phrase::Citation, "blas1"},
        text(". "),
        ir::PhraseInline{ir::Phrase::IsoC, "7.24.6"}};
    const auto trip = round_trip(described({element(ir::ElementKind::Remarks, {ir::BodyParagraph{prose}})}));
    // Whatever lines it is broken over: the reader joins them with a space.
    std::string one_line = trip.written.text;
    std::ranges::replace(one_line, '\n', ' ');
    CHECK(one_line == "\\remarks See \\iref{optional.ctor} and \\ref{res.on.arguments}, \\tref{tab:x}, "
                      "\\libconcept{copyable}, \\exposconcept{boolean-testable}, \\oldconcept{Cpp17Destructible}, "
                      "\\cv{} \\placeholder{T}, \\cvqual{cv1}, an \\ntbs{}, \\impldef{type of x}, and a "
                      "\\defn{target object of `f`} with \\textit{p} of \\Cpp{}\\supercite{blas1}. \\xrefc{7.24.6}");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - a footnote is written in the draft's inline form and read back") {
    const ir::FootnoteInline note{{ir::CodeInline{{"reserve()", {}}},
                                   ir::TextInline{" uses "},
                                   ir::CodeInline{{"T{x{}}", {}}},
                                   ir::TextInline{", "},
                                   ir::CodeInline{{"}", {}}},
                                   ir::TextInline{" and "},
                                   ir::TermInline{{ir::TextInline{"p"}}, ir::TermRole::Italic},
                                   ir::RefInline{"x.y"},
                                   ir::TextInline{"."}}};
    const auto               trip = round_trip(
        described({element(ir::ElementKind::Remarks, {ir::BodyParagraph{{text("Text."), note, text(" More.")}}})}));
    std::string one_line = trip.written.text;
    std::ranges::replace(one_line, '\n', ' ');
    CHECK(one_line == "\\remarks Text.\\footnote{`reserve()` uses `T{x{}}`, `}` and \\textit{p}\\iref{x.y}.} More.");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    const auto& paragraph = std::get<ir::BodyParagraph>(trip.read.elements.front().body.front()).text;
    CHECK(std::get<ir::FootnoteInline>(paragraph.at(1)) == note);
}

TEST_CASE("docblock_writer - a long paragraph is broken where the reader joins it") {
    std::string words;
    for (int i = 0; i < 60; ++i)
        words += "word ";
    words += "end.";
    const auto trip = round_trip(described({element(ir::ElementKind::Effects, {ir::BodyParagraph{{text(words)}}})}));
    CHECK(std::ranges::count(trip.written.text, '\n') >= 2);
    CHECK(std::ranges::all_of(trip.written.text | std::views::split('\n'),
                              [](auto&& line) { return std::ranges::distance(line) <= 96; }));
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - blank lines say where a numbered paragraph begins") {
    // Two paragraphs; a list that continues the second; prose that goes on with
    // that paragraph after the list; a third numbered paragraph; a code block
    // that opens a fourth.
    const auto descr =
        described({element(ir::ElementKind::Effects,
                           {ir::BodyParagraph{{text("First.")}},
                            ir::BodyParagraph{{text("Second:")}},
                            ir::Itemize{.items = {ir::ListItem{{text("one, and")}}, ir::ListItem{{text("two.")}}}},
                            ir::BodyParagraph{.text = {text("Then more.")}, .continuation = true},
                            ir::BodyParagraph{{text("Third.")}},
                            ir::AuthoredCode{.code = {"int x = 0;", {}}, .opens_paragraph = true},
                            ir::BodyParagraph{.text = {text("And on.")}, .continuation = true}})});
    const auto trip = round_trip(descr);
    CHECK(trip.written.text == "\\effects First.\n"
                               "\n"
                               "Second:\n"
                               "\\item one, and\n"
                               "\\item two.\n"
                               "\n"
                               "Then more.\n"
                               "\n"
                               "Third.\n"
                               "\n"
                               "\n"
                               "\\codeblock\n"
                               "int x = 0;\n"
                               "\\endcodeblock\n"
                               "And on.");
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    // Not only as the diff reads it: the blocks and their flags come back.
    REQUIRE(trip.read.elements.size() == 1);
    CHECK(trip.read.elements.front().body == descr.elements.front().body);
}

TEST_CASE("docblock_writer - a paragraph that continues a paragraph follows a \\par line") {
    const auto descr = described(
        {element(ir::ElementKind::Effects,
                 {ir::BodyParagraph{{text("One.")}},
                  ir::BodyParagraph{.text = {text("Two.")}, .continuation = true},
                  ir::BodyParagraph{{text("Three.")}},
                  ir::Note{.body = {ir::BodyParagraph{{text("Aside.")}},
                                    ir::BodyParagraph{.text = {text("More of it.")}, .continuation = true}}}})});
    const auto trip = round_trip(descr);
    CHECK(trip.written.text == "\\effects One.\n"
                               "\\par\n"
                               "Two.\n"
                               "\n"
                               "Three.\n"
                               "\\note Aside.\n"
                               "\\par\n"
                               "More of it.\n"
                               "\\endnote");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    REQUIRE(trip.read.elements.size() == 1);
    CHECK(trip.read.elements.front().body == descr.elements.front().body);
}

TEST_CASE("docblock_writer - a list in an item and code under an item are indented past it") {
    ir::ListItem outer{{text("If so, equivalent to:")}, {ir::AuthoredCode{{"a();\n\nb();", {}}}}};
    ir::ListItem holder{
        {text("Otherwise:")},
        {ir::Itemize{.items = {ir::ListItem{{text("inner one;")}}, ir::ListItem{{text("inner two.")}}}}}};
    const auto descr =
        described({element(ir::ElementKind::Effects, {ir::Itemize{.items = {outer, holder, {text("Last.")}}}})});
    const auto trip = round_trip(descr);
    CHECK(trip.written.text == "\\effects\n"
                               "\\item If so, equivalent to:\n"
                               "  \\codeblock\n"
                               "  a();\n"
                               "\n"
                               "  b();\n"
                               "  \\endcodeblock\n"
                               "\\item Otherwise:\n"
                               "  \\item inner one;\n"
                               "  \\item inner two.\n"
                               "\\item Last.");
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    REQUIRE(trip.read.elements.size() == 1);
    CHECK(trip.read.elements.front().body == descr.elements.front().body);
}

TEST_CASE("docblock_writer - every kind of block under an item is written indented past it and read back") {
    const ir::BodyParagraph further{{text("A further paragraph.")}};
    const ir::Note          note{
        .body = {ir::BodyParagraph{{text("A note.")}},
                 ir::BodyParagraph{.text = {text("Still the note's.")}, .continuation = true},
                 ir::Itemize{.items = {ir::ListItem{{text("in the note")}, {ir::AuthoredCode{{"n();", {}}}}}}}}};
    const ir::Example example{.body = {ir::AuthoredCode{{"e();", {}}}}};
    const ir::Table2D table{.stable_name = "tab:x",
                            .caption     = {text("Meanings")},
                            .column1     = {text("True")},
                            .column2     = {text("False")},
                            .rows        = {ir::Table2DRow{{code("a")}, {text("yes")}, {text("no")}}}};
    const ir::Table1D flat{.stable_name = "tab:y",
                           .caption     = {text("Constants")},
                           .column1     = {text("Constant")},
                           .column2     = {text("Meaning")},
                           .rows        = {ir::Table1DRow{{code("none")}, {text("Nothing.")}}}};
    const ir::Table general{.environment = "libreqtab2",
                            .stable_name = "tab:z",
                            .caption     = {text("Requirements")},
                            .top         = ir::TableRule::TopLine,
                            .continued   = ir::TableRule::TopLine,
                            .header = {ir::TableRow{{{text("Expression")}, {text("Result")}}, ir::TableRule::CapSep}},
                            .rows   = {ir::TableRow{{{code("a")}, {text("b")}}, ir::TableRule::None}}};
    const ir::Formula formula{"x.sum", "S = 1"};
    const ir::Itemize nested{
        .items = {ir::ListItem{{text("inner;")}, {note, further}}, ir::ListItem{{text("inner two.")}}}};
    const ir::ListItem outer{{text("Outer:")},
                             {further, note, further, example, table, flat, general, formula, nested}};
    const auto         descr =
        described({element(ir::ElementKind::Effects,
                           {ir::Itemize{.items = {outer, ir::ListItem{{text("Last.")}, {further}}}},
                            ir::BodyParagraph{.text = {text("After the list.")}, .continuation = true}})});
    const auto trip = round_trip(descr);
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    REQUIRE(trip.read.elements.size() == 1);
    CHECK(trip.read.elements.front().body == descr.elements.front().body);
    CHECK(trip.written.text.contains("\\item Outer:\n"
                                     "  \\par\n"
                                     "  A further paragraph.\n"
                                     "  \\note A note.\n"
                                     "  \\par\n"
                                     "  Still the note's.\n"
                                     "  \\item in the note\n"
                                     "    \\codeblock\n"
                                     "    n();\n"
                                     "    \\endcodeblock\n"
                                     "  \\endnote\n"));
    CHECK(trip.written.text.contains("  \\lib2dtab2[tab:x]{Meanings}\n  \\column True\n"));
    CHECK(trip.written.text.contains("  \\item inner;\n    \\note A note.\n"));
}

TEST_CASE("docblock_writer - an example under an item of a note's list is read back") {
    // [fs.path.nonmember]'s shape.
    const ir::ListItem item{{text("Equality.")}, {ir::Example{.body = {ir::BodyParagraph{{text("Never so.")}}}}}};
    const auto descr = described({element(ir::ElementKind::Returns,
                                          {ir::BodyParagraph{{text("True.")}},
                                           ir::Note{.body = {ir::BodyParagraph{{text("Two ways.")}},
                                                             ir::Itemize{.items = {item, {text("Other.")}}}}}})});
    const auto trip  = round_trip(descr);
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    REQUIRE(trip.read.elements.size() == 1);
    CHECK(trip.read.elements.front().body == descr.elements.front().body);
}

TEST_CASE("docblock_writer - Equivalent to under an item is a further paragraph and a code block") {
    const ir::ListItem item{{text("Otherwise:")}, {ir::EquivalentTo{ir::CodeText{"f();", {}}}}};
    const auto trip = round_trip(described({element(ir::ElementKind::Effects, {ir::Itemize{.items = {item}}})}));
    CHECK(trip.written.text == "\\effects\n"
                               "\\item Otherwise:\n"
                               "  \\par\n"
                               "  Equivalent to:\n"
                               "  \\codeblock\n"
                               "  f();\n"
                               "  \\endcodeblock");
    CHECK(trip.written.findings.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - Equivalent to is its sentence and a code block") {
    ir::CodeText body{"return val;", {ir::Span{7, 10, ir::SpanKind::ExposId, "val"}}};
    const auto   trip = round_trip(described({element(ir::ElementKind::Effects, {ir::EquivalentTo{body}})}));
    CHECK(trip.written.text == "\\effects Equivalent to:\n"
                               "\\codeblock\n"
                               "return @\\exposid{val}@;\n"
                               "\\endcodeblock");
    CHECK(trip.written.findings.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - notes, examples and tables") {
    ir::Table2D table{.stable_name = "tab:x",
                      .caption     = {text("Meanings")},
                      .column1     = {text("True")},
                      .column2     = {text("False")},
                      .rows        = {ir::Table2DRow{{code("a")}, {text("yes")}, {text("no")}}}};
    ir::Table1D flat{.stable_name = "tab:y",
                     .caption     = {text("Constants")},
                     .column1     = {text("Constant")},
                     .column2     = {text("Meaning")},
                     .rows        = {ir::Table1DRow{{code("none")}, {text("Nothing.")}}}};
    const auto  descr =
        described({element(ir::ElementKind::Remarks,
                           {ir::BodyParagraph{{text("As follows.")}},
                            ir::Note{.body = {ir::BodyParagraph{{text("A note.")}},
                                              ir::Itemize{.items = {ir::ListItem{{text("with an item.")}}}}}},
                            table,
                            flat,
                            ir::Example{.body = {ir::AuthoredCode{{"f();", {}}}}, .opens_paragraph = true}})});
    const auto trip = round_trip(descr);
    CHECK(trip.written.text == "\\remarks As follows.\n"
                               "\\note A note.\n"
                               "\\item with an item.\n"
                               "\\endnote\n"
                               "\\lib2dtab2[tab:x]{Meanings}\n"
                               "\\column True\n"
                               "\\column False\n"
                               "\\row `a`\n"
                               "\\cell yes\n"
                               "\\cell no\n"
                               "\\endlib2dtab2\n"
                               "\\libtab2[tab:y]{Constants}\n"
                               "\\column Constant\n"
                               "\\column Meaning\n"
                               "\\row `none`\n"
                               "\\cell Nothing.\n"
                               "\\endlibtab2\n"
                               "\n"
                               "\n"
                               "\\example\n"
                               "\\codeblock\n"
                               "f();\n"
                               "\\endcodeblock\n"
                               "\\endexample");
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    REQUIRE(trip.read.elements.size() == 1);
    CHECK(trip.read.elements.front().body == descr.elements.front().body);
}

TEST_CASE("docblock_writer - a range is its macro, and reads back with its bounds' mathematics") {
    const ir::RangeInline range{ir::RangeKind::HalfOpen,
                                ir::CodeText{"result - N", {ir::Span{9, 10, ir::SpanKind::MathVariable, "N"}}},
                                ir::CodeText{"result", {}}};
    const auto            trip =
        round_trip(described({element(ir::ElementKind::Expects, {ir::BodyParagraph{{range, text(" is valid.")}}})}));
    CHECK(trip.written.text == "\\expects \\range{result - $N$}{result} is valid.");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    CHECK(std::get<ir::RangeInline>(std::get<ir::BodyParagraph>(trip.read.elements.at(0).body.at(0)).text.at(0)) ==
          range);
}

TEST_CASE("docblock_writer - a grammar term, an indexed definition and an adjective definition read back") {
    const ir::TermInline indexed{.content   = {ir::TextInline{"contained value"}},
                                 .role      = ir::TermRole::Definition,
                                 .index     = "contained value!x",
                                 .adjective = 0};
    const auto           trip = round_trip(described({element(
        ir::ElementKind::Remarks,
        {ir::BodyParagraph{{text("A "),
                            ir::TermInline{{ir::TextInline{"type-id"}}, ir::TermRole::Grammar},
                            text(", the "),
                            indexed,
                            text(" and a "),
                            ir::adjective_definition(ir::TextInline{"contiguous"}, {ir::TextInline{"container"}}),
                            text(".")}}})}));
    CHECK(trip.written.text == "\\remarks A \\grammarterm{type-id}, the \\defnx{contained value}{contained value!x} "
                               "and a\n\\defnadj{contiguous}{container}.");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - mathematics, a variable in it and a dollar sign read back") {
    const ir::CodeInline variable{ir::CodeText{"i", {ir::Span{0, 1, ir::SpanKind::MathVariable, "i"}}}, true};
    const auto           trip =
        round_trip(described({element(ir::ElementKind::Complexity,
                                      {ir::BodyParagraph{{text("At most "),
                                                          ir::MathInline{"N \\log N"},
                                                          text(" steps for "),
                                                          variable,
                                                          text(", or "),
                                                          ir::MathInline{.tex = "\\bigoh{N}", .bare = true},
                                                          text("; it costs $5.")}}})}));
    CHECK(trip.written.text == "\\complexity At most $N \\log N$ steps for $i$, or \\bigoh{N}; it costs \\$5.");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    const auto& read = std::get<ir::BodyParagraph>(trip.read.elements.at(0).body.at(0)).text;
    CHECK(std::get<ir::MathInline>(read.at(1)) == ir::MathInline{"N \\log N"});
    CHECK(std::get<ir::CodeInline>(read.at(3)) == variable);
    CHECK(std::get<ir::MathInline>(read.at(5)).bare);
}

TEST_CASE("docblock_writer - a header reads back, less the index entry its macro makes") {
    const auto trip = round_trip(described(
        {element(ir::ElementKind::Remarks,
                 {ir::BodyParagraph{{text("Declared in "),
                                     ir::HeaderInline{"vector", ir::HeaderRole::Defined, ""},
                                     text(" and "),
                                     ir::HeaderInline{"assert.h", ir::HeaderRole::Named, "support.c.headers"},
                                     text(".")}}})}));
    CHECK(trip.written.text ==
          "\\remarks Declared in \\libheader{vector} and \\libheaderrefx{assert.h}{support.c.headers}.");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - an exposition-only concept in code is the draft's escape") {
    ir::CodeInline use{
        ir::CodeText{"different-from<P, pair>", {ir::Span{0, 14, ir::SpanKind::ExposConcept, "different-from"}}}};
    const auto trip = round_trip(
        described({element(ir::ElementKind::Constraints, {ir::BodyParagraph{{use, text(" is modeled.")}}})}));
    CHECK(trip.written.text == "\\constraints `@\\exposconcept{different-from}@<P, pair>` is modeled.");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - a keyword named as one is its prose macro") {
    ir::CodeInline keyword{ir::CodeText{"explicit", {ir::Span{0, 8, ir::SpanKind::Keyword, "explicit"}}}};
    const auto     trip = round_trip(
        described({element(ir::ElementKind::Remarks, {ir::BodyParagraph{{text("Inside "), keyword, text(".")}}})}));
    CHECK(trip.written.text == "\\remarks Inside \\keyword{explicit}.");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - a span in a code inline is written in the draft's escape") {
    ir::CodeInline named{ir::CodeText{"val.reset()", {ir::Span{0, 3, ir::SpanKind::ExposId, "val"}}}};
    const auto     trip = round_trip(described({element(ir::ElementKind::Effects, {ir::BodyParagraph{{named}}})}));
    CHECK(trip.written.text == "\\effects `@\\exposid{val}@.reset()`");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);

    ir::CodeInline spanned{ir::CodeText{"T&", {ir::Span{0, 1, ir::SpanKind::Placeholder, "T"}}}};
    const auto     placed =
        round_trip(described({element(ir::ElementKind::Returns, {ir::BodyParagraph{{spanned, text(".")}}})}));
    CHECK(placed.written.text == "\\returns `@\\placeholder{T}@&`.");
    CHECK(placed.written.findings.empty());
    CHECK(placed.same);
}

TEST_CASE("docblock_writer - what a docblock cannot say is a finding, and is not the same wording") {
    SECTION("raw LaTeX") {
        const auto trip = round_trip(described(
            {element(ir::ElementKind::Returns, {ir::BodyParagraph{{ir::RawInline{"\\range{first}{last}"}}}})}));
        CHECK(constructs(trip.written) == std::vector<std::string>{"raw LaTeX"});
        CHECK_FALSE(trip.same_given_names);
    }
    SECTION("a footnote whose braces do not balance") {
        const auto trip = round_trip(described(
            {element(ir::ElementKind::Remarks,
                     {ir::BodyParagraph{{text("Text."), ir::FootnoteInline{{ir::TextInline{"A } alone."}}}}}})}));
        CHECK(constructs(trip.written) == std::vector<std::string>{"unbalanced brace in a footnote"});
        CHECK_FALSE(trip.same_given_names);
    }
    SECTION("mathematics that no span marks") {
        const auto trip = round_trip(described({element(
            ir::ElementKind::Complexity,
            {ir::BodyParagraph{{ir::CodeInline{.code = {"N", {}}, .mathematics = true}, text(" steps.")}}})}));
        // Mathematics with no span is not a shape the importer makes. The
        // wording diff reads mathematics and code of one spelling as the same
        // words, so the finding is all that says the typesetting is lost.
        CHECK(constructs(trip.written) == std::vector<std::string>{"mathematics"});
    }
    SECTION("a paragraph in a list item that says it continues one") {
        ir::ListItem item{{text("An item.")}, {ir::BodyParagraph{.text = {text("More.")}, .continuation = true}}};
        const auto   trip = round_trip(described({element(ir::ElementKind::Effects, {ir::Itemize{.items = {item}}})}));
        CHECK(trip.written.findings == std::vector{Finding{"paragraph continues a paragraph", "in a list item"}});
    }
    SECTION("a list directly after a list in a list item") {
        const ir::Itemize inner{.items = {ir::ListItem{{text("inner.")}}}};
        ir::ListItem      item{{text("An item.")}, {inner, inner}};
        const auto        written =
            write_description(described({element(ir::ElementKind::Effects, {ir::Itemize{.items = {item}}})}));
        CHECK(constructs(written) == std::vector<std::string>{"list directly after a list"});
    }
    SECTION("a backslash in prose") {
        const auto trip = round_trip(
            described({element(ir::ElementKind::Remarks, {ir::BodyParagraph{{text("A lone \\[ bracket.")}}})}));
        CHECK(constructs(trip.written) == std::vector<std::string>{"backslash in prose"});
    }
    SECTION("inline code that says nothing") {
        const auto written = write_description(
            described({element(ir::ElementKind::Remarks, {ir::BodyParagraph{{code(""), text(".")}}})}));
        CHECK(constructs(written) == std::vector<std::string>{"empty inline code"});
    }
}

TEST_CASE("docblock_writer - quotation marks, a lone backtick and displayed mathematics are read back") {
    const auto trip = round_trip(described(
        {element(ir::ElementKind::Remarks,
                 {ir::BodyParagraph{{text("The ``as if'' rule, a ` alone and ``"),
                                     code("x"),
                                     text("'' at \x24"
                                          "5: "),
                                     ir::MathInline{.tex = "\\[ k = s + \\sum_j i_j \\]", .bare = true}}}})}));
    CHECK(trip.written.text == "\\remarks The ``as if'' rule, a \\` alone and ```x`'' at \\$5: \\[ k = s + "
                               "\\sum_j i_j \\]");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - code as the subscript of code in a listing is read back") {
    const ir::CodeText code = draft_import::parse_listing("static_cast<@$\\tcode{V}_\\tcode{fd}$@>(v)");
    const auto         trip = round_trip(described({element(ir::ElementKind::Returns, {ir::AuthoredCode{code}})}));
    CHECK(trip.written.text.contains("V@$_\\tcode{fd}$@"));
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - an item with no text of its own, and its blocks, are read back") {
    const ir::ListItem item{{}, {ir::AuthoredCode{ir::CodeText{"x();", {}}}}};
    const auto         trip = round_trip(described(
        {element(ir::ElementKind::Effects, {ir::Itemize{.items = {item, ir::ListItem{{text("Another.")}}}}})}));
    CHECK(trip.written.text == "\\effects\n\\item\n  \\codeblock\n  x();\n  \\endcodeblock\n\\item Another.");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - the draft slices read back as the wording the draft has, or say why not") {
    struct Slice {
        std::string_view file;
        std::string_view section;
        std::size_t      same; // of its descriptions, how many read back the same
        std::size_t      all;
    };
    // Every one reads back whole, since a span in a code inline is written in
    // the draft's escape (docs/plans/spectidy-specread.md).
    for (const Slice& slice : {Slice{"bit.cast.slice", "bit.cast", 1, 1},
                               Slice{"expected.object.assign.slice", "expected.object.assign", 7, 7},
                               Slice{"expected.object.swap.slice", "expected.object.swap", 2, 2},
                               Slice{"func.wrap.move.slice", "func.wrap.move", 17, 17},
                               Slice{"func.wrap.ref.slice", "func.wrap.ref", 14, 14},
                               Slice{"optional.assign.slice", "optional.assign", 8, 8},
                               Slice{"optional.ctor.slice", "optional.ctor", 9, 9},
                               Slice{"vector.data.slice", "vector.data", 1, 1}}) {
        const auto  descriptions = descriptions_of(slice.file, slice.section);
        std::size_t same         = 0;
        for (const ir::ItemDescr& descr : descriptions) {
            const auto trip = round_trip(descr);
            INFO(slice.file << "\n" << trip.written.text);
            same += trip.same_given_names ? 1 : 0;
            // Nothing is lost without a finding: a description that does not
            // read back holds something the writer named.
            CHECK((trip.same_given_names || std::ranges::any_of(trip.written.findings, [](const Finding& finding) {
                       return finding.construct != "exposition-only name in inline code";
                   })));
        }
        INFO(slice.file);
        CHECK(same == slice.same);
        CHECK(descriptions.size() == slice.all);
    }
}

TEST_CASE("docblock_writer - a formula and a reference to it are read back") {
    const ir::Formula formula{"x.sum", "S = \\sum_{i=0}^{k-1} g_i\n  \\cdot R^i"};
    const auto        trip = round_trip(described({element(
        ir::ElementKind::Remarks,
        {ir::BodyParagraph{{text("The sum is")}},
         formula,
         ir::BodyParagraph{{text("as "), ir::RefInline{.stable_name = "x.sum", .equation = true}, text(" says.")},
                           true},
         ir::Itemize{{ir::ListItem{{text("An item:")}, ir::DescriptionBody{ir::Formula{"x.item", "T = 1"}}}}}})}));
    CHECK(trip.written.text.contains("\\formula{x.sum}\nS = \\sum_{i=0}^{k-1} g_i\n  \\cdot R^i\n\\endformula\n"));
    CHECK(trip.written.text.contains("as \\eqref{x.sum} says."));
    CHECK(trip.written.text.contains("  \\formula{x.item}\n  T = 1\n  \\endformula"));
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - a table of any number of columns is read back whole") {
    using ir::TableRule;
    const auto cells = [](std::vector<std::string_view> words) {
        return words | std::views::transform([](std::string_view word) {
                   return word.empty() ? ir::Paragraph{} : ir::Paragraph{text(word)};
               }) |
               std::ranges::to<std::vector<ir::TableCell>>();
    };
    const ir::Table ops{.environment     = "floattable",
                        .stable_name     = "x.ops",
                        .caption         = {text("The "), code("op"), text(" names")},
                        .layout          = "l|p{3in}|l",
                        .top             = TableRule::HLine,
                        .header          = {{cells({"Op", "", "Is"})}, {cells({"", "b", "c"}), TableRule::RowSep}},
                        .rows            = {{cells({"a", "", "c"}), TableRule::RowSep},
                                            {cells({"", "b", "c"}), TableRule::CapSep},
                                            {cells({"a", "b", ""})}},
                        .opens_paragraph = true};
    const ir::Table requirements{.environment = "libreqtab2a",
                                 .stable_name = "x.req",
                                 .caption     = {text("Requirements")},
                                 .top         = TableRule::TopLine,
                                 .continued   = TableRule::HLine,
                                 .header      = {{cells({"A", "B"}), TableRule::CapSep}},
                                 .rows        = {{cells({"a", "b"})}}};
    const ir::Table results{.environment = "libtab2",
                            .stable_name = "x.cmp",
                            .caption     = {text("Results")},
                            .layout      = "cc",
                            .header      = {{cells({"A", "B"})}},
                            .rows        = {{cells({"a", "b"})}}};
    const ir::Table summary{.environment = "libsumtab",
                            .option      = "x{2.1in}",
                            .stable_name = "x.sum",
                            .caption     = {text("Summary")},
                            .rows        = {{cells({"a", "b", "c"}), TableRule::HLine}}};
    const auto      trip = round_trip(described({element(
        ir::ElementKind::Remarks, {ir::BodyParagraph{{text("The tables:")}}, ops, requirements, results, summary})}));
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    // The wording diff does not look at a rule or a layout, so the blocks are
    // compared themselves.
    const auto& body = trip.read.elements.at(0).body;
    REQUIRE(body.size() == 5);
    CHECK(std::get<ir::Table>(body[1]) == ops);
    CHECK(std::get<ir::Table>(body[2]) == requirements);
    CHECK(std::get<ir::Table>(body[3]) == results);
    CHECK(std::get<ir::Table>(body[4]) == summary);
    CHECK(trip.written.text.contains("\\table{libreqtab2a}{Requirements}{x.req}\n\\column A\n\\column B\n\\capsep\n"
                                     "\\hline\n\\row\n\\cell a\n\\cell b\n\\endtable\n"));
    CHECK(trip.written.text.contains("\\table{libsumtab}[x{2.1in}]{Summary}{x.sum}\n\\row\n\\cell a\n"));
}

TEST_CASE("docblock_writer - the small inline forms are the draft's macros, and read back") {
    const auto whole = [](ir::SpanKind kind, std::string payload, std::string spelling) -> ir::Inline {
        const std::size_t size = spelling.size();
        return ir::CodeInline{ir::CodeText{std::move(spelling), {ir::Span{0, size, kind, std::move(payload)}}}};
    };
    const ir::Paragraph prose{
        ir::PhraseInline{.phrase = ir::Phrase::State, .index = "e", .name = "i+1"},
        ir::PhraseInline{ir::Phrase::LogicalOperator, "and"},
        text(" "),
        ir::PhraseInline{.phrase = ir::Phrase::Unicode, .index = "1f921", .name = "clown face"},
        text(" "),
        ir::PhraseInline{ir::Phrase::CodePoint, "4dc0"},
        text(" "),
        ir::PhraseInline{ir::Phrase::UnicodeName, "space"},
        text(" "),
        ir::PhraseInline{ir::Phrase::Ellipsis},
        ir::PhraseInline{ir::Phrase::IsoFloat},
        ir::PhraseInline{ir::Phrase::Registered},
        text(" "),
        whole(ir::SpanKind::Mname, "LINE", "__LINE__"),
        text(" "),
        whole(ir::SpanKind::Verbatim, "|", "[b-a]"),
        text(" "),
        ir::TermInline{{ir::TextInline{"bold"}}, ir::TermRole::Bold},
        ir::TermInline{{ir::CodeInline{{"x_", {}}}}, ir::TermRole::Box},
        ir::TermInline{{ir::TextInline{"ClassName"}}, ir::TermRole::RegexGrammar},
        ir::TermInline{{ir::TextInline{"digit"}}, ir::TermRole::LocaleGrammar},
        ir::TermInline{.content   = {ir::TextInline{"linear algebra value types"}},
                       .role      = ir::TermRole::AdjectiveDefinition,
                       .index     = "value type",
                       .adjective = 14},
        ir::TermInline{.content = {ir::OldConceptRef{"Erasable"}, ir::TextInline{" from "}, ir::CodeInline{{"X", {}}}},
                       .role    = ir::TermRole::Definition,
                       .index   = "erasable"},
        ir::ConceptRef{.name = "boolean-testable", .exposition = true, .index = "boolean-testable"},
        ir::OldConceptRef{"Iterator", {}, ir::OldConceptForm::Definition},
        ir::OldConceptRef{"Erasable", {}, ir::OldConceptForm::Name},
        ir::OldConceptRef{"Formatter", {}, ir::OldConceptForm::New},
        ir::OldConceptRef{"BasicFormatter", {}, ir::OldConceptForm::NewDefinition}};
    const auto  trip     = round_trip(described({element(ir::ElementKind::Remarks, {ir::BodyParagraph{prose}})}));
    std::string one_line = trip.written.text;
    std::ranges::replace(one_line, '\n', ' ');
    for (const std::string_view form : {"\\state{e}{i+1}",
                                        "\\logop{and}",
                                        "\\unicode{1f921}{clown face}",
                                        "\\ucode{4dc0}",
                                        "\\uname{space}",
                                        "\\ldots{}\\IsoFloatUndated{}\\textregistered{}",
                                        "\\mname{LINE}",
                                        "\\verb|[b-a]|",
                                        "\\textbf{bold}\\mbox{`x_`}",
                                        "\\regrammarterm{ClassName}\\locgrammarterm{digit}",
                                        "\\defnadjx{linear algebra}{value types}{value type}",
                                        "\\defnx{\\oldconcept{Erasable} from `X`}{erasable}",
                                        "\\exposconceptx{boolean-testable}{boolean-testable}",
                                        "\\defnoldconcept{Iterator}",
                                        "\\oldconceptname{Erasable}",
                                        "\\newoldconcept{Formatter}",
                                        "\\defnnewoldconcept{BasicFormatter}"}) {
        CAPTURE(form);
        CHECK(one_line.contains(form));
    }
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - code an escape cannot hold is the draft's \\tcode") {
    // The `@` of the code's own, ahead of a span, would open a `@...@` escape.
    const ir::CodeInline named{ir::CodeText{"0 @ v.value", {ir::Span{6, 11, ir::SpanKind::ExposId, "value"}}}};
    const ir::CodeInline ticked{ir::CodeText{"a`b", {}}};
    const auto           trip =
        round_trip(described({element(ir::ElementKind::Effects, {ir::BodyParagraph{{named, text(" "), ticked}}})}));
    CHECK(trip.written.text == "\\effects \\tcode{0 @ v.\\exposid{value}} \\tcode{a`b}");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);

    // A span the escape holds is still written in it.
    const ir::CodeInline after{ir::CodeText{"value @ 0", {ir::Span{0, 5, ir::SpanKind::ExposId, "value"}}}};
    const auto kept = round_trip(described({element(ir::ElementKind::Effects, {ir::BodyParagraph{{after}}})}));
    CHECK(kept.written.text == "\\effects `@\\exposid{value}@ @ 0`");
    CHECK(kept.same);
}

TEST_CASE("docblock_writer - each span a \\tcode holds is read back") {
    const auto held = [](ir::SpanKind kind, std::string payload, std::string spelling) -> ir::Inline {
        const std::size_t size = spelling.size();
        return ir::CodeInline{ir::CodeText{"0 @ " + spelling, {ir::Span{4, 4 + size, kind, std::move(payload)}}}};
    };
    const ir::Paragraph prose{held(ir::SpanKind::ExposId, "value", "value"),
                              text(" "),
                              held(ir::SpanKind::Placeholder, "T", "T"),
                              text(" "),
                              held(ir::SpanKind::MathVariable, "i", "i"),
                              text(" "),
                              held(ir::SpanKind::Italic, "f", "f")};
    const auto          trip = round_trip(described({element(ir::ElementKind::Remarks, {ir::BodyParagraph{prose}})}));
    std::string         one_line = trip.written.text;
    std::ranges::replace(one_line, '\n', ' ');
    for (const std::string_view form : {"\\tcode{0 @ \\exposid{value}}",
                                        "\\tcode{0 @ \\placeholder{T}}",
                                        "\\tcode{0 @ $i$}",
                                        "\\tcode{0 @ \\textit{f}}"}) {
        CAPTURE(form);
        CHECK(one_line.contains(form));
    }
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - a grammar and an output block are read back, at top level and under an item") {
    const ir::EnvironmentBlock grammar{"ncbnf", "\\fmtnontermdef{x}\\br\n    \\opt{y}"};
    const ir::EnvironmentBlock output{"outputblock", "/dir1\n  file1\n\nfile2"};
    const auto                 trip = round_trip(
        described({element(ir::ElementKind::Remarks,
                           {ir::BodyParagraph{{text("The form is")}},
                            grammar,
                            output,
                            ir::Itemize{{ir::ListItem{{text("An item:")}, ir::DescriptionBody{grammar, output}}}}})}));
    CHECK(trip.written.text.contains("\\bnf{ncbnf}\n\\fmtnontermdef{x}\\br\n    \\opt{y}\n\\endbnf\n"));
    CHECK(trip.written.text.contains("\\outputblock\n/dir1\n  file1\n\nfile2\n\\endoutputblock\n"));
    CHECK(trip.written.text.contains("  \\bnf{ncbnf}\n  \\fmtnontermdef{x}\\br\n      \\opt{y}\n  \\endbnf"));
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - a block holding its own end tag is left out whole and said") {
    const auto lost = [](ir::BodyBlock block) {
        const auto trip = round_trip(
            described({element(ir::ElementKind::Remarks, {ir::BodyParagraph{{text("Before.")}}, std::move(block)})}));
        CHECK(trip.diagnostics.empty());
        CHECK_FALSE(trip.written.text.contains("\\end"));
        REQUIRE(trip.written.findings.size() == 1);
        CHECK(trip.written.findings.front().construct == "block holds its own end tag");
        return trip.written.findings.front().detail;
    };
    CHECK(lost(ir::EnvironmentBlock{"ncbnf", "a\n  \\endbnf"}) == "\\endbnf");
    CHECK(lost(ir::EnvironmentBlock{"outputblock", "\\endoutputblock \nb"}) == "\\endoutputblock");
    CHECK(lost(ir::Formula{"x", "\\endformula"}) == "\\endformula");

    // The element keeps its tag where the block was all it held.
    const auto alone = round_trip(described({element(ir::ElementKind::Remarks, {ir::Formula{"x", "\\endformula"}})}));
    CHECK(alone.written.text.contains("\\remarks"));
}

TEST_CASE("docblock_writer - a table's cell is read back with its blocks") {
    ir::TableCell cell{text("Equivalent to")};
    cell.blocks = {ir::AuthoredCode{{"f();", {}}},
                   ir::BodyParagraph{{text("otherwise.")}},
                   ir::Itemize{{ir::ListItem{{text("one")}}}},
                   ir::Note{.body = {ir::BodyParagraph{{text("Once.")}}}},
                   ir::Example{.body = {ir::AuthoredCode{{"g();", {}}}}}};
    ir::TableCell bare;
    bare.blocks = {ir::Itemize{{ir::ListItem{{text("alone")}}}}};
    const ir::Table table{
        .environment = "floattable",
        .stable_name = "x.t",
        .caption     = {text("Types")},
        .layout      = "lll",
        .top         = ir::TableRule::TopLine,
        .rows        = {{{{text("a")}, cell, bare}, ir::TableRule::RowSep}, {{{text("b")}, {}, {text("c")}}}}};
    const auto trip =
        round_trip(described({element(ir::ElementKind::Remarks, {ir::BodyParagraph{{text("See.")}}, table})}));
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    CAPTURE(trip.written.text);
    CHECK(std::get<ir::Table>(trip.read.elements.at(0).body.at(1)) == table);
    CHECK(trip.written.text.contains("\\cell Equivalent to\n  \\codeblock\n  f();\n  \\endcodeblock\n"
                                     "  \\par\n  otherwise.\n"));
}

TEST_CASE("docblock_writer - an element with no paragraph number follows a \\par line") {
    const auto descr = described({element(ir::ElementKind::Mandates, {ir::BodyParagraph{{text("One.")}, true}}),
                                  element(ir::ElementKind::Effects, {ir::BodyParagraph{{text("Two.")}}}),
                                  element(ir::ElementKind::Returns, {ir::BodyParagraph{{text("Three.")}, true}})},
                                 {ir::BodyParagraph{{text("Before.")}}});
    const auto trip  = round_trip(descr);
    CHECK(trip.written.text == "Before.\n\\par\n\\mandates One.\n\\effects Two.\n\\par\n\\returns Three.");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    CHECK(ir::is_continuation(trip.read.elements.at(2).body.at(0)));
}

TEST_CASE("docblock_writer - an element's name is the draft's macro, never at the start of a line") {
    const auto name = [](ir::ElementKind kind) -> ir::Inline { return ir::ElementNameInline{kind}; };
    // A paragraph long enough that a line would break before the name.
    const std::string words(70, 'a');
    ir::TableCell     cell{name(ir::ElementKind::Expects), text(" it holds.")};
    ir::Table         table{.environment = "floattable",
                            .stable_name = "x.t",
                            .caption     = {text("Types")},
                            .layout      = "ll",
                            .top         = ir::TableRule::TopLine,
                            .rows        = {{{cell, {text("b")}}, ir::TableRule::RowSep}}};
    const auto        trip = round_trip(described(
        {element(ir::ElementKind::Remarks,
                 {ir::BodyParagraph{{text(words + " "), name(ir::ElementKind::Returns), text(" is reversed.")}},
                  ir::Itemize{{ir::ListItem{{name(ir::ElementKind::Mandates), text(" it is.")}}}},
                  table})}));
    CAPTURE(trip.written.text);
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    CHECK(trip.written.text.contains("\\item \\mandates it is."));
    CHECK(trip.written.text.contains("\\cell \\expects it holds."));
    CHECK_FALSE(trip.written.text.contains("\n\\returns"));

    // A further paragraph that begins with one stands on the `\par` line.
    const auto further = round_trip(
        described({element(ir::ElementKind::Remarks,
                           {ir::BodyParagraph{{text("One.")}},
                            ir::BodyParagraph{{name(ir::ElementKind::Expects), text(" two.")}, true},
                            ir::Itemize{{ir::ListItem{{text("Three:")},
                                                      ir::DescriptionBody{ir::BodyParagraph{
                                                          {name(ir::ElementKind::Mandates), text(" four.")}}}}}}})}));
    CAPTURE(further.written.text);
    CHECK(further.written.findings.empty());
    CHECK(further.same);
    CHECK(further.written.text.contains("\\par \\expects two."));
    CHECK(further.written.text.contains("  \\par \\mandates four."));

    // Where a paragraph would begin its line with one, the docblock cannot say it.
    const auto lost =
        write_description(described({}, {ir::BodyParagraph{{name(ir::ElementKind::Returns), text(" element.")}}}));
    CHECK(constructs(lost) == std::vector<std::string>{"element name at the start of a line"});
}

TEST_CASE("docblock_writer - an index entry is the draft's macro, read back where it was") {
    const auto entry = [](std::string_view latex) -> ir::Inline { return ir::IndexInline{std::string(latex)}; };
    const auto descr =
        described({element(ir::ElementKind::Effects,
                           {ir::BodyParagraph{{entry("\\indextext{block (execution)}"),
                                               text("Blocks "),
                                               entry("\\indexlibraryglobal{wait}"),
                                               text("here.")}},
                            ir::BodyParagraph{{entry("\\indextext{number!subnormal}"), text("And again.")}}})});
    const auto trip = round_trip(descr);
    CAPTURE(trip.written.text);
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(
        trip.written.text.contains("\\effects \\indextext{block (execution)}Blocks \\indexlibraryglobal{wait}here."));
    CHECK(trip.read.elements == descr.elements);
}

TEST_CASE("docblock_writer - a caret and a reflection are written as their characters") {
    const ir::CodeInline code{ir::CodeText{
        "^^x ^ y", {ir::Span{0, 3, ir::SpanKind::Reflexpr, ""}, ir::Span{4, 5, ir::SpanKind::Caret, ""}}}};
    const auto           descr = described({element(ir::ElementKind::Effects, {ir::BodyParagraph{{code}}})});
    const auto           trip  = round_trip(descr);
    CAPTURE(trip.written.text);
    CHECK(trip.written.findings.empty());
    CHECK(trip.written.text.contains("`^^x ^ y`"));
    CHECK(trip.diagnostics.empty());
}

TEST_CASE("docblock_writer - a reflection around spans is written as its characters") {
    const ir::CodeText marked{"^^T",
                              {ir::Span{2, 3, ir::SpanKind::MathVariable, "T"}},
                              {},
                              {ir::LayoutHint{0, ir::LayoutHintKind::Reflexpr, false},
                               ir::LayoutHint{3, ir::LayoutHintKind::ReflexprEnd, false}}};
    ir::CodeText       characters = marked;
    characters.hints.clear();
    const auto written = [](const ir::CodeText& code) {
        const ir::CodeInline inline_code{code};
        return write_description(described({element(ir::ElementKind::Effects, {ir::BodyParagraph{{inline_code}}})}))
            .text;
    };
    CHECK(written(marked) == written(characters));
    CHECK_FALSE(written(marked).contains("reflexpr"));
}

TEST_CASE("docblock_writer - an item with no declaration is written after \\itemdescr") {
    ir::SpecItem item;
    item.descr = described({element(ir::ElementKind::Throws, {ir::BodyParagraph{{text("Nothing.")}}})},
                           {ir::BodyParagraph{{text("The expression is well-formed.")}}});

    CHECK(docblock_writer::write_item(item).text == write_description(item.descr).text);

    item.bare_itemdescr                    = true;
    const docblock_writer::Written written = docblock_writer::write_item(item);
    CHECK(written.findings.empty());
    CHECK(written.text == "\\itemdescr\n" + write_description(item.descr).text);

    const auto read = grammar::parse_docblock(docblock_writer::decorate(written.text));
    CHECK(read.diags.empty());
    CHECK(read.block.markers.itemdescr);
    CHECK(lowering::lower(read.block).descr == item.descr);

    item.descr = {};
    CHECK(docblock_writer::write_item(item).text == "\\itemdescr");
}

TEST_CASE("docblock_writer - an element headed by an index entry reads back with it at the head") {
    const auto trip = round_trip(described(
        {element(ir::ElementKind::Effects,
                 {ir::BodyParagraph{{ir::IndexInline{"\\indextext{block (execution)}"}, text("Blocks.")}}})}));
    CHECK(trip.written.text == "\\effects \\indextext{block (execution)}Blocks.");
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
}

TEST_CASE("docblock_writer - a tail note and a tail example keep their form under an item and in a cell") {
    ir::Note note;
    note.body = {ir::BodyParagraph{{text("Once.")}}};
    note.tail = true;
    ir::Example example;
    example.body = {ir::BodyParagraph{{text("Twice.")}}};
    example.tail = true;
    ir::ListItem item{{text("one")}};
    item.blocks = {note, example};
    ir::TableCell cell{text("b")};
    cell.blocks = {note};
    ir::Table table;
    table.environment = "floattable";
    table.stable_name = "x.t";
    table.caption     = {text("Types")};
    table.layout      = "ll";
    table.top         = ir::TableRule::TopLine;
    table.rows        = {{{{text("a")}, cell}, ir::TableRule::None}};
    const auto trip   = round_trip(described({element(
        ir::ElementKind::Remarks, {ir::BodyParagraph{{text("See.")}}, ir::Itemize{{item}}, table, example})}));
    CAPTURE(trip.written.text);
    CHECK(trip.written.findings.empty());
    CHECK(trip.diagnostics.empty());
    CHECK(trip.same);
    CHECK(trip.written.text.contains("\\tailnote Once.\n  \\endtailnote"));
    CHECK(trip.written.text.contains("\\tailexample Twice.\n  \\endtailexample"));
}

TEST_CASE("docblock_writer - how an index entry was laid out is not said") {
    ir::IndexInline entry{"\\indextext{x}"};
    entry.before_text = true;
    entry.no_percent  = true;
    const auto written =
        write_description(described({element(ir::ElementKind::Effects, {ir::BodyParagraph{{entry, text("Now.")}}})}));
    CHECK(written.findings.empty());
    CHECK(written.text ==
          write_description(described({element(ir::ElementKind::Effects,
                                               {ir::BodyParagraph{{ir::IndexInline{entry.latex}, text("Now.")}}})}))
              .text);
}
