// tests/beman/specgen/ir_json.test.cpp                             -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/ir_json.hpp>
#include <beman/specgen/ir_json.hpp> // Re-inclusion verification

#include <beman/specgen/ir.hpp>

#include <beman/specgen/body_test.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <expected>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

using namespace beman::specgen::ir;

TEST_CASE("ir_json - JSON emission of a value_or-shaped item") {
    // value_or-shaped item: one signature with an exposid span, Mandates prose,
    // Effects: Equivalent to.
    SpecItem item;
    CodeText sig;
    sig.text = "template<class U = remove_cv_t<T>> constexpr remove_cv_t<T> "
               "value_or(U&& u) const &;";
    item.decl.signatures.push_back(sig);
    item.decl.index.push_back({IndexKind::Member, "value_or", "optional"});

    DescriptionElement mand;
    mand.kind = ElementKind::Mandates;
    Paragraph p;
    p.push_back(CodeInline{{"is_copy_constructible_v<T>", {}}});
    p.push_back(TextInline{" is "});
    p.push_back(CodeInline{{"true", {}}});
    p.push_back(TextInline{"."});
    mand.body.push_back(beman::specgen::ir::BodyParagraph{std::move(p)});
    item.descr.elements.push_back(std::move(mand));

    DescriptionElement eff;
    eff.kind = ElementKind::Effects;
    CodeText body;
    body.text = "return has_value() ? **this : static_cast<T>(std::forward<U>(u));";
    // pretend has_value were exposition-only, to exercise span emission
    body.spans.push_back({7, 16, SpanKind::ExposId, "has-value"});
    eff.body.push_back(EquivalentTo{std::move(body)});
    item.descr.elements.push_back(std::move(eff));

    const std::string json = emit_json(item);

    CHECK(json.find("\"type\":\"item-v4\"") != std::string::npos);
    CHECK(json.find("\"kind\":\"mandates\"") != std::string::npos);
    CHECK(json.find("\"equivalent\"") != std::string::npos);
    CHECK(json.find("\"exposid\"") != std::string::npos);
    CHECK(json.find("\"payload\":\"has-value\"") != std::string::npos);
    CHECK(json.find("\"member\"") != std::string::npos);
    CHECK(json.find("value_or") != std::string::npos);
}

TEST_CASE("ir_json - two-dimensional tables round-trip through JSON") {
    SpecItem item;
    item.decl.signatures.push_back({"optional& operator=(const optional& rhs);", {}});

    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(Table2D{
        .stable_name = "optional.assign.copy",
        .caption     = {CodeInline{{"optional::operator=(const optional&)", {}}}, TextInline{" effects"}},
        .column1     = {CodeInline{{"*this", {}}}, TextInline{" contains a value"}},
        .column2     = {CodeInline{{"*this", {}}}, TextInline{" does not contain a value"}},
        .rows        = {{.header = {CodeInline{{"rhs", {}}}, TextInline{" contains a value"}},
                         .cell1  = {TextInline{"assigns the contained value"}},
                         .cell2  = {TextInline{"direct-non-list-initializes the contained value"}}}},
    });
    item.descr.elements.push_back(std::move(effects));

    const std::string json = emit_json(item);
    CHECK(json.find("\"table\"") != std::string::npos);
    CHECK(json.find("\"stable\":\"optional.assign.copy\"") != std::string::npos);
    const auto parsed = parse_item(json);
    REQUIRE(parsed.has_value());
    const auto& table = body_test::first<beman::specgen::ir::Table2D>(parsed->descr.elements.front());
    REQUIRE((table != nullptr));
    CHECK(table->stable_name == "optional.assign.copy");
    REQUIRE(table->rows.size() == 1);
    CHECK(std::get<TextInline>(table->rows.front().cell2.front()).text.starts_with("direct-non-list"));
    CHECK(emit_json(*parsed) == json);
}

TEST_CASE("ir_json - flat two-column tables round-trip through JSON") {
    SpecItem item;
    item.decl.signatures.push_back({"enum class whatwg_error { invalid_byte, truncated_sequence };", {}});

    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body.push_back(Table1D{
        .stable_name = "demo.errors.tab",
        .caption     = {CodeInline{{"whatwg_error", {}}}, TextInline{" meanings"}},
        .column1     = {TextInline{"Constant"}},
        .column2     = {TextInline{"Meaning"}},
        .rows        = {{.cell1 = {CodeInline{{"invalid_byte", {}}}},
                         .cell2 = {TextInline{"the input holds an invalid byte"}}}},
    });
    item.descr.elements.push_back(std::move(remarks));

    const std::string json = emit_json(item);
    CHECK(json.find("\"flat-table\"") != std::string::npos);
    CHECK(json.find("\"stable\":\"demo.errors.tab\"") != std::string::npos);
    const auto parsed = parse_item(json);
    REQUIRE(parsed.has_value());
    const auto& table = body_test::first<beman::specgen::ir::Table1D>(parsed->descr.elements.front());
    REQUIRE((table != nullptr));
    CHECK(table->stable_name == "demo.errors.tab");
    REQUIRE(table->rows.size() == 1);
    CHECK(std::get<CodeInline>(table->rows.front().cell1.front()).code.text == "invalid_byte");
    CHECK(emit_json(*parsed) == json);
}

TEST_CASE("ir_json - document structure emission") {
    Document doc;
    Section  sec;
    sec.stable_name = "optional.ctor";
    sec.title       = "Constructors";
    sec.children.push_back(Synopsis{.name = {}, .code = {"constexpr optional() noexcept;", {}}, .roster = {}});
    doc.nodes.push_back(std::move(sec));

    const std::string json = emit_json(doc);
    CHECK(json.find("\"stable\":\"optional.ctor\"") != std::string::npos);
    CHECK(json.find("\"type\":\"synopsis\"") != std::string::npos);
}

// --- deserialization -------------------------------------------------------

namespace {

// A failed parse rendered for Catch2's INFO. With the error carried inside
// the result (decision expected-error-taxonomy) rather than written through an
// out-param, there is no `ParseError error;` to declare ahead of the call and
// no way to read a stale one after a success.
template <class T>
std::string parse_failure(const std::expected<T, ParseError>& result) {
    return result ? std::string{"parsed"}
                  : "parse error at " + std::to_string(result.error().offset) + ": " + result.error().message;
}

// The round-trip invariant: re-emitting a parsed document reproduces the
// bytes it was parsed from.
void check_round_trip(const Document& doc) {
    const std::string once   = emit_json(doc);
    const auto        parsed = parse_document(once);
    INFO(parse_failure(parsed));
    INFO("json: " << once);
    REQUIRE(parsed.has_value());
    CHECK(emit_json(*parsed) == once);
}

// A document exercising every node kind, span kind, and index kind.
Document kitchen_sink() {
    Document doc;

    Synopsis syn;
    syn.code.text = "template <class T>\nclass optional;";
    syn.code.spans.push_back({19, 20, SpanKind::ExposId, "val"});
    syn.code.spans.push_back({25, 33, SpanKind::LibraryIndex, ""});
    doc.nodes.push_back(syn);

    Section sec;
    sec.stable_name = "optional.ctor";
    sec.title       = "Constructors";

    SpecItem item;
    item.decl.signatures.push_back({"constexpr optional() noexcept;", {}});
    item.decl.signatures.push_back({"constexpr optional(nullopt_t) noexcept;", {{10, 17, SpanKind::SeeBelow, ""}}});
    item.decl.signatures.push_back(
        {"using iterator = implementation-defined;", {{17, 39, SpanKind::ImplDefined, ""}}});
    item.decl.index.push_back({IndexKind::Global, "swap", ""});
    item.decl.index.push_back({IndexKind::Constructor, "optional", ""});
    item.decl.index.push_back({IndexKind::Destructor, "optional", ""});
    item.decl.index.push_back({IndexKind::Member, "value", "optional"});
    item.decl.index.push_back({IndexKind::MemberX, "value_type", "optional"});
    item.decl.index.push_back({IndexKind::MemberExpos, "val", "optional"});
    item.decl.index.push_back({IndexKind::Zombie, "auto_ptr", ""});
    item.decl.index.push_back({IndexKind::Misc, "optional", "class template"});

    DescriptionElement mandates;
    mandates.kind = ElementKind::Mandates;
    mandates.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{CodeInline{{"is_copy_constructible_v<T>", {{0, 2, SpanKind::Placeholder, "X"}}}},
                                      TextInline{" is "},
                                      CodeInline{{"true", {}}},
                                      RefInline{"optional.general"}}});
    mandates.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{CodeInline{{"U", {}}}, TextInline{" models "}, ConceptRef{"copyable"}}});
    mandates.body.push_back(
        beman::specgen::ir::BodyParagraph{beman::specgen::ir::Paragraph{TextInline{"A second paragraph."}}});
    item.descr.elements.push_back(std::move(mandates));

    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(EquivalentTo{{"return has_value() ? *this : nullopt;", {{7, 16, SpanKind::Ref, "x.y"}}}});
    item.descr.elements.push_back(std::move(effects));

    sec.children.push_back(std::move(item));
    sec.children.push_back(FreeParagraph{{TextInline{"Free prose."}}});

    Section nested;
    nested.stable_name = "optional.ctor.nested";
    nested.title       = "Nested";
    sec.children.push_back(std::move(nested));

    doc.nodes.push_back(std::move(sec));
    return doc;
}

} // namespace

TEST_CASE("ir_json - round-trip: empty document") { check_round_trip(Document{}); }

TEST_CASE("ir_json - round-trip: every node, span, and index kind") { check_round_trip(kitchen_sink()); }

// How each character is escaped is json_writer's, and
// json/writer.test.cpp pins it; what the IR owes is that a string
// needing escapes comes back out of the parser unchanged.
TEST_CASE("ir_json - placeholder and old-concept inlines round-trip, in prose and inside a changed run") {
    Document doc;
    doc.nodes.push_back(
        FreeParagraph{{TextInline{"For each "},
                       PlaceholderInline{"cv"},
                       TextInline{" meeting "},
                       OldConceptRef{"Destructible"},
                       ChangedInline{Change::Added, {PlaceholderInline{"noex"}, OldConceptRef{"X"}}}}});

    const std::string json = emit_json(doc);
    CHECK(json.find("{\"t\":\"placeholder\",\"text\":\"cv\"}") != std::string::npos);
    CHECK(json.find("{\"t\":\"oldconcept\",\"name\":\"Destructible\"}") != std::string::npos);
    // Inside a run they spell the same as outside one.
    CHECK(json.find("\"inlines\":[{\"t\":\"placeholder\",\"text\":\"noex\"},{\"t\":\"oldconcept\"") !=
          std::string::npos);

    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
    CHECK(emit_json(*back) == json);
}

TEST_CASE("ir_json - round-trip: strings needing escapes") {
    Document doc;
    Synopsis syn;
    // Quote, backslash, newline, tab, carriage return, and a control character
    // the emitter writes as \u00XX.
    syn.code.text = "a \"q\" \\ b\n\tc\r\x01 d";
    doc.nodes.push_back(syn);
    doc.nodes.push_back(FreeParagraph{{TextInline{"unicode: \xE2\x88\x80 \xC2\xA9"}}});
    check_round_trip(doc);
}

TEST_CASE("ir_json - round-trip: an element's itemize, with and without lead-in prose") {
    DescriptionElement mandates;
    mandates.kind = ElementKind::Mandates;
    mandates.body.push_back(
        Itemize{{{CodeInline{{"A", {}}}, TextInline{" is "}, CodeInline{{"true", {}}}, TextInline{","}},
                 {CodeInline{{"B", {}}}, TextInline{" is "}, CodeInline{{"true", {}}}, TextInline{"."}}}});
    DescriptionElement constraints;
    constraints.kind = ElementKind::Constraints;
    constraints.body.push_back(beman::specgen::ir::BodyParagraph{
        beman::specgen::ir::Paragraph{TextInline{"All of the following are true:"}}});
    constraints.body.push_back(Itemize{{{TextInline{"one."}}}});

    SpecItem item;
    item.descr.elements = {std::move(mandates), std::move(constraints)};
    Document doc;
    doc.nodes.push_back(std::move(item));
    check_round_trip(doc);

    const auto parsed = parse_document(emit_json(doc));
    REQUIRE(parsed.has_value());
    const auto& elements = std::get<SpecItem>(parsed->nodes[0]).descr.elements;
    REQUIRE((body_test::first<beman::specgen::ir::Itemize>(elements[0]) != nullptr));
    CHECK(body_test::first<beman::specgen::ir::Itemize>(elements[0])->items.size() == 2);
    REQUIRE((body_test::first<beman::specgen::ir::Itemize>(elements[1]) != nullptr));
    CHECK(body_test::paragraph_count(elements[1]) == 1);
}

TEST_CASE("ir_json - round-trip preserves every disposition") {
    Document doc;
    Synopsis syn;
    syn.code.text = "class widget;";
    for (int i = 0; i <= static_cast<int>(Disposition::Undocumented); ++i)
        syn.roster.push_back({"member" + std::to_string(i), static_cast<Disposition>(i), "widget.obs"});
    doc.nodes.push_back(std::move(syn));
    check_round_trip(doc);

    const auto parsed = parse_document(emit_json(doc));
    REQUIRE(parsed.has_value());
    const auto& roster = std::get<Synopsis>(parsed->nodes.at(0)).roster;
    REQUIRE(roster.size() == static_cast<std::size_t>(Disposition::Undocumented) + 1);
    CHECK(roster.at(0).disposition == Disposition::Described);
    CHECK(roster.back().disposition == Disposition::Undocumented);
    CHECK(roster.back().section == "widget.obs");
}

// A roster key absent from the JSON is the hand-written-golden case: an entry
// spelling only `name` must default to Described, so omitting the key reports
// nothing rather than manufacturing a coverage error.
TEST_CASE("ir_json - a roster entry with no disposition key defaults to described") {
    const auto parsed = parse_document(R"({"nodes":[{"type":"synopsis","code":{"text":"","spans":[]},)"
                                       R"("roster":[{"name":"f"}]}]})");
    REQUIRE(parsed.has_value());
    const auto& roster = std::get<Synopsis>(parsed->nodes.at(0)).roster;
    REQUIRE(roster.size() == 1);
    CHECK(roster.at(0).name == "f");
    CHECK(roster.at(0).disposition == Disposition::Described);
    CHECK(roster.at(0).section.empty());
    CHECK(roster.at(0).kind == MemberKind::Function);
}

TEST_CASE("ir_json - round-trip preserves a roster entry's member kind") {
    // `kind` is a second axis on a roster entry, independent of
    // `disposition`: private data and a private function differ only here,
    // and design §6 treats them differently.
    Document doc;
    Synopsis syn;
    syn.code.text = "class widget;";
    syn.roster.push_back({"value_", Disposition::Private, "", MemberKind::Data});
    syn.roster.push_back({"helper", Disposition::Private, "", MemberKind::Function});
    doc.nodes.push_back(std::move(syn));
    check_round_trip(doc);

    const auto parsed = parse_document(emit_json(doc));
    REQUIRE(parsed.has_value());
    const auto& roster = std::get<Synopsis>(parsed->nodes.at(0)).roster;
    REQUIRE(roster.size() == 2);
    CHECK(roster.at(0).kind == MemberKind::Data);
    CHECK(roster.at(1).kind == MemberKind::Function);
}

TEST_CASE("ir_json - round-trip preserves the document-level validator channels") {
    // Neither list hangs off a node: a surviving namespace
    // qualifier and a body the tool never rendered are facts about the
    // header, so `Document` carries them beside the forest. Both are ignored
    // by every renderer and read only by validate.cpp, which is exactly why
    // no golden's *rendered* output can tell whether they survived emission.
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "widget", .code = {"class widget;", {}}, .roster = {}});
    doc.foreign_namespaces   = {{"detail", "demo::detail"}};
    doc.foreign_declarations = {{"probe_witness", "typeclass_base.hpp"}};
    doc.unextracted_uses     = {{"widget::widget", "hard_reset"}, {"widget::reset", "clone"}};
    check_round_trip(doc);

    const auto parsed = parse_document(emit_json(doc));
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->foreign_namespaces.size() == 1);
    CHECK(parsed->foreign_namespaces.at(0).qualified == "demo::detail");
    REQUIRE(parsed->foreign_declarations.size() == 1);
    CHECK(parsed->foreign_declarations.at(0).name == "probe_witness");
    CHECK(parsed->foreign_declarations.at(0).header == "typeclass_base.hpp");
    REQUIRE(parsed->unextracted_uses.size() == 2);
    CHECK(parsed->unextracted_uses.at(0).function == "widget::widget");
    CHECK(parsed->unextracted_uses.at(0).member == "hard_reset");
    CHECK(parsed->unextracted_uses.at(1).member == "clone");
}

TEST_CASE("ir_json - round-trip preserves itemdecl entity identities") {
    Document doc;
    SpecItem item;
    item.decl.signatures = {{"template<class T> inline constexpr int alpha_policy = 0;", {}}};
    item.decl.entities   = {"alpha_policy"};
    doc.nodes.push_back(std::move(item));
    check_round_trip(doc);

    const auto parsed = parse_document(emit_json(doc));
    REQUIRE(parsed.has_value());
    const auto& entities = std::get<SpecItem>(parsed->nodes.at(0)).decl.entities;
    REQUIRE(entities.size() == 1);
    CHECK(entities.front() == "alpha_policy");
}

TEST_CASE("ir_json - round-trip preserves paper-only entity identities") {
    Document doc;
    doc.paper_entities = std::vector<std::string>{"tag", "tag_t"};

    auto parsed = parse_document(emit_json(doc));
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->paper_entities.has_value());
    CHECK(*parsed->paper_entities == std::vector<std::string>{"tag", "tag_t"});
}

TEST_CASE("ir_json - round-trip preserves every element kind") {
    Document doc;
    SpecItem item;
    for (int i = 0; i <= static_cast<int>(ElementKind::Default); ++i)
        item.descr.elements.push_back(body_test::element(static_cast<ElementKind>(i), {{TextInline{"prose"}}}, {}));
    doc.nodes.push_back(std::move(item));
    check_round_trip(doc);

    const auto parsed = parse_document(emit_json(doc));
    INFO(parse_failure(parsed));
    REQUIRE(parsed.has_value());
    const auto& elements = std::get<SpecItem>(parsed->nodes[0]).descr.elements;
    REQUIRE(elements.size() == 21);
    for (int i = 0; i <= static_cast<int>(ElementKind::Default); ++i)
        CHECK(elements[static_cast<std::size_t>(i)].kind == static_cast<ElementKind>(i));
}

TEST_CASE("ir_json - parse tolerates whitespace, key order, and unknown keys") {
    // Deliberately not the emitter's own layout: a hand-edited golden.
    const std::string json   = R"({
        "nodes": [
            {
                "title": "Constructors",
                "type": "section",
                "note": "unknown keys are ignored",
                "stable": "optional.ctor",
                "children": [ { "type": "synopsis", "code": { "spans": [], "text": "int f();" } } ]
            }
        ]
    })";
    const auto        parsed = parse_document(json);
    INFO(parse_failure(parsed));
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->nodes.size() == 1);
    const auto& sec = std::get<Section>(parsed->nodes[0]);
    CHECK(sec.stable_name == "optional.ctor");
    CHECK(sec.title == "Constructors");
    REQUIRE(sec.children.size() == 1);
    CHECK(std::get<Synopsis>(sec.children[0]).code.text == "int f();");
}

TEST_CASE("ir_json - parse rejects malformed input") {
    auto rejects = [](std::string_view json) {
        const auto parsed = parse_document(json);
        INFO("input: " << json);
        REQUIRE_FALSE(parsed.has_value());
        CHECK(!parsed.error().message.empty());
    };

    rejects("");
    rejects("{");
    rejects(R"({"nodes":)");
    rejects(R"({"nodes":[{"type":"bogus"}]})");
    rejects(R"({"nodes":[{"type":"synopsis","code":{"text":"x","spans":[{"kind":"nope"}]}}]})");
    rejects(R"({"nodes":[{"type":"item","descr":{"elements":[{"kind":"nope"}]}}]})");
    rejects(R"({"nodes":[{"type":"para","content":[{"t":"nope"}]}]})");
    rejects(R"({"nodes":[]} trailing)");
    rejects(R"({"nodes":[{"type":"synopsis","code":{"text":"unterminated)");
}

TEST_CASE("ir_json - parse reports a useful error offset") {
    const std::string json   = R"({"nodes":[{"type":"synopsis","code":{"text":"x","spans":[{"kind":"nope"}]}}]})";
    const auto        parsed = parse_document(json);
    REQUIRE_FALSE(parsed.has_value());
    CHECK(parsed.error().message.find("nope") != std::string::npos);
    CHECK(parsed.error().offset > 0);
    CHECK(parsed.error().offset <= json.size());
}

TEST_CASE("ir_json - item and code parse entry points") {
    SpecItem item;
    item.decl.signatures.push_back({"int f();", {}});
    item.descr.elements.push_back(body_test::element(ElementKind::Returns, {{TextInline{"Nothing."}}}, {}));
    const auto parsed = parse_item(emit_json(item));
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->decl.signatures.size() == 1);
    CHECK(parsed->decl.signatures[0].text == "int f();");
    REQUIRE(parsed->descr.elements.size() == 1);
    CHECK(parsed->descr.elements[0].kind == ElementKind::Returns);

    // A non-item node through the item entry point is an error.
    CHECK(!parse_item(R"({"type":"synopsis","code":{"text":"x","spans":[]}})").has_value());

    const auto code = parse_code(emit_json(CodeText{"x", {{0, 1, SpanKind::ExposId, "val"}}}));
    REQUIRE(code.has_value());
    CHECK(code->text == "x");
    REQUIRE(code->spans.size() == 1);
    CHECK(code->spans[0].kind == SpanKind::ExposId);
    CHECK(code->spans[0].payload == "val");
}

// --- change marks (docs/plans/wording-diff.md) -----------------------------

namespace {

// One of everything a mark can sit on, unmarked: the shape every pre-diff
// golden has, which the marks must leave byte-identical.
Document unmarked_document() {
    Document doc;
    doc.nodes.push_back(Synopsis{.name = "gadget", .code = {"class gadget;", {}}, .roster = {}});
    SpecItem item;
    item.decl.signatures.push_back({"void f();", {}});
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body.push_back(BodyParagraph{{TextInline{"Does "}, CodeInline{{"f", {}}}, TextInline{"."}}});
    item.descr.elements.push_back(std::move(effects));
    doc.nodes.push_back(Section{"gadget.f", "F", {item, FreeParagraph{{TextInline{"Free."}}}}});
    return doc;
}

} // namespace

TEST_CASE("ir_json - an unmarked document emits no change keys at all") {
    const std::string json = emit_json(unmarked_document());
    CHECK(json.find("\"change\"") == std::string::npos);
    CHECK(json.find("\"changes\"") == std::string::npos);
    CHECK(json.find("\"changed\"") == std::string::npos);
}

TEST_CASE("ir_json - change marks round-trip on every node, element, code text and prose run") {
    Document doc                            = unmarked_document();
    std::get<Synopsis>(doc.nodes[0]).change = Change::Removed;
    auto& section                           = std::get<Section>(doc.nodes[1]);
    section.change                          = Change::Added;
    auto& item                              = std::get<SpecItem>(section.children[0]);
    item.change                             = Change::Added;
    item.decl.signatures[0].changes.push_back({0, 4, Change::Removed});
    auto& effects  = item.descr.elements[0];
    effects.change = Change::Removed;
    std::get<BodyParagraph>(effects.body[0])
        .text.push_back(ChangedInline{Change::Added,
                                      {TextInline{" See "},
                                       RefInline{"gadget.g"},
                                       TextInline{" and "},
                                       CodeInline{{"g", {}}},
                                       ConceptRef{"C"}}});
    std::get<FreeParagraph>(section.children[1]).change = Change::Removed;

    const std::string json = emit_json(doc);
    CHECK(json.find("\"change\":\"added\"") != std::string::npos);
    CHECK(json.find("\"change\":\"removed\"") != std::string::npos);
    CHECK(json.find("\"changes\":[{\"begin\":0,\"end\":4,\"change\":\"removed\"}]") != std::string::npos);
    CHECK(json.find("{\"t\":\"changed\",\"change\":\"added\",\"inlines\":[{\"t\":\"text\",\"text\":\" See \"},"
                    "{\"t\":\"ref\",\"stable\":\"gadget.g\"}") != std::string::npos);

    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(std::get<Synopsis>(back->nodes[0]).change == Change::Removed);
    const auto& section_back = std::get<Section>(back->nodes[1]);
    CHECK(section_back.change == Change::Added);
    const auto& item_back = std::get<SpecItem>(section_back.children[0]);
    CHECK(item_back.change == Change::Added);
    CHECK(item_back.decl.signatures[0].changes == std::vector<ChangeRun>{{0, 4, Change::Removed}});
    CHECK(item_back.descr.elements[0].change == Change::Removed);
    const auto* run =
        std::get_if<ChangedInline>(&std::get<BodyParagraph>(item_back.descr.elements[0].body[0]).text.back());
    REQUIRE(run != nullptr);
    CHECK(run->change == Change::Added);
    REQUIRE(run->inlines.size() == 5);
    CHECK(std::get<RefInline>(run->inlines[1]).stable_name == "gadget.g");
    CHECK(std::get<ConceptRef>(run->inlines[4]).name == "C");
    CHECK(std::get<FreeParagraph>(section_back.children[1]).change == Change::Removed);
    CHECK(emit_json(*back) == json);
}

TEST_CASE("ir_json - an absent change key parses as unmarked, and an unknown mark is an error") {
    const auto plain = parse_item(R"({"type":"item","decl":{"signatures":[{"text":"void f();","spans":[]}],)"
                                  R"("index":[],"entities":[]},"descr":{"elements":[]}})");
    REQUIRE(plain.has_value());
    CHECK(plain->change == Change::Same);
    CHECK(plain->decl.signatures[0].changes.empty());

    const auto bogus = parse_item(R"({"type":"item","decl":{"signatures":[],"index":[],"entities":[]},)"
                                  R"("descr":{"elements":[]},"change":"modified"})");
    REQUIRE(!bogus.has_value());
    CHECK(bogus.error().message.find("unknown change 'modified'") != std::string::npos);
}

TEST_CASE("ir_json - legacy description slots migrate in rendering order") {
    const auto parsed = parse_item(R"({"type":"item","descr":{"elements":[{
        "kind":"effects","equivalent":{"text":"work();","spans":[]},
        "itemize":[[{"t":"text","text":"a condition"}]],
        "paragraphs":[[{"t":"text","text":"A lead-in."}]]}]}})");
    REQUIRE(parsed.has_value());
    const auto& body = parsed->descr.elements.front().body;
    REQUIRE(body.size() == 3);
    CHECK(std::holds_alternative<BodyParagraph>(body[0]));
    CHECK(std::holds_alternative<Itemize>(body[1]));
    CHECK(std::holds_alternative<EquivalentTo>(body[2]));
    const auto emitted = emit_json(*parsed);
    CHECK(emitted.find("item-v4") != std::string::npos);
    CHECK(emitted.find("paragraphs") == std::string::npos);
    CHECK(parse_item(emitted).has_value());
}

TEST_CASE("ir_json - mixed legacy and ordered bodies are rejected") {
    const auto parsed = parse_item(R"({"type":"item-v2","descr":{"elements":[{
        "kind":"effects","body":[],"paragraphs":[]}]}})");
    REQUIRE_FALSE(parsed.has_value());
    CHECK(parsed.error().message.find("mixes ordered body and legacy") != std::string::npos);
}

TEST_CASE("ir_json - a late block tag selects the correct overlapping table shape") {
    const auto parsed = parse_item(R"({"type":"item-v2","descr":{"elements":[{
        "kind":"remarks","body":[{"stable":"t","rows":[{"cell1":[{"t":"text","text":"left"}],
        "cell2":[{"t":"text","text":"right"}]}],"block":"flat-table"}]}]}})");
    REQUIRE(parsed.has_value());
    const auto& table = std::get<Table1D>(parsed->descr.elements.front().body.front());
    REQUIRE(table.rows.size() == 1);
    CHECK(std::get<TextInline>(table.rows.front().cell1.front()).text == "left");
    CHECK(std::get<TextInline>(table.rows.front().cell2.front()).text == "right");
}

TEST_CASE("ir_json - leading descriptions round-trip and accept earlier item tags") {
    const auto item = parse_item(R"({"type":"item-v3","descr":{"elements":[],"leading":[
      {"block":"paragraph","text":[{"t":"text","text":"Leading wording."}]}]}})");
    REQUIRE(item.has_value());
    REQUIRE(item->descr.leading.size() == 1);
    CHECK(emit_json(*item).find("item-v4") != std::string::npos);
    const auto copy = parse_item(emit_json(*item));
    REQUIRE(copy.has_value());
    CHECK(emit_json(*copy) == emit_json(*item));
    CHECK(parse_item(R"({"type":"item-v2","descr":{"elements":[]}})").has_value());
    CHECK(parse_item(R"({"type":"item","descr":{"elements":[]}})").has_value());
}

TEST_CASE("ir_json - explicit coverage and change marks survive the item-v4 boundary") {
    SpecItem           item;
    DescriptionElement element;
    item.change      = Change::Added;
    element.kind     = ElementKind::Constraints;
    element.coverage = {{CodeInline{{"detail::trait<T>", {}}}, TextInline{" is "}, CodeInline{{"false", {}}}}};
    element.change   = Change::Removed;
    item.descr.elements.push_back(element);
    const auto json = emit_json(item);
    CHECK(json.find("item-v4") != std::string::npos);
    const auto saved = parse_item(json);
    REQUIRE(saved.has_value());
    CHECK(saved->change == Change::Added);
    REQUIRE(saved->descr.elements.size() == 1);
    CHECK(saved->descr.elements.front().coverage.size() == 1);
    CHECK(saved->descr.elements.front().change == Change::Removed);
    CHECK(emit_json(*saved) == json);
    CHECK(parse_item(R"({"type":"item-v3","descr":{"elements":[]}})").has_value());
}

TEST_CASE("ir_json - block marks round-trip and are omitted at their default") {
    SpecItem           item;
    DescriptionElement effects;
    effects.kind = ElementKind::Effects;
    effects.body = {
        BodyParagraph{{TextInline{"Kept."}}},
        BodyParagraph{{TextInline{"New."}}, false, Change::Added},
        Itemize{{{TextInline{"gone"}}}, Change::Removed},
        Note{{BodyParagraph{{TextInline{"n"}}, false, Change::Added}}, Change::Same},
    };
    item.descr.elements.push_back(std::move(effects));
    item.descr.leading.push_back(EquivalentTo{{"x;", {}}, Change::Removed});

    const std::string json = emit_json(item);
    CHECK(json.find(R"({"block":"paragraph","text":[{"t":"text","text":"Kept."}],"continuation":false})") !=
          std::string::npos);
    CHECK(json.find(R"("text":"New."}],"continuation":false,"change":"added"})") != std::string::npos);
    CHECK(json.find(R"("change":"removed"})") != std::string::npos);

    const auto back = parse_item(json);
    REQUIRE(back.has_value());
    const auto& body = back->descr.elements[0].body;
    REQUIRE(body.size() == 4);
    CHECK(block_change(body[0]) == Change::Same);
    CHECK(block_change(body[1]) == Change::Added);
    CHECK(block_change(body[2]) == Change::Removed);
    CHECK(block_change(std::get<Note>(body[3]).body[0]) == Change::Added);
    CHECK(block_change(back->descr.leading[0]) == Change::Removed);
    CHECK(emit_json(*back) == json);
}

TEST_CASE("ir_json - a block that opens a paragraph round-trips and is silent at its default") {
    SpecItem           item;
    DescriptionElement remarks;
    remarks.kind = ElementKind::Remarks;
    remarks.body = {
        BodyParagraph{{TextInline{"Prose."}}},
        Note{{BodyParagraph{{TextInline{"in the paragraph before it"}}}}},
        Note{{BodyParagraph{{TextInline{"numbered"}}}}, Change::Same, true},
        Example{{AuthoredCode{{"f();", {}}}}, Change::Same, true},
        AuthoredCode{{"g();", {}}, Change::Same, true},
        Itemize{{{TextInline{"one"}}}, Change::Same, true},
        Table1D{.stable_name = "t", .opens_paragraph = true},
        Table2D{.stable_name = "u", .opens_paragraph = true},
    };
    item.descr.elements.push_back(std::move(remarks));

    const std::string json = emit_json(item);
    CHECK(json.find(R"({"block":"note","body":[{"block":"paragraph","text":[{"t":"text","text":"in the paragraph )"
                    R"(before it"}],"continuation":false}]})") != std::string::npos);
    CHECK(json.find(R"("text":"numbered"}],"continuation":false}],"opens_paragraph":true})") != std::string::npos);
    CHECK(std::ranges::distance(std::views::split(json, std::string_view{R"("opens_paragraph":true)"})) == 7);

    const auto back = parse_item(json);
    REQUIRE(back.has_value());
    CHECK(back->descr == item.descr);
    CHECK(emit_json(*back) == json);
}

TEST_CASE("ir_json - an elided mark round-trips") {
    Document doc;
    doc.nodes.push_back(FreeParagraph{{TextInline{"hidden"}}, Change::Elided});
    const std::string json = emit_json(doc);
    CHECK(json.find("\"change\":\"elided\"") != std::string::npos);
    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(std::get<FreeParagraph>(back->nodes[0]).change == Change::Elided);
}

TEST_CASE("ir_json - table-reference and raw inlines round-trip") {
    Document doc;
    doc.nodes.push_back(FreeParagraph{{TextInline{"See "},
                                       TableRef{"optional.assign.copy"},
                                       RawInline{"\\term{x}"},
                                       ChangedInline{Change::Added, {TableRef{"t"}, RawInline{"\\y"}}}}});

    const std::string json = emit_json(doc);
    CHECK(json.find("{\"t\":\"tableref\",\"stable\":\"optional.assign.copy\"}") != std::string::npos);
    CHECK(json.find("{\"t\":\"raw\",\"latex\":\"\\\\term{x}\"}") != std::string::npos);

    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
    CHECK(emit_json(*back) == json);
}

TEST_CASE("ir_json - a prose inline's line-break hints round-trip and are omitted when there are none") {
    Document doc;
    doc.nodes.push_back(FreeParagraph{{TextInline{"An implementation ", {{5, LayoutHintKind::Hyphen}}},
                                       OldConceptRef{"UnaryTypeTrait", {{5, LayoutHintKind::Hyphen}}},
                                       ConceptRef{.name = "invocable", .hints = {{2, LayoutHintKind::Break, true}}},
                                       PlaceholderInline{.text = "long-name", .hints = {{5, LayoutHintKind::Break}}},
                                       TextInline{"."}}});

    const std::string json = emit_json(doc);
    CHECK(json.find("{\"t\":\"text\",\"text\":\"An implementation \",\"hints\":[{\"at\":5,\"kind\":\"hyphen\"}]}") !=
          std::string::npos);
    CHECK(json.find("{\"t\":\"oldconcept\",\"name\":\"UnaryTypeTrait\",\"hints\":[{\"at\":5,\"kind\":\"hyphen\"}]}") !=
          std::string::npos);
    CHECK(json.find("\"hints\":[{\"at\":2,\"kind\":\"brk\",\"braced\":true}]") != std::string::npos);
    CHECK(json.find("{\"t\":\"text\",\"text\":\".\"}") != std::string::npos);

    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
    CHECK(emit_json(*back) == json);
}

TEST_CASE("ir_json - an ellipsis span and a math-open hint round-trip by name") {
    Document doc;
    doc.nodes.push_back(FreeParagraph{{CodeInline{CodeText{
        "T_0, ..., T_N",
        {{1, 3, SpanKind::Subscript, "0"}, {5, 8, SpanKind::Ellipsis, ""}, {11, 13, SpanKind::Subscript, "N"}},
        {},
        {{10, LayoutHintKind::MathOpen}}}}}});

    const std::string json = emit_json(doc);
    CHECK(json.find(R"({"begin":5,"end":8,"kind":"ellipsis","payload":""})") != std::string::npos);
    CHECK(json.find(R"("hints":[{"at":10,"kind":"math-open"}])") != std::string::npos);

    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
    CHECK(emit_json(*back) == json);
}

TEST_CASE("ir_json - a math span, an ordinal span, and mathematics in running text round-trip") {
    // Issue #339. The flag is written only when set, so a code inline that is
    // not mathematics reads as it always did.
    Document doc;
    doc.nodes.push_back(FreeParagraph{
        {CodeInline{CodeText{"a[\\rho]", {{2, 6, SpanKind::Math, "\\rho"}}}},
         CodeInline{CodeText{"ith", {{0, 1, SpanKind::MathVariable, "i"}, {1, 3, SpanKind::Ordinal, "th"}}}, true}}});

    const std::string json = emit_json(doc);
    CHECK(json.find(R"({"begin":2,"end":6,"kind":"math","payload":"\\rho"})") != std::string::npos);
    CHECK(json.find(R"({"begin":1,"end":3,"kind":"ordinal","payload":"th"})") != std::string::npos);
    CHECK(json.find(R"("math":true)") != std::string::npos);
    CHECK(json.find(R"("math":false)") == std::string::npos);

    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
    CHECK(emit_json(*back) == json);
}

TEST_CASE("ir_json - a synopsis's base-class declarations round-trip and are silent when there are none") {
    Document doc;
    Synopsis with;
    with.name           = "f";
    with.code           = {"class f {\n  R call();\n};", {}};
    with.declared       = CodeText{"class f {\n};", {}};
    with.declared_bases = {CodeText{"constexpr R call();\n", {}}};
    doc.nodes.push_back(with);
    Synopsis without = with;
    without.declared_bases.clear();
    doc.nodes.push_back(without);

    const std::string json = emit_json(doc);
    CHECK(std::ranges::distance(std::views::split(json, std::string_view{"\"declared_bases\""})) == 2);
    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
}

TEST_CASE("ir_json - a term and a fixed phrase round-trip") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TermInline{{TextInline{"valid "}, CodeInline{{"T", {}}}}},
                                         TermInline{{TextInline{"Effects"}}, TermRole::ElementName},
                                         PhraseInline{Phrase::ImplementationDefined, "what"},
                                         PhraseInline{Phrase::Ntbs}}}};
    Document doc;
    doc.nodes.push_back(item);
    const std::string json = emit_json(doc);
    CHECK(json.contains("\"role\":\"element-name\""));
    CHECK(json.contains("\"phrase\":\"ntbs\""));
    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
}

// Issue #401: a footnote, inside a paragraph and inside a changed run.
TEST_CASE("ir_json - a footnote round-trips") {
    SpecItem             item;
    const FootnoteInline note{{CodeInline{{"reserve()", {}}}, TextInline{" can throw"}, RefInline{"x"}}};
    item.descr.leading = {BodyParagraph{{TextInline{"Throws."}, note, ChangedInline{Change::Added, {note}}}}};
    Document doc;
    doc.nodes.push_back(item);
    const std::string json = emit_json(doc);
    CHECK(json.contains("\"t\":\"footnote\""));
    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
}

TEST_CASE("ir_json - an inherited item round-trips and is silent at its default") {
    SpecItem plain;
    plain.decl.signatures.push_back({"void f();", {}});
    CHECK(emit_json(plain).find("as_draft") == std::string::npos);
    CHECK(emit_json(plain).find("covers") == std::string::npos);
    CHECK(emit_json(plain).find("describes_synopsis") == std::string::npos);

    SpecItem inherited           = plain;
    inherited.as_draft           = true;
    inherited.describes_synopsis = true;
    inherited.covers             = {
        {ElementKind::Constraints, {CodeInline{{"P", {}}}, TextInline{" is "}, CodeInline{{"true", {}}}}}};
    Document doc;
    doc.nodes.push_back(inherited);

    const std::string json = emit_json(doc);
    CHECK(json.find("\"as_draft\":true") != std::string::npos);
    CHECK(json.find("\"element\":\"constraints\"") != std::string::npos);
    CHECK(json.find("\"describes_synopsis\":true") != std::string::npos);
    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
    CHECK(emit_json(*back) == json);
}

TEST_CASE("ir_json - a list item with blocks is an object, one without is the array it always was") {
    // Issue #367. A reader that knows only the array rejects the object,
    // rather than dropping the code it holds.
    Document doc;
    Itemize  list;
    list.items.push_back(ListItem{{TextInline{"plain"}}});
    list.items.push_back(
        ListItem{Paragraph{TextInline{"equivalent to:"}},
                 beman::specgen::ir::DescriptionBody{beman::specgen::ir::AuthoredCode{CodeText{"f();", {}}}}});
    Table2D table;
    table.stable_name        = "x.t";
    table.floattable_columns = "lx{0.35\\hsize}x{0.35\\hsize}";
    SpecItem item;
    item.descr.leading = {list, table};
    doc.nodes.push_back(Section{"x", "X", {item}});

    const std::string json = emit_json(doc);
    CHECK(json.find(R"("items":[[{"t":"text","text":"plain"}],{"text":[{"t":"text","text":"equivalent to:"}],)"
                    R"("blocks":[{"block":"code","code":{"text":"f();","spans":[]}}]}])") != std::string::npos);
    CHECK(json.find(R"("floattable":"lx{0.35\\hsize}x{0.35\\hsize}")") != std::string::npos);

    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
    CHECK(emit_json(*back) == json);
}

TEST_CASE("ir_json - a range round-trips, its kind by name and its bounds as code") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{RangeInline{
        RangeKind::Closed, CodeText{"first", {}}, CodeText{"first + N", {Span{8, 9, SpanKind::MathVariable, "N"}}}}}}};
    Document doc;
    doc.nodes.push_back(item);
    const std::string json = emit_json(doc);
    CHECK(json.contains("\"t\":\"range\",\"kind\":\"closed\""));
    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
}

TEST_CASE("ir_json - a definition's index entry and an adjective definition round-trip") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{TermInline{.content   = {TextInline{"contained value"}},
                                                    .role      = TermRole::Definition,
                                                    .index     = "contained value!\\idxcode{optional}",
                                                    .adjective = 0},
                                         adjective_definition(TextInline{"contiguous"}, {TextInline{"container"}}),
                                         TermInline{{TextInline{"type-id"}}, TermRole::Grammar}}}};
    Document doc;
    doc.nodes.push_back(item);
    const std::string json = emit_json(doc);
    CHECK(json.contains("\"role\":\"adjective-definition\""));
    CHECK(json.contains("\"adjective\":10"));
    CHECK(json.contains("\"role\":\"grammar\""));
    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
}

TEST_CASE("ir_json - mathematics round-trips") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{{MathInline{"N \\log N"}, MathInline{.tex = "\\bigoh{N}", .bare = true}}}};
    Document doc;
    doc.nodes.push_back(item);
    const std::string json = emit_json(doc);
    CHECK(json.contains("{\"t\":\"math\",\"tex\":\"N \\\\log N\"}"));
    CHECK(json.contains("\"bare\":true"));
    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
}

TEST_CASE("ir_json - a header round-trips") {
    SpecItem item;
    item.descr.leading = {BodyParagraph{
        {HeaderInline{"vector", HeaderRole::Named, "vector.syn"}, HeaderInline{"new", HeaderRole::Defined, ""}}}};
    Document doc;
    doc.nodes.push_back(item);
    const std::string json = emit_json(doc);
    CHECK(json.contains("{\"t\":\"header\",\"name\":\"vector\",\"role\":\"named\",\"ref\":\"vector.syn\"}"));
    CHECK(json.contains("{\"t\":\"header\",\"name\":\"new\",\"role\":\"defined\"}"));
    const auto back = parse_document(json);
    REQUIRE(back.has_value());
    CHECK(*back == doc);
}

TEST_CASE("ir_json - a formula and a reference to one round-trip") {
    SpecItem item;
    item.descr.leading = {
        BodyParagraph{{TextInline{"See "}, beman::specgen::ir::RefInline{.stable_name = "x.sum", .equation = true}}},
        beman::specgen::ir::Formula{"x.sum", "S = \\sum_i g_i", Change::Same, true},
        Note{{beman::specgen::ir::Formula{"x.note", "T"}}}};
    const std::string json = emit_json(item);
    CHECK(json.find(R"({"t":"ref","stable":"x.sum","equation":true})") != std::string::npos);
    CHECK(json.find(R"({"block":"formula","label":"x.sum","tex":"S = \\sum_i g_i","opens_paragraph":true})") !=
          std::string::npos);
    CHECK(json.find(R"({"block":"formula","label":"x.note","tex":"T"})") != std::string::npos);
    Document doc;
    doc.nodes.push_back(Section{"x", "X", {item}});
    const auto parsed = parse_document(emit_json(doc));
    REQUIRE(parsed.has_value());
    CHECK(emit_json(*parsed) == emit_json(doc));
}

TEST_CASE("ir_json - a table of any number of columns round-trips") {
    using beman::specgen::ir::Table;
    using beman::specgen::ir::TableRule;
    SpecItem item;
    item.descr.leading = {Table{.environment     = "libreqtab4b",
                                .option          = "floattable",
                                .stable_name     = "x.req",
                                .caption         = {TextInline{"Cap"}},
                                .layout          = "ll",
                                .top             = TableRule::HLine,
                                .continued       = TableRule::TopLine,
                                .header          = {{{{TextInline{"A"}}, {}}, TableRule::CapSep}},
                                .rows            = {{{{TextInline{"a"}}, {TextInline{"b"}}}, TableRule::RowSep}},
                                .opens_paragraph = true},
                          Note{{Table{.environment = "libefftab",
                                      .stable_name = "x.eff",
                                      .caption     = {TextInline{"Cap"}},
                                      .rows        = {{{{TextInline{"a"}}, {}}}}}}}};
    Document doc;
    doc.nodes.push_back(Section{"x", "X", {item}});
    const std::string json = emit_json(doc);
    CHECK(
        json.contains(R"({"block":"general-table","environment":"libreqtab4b","option":"floattable","stable":"x.req",)"
                      R"("caption":[{"t":"text","text":"Cap"}],"layout":"ll","top":"hline","continued":"topline",)"
                      R"("header":[{"cells":[[{"t":"text","text":"A"}],[]],"rule":"capsep"}],)"
                      R"("rows":[{"cells":[[{"t":"text","text":"a"}],[{"t":"text","text":"b"}]],"rule":"rowsep"}],)"
                      R"("opens_paragraph":true})"));
    CHECK(json.contains(
        R"({"block":"general-table","environment":"libefftab","stable":"x.eff","caption":[{"t":"text","text":"Cap"}],)"
        R"("rows":[{"cells":[[{"t":"text","text":"a"}],[]]}]})"));
    const auto parsed = parse_document(json);
    REQUIRE(parsed.has_value());
    CHECK(*parsed == doc);
}

TEST_CASE("ir_json - a grammar and an output block round-trip") {
    using beman::specgen::ir::EnvironmentBlock;
    SpecItem item;
    item.descr.leading     = {EnvironmentBlock{"ncbnf", "\\opt{x}", Change::Same, true},
                              Note{{EnvironmentBlock{"outputblock", "a"}}}};
    const std::string json = emit_json(item);
    CHECK(json.find(R"({"block":"environment","environment":"ncbnf","text":"\\opt{x}","opens_paragraph":true})") !=
          std::string::npos);
    CHECK(json.find(R"({"block":"environment","environment":"outputblock","text":"a"})") != std::string::npos);
    Document doc;
    doc.nodes.push_back(Section{"x", "X", {item}});
    const auto parsed = parse_document(emit_json(doc));
    REQUIRE(parsed.has_value());
    CHECK(emit_json(*parsed) == emit_json(doc));
}

TEST_CASE("ir_json - a table's cell with blocks is an object, and one without an array") {
    using beman::specgen::ir::Table;
    using beman::specgen::ir::TableCell;
    TableCell cell{{TextInline{"a"}}};
    cell.blocks = {Note{.body = {BodyParagraph{{TextInline{"n"}}}}, .tail = true}};
    SpecItem item;
    item.descr.leading = {Table{.environment = "libefftab",
                                .stable_name = "x.eff",
                                .caption     = {TextInline{"Cap"}},
                                .rows        = {{{cell, {TextInline{"b"}}}}}}};
    Document doc;
    doc.nodes.push_back(Section{"x", "X", {item}});
    const std::string json = emit_json(doc);
    CHECK(json.contains(R"("rows":[{"cells":[{"text":[{"t":"text","text":"a"}],"blocks":[{"block":"note",)"));
    CHECK(json.contains(R"([{"t":"text","text":"b"}]]}])"));
    const auto parsed = parse_document(json);
    REQUIRE(parsed.has_value());
    CHECK(*parsed == doc);
}

TEST_CASE("ir_json - a description in an itemdescr of its own says so, and one that is not says nothing") {
    SpecItem prose;
    prose.descr.leading = {BodyParagraph{{TextInline{"Running."}}}};
    SpecItem bare       = prose;
    bare.bare_itemdescr = true;
    Document doc;
    doc.nodes.push_back(Section{"x", "X", {prose}});
    CHECK(emit_json(doc).find("bare_itemdescr") == std::string::npos);
    doc.nodes              = {Section{"x", "X", {bare}}};
    const std::string json = emit_json(doc);
    CHECK(json.find("\"bare_itemdescr\":true") != std::string::npos);
    const auto parsed = parse_document(json);
    REQUIRE(parsed.has_value());
    CHECK(*parsed == doc);
}

TEST_CASE("ir_json - an element's name round-trips, in a changed run too") {
    using beman::specgen::ir::ChangedInline;
    using beman::specgen::ir::ElementNameInline;
    SpecItem item;
    item.descr.leading = {BodyParagraph{{ElementNameInline{ElementKind::Returns},
                                         ChangedInline{.change  = beman::specgen::ir::Change::Added,
                                                       .inlines = {ElementNameInline{ElementKind::Effects}}}}}};
    Document doc;
    doc.nodes.push_back(Section{"x", "X", {item}});
    const std::string json = emit_json(doc);
    CHECK(json.find(R"({"t":"element-name","element":"returns"})") != std::string::npos);
    const auto parsed = parse_document(json);
    REQUIRE(parsed.has_value());
    CHECK(*parsed == doc);
}

TEST_CASE("ir_json - an index entry in running text round-trips") {
    using beman::specgen::ir::IndexInline;
    SpecItem item;
    item.descr.leading = {BodyParagraph{{IndexInline{"\\indextext{x}"}, TextInline{"Text."}}}};
    Document doc;
    doc.nodes.push_back(Section{"x", "X", {item}});
    const std::string json = emit_json(doc);
    CHECK(json.find(R"({"t":"index","latex":"\\indextext{x}"})") != std::string::npos);
    const auto parsed = parse_document(json);
    REQUIRE(parsed.has_value());
    CHECK(*parsed == doc);
}

TEST_CASE("ir_json - the hints around a reflection round-trip by name") {
    namespace ir = beman::specgen::ir;
    ir::SpecItem       item;
    const ir::CodeText code{"^^T",
                            {ir::Span{2, 3, ir::SpanKind::MathVariable, "T"}},
                            {},
                            {ir::LayoutHint{0, ir::LayoutHintKind::Reflexpr, false},
                             ir::LayoutHint{3, ir::LayoutHintKind::ReflexprEnd, false}}};
    item.descr.leading = {ir::BodyParagraph{{ir::CodeInline{code}}}};
    ir::Document document;
    document.nodes.push_back(ir::Section{"x", "X", {item}});
    const std::string json = emit_json(document);
    CHECK(json.contains(R"("kind":"reflexpr")"));
    CHECK(json.contains(R"("kind":"reflexpr-end")"));
    const auto parsed = parse_document(json);
    REQUIRE(parsed.has_value());
    CHECK(*parsed == document);
}

TEST_CASE("ir_json - the caret and reflection spans round-trip by name") {
    namespace ir = beman::specgen::ir;
    CHECK(ir::span_kind_name(ir::SpanKind::Caret) == "caret");
    CHECK(ir::span_kind_name(ir::SpanKind::Reflexpr) == "reflexpr");
    CHECK(ir::span_kind_from_name("caret") == ir::SpanKind::Caret);
    CHECK(ir::span_kind_from_name("reflexpr") == ir::SpanKind::Reflexpr);
}

TEST_CASE("ir_json - an index entry's layout round-trips, and says nothing where it is the common one") {
    namespace ir = beman::specgen::ir;
    ir::IndexInline entry{"\\indextext{x}"};
    entry.own_line    = true;
    entry.after_text  = true;
    entry.before_text = true;
    entry.no_percent  = true;
    entry.space_after = true;
    entry.below_label = true;
    ir::SpecItem item;
    item.descr.leading = {ir::BodyParagraph{{entry, ir::IndexInline{"\\indextext{y}"}}}};
    ir::Document document;
    document.nodes.push_back(ir::Section{"x", "X", {item}});
    const std::string json = emit_json(document);
    CHECK(json.contains(R"({"t":"index","latex":"\\indextext{y}"})"));
    CHECK(json.contains(R"("below-label":true)"));
    const auto parsed = parse_document(json);
    REQUIRE(parsed.has_value());
    CHECK(*parsed == document);
    CHECK(ir::without_typesetting(ir::PlainInline{entry}) == ir::PlainInline{ir::IndexInline{entry.latex}});
}
