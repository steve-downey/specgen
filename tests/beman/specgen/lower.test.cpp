// tests/beman/specgen/lower.test.cpp                               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/lower.hpp>
#include <beman/specgen/lower.hpp> // Re-inclusion verification

#include <beman/specgen/body_test.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <variant>
#include <vector>

using namespace beman::specgen::lowering;
namespace grammar = beman::specgen::grammar;
namespace ir      = beman::specgen::ir;

namespace {

// Parse-then-lower: the path the front end will take.
Lowered lower_text(std::string_view markup) {
    auto parsed = grammar::parse_docblock(markup);
    REQUIRE(parsed.ok());
    return lower(parsed.block);
}

const std::string& code_of(const ir::Inline& in) { return std::get<ir::CodeInline>(in).code.text; }
const std::string& text_of(const ir::Inline& in) { return std::get<ir::TextInline>(in).text; }

} // namespace

TEST_CASE("lower - HeaderIsIdempotent") {
    // Placeholder: verifies header re-inclusion safety and build coherency.
    // This test always passes if the file compiles.
    REQUIRE(true);
}

TEST_CASE("lower - value_or shape: mandates prose + effects-equiv placeholder") {
    auto out = lower_text("//! \\mandates `is_copy_constructible_v<T>` is `true`.\n"
                          "//! \\effects-equiv\n");

    REQUIRE(out.descr.elements.size() == 2);

    // Canonical order puts Mandates before Effects regardless of authoring.
    const auto& mandates = out.descr.elements[0];
    CHECK(mandates.kind == ir::ElementKind::Mandates);
    REQUIRE(body_test::paragraph_count(mandates) == 1);
    const auto& p = body_test::paragraph(mandates, 0);
    REQUIRE(p.size() == 4);
    CHECK(code_of(p[0]) == "is_copy_constructible_v<T>");
    CHECK(text_of(p[1]) == " is ");
    CHECK(code_of(p[2]) == "true");
    CHECK(text_of(p[3]) == ".");
    // Spans stay empty here; resolution is the front end's job.
    CHECK(std::get<ir::CodeInline>(p[0]).code.spans.empty());
    CHECK(!(body_test::first<beman::specgen::ir::EquivalentTo>(mandates) != nullptr));

    // The extraction marker becomes an Effects element holding an empty
    // EquivalentTo — the slot the front end fills from the definition body.
    const auto& effects = out.descr.elements[1];
    CHECK(effects.kind == ir::ElementKind::Effects);
    CHECK((body_test::paragraph_count(effects) == 0));
    REQUIRE((body_test::first<beman::specgen::ir::EquivalentTo>(effects) != nullptr));
    CHECK(body_test::first<beman::specgen::ir::EquivalentTo>(effects)->code.text.empty());
    CHECK(body_test::first<beman::specgen::ir::EquivalentTo>(effects)->code.spans.empty());

    CHECK(out.directives.effects_equiv);
    CHECK(!out.directives.returns_expr);
}

TEST_CASE("lower - emplace shape: several elements, canonical order enforced") {
    // Authored deliberately out of canonical order.
    auto out = lower_text("//! \\returns A reference to the new contained value.\n"
                          "//! \\throws Any exception thrown by the initialization.\n"
                          "//! \\effects Destroys the contained value if there is one.\n"
                          "//! \\mandates `is_constructible_v<T, Args...>` is `true`.\n");

    REQUIRE(out.descr.elements.size() == 4);
    CHECK(out.descr.elements[0].kind == ir::ElementKind::Mandates);
    CHECK(out.descr.elements[1].kind == ir::ElementKind::Effects);
    CHECK(out.descr.elements[2].kind == ir::ElementKind::Returns);
    CHECK(out.descr.elements[3].kind == ir::ElementKind::Throws);

    REQUIRE(body_test::paragraph_count(out.descr.elements[1]) == 1);
    REQUIRE(body_test::paragraph(out.descr.elements[1], 0).size() == 1);
    CHECK(text_of(body_test::paragraph(out.descr.elements[1], 0)[0]) ==
          "Destroys the contained value if there is one.");
}

TEST_CASE("lower - Constant When sits between Mandates and Preconditions") {
    auto out = lower_text("//! \\expects `p` is not null.\n"
                          "//! \\constantwhen `T` has no constexpr-unknown representation.\n"
                          "//! \\mandates `T` is complete.\n");

    REQUIRE(out.descr.elements.size() == 3);
    CHECK(out.descr.elements[0].kind == ir::ElementKind::Mandates);
    CHECK(out.descr.elements[1].kind == ir::ElementKind::ConstantWhen);
    CHECK(out.descr.elements[2].kind == ir::ElementKind::Expects);
}

TEST_CASE("lower - hardened preconditions remain distinct and precede effects") {
    auto out = lower_text("//! \\effects Performs the operation.\n"
                          "//! \\hardexpects `*this` contains a value.\n");

    REQUIRE(out.descr.elements.size() == 2);
    CHECK(out.descr.elements[0].kind == ir::ElementKind::HardExpects);
    CHECK(out.descr.elements[1].kind == ir::ElementKind::Effects);
}

TEST_CASE("lower - multi-paragraph prose survives") {
    auto out = lower_text("//! \\effects First paragraph.\n"
                          "//!\n"
                          "//! Second paragraph.\n");
    REQUIRE(out.descr.elements.size() == 1);
    REQUIRE(body_test::paragraph_count(out.descr.elements[0]) == 2);
    CHECK(text_of(body_test::paragraph(out.descr.elements[0], 0)[0]) == "First paragraph.");
    CHECK(text_of(body_test::paragraph(out.descr.elements[0], 1)[0]) == "Second paragraph.");
}

TEST_CASE("lower - a block that opens a paragraph of its own says so in the IR") {
    auto out = lower_text("//! \\returns A reference.\n"
                          "//!\n"
                          "//!\n"
                          "//! \\note A note.\n"
                          "//! \\endnote\n"
                          "//! \\example An example.\n"
                          "//! \\endexample\n");
    REQUIRE(out.descr.elements.size() == 1);
    const auto& body = out.descr.elements.front().body;
    REQUIRE(body.size() == 3);
    CHECK(ir::opens_paragraph(body[1]));
    CHECK_FALSE(ir::opens_paragraph(body[2]));
}

TEST_CASE("lower - authored items and references become semantic IR") {
    auto out = lower_text("//! \\constraints All of:\n"
                          "//! \\item `A` is `true`,\n"
                          "//! \\item `B` follows \\iref{external.requirements}.\n");
    REQUIRE(out.descr.elements.size() == 1);
    const ir::DescriptionElement& constraints = out.descr.elements.front();
    REQUIRE(body_test::paragraph_count(constraints) == 1);
    CHECK(text_of(body_test::paragraph(constraints).front()) == "All of:");
    REQUIRE((body_test::first<beman::specgen::ir::Itemize>(constraints) != nullptr));
    REQUIRE(body_test::first<beman::specgen::ir::Itemize>(constraints)->items.size() == 2);
    CHECK(code_of(body_test::first<beman::specgen::ir::Itemize>(constraints)->items.at(0).text.at(0)) == "A");
    CHECK(text_of(body_test::first<beman::specgen::ir::Itemize>(constraints)->items.at(0).text.back()) == ",");
    REQUIRE(body_test::first<beman::specgen::ir::Itemize>(constraints)->items.at(1).text.size() == 4);
    CHECK(code_of(body_test::first<beman::specgen::ir::Itemize>(constraints)->items.at(1).text.at(0)) == "B");
    CHECK(text_of(body_test::first<beman::specgen::ir::Itemize>(constraints)->items.at(1).text.at(1)) == " follows ");
    CHECK(std::get<ir::RefInline>(body_test::first<beman::specgen::ir::Itemize>(constraints)->items.at(1).text.at(2))
              .stable_name == "external.requirements");
    CHECK(text_of(body_test::first<beman::specgen::ir::Itemize>(constraints)->items.at(1).text.at(3)) == ".");
}

TEST_CASE("lower - authored two-dimensional tables become semantic IR") {
    auto out = lower_text("//! \\effects\n"
                          "//! \\lib2dtab2[optional.assign.copy]{Assignment effects}\n"
                          "//! \\column `*this` has a value\n"
                          "//! \\column `*this` has no value\n"
                          "//! \\row `rhs` has a value\n"
                          "//! \\cell assign `*rhs`.\n"
                          "//! \\cell initialize from `*rhs`.\n"
                          "//! \\endlib2dtab2\n");
    REQUIRE(out.descr.elements.size() == 1);
    const auto& table = body_test::first<beman::specgen::ir::Table2D>(out.descr.elements.front());
    REQUIRE((table != nullptr));
    CHECK(table->stable_name == "optional.assign.copy");
    CHECK(text_of(table->caption.front()) == "Assignment effects");
    CHECK(code_of(table->column1.front()) == "*this");
    REQUIRE(table->rows.size() == 1);
    CHECK(code_of(table->rows.front().header.front()) == "rhs");
    CHECK(code_of(table->rows.front().cell2.at(1)) == "*rhs");
}

TEST_CASE("lower - authored flat two-column tables become semantic IR") {
    auto out = lower_text("//! \\remarks\n"
                          "//! \\libtab2[demo.errors.tab]{Enum class errors}\n"
                          "//! \\column Constant\n"
                          "//! \\column Meaning\n"
                          "//! \\row `invalid_byte`\n"
                          "//! \\cell the input holds an invalid `byte`.\n"
                          "//! \\endlibtab2\n");
    REQUIRE(out.descr.elements.size() == 1);
    const auto& table = body_test::first<beman::specgen::ir::Table1D>(out.descr.elements.front());
    REQUIRE((table != nullptr));
    CHECK(table->stable_name == "demo.errors.tab");
    CHECK(text_of(table->caption.front()) == "Enum class errors");
    CHECK(text_of(table->column1.front()) == "Constant");
    REQUIRE(table->rows.size() == 1);
    CHECK(code_of(table->rows.front().cell1.front()) == "invalid_byte");
    CHECK(code_of(table->rows.front().cell2.at(1)) == "byte");
}

TEST_CASE("lower - returns-expr leaves no placeholder element") {
    // Its Returns is a bare expression, built by the front end from a body
    // that is one `return E;`: there is no Equivalent to: block to fill.
    auto out = lower_text("//! \\returns-expr\n");
    CHECK(out.descr.elements.empty());
    CHECK(out.directives.returns_expr);
}

TEST_CASE("lower - the draft's prose macros lower to the inline kinds the importer gives them") {
    // The same IR a draft import of the same sentence has (issue #316).
    auto out = lower_text("//! \\remarks Within subclause \\ref{func.wrap.ref}, a type that satisfies\n"
                          "//! \\exposconcept{constexpr-param} models \\libconcept{copyable} for some\n"
                          "//! \\cvqual{cv2}, as \\tref{gadget.table} shows\\iref{gadget.general}.\n");
    REQUIRE(out.descr.elements.size() == 1);
    const auto& p = body_test::paragraph(out.descr.elements[0], 0);
    REQUIRE(p.size() == 13);
    CHECK(std::get<ir::RefInline>(p[1]) == ir::RefInline{.stable_name = "func.wrap.ref", .bare = true});
    CHECK(std::get<ir::ConceptRef>(p[3]) == ir::ConceptRef{.name = "constexpr-param", .exposition = true});
    CHECK(std::get<ir::ConceptRef>(p[5]) == ir::ConceptRef{.name = "copyable"});
    CHECK(std::get<ir::PlaceholderInline>(p[7]) == ir::PlaceholderInline{.text = "cv2", .cv_qualifier = true});
    CHECK(std::get<ir::TableRef>(p[9]) == ir::TableRef{"gadget.table"});
    CHECK(std::get<ir::RefInline>(p[11]) == ir::RefInline{.stable_name = "gadget.general"});
}

TEST_CASE("lower - directives are carried out of band, not into the IR") {
    auto out = lower_text("//! \\expos(has-value)\n"
                          "//! \\merge\n"
                          "//! \\constraints-in-decl\n"
                          "//! \\at optional.ctor\n"
                          "//! \\freestanding\n"
                          "//! \\freestanding-deleted\n");

    // None of this is wording, so none of it reaches the IR.
    CHECK(out.descr.elements.empty());

    CHECK(out.directives.expos);
    REQUIRE(out.directives.expos_name.has_value());
    CHECK(*out.directives.expos_name == "has-value");
    CHECK(out.directives.merge);
    CHECK(out.directives.constraints_in_decl);
    REQUIRE(out.directives.at_anchor.has_value());
    CHECK(*out.directives.at_anchor == "optional.ctor");
    CHECK(out.directives.freestanding);
    CHECK(out.directives.freestanding_deleted);

    CHECK(!out.directives.omit);
    CHECK(!out.directives.describe);
    CHECK(!out.directives.also);
    CHECK(!out.directives.seebelow);
}

TEST_CASE("lower - empty block lowers to nothing") {
    auto out = lower_text("");
    CHECK(out.descr.elements.empty());
    CHECK(!out.directives.expos);
}

TEST_CASE("lower - exposid name derivation") {
    CHECK(exposid_name("val_") == "val");
    CHECK(exposid_name("has_value_") == "has-value");
    CHECK(exposid_name("value") == "value");
    CHECK(exposid_name("some_long_name__") == "some-long-name");
    // Degenerate inputs must not misbehave.
    CHECK(exposid_name("") == "");
    CHECK(exposid_name("___") == "");
    CHECK(exposid_name("_leading") == "-leading");
}

TEST_CASE("lower - coverage metadata remains separate from the authored body") {
    const auto result = lower_text("\\constraints\n\\covers !detail::trait<T>\nThe condition holds.");
    REQUIRE(result.descr.elements.size() == 1);
    const auto& element = result.descr.elements.front();
    REQUIRE(element.coverage.size() == 1);
    CHECK(code_of(element.coverage.front().front()) == "detail::trait<T>");
    CHECK(code_of(element.coverage.front().back()) == "false");
    CHECK(element.body.size() == 1);
}

TEST_CASE("lower - covers naming an element lowers to a claim for the inherited description") {
    const auto lowered = lower(grammar::parse_docblock("\\asdraft\n\\covers constraints !detail::trait<T>").block);
    CHECK(lowered.directives.asdraft);
    REQUIRE(lowered.inherited_covers.size() == 1);
    CHECK(lowered.inherited_covers.front().kind == ir::ElementKind::Constraints);
    CHECK_FALSE(lowered.inherited_covers.front().claim.empty());
    CHECK(lowered.descr.elements.empty());
}

TEST_CASE("lower - \\keyword is code that is one keyword span, as the draft importer reads it") {
    auto out = lower_text("//! \\remarks The expression inside \\keyword{explicit} is `true`.\n");
    REQUIRE(out.descr.elements.size() == 1);
    const auto& text = std::get<ir::BodyParagraph>(out.descr.elements[0].body.at(0)).text;
    REQUIRE(text.size() == 5);
    const auto& code = std::get<ir::CodeInline>(text[1]).code;
    CHECK(code.text == "explicit");
    CHECK(code.spans == std::vector{ir::Span{0, 8, ir::SpanKind::Keyword, "explicit"}});
    CHECK(std::get<ir::CodeInline>(text[3]).code.spans.empty());
}

TEST_CASE("lower - a range macro is a range, as the draft importer reads it") {
    auto out = lower_text("//! \\expects \\range{first}{last} is a valid range.\n");
    REQUIRE(out.descr.elements.size() == 1);
    const auto& text = std::get<ir::BodyParagraph>(out.descr.elements[0].body.at(0)).text;
    REQUIRE(text.size() == 2);
    CHECK(std::get<ir::RangeInline>(text[0]) ==
          ir::RangeInline{ir::RangeKind::HalfOpen, ir::CodeText{"first", {}}, ir::CodeText{"last", {}}});
}

TEST_CASE("lower - an indexed definition and an adjective definition are terms, as the importer reads them") {
    auto out = lower_text("//! \\remarks The \\defnx{contained value}{contained value!x} of a "
                          "\\defnadj{contiguous}{container}.\n");
    REQUIRE(out.descr.elements.size() == 1);
    const auto& text = std::get<ir::BodyParagraph>(out.descr.elements[0].body.at(0)).text;
    REQUIRE(text.size() == 5);
    CHECK(std::get<ir::TermInline>(text[1]).index == "contained value!x");
    CHECK(std::get<ir::TermInline>(text[3]) ==
          ir::adjective_definition(ir::TextInline{"contiguous"}, {ir::TextInline{"container"}}));
}

TEST_CASE("lower - mathematics is what the draft importer reads of the same text") {
    auto out = lower_text("//! \\complexity At most $N \\log N$ steps for $i$.\n");
    REQUIRE(out.descr.elements.size() == 1);
    const auto& text = std::get<ir::BodyParagraph>(out.descr.elements[0].body.at(0)).text;
    REQUIRE(text.size() == 5);
    CHECK(std::get<ir::MathInline>(text[1]) == ir::MathInline{"N \\log N"});
    CHECK(std::get<ir::CodeInline>(text[3]).mathematics);
}

TEST_CASE("lower - a header is the header the draft importer reads of the same macro") {
    auto out = lower_text("//! \\remarks Declared in \\libheaderref{vector}.\n");
    REQUIRE(out.descr.elements.size() == 1);
    const auto& text = std::get<ir::BodyParagraph>(out.descr.elements[0].body.at(0)).text;
    REQUIRE(text.size() == 3);
    CHECK(std::get<ir::HeaderInline>(text[1]) == ir::HeaderInline{"vector", ir::HeaderRole::Named, "vector.syn"});
}
