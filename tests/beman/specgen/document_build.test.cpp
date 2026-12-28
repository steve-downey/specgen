// tests/beman/specgen/document_build.test.cpp                     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// build_tree() and group_items() (decision document-build-stages) driven by
// synthetic DocEvent/GroupCandidate values — tests of the `\rSec`
// frame-stack fold and the `\also`/empty-descr grouping relation that do not
// need a Clang parse, since both are clang-free (frontend/classify.cpp's classify()
// remains the only place that touches a clang::Decl*, and is exercised
// instead by the Tier B tests in tests/beman/specgen/frontend/).
//
// group_items() takes vector<GroupCandidate>, not ir::Document — see
// document_build.hpp's top-of-file note. Two cases here exist specifically
// to pin the two properties that note explains: an `\also` item with real
// content and no preceding primary must keep that content (not have it
// cleared just because it *asked* to join), and grouping must be decided in
// push order, before the placement-key sort — not after.

#include <beman/specgen/document_build.hpp>
#include <beman/specgen/document_build.hpp> // Re-inclusion verification
#include <beman/specgen/ir.hpp>

#include <beman/specgen/body_test.hpp>

#include <catch2/catch_test_macros.hpp>

#include <ranges>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace db = beman::specgen::document_build;
namespace ir = beman::specgen::ir;

using beman::specgen::Severity;

namespace {

ir::SpecItem make_item(std::string sig_text, bool with_descr) {
    ir::SpecItem item;
    item.decl.signatures.push_back(ir::CodeText{std::move(sig_text), {}});
    if (with_descr)
        item.descr.elements.push_back(body_test::element(ir::ElementKind::Effects, {}, {}));
    return item;
}

// Most of this file's cases only care about the tree, not the diagnostics
// channel build_tree returns alongside it — this helper
// keeps them all reading `build(...)` as an ir::Document.
// Diagnostics-specific cases below call db::build_tree directly instead.
ir::Document build(std::vector<db::DocEvent> events) { return db::build_tree(std::span(events)).document; }

} // namespace

// --- build_tree: frame-stack nesting/un-nesting -----------------------------

TEST_CASE("build_tree - flat items with no sections sort into placement-key order at the root") {
    // Placement keys deliberately out of push order: the root frame is
    // sorted too (design §3.3), not just left in source order. Neither item
    // wants to join, so the sort is the only thing reordering them.
    auto doc = build({
        db::ItemDecl{20, false, make_item("B();", true)},
        db::ItemDecl{10, false, make_item("A();", true)},
    });
    REQUIRE(doc.nodes.size() == 2);
    const auto* first  = std::get_if<ir::SpecItem>(&doc.nodes[0]);
    const auto* second = std::get_if<ir::SpecItem>(&doc.nodes[1]);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    CHECK(first->decl.signatures[0].text == "A();");
    CHECK(second->decl.signatures[0].text == "B();");
}

TEST_CASE("build_tree - a \\rSec nests a section and folds it in at EOF") {
    auto doc = build({
        db::SectionOpen{100, 1, "widget.cons", "Constructors"},
        db::ItemDecl{5, false, make_item("widget();", true)},
    });
    REQUIRE(doc.nodes.size() == 1);
    const auto* section = std::get_if<ir::Section>(&doc.nodes[0]);
    REQUIRE(section != nullptr);
    CHECK(section->stable_name == "widget.cons");
    CHECK(section->title == "Constructors");
    REQUIRE(section->children.size() == 1);
    CHECK(std::holds_alternative<ir::SpecItem>(section->children[0]));
}

TEST_CASE("build_tree - a matching END fence closes an ordinary section") {
    auto doc = build({
        db::SectionOpen{100, 1, "widget.cons", "Constructors"},
        db::ItemDecl{110, false, make_item("widget();", true)},
        db::SectionClose{"widget.cons", 7},
        db::ItemDecl{120, false, make_item("helper();", true)},
    });

    REQUIRE(doc.nodes.size() == 2);
    const auto* section = std::get_if<ir::Section>(&doc.nodes[0]);
    REQUIRE(section != nullptr);
    REQUIRE(section->children.size() == 1);
    CHECK(std::get<ir::SpecItem>(section->children[0]).decl.signatures[0].text == "widget();");
    CHECK(std::get<ir::SpecItem>(doc.nodes[1]).decl.signatures[0].text == "helper();");
}

TEST_CASE("build_tree - a mismatched END fence warns and leaves the section open") {
    std::vector<db::DocEvent> events{
        db::SectionOpen{100, 1, "widget.cons", "Constructors"},
        db::SectionClose{"widget.obs", 8, "support.hpp"},
        db::ItemDecl{120, false, make_item("widget();", true)},
    };
    auto result = db::build_tree(std::span(events));

    REQUIRE(result.document.nodes.size() == 1);
    const auto& section = std::get<ir::Section>(result.document.nodes[0]);
    REQUIRE(section.children.size() == 1);
    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics[0].line == 8);
    CHECK(result.diagnostics[0].file == "support.hpp");
    CHECK(result.diagnostics[0].message == "END [widget.obs] does not match open section [widget.cons]");
}

TEST_CASE("build_tree - an END fence at the root warns and leaves the tree unchanged") {
    std::vector<db::DocEvent> events{
        db::SectionClose{"widget.cons", 4},
        db::ItemDecl{10, false, make_item("helper();", true)},
    };
    auto result = db::build_tree(std::span(events));

    REQUIRE(result.document.nodes.size() == 1);
    CHECK(std::holds_alternative<ir::SpecItem>(result.document.nodes[0]));
    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics[0].line == 4);
    CHECK(result.diagnostics[0].message == "END [widget.cons] has no open section to close");
}

TEST_CASE("build_tree - un-nesting: a shallower \\rSec closes only the frames at or below its depth") {
    // \rSec1 A, \rSec2 B nested in A, \rSec2 D — a second depth-2 section —
    // closes only B (depth 2 >= 2), leaving A open, so B and D land as
    // siblings under A rather than D nesting inside B.
    auto doc = build({
        db::SectionOpen{0, 1, "a", "A"},
        db::SectionOpen{1, 2, "a.b", "B"},
        db::SectionOpen{2, 2, "a.d", "D"},
    });
    REQUIRE(doc.nodes.size() == 1);
    const auto* a = std::get_if<ir::Section>(&doc.nodes[0]);
    REQUIRE(a != nullptr);
    CHECK(a->stable_name == "a");
    REQUIRE(a->children.size() == 2);
    const auto* b = std::get_if<ir::Section>(&a->children[0]);
    const auto* d = std::get_if<ir::Section>(&a->children[1]);
    REQUIRE(b != nullptr);
    REQUIRE(d != nullptr);
    CHECK(b->stable_name == "a.b");
    CHECK(d->stable_name == "a.d");
}

TEST_CASE("build_tree - a depth jump closes several frames at once") {
    // \rSec1 A, \rSec2 B nested in A, \rSec3 C nested in B, an item in C,
    // then \rSec1 D: closes C (3>=1), then B (2>=1), then A (1>=1) in one
    // step, so D opens as A's sibling at the root rather than nesting inside
    // any of them.
    auto doc = build({
        db::SectionOpen{0, 1, "a", "A"},
        db::SectionOpen{1, 2, "a.b", "B"},
        db::SectionOpen{2, 3, "a.b.c", "C"},
        db::ItemDecl{3, false, make_item("f();", true)},
        db::SectionOpen{4, 1, "d", "D"},
    });
    REQUIRE(doc.nodes.size() == 2);
    const auto* a = std::get_if<ir::Section>(&doc.nodes[0]);
    const auto* d = std::get_if<ir::Section>(&doc.nodes[1]);
    REQUIRE(a != nullptr);
    REQUIRE(d != nullptr);
    CHECK(a->stable_name == "a");
    CHECK(d->stable_name == "d");
    REQUIRE(a->children.size() == 1);
    const auto* b = std::get_if<ir::Section>(&a->children[0]);
    REQUIRE(b != nullptr);
    REQUIRE(b->children.size() == 1);
    const auto* c = std::get_if<ir::Section>(&b->children[0]);
    REQUIRE(c != nullptr);
    CHECK(c->stable_name == "a.b.c");
    REQUIRE(c->children.size() == 1);
    CHECK(std::holds_alternative<ir::SpecItem>(c->children[0]));
    CHECK(d->children.empty());
}

TEST_CASE("build_tree - Ignored events contribute no node") {
    auto doc = build({
        db::Ignored{},
        db::ItemDecl{1, false, make_item("f();", true)},
        db::Ignored{},
    });
    REQUIRE(doc.nodes.size() == 1);
}

TEST_CASE("build_tree - a class-general paragraph stays adjacent to its synopsis in the active section") {
    db::SynopsisDecl synopsis;
    synopsis.offset        = 10;
    synopsis.synopsis.code = ir::CodeText{"template <class T> class widget;", {}};
    synopsis.general       = ir::FreeParagraph{{ir::TextInline{"Class-general wording."}}};

    auto doc = build({
        db::SectionOpen{0, 1, "widget.general", "General"},
        std::move(synopsis),
        db::ItemDecl{20, false, make_item("f();", true)},
    });

    REQUIRE(doc.nodes.size() == 1);
    const auto* section = std::get_if<ir::Section>(&doc.nodes[0]);
    REQUIRE(section != nullptr);
    REQUIRE(section->children.size() == 3);
    CHECK(std::holds_alternative<ir::Synopsis>(section->children[0]));
    CHECK(std::holds_alternative<ir::FreeParagraph>(section->children[1]));
    CHECK(std::holds_alternative<ir::SpecItem>(section->children[2]));
}

TEST_CASE("build_tree - a class's own description follows its synopsis and the derived general paragraph") {
    // The three share one placement key (design §5.2, issue #18), so only the
    // stable sort's push order keeps them in this order: the synopsis, the
    // paragraph derived from the class's static_asserts, and the class's own
    // authored wording. The last is a SpecItem carrying no signatures --
    // a description with no itemdecl, which is what class-general wording is.
    db::SynopsisDecl synopsis;
    synopsis.offset        = 10;
    synopsis.synopsis.code = ir::CodeText{"template <class T> class widget;", {}};
    synopsis.general       = ir::FreeParagraph{{ir::TextInline{"A program that instantiates ..."}}};
    synopsis.descr.elements.push_back(body_test::element(ir::ElementKind::Remarks, {}, {}));

    auto doc = build({std::move(synopsis)});

    REQUIRE(doc.nodes.size() == 3);
    CHECK(std::holds_alternative<ir::Synopsis>(doc.nodes[0]));
    CHECK(std::holds_alternative<ir::FreeParagraph>(doc.nodes[1]));
    const auto* descr = std::get_if<ir::SpecItem>(&doc.nodes[2]);
    REQUIRE(descr != nullptr);
    CHECK(descr->decl.signatures.empty());
    REQUIRE(descr->descr.elements.size() == 1);
    CHECK(descr->descr.elements[0].kind == ir::ElementKind::Remarks);
}

TEST_CASE("build_tree - an empty class description contributes no node") {
    db::SynopsisDecl synopsis;
    synopsis.offset        = 10;
    synopsis.synopsis.code = ir::CodeText{"class widget;", {}};

    auto doc = build({std::move(synopsis)});

    REQUIRE(doc.nodes.size() == 1);
    CHECK(std::holds_alternative<ir::Synopsis>(doc.nodes[0]));
}

TEST_CASE("build_tree - a SynopsisDecl with no code contributes its wording and no synopsis node") {
    // What the header-synopsis fold forwards for a class it folded into the
    // gathered node (issue #41): the code is gone, but the class-general
    // paragraph and the class's own description have no route and still
    // belong in the section that is open. An empty Synopsis is not a node --
    // it renders as an empty code block and the validator rejects it -- so
    // the two arrive without one.
    db::SynopsisDecl synopsis;
    synopsis.offset  = 10;
    synopsis.general = ir::FreeParagraph{{ir::TextInline{"A program that instantiates it is ill-formed."}}};
    synopsis.descr.elements.push_back(body_test::element(ir::ElementKind::Remarks, {}, {}));

    auto doc = build({std::move(synopsis)});

    REQUIRE(doc.nodes.size() == 2);
    CHECK(std::holds_alternative<ir::FreeParagraph>(doc.nodes[0]));
    const auto* descr = std::get_if<ir::SpecItem>(&doc.nodes[1]);
    REQUIRE(descr != nullptr);
    CHECK(descr->decl.signatures.empty());
    REQUIRE(descr->descr.elements.size() == 1);
    CHECK(descr->descr.elements[0].kind == ir::ElementKind::Remarks);
}

TEST_CASE("group_items - a description-only item is neither a group primary nor a follower") {
    // Grouping moves *signatures*, so an item with no itemdecl -- a class's
    // own description -- cannot take part. Were it a primary, the following
    // empty-descr member would append its signature to it and the class's
    // wording would come out labelled as that member's.
    ir::SpecItem class_descr;
    class_descr.descr.elements.push_back(body_test::element(ir::ElementKind::Remarks, {}, {}));

    auto doc = build({
        db::ItemDecl{10, false, std::move(class_descr)},
        db::ItemDecl{20, true, make_item("f();", true)},
    });

    REQUIRE(doc.nodes.size() == 2);
    const auto* first  = std::get_if<ir::SpecItem>(&doc.nodes[0]);
    const auto* second = std::get_if<ir::SpecItem>(&doc.nodes[1]);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    CHECK(first->decl.signatures.empty());
    REQUIRE(second->decl.signatures.size() == 1);
    CHECK(second->decl.signatures[0].text == "f();");
}

TEST_CASE("build_tree - a pending in-class item is injected into the section its \\ref group names, "
          "sorted against the section's own children by placement key") {
    // The class's own SynopsisDecl (and the pending member it harvested) is
    // seen before the \rSec section it targets even opens — collect_
    // inclass_items routes by stable name, not by tree position — and the
    // pending item's placement key (2) sorts it ahead of the section's own
    // out-of-line item (key 5). Neither is a join candidate: this pending item
    // has wants_join false, and ordinary items group in their own stream.
    db::PendingItem  pending{"widget.cons", 2, make_item("widget(int);", true)};
    db::SynopsisDecl synopsis{
        0, ir::Synopsis{.name = {}, .code = ir::CodeText{"class widget { ... };", {}}, .roster = {}}, {pending}};

    auto doc = build({
        std::move(synopsis),
        db::SectionOpen{10, 1, "widget.cons", "Constructors"},
        db::ItemDecl{5, false, make_item("widget();", true)},
    });

    REQUIRE(doc.nodes.size() == 2);
    CHECK(std::holds_alternative<ir::Synopsis>(doc.nodes[0]));
    const auto* section = std::get_if<ir::Section>(&doc.nodes[1]);
    REQUIRE(section != nullptr);
    CHECK(section->stable_name == "widget.cons");
    REQUIRE(section->children.size() == 2);
    const auto* first  = std::get_if<ir::SpecItem>(&section->children[0]);
    const auto* second = std::get_if<ir::SpecItem>(&section->children[1]);
    REQUIRE(first != nullptr);
    REQUIRE(second != nullptr);
    CHECK(first->decl.signatures[0].text == "widget(int);"); // key 2
    CHECK(second->decl.signatures[0].text == "widget();");   // key 5
}

TEST_CASE("build_tree - grouping applies independently inside a nested Section") {
    // A primary/follower pair inside a \rSec, proving stage 3 runs per frame
    // (at that frame's own close) rather than needing a separate recursive
    // pass over the finished tree.
    auto doc = build({
        db::SectionOpen{0, 1, "span.access", "Access"},
        db::ItemDecl{1, false, make_item("front();", true)},
        db::ItemDecl{2, true, make_item("front() const;", false)},
    });
    REQUIRE(doc.nodes.size() == 1);
    const auto* section = std::get_if<ir::Section>(&doc.nodes[0]);
    REQUIRE(section != nullptr);
    REQUIRE(section->children.size() == 1);
    const auto* merged = std::get_if<ir::SpecItem>(&section->children[0]);
    REQUIRE(merged != nullptr);
    CHECK(merged->decl.signatures.size() == 2);
}

// --- Regression: content preservation and push-order grouping ---------------

TEST_CASE("build_tree - an \\also item with content and no preceding primary keeps its content") {
    // A follower's own descr must survive when no primary precedes it -- it
    // must not be cleared just because the item *asked* to join.
    auto doc = build({
        db::ItemDecl{1, /*wants_join=*/true, make_item("scratch();", /*with_descr=*/true)},
    });
    REQUIRE(doc.nodes.size() == 1);
    const auto* item = std::get_if<ir::SpecItem>(&doc.nodes[0]);
    REQUIRE(item != nullptr);
    REQUIRE(item->decl.signatures.size() == 1);
    REQUIRE(item->descr.elements.size() == 1); // content preserved, not dropped
}

TEST_CASE("build_tree - grouping is decided in push order, before the placement-key sort") {
    // The primary is pushed first with the *larger* placement
    // key (200 -- e.g. declared later in the class body than the follower);
    // the follower is pushed immediately after it (key 100) and wants to
    // join. Grouping is decided against push-order
    // adjacency, merging the two before the sort ever reorders them by key.
    // A post-sort grouping pass would instead see key-100 first with nothing
    // before it, and key-200 second not wanting to join, producing two
    // ungrouped items -- exactly the bug this test pins against regressing.
    auto doc = build({
        db::ItemDecl{200, false, make_item("primary();", true)},
        db::ItemDecl{100, true, make_item("follower();", false)},
    });
    REQUIRE(doc.nodes.size() == 1);
    const auto* merged = std::get_if<ir::SpecItem>(&doc.nodes[0]);
    REQUIRE(merged != nullptr);
    REQUIRE(merged->decl.signatures.size() == 2);
    CHECK(merged->decl.signatures[0].text == "primary();");
    CHECK(merged->decl.signatures[1].text == "follower();");
    REQUIRE(merged->descr.elements.size() == 1); // the primary's own descr, untouched
}

TEST_CASE("build_tree - push-order grouping also holds inside a section frame") {
    // The same push-order guarantee as the test above, but for a frame
    // closed by close_top() rather than for the root. build_tree groups at
    // two separate call sites -- once per closed frame, once for the root --
    // and only the root one is pinned above, so moving just this one after
    // sort_frame would otherwise go unnoticed.
    auto doc = build({
        db::SectionOpen{10, 1, "widget.cons", "Constructors"},
        db::ItemDecl{200, false, make_item("primary();", true)},
        db::ItemDecl{100, true, make_item("follower();", false)},
    });
    REQUIRE(doc.nodes.size() == 1);
    const auto* section = std::get_if<ir::Section>(&doc.nodes[0]);
    REQUIRE(section != nullptr);
    REQUIRE(section->children.size() == 1);
    const auto* merged = std::get_if<ir::SpecItem>(&section->children[0]);
    REQUIRE(merged != nullptr);
    REQUIRE(merged->decl.signatures.size() == 2);
    CHECK(merged->decl.signatures[0].text == "primary();");
    CHECK(merged->decl.signatures[1].text == "follower();");
}

// --- group_items: the \\also/empty-descr grouping relation ------------------
//
// group_items() operates on one frame's own children, in push order, each
// tagged with whether it wants to join (see document_build.hpp) -- not on an
// ir::Document. These tests drive it directly with synthetic candidate lists.

TEST_CASE("group_items - a wants_join candidate joins the SpecItem immediately before it") {
    std::vector<db::GroupCandidate> candidates;
    candidates.push_back(db::GroupCandidate{0, make_item("front();", true), false});
    candidates.push_back(db::GroupCandidate{1, make_item("front() const;", false), true});

    auto grouped = db::group_items(std::move(candidates));

    REQUIRE(grouped.size() == 1);
    CHECK(grouped[0].key == 0); // the primary's key survives
    const auto* merged = std::get_if<ir::SpecItem>(&grouped[0].node);
    REQUIRE(merged != nullptr);
    REQUIRE(merged->decl.signatures.size() == 2);
    CHECK(merged->decl.signatures[0].text == "front();");
    CHECK(merged->decl.signatures[1].text == "front() const;");
    REQUIRE(merged->descr.elements.size() == 1); // the primary's own descr, untouched
}

TEST_CASE("group_items - a run of followers all join the same primary") {
    std::vector<db::GroupCandidate> candidates;
    candidates.push_back(db::GroupCandidate{0, make_item("f(int);", true), false});
    candidates.push_back(db::GroupCandidate{1, make_item("f(long);", false), true});
    candidates.push_back(db::GroupCandidate{2, make_item("f(double);", false), true});

    auto grouped = db::group_items(std::move(candidates));

    REQUIRE(grouped.size() == 1);
    const auto* merged = std::get_if<ir::SpecItem>(&grouped[0].node);
    REQUIRE(merged != nullptr);
    REQUIRE(merged->decl.signatures.size() == 3);
}

TEST_CASE("group_items - repeated overload indexes are deduplicated exactly") {
    auto primary  = make_item("value() &;", true);
    auto follower = make_item("value() const &;", false);
    primary.decl.index.push_back({ir::IndexKind::Member, "value", "optional"});
    follower.decl.index.push_back({ir::IndexKind::Member, "value", "optional"});

    std::vector<db::GroupCandidate> candidates;
    candidates.push_back(db::GroupCandidate{0, std::move(primary), false});
    candidates.push_back(db::GroupCandidate{1, std::move(follower), true});

    auto grouped = db::group_items(std::move(candidates));

    REQUIRE(grouped.size() == 1);
    const auto& merged = std::get<ir::SpecItem>(grouped[0].node);
    REQUIRE(merged.decl.signatures.size() == 2);
    REQUIRE(merged.decl.index.size() == 1);
    CHECK(merged.decl.index[0].kind == ir::IndexKind::Member);
    CHECK(merged.decl.index[0].name == "value");
    CHECK(merged.decl.index[0].parent == "optional");
}

TEST_CASE("group_items - distinct alias indexes survive grouping in order") {
    auto primary  = make_item("using value_type = T;", true);
    auto follower = make_item("using reference = T&;", false);
    primary.decl.entities.push_back("value_type");
    follower.decl.entities.push_back("reference");
    primary.decl.index.push_back({ir::IndexKind::Member, "value_type", "optional"});
    follower.decl.index.push_back({ir::IndexKind::Member, "reference", "optional"});

    std::vector<db::GroupCandidate> candidates;
    candidates.push_back(db::GroupCandidate{0, std::move(primary), false});
    candidates.push_back(db::GroupCandidate{1, std::move(follower), true});

    auto grouped = db::group_items(std::move(candidates));

    REQUIRE(grouped.size() == 1);
    const auto& merged = std::get<ir::SpecItem>(grouped[0].node);
    REQUIRE(merged.decl.signatures.size() == 2);
    REQUIRE(merged.decl.index.size() == 2);
    CHECK(merged.decl.index[0].name == "value_type");
    CHECK(merged.decl.index[1].name == "reference");
    REQUIRE(merged.decl.entities.size() == 2);
    CHECK(merged.decl.entities[0] == "value_type");
    CHECK(merged.decl.entities[1] == "reference");
}

TEST_CASE("group_items - a wants_join candidate with nothing before it stays standalone") {
    std::vector<db::GroupCandidate> candidates;
    candidates.push_back(db::GroupCandidate{0, make_item("scratch();", true), true}); // no primary to join

    auto grouped = db::group_items(std::move(candidates));

    REQUIRE(grouped.size() == 1);
    const auto* item = std::get_if<ir::SpecItem>(&grouped[0].node);
    REQUIRE(item != nullptr);
    REQUIRE(item->decl.signatures.size() == 1);
    REQUIRE(item->descr.elements.size() == 1); // content kept: it never found a primary
}

TEST_CASE("group_items - a wants_join candidate does not join a non-SpecItem predecessor") {
    std::vector<db::GroupCandidate> candidates;
    candidates.push_back(db::GroupCandidate{
        0, ir::Synopsis{.name = {}, .code = ir::CodeText{"class widget { ... };", {}}, .roster = {}}, false});
    candidates.push_back(db::GroupCandidate{1, make_item("widget();", true), true});

    auto grouped = db::group_items(std::move(candidates));

    REQUIRE(grouped.size() == 2);
    CHECK(std::holds_alternative<ir::Synopsis>(grouped[0].node));
    const auto* item = std::get_if<ir::SpecItem>(&grouped[1].node);
    REQUIRE(item != nullptr);
    REQUIRE(item->decl.signatures.size() == 1);
}

// An undocumented definition asks to join whatever precedes it. With nothing
// to join it has nothing to say either, and is left out (issue #433), where
// it used to stand as an item with no description -- and a run of them as one
// item holding every signature. One with a description keeps it.
TEST_CASE("group_items - an empty follower with nothing to join is dropped") {
    std::vector<db::GroupCandidate> candidates;
    candidates.push_back(db::GroupCandidate{0, make_item("hidden(int);", false), true});
    candidates.push_back(db::GroupCandidate{1, make_item("void f();", false), true});
    candidates.push_back(db::GroupCandidate{2, make_item("void g();", true), true});
    candidates.push_back(db::GroupCandidate{3, make_item("void h();", false), true});

    auto grouped = db::group_items(std::move(candidates));

    REQUIRE(grouped.size() == 1);
    const auto* item = std::get_if<ir::SpecItem>(&grouped[0].node);
    REQUIRE(item != nullptr);
    REQUIRE(item->decl.signatures.size() == 2);
    CHECK(item->decl.signatures[0].text == "void g();");
    CHECK(item->decl.signatures[1].text == "void h();");
}

TEST_CASE("group_items - two candidates that both decline to join are left ungrouped") {
    std::vector<db::GroupCandidate> candidates;
    candidates.push_back(db::GroupCandidate{0, make_item("size() const;", true), false});
    candidates.push_back(db::GroupCandidate{1, make_item("empty() const;", true), false}); // unrelated, own descr

    auto grouped = db::group_items(std::move(candidates));

    REQUIRE(grouped.size() == 2);
    for (const db::GroupCandidate& c : grouped) {
        const auto* item = std::get_if<ir::SpecItem>(&c.node);
        REQUIRE(item != nullptr);
        REQUIRE(item->decl.signatures.size() == 1);
        REQUIRE(item->descr.elements.size() == 1);
    }
}

TEST_CASE("group_items - named followers join interleaved preceding primaries") {
    std::vector<db::GroupCandidate> candidates{
        {10, make_item("f() &;", true), false, "left"},
        {20, make_item("f() &&;", true), false, "right"},
        {30, make_item("f() const &;", false), false, std::nullopt, "left"},
        {40, make_item("f() const &&;", false), false, std::nullopt, "right"},
    };

    auto grouped = db::group_items(std::move(candidates));

    REQUIRE(grouped.size() == 2);
    const auto& left  = std::get<ir::SpecItem>(grouped[0].node);
    const auto& right = std::get<ir::SpecItem>(grouped[1].node);
    REQUIRE(left.decl.signatures.size() == 2);
    REQUIRE(right.decl.signatures.size() == 2);
    CHECK(left.decl.signatures[1].text == "f() const &;");
    CHECK(right.decl.signatures[1].text == "f() const &&;");
}

TEST_CASE("group_items - duplicate and unresolved names are errors and retain their items") {
    std::vector<db::GroupCandidate> candidates{
        {10, make_item("first();", true), false, "same", std::nullopt, 7},
        {20, make_item("duplicate();", true), false, "same", std::nullopt, 9},
        {30, make_item("forward();", false), false, std::nullopt, "later", 11},
        {40, make_item("later();", true), false, "later", std::nullopt, 13},
        {50, make_item("missing();", false), false, std::nullopt, "absent", 15},
    };
    std::vector<db::Diagnostic> diagnostics;

    auto grouped = db::group_items(std::move(candidates), &diagnostics);

    CHECK(grouped.size() == 5);
    REQUIRE(diagnostics.size() == 3);
    CHECK(diagnostics[0].line == 9);
    CHECK(diagnostics[0].message == "duplicate \\group id 'same' in this section");
    CHECK(diagnostics[1].line == 11);
    CHECK(diagnostics[1].message == "\\also target 'later' has no preceding \\group primary in this section");
    CHECK(diagnostics[2].line == 15);
    CHECK(diagnostics[2].message == "\\also target 'absent' has no preceding \\group primary in this section");
}

TEST_CASE("build_tree - named group targets are local to one section frame") {
    std::vector<db::DocEvent> events{
        db::SectionOpen{0, 1, "one", "One"},
        db::ItemDecl{10, false, make_item("primary();", true), {}, "shared", std::nullopt, 4},
        db::SectionOpen{20, 1, "two", "Two"},
        db::ItemDecl{30, false, make_item("follower();", false), {}, std::nullopt, "shared", 8},
    };

    auto result = db::build_tree(std::span(events));

    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics[0].line == 8);
    REQUIRE(result.document.nodes.size() == 2);
    const auto& second = std::get<ir::Section>(result.document.nodes[1]);
    REQUIRE(second.children.size() == 1);
    CHECK(std::get<ir::SpecItem>(second.children[0]).decl.signatures[0].text == "follower();");
}

// --- build_tree: the diagnostics channel ------------------------------------
//
// classify() is the one that decides which findings an event carries
// (frontend/classify.cpp, exercised end to end in
// tests/beman/specgen/frontend/diagnostics.test.cpp); these cases only pin
// that build_tree collects whatever an event carries, leaves the tree itself
// untouched either way, and does not invent one for an event that carries
// none.

TEST_CASE("build_tree - an Ignored event with no diagnostic contributes neither a node nor a diagnostic") {
    std::vector<db::DocEvent> events{db::Ignored{}};
    auto                      result = db::build_tree(std::span(events));
    CHECK(result.document.nodes.empty());
    CHECK(result.diagnostics.empty());
}

TEST_CASE("build_tree - an Ignored event's Diagnostic is collected without perturbing the tree") {
    std::vector<db::DocEvent> events{
        db::Ignored{{db::Diagnostic{Severity::Warning, 7, "malformed \\rSec marker: expected ']'"}}},
        db::ItemDecl{1, false, make_item("f();", true)},
    };
    auto result = db::build_tree(std::span(events));

    REQUIRE(result.document.nodes.size() == 1); // the Ignored event contributes no node
    CHECK(std::holds_alternative<ir::SpecItem>(result.document.nodes[0]));

    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics[0].line == 7);
    CHECK(result.diagnostics[0].severity == Severity::Warning);
    CHECK(result.diagnostics[0].message == "malformed \\rSec marker: expected ']'");
}

TEST_CASE("build_tree - diagnostics from inside a section frame surface alongside diagnostics at the root") {
    std::vector<db::DocEvent> events{
        db::Ignored{{db::Diagnostic{Severity::Warning, 1, "root diagnostic"}}},
        db::SectionOpen{2, 1, "widget.cons", "Constructors"},
        db::Ignored{{db::Diagnostic{Severity::Warning, 3, "nested diagnostic"}}},
        db::ItemDecl{4, false, make_item("widget();", true)},
    };
    auto result = db::build_tree(std::span(events));

    REQUIRE(result.diagnostics.size() == 2);
    CHECK(result.diagnostics[0].line == 1);
    CHECK(result.diagnostics[1].line == 3);
}

// --- the docblock findings the other two event kinds carry ------------------
//
// An item's own markup findings ride its ItemDecl or SynopsisDecl, not just
// Ignored. These pin those two channels,
// and — the part that is easy to get wrong — that a finding
// survives the two transformations build_tree applies to its item.

TEST_CASE("build_tree - an ItemDecl's docblock diagnostics are collected") {
    std::vector<db::DocEvent> events{
        db::ItemDecl{
            1,
            false,
            make_item("f();", true),
            {db::Diagnostic{Severity::Note, 12, "\\effects appears after \\remarks; output is canonicalized"}}},
    };
    auto result = db::build_tree(std::span(events));

    REQUIRE(result.document.nodes.size() == 1); // the item is built exactly as before
    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics[0].severity == Severity::Note);
    CHECK(result.diagnostics[0].line == 12);
}

TEST_CASE("build_tree - a group follower's diagnostics survive being merged into its primary") {
    // The follower's *content* is dropped by \also grouping (design §4.3);
    // the fact that its markup was malformed is a separate claim and must
    // not be dropped with it.
    std::vector<db::DocEvent> events{
        db::ItemDecl{1, false, make_item("f(int);", true)},
        db::ItemDecl{
            2, true, make_item("f(long);", true), {db::Diagnostic{Severity::Error, 20, "unknown tag \\effect"}}},
    };
    auto result = db::build_tree(std::span(events));

    REQUIRE(result.document.nodes.size() == 1); // merged into the primary
    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics[0].severity == Severity::Error);
    CHECK(result.diagnostics[0].message == "unknown tag \\effect");
}

TEST_CASE("build_tree - a SynopsisDecl's member diagnostics survive a pending item routed nowhere") {
    // A pending member whose stable name names no \rSec section is dropped
    // (design §3.3). Its class's diagnostics are collected when the
    // SynopsisDecl is visited, so the drop cannot take them with it — which
    // is why they ride the SynopsisDecl rather than the PendingItem.
    db::SynopsisDecl syn;
    syn.offset      = 1;
    syn.pending     = {db::PendingItem{"no.such.section", 2, ir::SpecItem{}}};
    syn.diagnostics = {db::Diagnostic{Severity::Error, 5, "unknown tag \\effect"}};

    std::vector<db::DocEvent> events{std::move(syn)};
    auto                      result = db::build_tree(std::span(events));

    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics[0].message == "unknown tag \\effect");
}

TEST_CASE("build_tree - section prose keeps paragraph order and interrupts adjacent grouping") {
    std::vector<db::DocEvent> events{
        db::SectionOpen{1, 3, "demo.general", "General"},
        db::ItemDecl{2, false, make_item("before();", true)},
        db::SectionProse{3,
                         {ir::BodyParagraph{{ir::TextInline{"First paragraph."}}},
                          ir::BodyParagraph{{ir::TextInline{"Second paragraph."}}}},
                         {},
                         10,
                         "part.hpp"},
        db::ItemDecl{4, true, make_item("after();", true)},
    };
    const auto result = db::build_tree(events);
    CHECK(result.diagnostics.empty());
    REQUIRE(result.document.nodes.size() == 1);
    const auto& children = std::get<ir::Section>(result.document.nodes.front()).children;
    REQUIRE(children.size() == 3);
    CHECK(std::holds_alternative<ir::SpecItem>(children[0]));
    const auto& prose = std::get<ir::SpecItem>(children[1]);
    CHECK(prose.decl.signatures.empty());
    REQUIRE(prose.descr.leading.size() == 2);
    CHECK(std::get<ir::TextInline>(std::get<ir::BodyParagraph>(prose.descr.leading[0]).text.front()).text ==
          "First paragraph.");
    CHECK(std::get<ir::TextInline>(std::get<ir::BodyParagraph>(prose.descr.leading[1]).text.front()).text ==
          "Second paragraph.");
    CHECK(std::get<ir::SpecItem>(children[2]).decl.signatures.front().text == "after();");
}

// An item's placement key is where its member is declared in the class, ahead
// of the section an out-of-line definition documents it in; prose is keyed by
// its own offset. Each stands where it is written all the same (issue #383):
// prose ahead of the section's first item leads it, ahead of an in-class
// member injected from the class too, prose between two items stays between
// them, and prose after the last item stays last.
TEST_CASE("build_tree - section prose stands where it is written among out-of-line items") {
    const auto prose = [](unsigned offset, std::string text) {
        return db::SectionProse{offset, {ir::BodyParagraph{{ir::TextInline{std::move(text)}}}}, {}, 1, "part.hpp"};
    };
    db::SynopsisDecl syn;
    syn.offset  = 1;
    syn.pending = {db::PendingItem{"demo.assign", 25, make_item("inline_member();", true)}};
    std::vector<db::DocEvent> events;
    events.emplace_back(std::move(syn));
    events.emplace_back(db::SectionOpen{100, 3, "demo.assign", "Assignment"});
    events.emplace_back(prose(110, "Leading."));
    events.emplace_back(db::ItemDecl{20, false, make_item("first();", true)});
    events.emplace_back(prose(130, "Between."));
    events.emplace_back(db::ItemDecl{30, false, make_item("second();", true)});
    events.emplace_back(prose(150, "Trailing."));
    const auto result = db::build_tree(events);
    CHECK(result.diagnostics.empty());
    REQUIRE(result.document.nodes.size() == 1);
    const auto& children = std::get<ir::Section>(result.document.nodes.front()).children;
    const auto  label    = [](const ir::Node& node) {
        const auto& item = std::get<ir::SpecItem>(node);
        if (!item.decl.signatures.empty())
            return item.decl.signatures.front().text;
        return std::get<ir::TextInline>(std::get<ir::BodyParagraph>(item.descr.leading.front()).text.front()).text;
    };
    const std::vector<std::string> order = children | std::views::transform(label) | std::ranges::to<std::vector>();
    CHECK(order ==
          std::vector<std::string>{"Leading.", "first();", "inline_member();", "Between.", "second();", "Trailing."});
}

// A detached `\verbatim-itemdecl` item has no declaration to be placed by
// either: it takes the place of what follows it, and after everything else
// where nothing does.
TEST_CASE("build_tree - a detached item stands where it is written among out-of-line items") {
    const auto detached = [](unsigned offset, std::string text) {
        db::ItemDecl out{offset, false, make_item(std::move(text), true)};
        out.detached = true;
        return out;
    };
    std::vector<db::DocEvent> events;
    events.emplace_back(db::SectionOpen{100, 3, "demo.cons", "Constructors"});
    events.emplace_back(detached(110, "leading();"));
    events.emplace_back(db::ItemDecl{20, false, make_item("first();", true)});
    events.emplace_back(detached(130, "between();"));
    events.emplace_back(db::ItemDecl{30, false, make_item("second();", true)});
    events.emplace_back(detached(150, "trailing();"));
    const auto result = db::build_tree(events);
    REQUIRE(result.document.nodes.size() == 1);
    const auto& children = std::get<ir::Section>(result.document.nodes.front()).children;
    const auto  label = [](const ir::Node& node) { return std::get<ir::SpecItem>(node).decl.signatures.front().text; };
    const std::vector<std::string> order = children | std::views::transform(label) | std::ranges::to<std::vector>();
    CHECK(order == std::vector<std::string>{"leading();", "first();", "between();", "second();", "trailing();"});
}

TEST_CASE("build_tree - detached prose after a section fence reports its source") {
    std::vector<db::DocEvent> events{
        db::SectionOpen{1, 3, "demo.general", "General"},
        db::SectionClose{"demo.general", 3, "part.hpp"},
        db::SectionProse{4, {ir::BodyParagraph{{ir::TextInline{"Unplaced prose."}}}}, {}, 12, "part.hpp"},
    };
    const auto result = db::build_tree(events);
    REQUIRE(result.diagnostics.size() == 1);
    CHECK(result.diagnostics.front().severity == Severity::Error);
    CHECK(result.diagnostics.front().line == 12);
    CHECK(result.diagnostics.front().file == "part.hpp");
    CHECK(result.diagnostics.front().message == "detached prose requires an open section");
    REQUIRE(result.document.nodes.size() == 1);
    CHECK(std::get<ir::Section>(result.document.nodes.front()).children.empty());
}

TEST_CASE("group_pending_items - named and adjacent overloads group within their class and target") {
    std::vector<db::PendingItem> pending;
    auto                         primary = db::PendingItem{"widget.ctor", 10, make_item("widget();", true)};
    primary.group_id                     = "ctors";
    primary.grouping_scope               = "widget";
    pending.push_back(std::move(primary));
    auto other           = db::PendingItem{"widget.ctor", 20, make_item("size();", true)};
    other.grouping_scope = "widget";
    pending.push_back(std::move(other));
    auto named           = db::PendingItem{"widget.ctor", 30, make_item("widget(int);", false)};
    named.also_target    = "ctors";
    named.grouping_scope = "widget";
    pending.push_back(std::move(named));
    auto adjacent           = db::PendingItem{"widget.ctor", 40, make_item("widget(long);", false)};
    adjacent.wants_join     = true;
    adjacent.grouping_scope = "widget";
    pending.push_back(std::move(adjacent));
    const auto grouped = db::group_pending_items(std::move(pending));
    REQUIRE(grouped.size() == 2);
    CHECK(std::get<ir::SpecItem>(grouped.front().item).decl.signatures.size() == 3);
    CHECK(grouped.front().offset == 10);
}

TEST_CASE("group_pending_items - a different class or target cannot supply a primary") {
    auto primary            = db::PendingItem{"widget.ctor", 10, make_item("widget();", true)};
    primary.group_id        = "ctors";
    primary.grouping_scope  = "widget";
    auto follower           = db::PendingItem{"widget.ctor", 20, make_item("other();", true)};
    follower.also_target    = "ctors";
    follower.grouping_scope = "other";
    std::vector<db::Diagnostic> findings;
    const auto                  grouped = db::group_pending_items({primary, follower}, &findings);
    CHECK(grouped.size() == 2);
    REQUIRE(findings.size() == 1);
    CHECK(findings.front().message.find("no preceding") != std::string::npos);
    follower.grouping_scope = "widget";
    follower.stable         = "other.ctor";
    findings.clear();
    CHECK(db::group_pending_items({primary, follower}, &findings).size() == 2);
    CHECK(findings.size() == 1);
}

TEST_CASE("group_pending_items - routed and ordinary streams group independently") {
    db::SynopsisDecl synopsis;
    synopsis.offset             = 1;
    synopsis.synopsis.code.text = "class widget {};";
    auto primary                = db::PendingItem{"widget.ops", 2, make_item("void f();", true)};
    primary.group_id            = "routed";
    auto follower               = db::PendingItem{"widget.ops", 4, make_item("void f(int);", false)};
    follower.also_target        = "routed";
    synopsis.pending            = {primary, follower};
    std::vector<db::DocEvent> events{synopsis,
                                     db::SectionOpen{10, 1, "widget.ops", "Operations"},
                                     db::ItemDecl{3, false, make_item("void g();", true)},
                                     db::ItemDecl{5, true, make_item("void g(int);", false)}};
    const auto                result  = db::build_tree(events);
    const auto&               section = std::get<ir::Section>(result.document.nodes.back());
    REQUIRE(section.children.size() == 2);
    CHECK(std::get<ir::SpecItem>(section.children.front()).decl.signatures.size() == 2);
    CHECK(std::get<ir::SpecItem>(section.children.back()).decl.signatures.size() == 2);
}
