// tests/beman/specgen/inherit.test.cpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/inherit.hpp>
#include <beman/specgen/inherit.hpp> // Re-inclusion verification

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/ir.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace beman::specgen::ir;
namespace inherit = beman::specgen::inherit;

namespace {

Paragraph text(std::string s) { return {TextInline{std::move(s)}}; }

DescriptionElement element(ElementKind kind, std::string words) {
    DescriptionElement e;
    e.kind = kind;
    e.body = {BodyParagraph{text(std::move(words))}};
    return e;
}

SpecItem item(std::string signature, std::vector<std::string> entities, std::vector<DescriptionElement> elements) {
    SpecItem it;
    it.decl.signatures.push_back({std::move(signature), {}});
    it.decl.entities  = std::move(entities);
    it.descr.elements = std::move(elements);
    return it;
}

SpecItem
marked(std::string signature, std::vector<std::string> entities, std::vector<DescriptionElement> elements = {}) {
    SpecItem it = item(std::move(signature), std::move(entities), std::move(elements));
    it.as_draft = true;
    return it;
}

Document in_section(std::string stable, std::vector<Node> children) {
    Document doc;
    doc.nodes.push_back(Section{std::move(stable), "Title", std::move(children)});
    return doc;
}

const SpecItem& item_at(const Document& doc, std::size_t index) {
    return std::get<SpecItem>(std::get<Section>(doc.nodes.front()).children.at(index));
}

const DescriptionElement* element_of(const SpecItem& it, ElementKind kind) {
    const auto found = std::ranges::find(it.descr.elements, kind, &DescriptionElement::kind);
    return found == it.descr.elements.end() ? nullptr : &*found;
}

} // namespace

TEST_CASE("inherit - an item takes the description of the baseline item it pairs with") {
    const Document baseline =
        in_section("s",
                   {item("void f();",
                         {"f"},
                         {element(ElementKind::Effects, "Does f."), element(ElementKind::Returns, "Nothing.")})});
    Document current = in_section("s", {marked("constexpr void f();", {"f"})});

    REQUIRE(inherit::has_unresolved(current));
    REQUIRE(inherit::resolve(current, baseline).empty());
    CHECK_FALSE(inherit::has_unresolved(current));

    const SpecItem& resolved = item_at(current, 0);
    CHECK(resolved.decl.signatures.front().text == "constexpr void f();");
    CHECK(resolved.descr ==
          item("", {}, {element(ElementKind::Effects, "Does f."), element(ElementKind::Returns, "Nothing.")}).descr);
}

TEST_CASE("inherit - an overload pairs with the baseline overload that reads most like it") {
    const Document baseline =
        in_section("s",
                   {item("void f(int);", {"f"}, {element(ElementKind::Effects, "Int.")}),
                    item("void f(const string&);", {"f"}, {element(ElementKind::Effects, "String.")})});
    // The header lists the overloads in the other order, and adds a specifier.
    Document current =
        in_section("s", {marked("constexpr void f(const string&);", {"f"}), marked("constexpr void f(int);", {"f"})});

    REQUIRE(inherit::resolve(current, baseline).empty());
    CHECK(element_of(item_at(current, 0), ElementKind::Effects)->body ==
          element(ElementKind::Effects, "String.").body);
    CHECK(element_of(item_at(current, 1), ElementKind::Effects)->body == element(ElementKind::Effects, "Int.").body);
}

TEST_CASE("inherit - an item takes a baseline item once") {
    const Document baseline = in_section("s", {item("void f();", {"f"}, {element(ElementKind::Effects, "Once.")})});
    Document       current  = in_section("s", {marked("void f();", {"f"}), marked("void f();", {"f"})});

    const auto findings = inherit::resolve(current, baseline);
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().severity == beman::specgen::Severity::Error);
    CHECK(findings.front().message.contains("no item of the baseline"));
    CHECK(inherit::has_unresolved(current));
}

TEST_CASE("inherit - an authored element replaces the baseline's element of its kind") {
    const Document baseline = in_section(
        "s",
        {item("void f();",
              {"f"},
              {element(ElementKind::Effects, "Old effects."), element(ElementKind::Remarks, "Kept remarks.")})});
    Document current = in_section("s", {marked("void f();", {"f"}, {element(ElementKind::Effects, "New effects.")})});

    REQUIRE(inherit::resolve(current, baseline).empty());
    const SpecItem& resolved = item_at(current, 0);
    CHECK(element_of(resolved, ElementKind::Effects)->body == element(ElementKind::Effects, "New effects.").body);
    CHECK(element_of(resolved, ElementKind::Remarks)->body == element(ElementKind::Remarks, "Kept remarks.").body);
}

TEST_CASE("inherit - a derivation's conjuncts move onto the inherited element and its words stay") {
    const Document baseline =
        in_section("s", {item("void f();", {"f"}, {element(ElementKind::Constraints, "`C<T>` is `true`.")})});
    DescriptionElement derived = element(ElementKind::Constraints, "derived words");
    derived.derived            = true;
    derived.conjuncts          = {text("C<T> is true")};
    Document current           = in_section("s", {marked("void f();", {"f"}, {derived})});

    REQUIRE(inherit::resolve(current, baseline).empty());
    const DescriptionElement* constraints = element_of(item_at(current, 0), ElementKind::Constraints);
    REQUIRE(constraints != nullptr);
    CHECK(constraints->body == element(ElementKind::Constraints, "`C<T>` is `true`.").body);
    CHECK(constraints->conjuncts == std::vector<Paragraph>{text("C<T> is true")});
    CHECK_FALSE(constraints->derived);
}

TEST_CASE("inherit - a derivation with no baseline counterpart is new wording and stays") {
    const Document baseline = in_section("s", {item("void f();", {"f"}, {element(ElementKind::Effects, "Does f.")})});
    DescriptionElement derived = element(ElementKind::Constraints, "derived words");
    derived.derived            = true;
    Document current           = in_section("s", {marked("void f();", {"f"}, {derived})});

    REQUIRE(inherit::resolve(current, baseline).empty());
    const DescriptionElement* constraints = element_of(item_at(current, 0), ElementKind::Constraints);
    REQUIRE(constraints != nullptr);
    CHECK(constraints->derived);
}

TEST_CASE("inherit - a covers claim lands on the inherited element, or is an error without one") {
    const Document baseline =
        in_section("s", {item("void f();", {"f"}, {element(ElementKind::Constraints, "`C<T>` is `true`.")})});

    Document with = in_section("s", {marked("void f();", {"f"})});
    std::get<SpecItem>(std::get<Section>(with.nodes.front()).children.front()).covers = {
        {ElementKind::Constraints, text("P is true")}};
    REQUIRE(inherit::resolve(with, baseline).empty());
    CHECK(element_of(item_at(with, 0), ElementKind::Constraints)->coverage ==
          std::vector<Paragraph>{text("P is true")});
    CHECK(item_at(with, 0).covers.empty());

    Document without = in_section("s", {marked("void f();", {"f"})});
    std::get<SpecItem>(std::get<Section>(without.nodes.front()).children.front()).covers = {
        {ElementKind::Mandates, text("P is true")}};
    const auto findings = inherit::resolve(without, baseline);
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().message.contains("mandates"));
}

TEST_CASE("inherit - an item with no counterpart is an error and is left as it was") {
    const Document baseline = in_section("s", {item("void g();", {"g"}, {element(ElementKind::Effects, "Does g.")})});
    Document       current  = in_section("s", {marked("void f();", {"f"})});

    const auto findings = inherit::resolve(current, baseline);
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().severity == beman::specgen::Severity::Error);
    CHECK(findings.front().where == "void f();");
    CHECK(findings.front().message.contains("section s"));
    CHECK(item_at(current, 0).as_draft);
}

TEST_CASE("inherit - a section the baseline lacks leaves its marked items without a pair") {
    Document   current  = in_section("new.section", {marked("void f();", {"f"})});
    const auto findings = inherit::resolve(current, Document{});
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().message.contains("\\asdraft"));
}

TEST_CASE("inherit - an unmarked item is not touched") {
    const Document baseline = in_section("s", {item("void f();", {"f"}, {element(ElementKind::Effects, "Base.")})});
    Document       current  = in_section("s", {item("void f();", {"f"}, {element(ElementKind::Effects, "Mine.")})});
    const Document before   = current;

    CHECK(inherit::resolve(current, baseline).empty());
    CHECK(current == before);
}

TEST_CASE("inherit - an item that names no entity takes the baseline item its declaration reads like") {
    const Document baseline = in_section("s",
                                         {item("void f(int);", {"f"}, {element(ElementKind::Effects, "Int.")}),
                                          item("void g(string);", {"g"}, {element(ElementKind::Effects, "String.")})});
    // Typed as a `\verbatim-itemdecl`: no entities, and a declaration that reads like `g`'s.
    Document current = in_section("s", {marked("constexpr void g(string);", {})});

    REQUIRE(inherit::resolve(current, baseline).empty());
    CHECK(element_of(item_at(current, 0), ElementKind::Effects)->body ==
          element(ElementKind::Effects, "String.").body);
}

TEST_CASE("inherit - an item that names no entity and reads like nothing is unpaired") {
    const Document baseline = in_section("s", {item("void f(int);", {"f"}, {element(ElementKind::Effects, "Int.")})});
    Document       current  = in_section("s", {marked("template<class T> struct widget_traits;", {})});

    const auto findings = inherit::resolve(current, baseline);
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().severity == beman::specgen::Severity::Error);
}

TEST_CASE("inherit - an item pairs by how it reads with a baseline item that names no entity") {
    // The draft's index says nothing of an exposition-only member, so its item
    // has no names where the header's has the member's.
    const Document baseline =
        in_section("s",
                   {item("template<class VT>\n  static constexpr bool is-callable-from = see below;",
                         {},
                         {element(ElementKind::Remarks, "Equal to something.")}),
                    item("void f(int);", {"f"}, {element(ElementKind::Effects, "Int.")})});
    Document current = in_section(
        "s",
        {marked("void f(int);", {"f"}),
         marked("template<class VT>\n  static constexpr bool is-callable-from = see below;", {"is_callable_from"})});

    REQUIRE(inherit::resolve(current, baseline).empty());
    CHECK(element_of(item_at(current, 0), ElementKind::Effects) != nullptr);
    CHECK(element_of(item_at(current, 1), ElementKind::Remarks)->body ==
          element(ElementKind::Remarks, "Equal to something.").body);
}

TEST_CASE("inherit - a named baseline item is not taken by an item of another name, however alike") {
    const Document baseline = in_section("s", {item("void f(int);", {"f"}, {element(ElementKind::Effects, "Int.")})});
    Document       current  = in_section("s", {marked("void g(int);", {"g"})});

    const auto findings = inherit::resolve(current, baseline);
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().severity == beman::specgen::Severity::Error);
}

TEST_CASE("inherit - an item of some name that reads like no unnamed baseline item is unpaired") {
    const Document baseline =
        in_section("s", {item("template<class T> struct widget_traits;", {}, {element(ElementKind::Remarks, "R.")})});
    Document current = in_section("s", {marked("void g(int);", {"g"})});

    const auto findings = inherit::resolve(current, baseline);
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().severity == beman::specgen::Severity::Error);
}

namespace {

// `text` with one exposition-only name in it, in the form `nc` says.
CodeText with_exposid(std::string text, std::string name, std::optional<bool> nc) {
    const std::size_t begin = text.find(name);
    return CodeText{std::move(text), {Span{begin, begin + name.size(), SpanKind::ExposId, std::move(name), nc}}};
}

SpecItem declared(CodeText signature, std::vector<std::string> entities) {
    SpecItem it;
    it.decl.signatures.push_back(std::move(signature));
    it.decl.entities = std::move(entities);
    return it;
}

} // namespace

TEST_CASE("inherit - a paired declaration is typeset in the form the baseline's has") {
    // The draft wrote `\exposidnc` where the default is `\exposid`.
    SpecItem drafted = declared(with_exposid("static constexpr bool is-ok = see below;", "is-ok", true), {});
    drafted.descr.elements.push_back(element(ElementKind::Remarks, "The draft's."));
    const Document baseline = in_section("s", {drafted});

    SECTION("an item that inherits its description") {
        SpecItem asking  = declared(with_exposid("static constexpr bool is-ok = see below;", "is-ok", {}), {"is_ok"});
        asking.as_draft  = true;
        Document current = in_section("s", {asking});
        REQUIRE(inherit::resolve(current, baseline).empty());
        CHECK(item_at(current, 0).decl.signatures.front().spans.front().no_correction == std::optional<bool>{true});
        CHECK(element_of(item_at(current, 0), ElementKind::Remarks) != nullptr);
    }
    SECTION("an item with a description of its own, which it keeps") {
        SpecItem authored = declared(with_exposid("static constexpr bool is-ok = see below;", "is-ok", {}), {"is_ok"});
        authored.descr.elements.push_back(element(ElementKind::Remarks, "The paper's."));
        Document current = in_section("s", {authored});
        REQUIRE(inherit::resolve(current, baseline).empty());
        CHECK(item_at(current, 0).decl.signatures.front().spans.front().no_correction == std::optional<bool>{true});
        CHECK(element_of(item_at(current, 0), ElementKind::Remarks)->body ==
              element(ElementKind::Remarks, "The paper's.").body);
    }
    SECTION("a form the document set stays") {
        Document current =
            in_section("s", {declared(with_exposid("static constexpr bool is-ok = see below;", "is-ok", false), {})});
        REQUIRE(inherit::resolve(current, baseline).empty());
        CHECK(item_at(current, 0).decl.signatures.front().spans.front().no_correction == std::optional<bool>{false});
    }
    SECTION("a span that says something else takes nothing") {
        Document current =
            in_section("s", {declared(with_exposid("static constexpr bool is-fine = see below;", "is-fine", {}), {})});
        REQUIRE(inherit::resolve(current, baseline).empty());
        CHECK_FALSE(item_at(current, 0).decl.signatures.front().spans.front().no_correction.has_value());
    }
}

TEST_CASE("inherit - an extracted synopsis takes the forms of the baseline's synopsis of its class") {
    // The draft writes the first `func` plain and the second without the italic
    // correction; the n-th span naming a member takes the n-th one's form.
    const auto synopsis_of = [](std::optional<bool> first, std::optional<bool> second) {
        Synopsis synopsis;
        synopsis.name         = "wrapper";
        synopsis.code.text    = "class wrapper {\n  F func;\n  F* ptr = &func;\n};";
        const std::size_t one = synopsis.code.text.find("func");
        const std::size_t two = synopsis.code.text.find("func", one + 1);
        synopsis.code.spans   = {{one, one + 4, SpanKind::ExposId, "func", first},
                                 {two, two + 4, SpanKind::ExposId, "func", second}};
        return synopsis;
    };
    const Document baseline{.nodes = {synopsis_of({}, true)}};

    Document current{.nodes = {synopsis_of({}, {})}};
    REQUIRE(inherit::resolve(current, baseline).empty());
    const auto& spans = std::get<Synopsis>(current.nodes.front()).code.spans;
    CHECK_FALSE(spans[0].no_correction.has_value());
    CHECK(spans[1].no_correction == std::optional<bool>{true});

    // A form the document set stays.
    Document set{.nodes = {synopsis_of({}, false)}};
    REQUIRE(inherit::resolve(set, baseline).empty());
    CHECK(std::get<Synopsis>(set.nodes.front()).code.spans[1].no_correction == std::optional<bool>{false});
}

TEST_CASE("inherit - an item that inherits is paired before one that only takes the form") {
    SpecItem first = declared(with_exposid("void f(int) with-x;", "with-x", false), {"f"});
    first.descr.elements.push_back(element(ElementKind::Effects, "Int."));
    const Document baseline = in_section("s", {first});

    // The unmarked overload comes first and reads as much like the baseline's
    // as the marked one does; the marked one still gets the pair.
    SpecItem asking  = declared(with_exposid("void f(int) with-x;", "with-x", {}), {"f"});
    asking.as_draft  = true;
    Document current = in_section("s", {declared(with_exposid("void f(int) with-x;", "with-x", {}), {"f"}), asking});

    REQUIRE(inherit::resolve(current, baseline).empty());
    CHECK_FALSE(item_at(current, 0).decl.signatures.front().spans.front().no_correction.has_value());
    CHECK(element_of(item_at(current, 1), ElementKind::Effects) != nullptr);
}

// Issue #332: the description beside a namespace-scope exposition-only
// synopsis pairs by the synopsis's declaration.
namespace {

SpecItem prose(std::string words) {
    SpecItem it;
    it.descr.leading = {BodyParagraph{text(std::move(words))}};
    return it;
}

Document beside_synopsis(std::string declaration) {
    Synopsis synopsis;
    synopsis.name      = "thing_like";
    synopsis.code.text = "namespace std {\n  " + std::move(declaration) + "\n}";
    SpecItem description;
    description.as_draft           = true;
    description.describes_synopsis = true;
    return in_section("s", {synopsis, description});
}

std::vector<std::string> leading_words(const SpecItem& it) {
    std::vector<std::string> out;
    std::ranges::for_each(it.descr.leading, [&](const BodyBlock& block) {
        out.push_back(std::get<TextInline>(std::get<BodyParagraph>(block).text.front()).text);
    });
    return out;
}

} // namespace

TEST_CASE("inherit - a namespace-scope expos description takes the paragraphs after the draft's declaration") {
    SpecItem declared_only;
    declared_only.decl.signatures.push_back({"template<class T> concept thing-like = true;", {}});
    const Document baseline =
        in_section("s",
                   {prose("The section's general paragraph."),
                    declared_only,
                    prose("First."),
                    FreeParagraph{text("Second.")},
                    item("void other();", {"other"}, {element(ElementKind::Effects, "Other's.")}),
                    prose("After other.")});

    Document current = beside_synopsis("template<class T> concept thing-like = true;");
    REQUIRE(inherit::resolve(current, baseline).empty());
    const SpecItem& resolved = item_at(current, 1);
    CHECK_FALSE(resolved.as_draft);
    CHECK_FALSE(resolved.describes_synopsis);
    CHECK(leading_words(resolved) == std::vector<std::string>{"First.", "Second."});
}

// The paragraphs after the declaration stop at one another item has taken: a
// description with no declaration that asks to inherit pairs with the first
// such paragraph, before the walk reaches the description beside the synopsis.
TEST_CASE("inherit - a namespace-scope expos description does not take a paragraph another item took") {
    SpecItem declared_only;
    declared_only.decl.signatures.push_back({"template<class T> concept thing-like = true;", {}});
    const Document baseline = in_section("s", {declared_only, prose("First."), prose("Second.")});

    SpecItem asks;
    asks.as_draft     = true;
    Document current  = beside_synopsis("template<class T> concept thing-like = true;");
    auto&    children = std::get<Section>(current.nodes.front()).children;
    children.insert(children.begin(), asks);
    CHECK_FALSE(inherit::resolve(current, baseline).empty());
    CHECK(leading_words(item_at(current, 0)) == std::vector<std::string>{"First."});
    CHECK(item_at(current, 2).as_draft);
}

TEST_CASE("inherit - a namespace-scope expos description takes the draft's item's own description") {
    SpecItem drafted = item(
        "template<class T> constexpr bool is-thing = see below;", {}, {element(ElementKind::Remarks, "Drafted.")});
    const Document baseline = in_section("s", {prose("General."), drafted});

    Document current = beside_synopsis("template<class T> constexpr bool is-thing = see below;");
    REQUIRE(inherit::resolve(current, baseline).empty());
    CHECK(element_of(item_at(current, 1), ElementKind::Remarks) != nullptr);
    CHECK(item_at(current, 1).descr.leading.empty());
}

// A span on the `namespace std {` line is outside the declarations the
// synopsis is compared by, and is left out with the line. The declaration's
// own spans keep each exposition-only name one token, as the draft's
// listing reads it, so the two read alike.
TEST_CASE("inherit - a span on the synopsis's namespace line is no part of how its declaration reads") {
    const Document baseline =
        in_section("s",
                   {prose("General."),
                    item("concept @\\exposid{a-b}@ = @\\exposid{c-d}@ && @\\exposid{e-f}@;", {}, {}),
                    prose("Named.")});

    Document current = beside_synopsis("concept a-b = c-d && e-f;");
    auto&    code    = std::get<Synopsis>(std::get<Section>(current.nodes[0]).children[0]).code;
    REQUIRE(code.text == "namespace std {\n  concept a-b = c-d && e-f;\n}");
    const auto exposid = [](unsigned begin, unsigned end, std::string name) {
        return Span{begin, end, SpanKind::ExposId, std::move(name), std::nullopt};
    };
    code.spans = {exposid(10, 13, "std"), exposid(26, 29, "a-b"), exposid(32, 35, "c-d"), exposid(39, 42, "e-f")};

    REQUIRE(inherit::resolve(current, baseline).empty());
    CHECK(leading_words(item_at(current, 1)) == std::vector<std::string>{"Named."});
}

TEST_CASE("inherit - a namespace-scope expos description with no declaration reading alike is an error") {
    const Document baseline = in_section("s", {prose("General."), item("void other(int, long);", {"other"}, {})});
    Document       current  = beside_synopsis("template<class T> concept thing-like = true;");
    const auto     findings = inherit::resolve(current, baseline);
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().severity == beman::specgen::Severity::Error);
    CHECK(findings.front().where == "thing_like");
}

TEST_CASE("inherit - fewer descriptions with no declaration than the baseline's section has is a warning") {
    const auto bare = [](bool as_draft) {
        SpecItem it;
        it.bare_itemdescr = true;
        it.as_draft       = as_draft;
        return it;
    };
    const Document baseline = in_section("s", {bare(false), bare(false), bare(false)});

    Document   current  = in_section("s", {bare(true)});
    const auto findings = inherit::resolve(current, baseline);
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().severity == beman::specgen::Severity::Warning);
    CHECK(findings.front().where == "section s");
    CHECK(findings.front().message ==
          "the baseline has 3 descriptions with no declaration and the header 1; the last 2 are not inherited");

    // Nothing of the section is asked for, or the baseline lacks it.
    Document worded = in_section("s", {bare(false)});
    CHECK(inherit::resolve(worded, baseline).empty());
    Document elsewhere = in_section("t", {prose("Words.")});
    CHECK(inherit::resolve(elsewhere, baseline).empty());
}

TEST_CASE("inherit - descriptions with no declaration pair by their order within the section") {
    const auto bare = [](std::string words, bool as_draft) {
        SpecItem it;
        it.bare_itemdescr = true;
        it.as_draft       = as_draft;
        if (!words.empty())
            it.descr.elements = {element(ElementKind::Effects, std::move(words))};
        return it;
    };
    // The draft's index says of one what a header cannot: it pairs all the same.
    SpecItem indexed          = bare("First.", false);
    indexed.decl.entities     = {"f"};
    const Document baseline   = in_section("s", {indexed, bare("Second.", false)});
    const auto     effects_of = [](const Document& doc, std::size_t index) {
        return element_of(item_at(doc, index), ElementKind::Effects)->body;
    };
    const auto body = [](std::string words) { return element(ElementKind::Effects, std::move(words)).body; };

    Document both = in_section("s", {bare("", true), bare("", true)});
    REQUIRE(inherit::resolve(both, baseline).empty());
    CHECK(effects_of(both, 0) == body("First."));
    CHECK(effects_of(both, 1) == body("Second."));

    // One the document words itself has its place all the same.
    Document mine = in_section("s", {bare("Mine.", false), bare("", true)});
    REQUIRE(inherit::resolve(mine, baseline).empty());
    CHECK(effects_of(mine, 0) == body("Mine."));
    CHECK(effects_of(mine, 1) == body("Second."));

    // More than the draft's section has: those that pair, and a finding for the rest.
    Document   more     = in_section("s", {bare("", true), bare("", true), bare("", true)});
    const auto findings = inherit::resolve(more, baseline);
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().where == "a description with no declaration");
    CHECK(findings.front().message == "\\asdraft: no item of the baseline's section s declares this");
    CHECK(effects_of(more, 1) == body("Second."));
    CHECK(item_at(more, 2).as_draft);

    // Fewer: the first takes the first, and the one left is warned of.
    Document   fewer = in_section("s", {bare("", true)});
    const auto left  = inherit::resolve(fewer, baseline);
    REQUIRE(left.size() == 1);
    CHECK(left.front().severity == beman::specgen::Severity::Warning);
    CHECK(left.front().message ==
          "the baseline has 2 descriptions with no declaration and the header 1; the last one is not inherited");
    CHECK(effects_of(fewer, 0) == body("First."));
}
