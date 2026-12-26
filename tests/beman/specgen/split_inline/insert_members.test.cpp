// tests/beman/specgen/split_inline/insert_members.test.cpp        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/insert_members.hpp>
#include <beman/specgen/split_inline/insert_members.hpp> // Re-inclusion verification

#include <beman/specgen/ir.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ir           = beman::specgen::ir;
namespace split_inline = beman::specgen::split_inline;

namespace {

// The class `c` of `source`, with a member function at each of `functions`,
// each a declaration on one line that ends with its line.
split_inline::ClassBody whole(std::string_view source, const std::vector<std::string_view>& functions) {
    split_inline::ClassBody body;
    body.name        = "c";
    body.line        = 1;
    body.begin       = static_cast<unsigned>(source.find('{') + 1);
    body.end         = static_cast<unsigned>(source.rfind('}'));
    std::size_t from = body.begin;
    for (const std::string_view function : functions) { // test fixture
        from = source.find(function, from);
        REQUIRE(from != std::string_view::npos);
        body.functions.push_back(static_cast<unsigned>(from));
        body.function_ends.push_back(static_cast<unsigned>(source.find('\n', from) - 1));
        from += function.size();
    }
    return body;
}

constexpr std::string_view kSynopsis = "namespace std {\n"
                                       "  class c {\n"
                                       "  public:\n"
                                       "    // [c.ctor], constructors\n"
                                       "    c();\n"
                                       "    explicit c(int);\n"
                                       "    c(const c&) = delete;\n"
                                       "\n"
                                       "    // [c.observe], observers\n"
                                       "    bool has_value() const;\n"
                                       "    int value() const;\n"
                                       "\n"
                                       "    // [c.mod], modifiers\n"
                                       "    void reset();\n"
                                       "\n"
                                       "  private:\n"
                                       "    void helper();\n"
                                       "  };\n"
                                       "  void swap(c&, c&);\n"
                                       "}";

const split_inline::DraftSynopsis kDraft{"c", {std::string(kSynopsis), {}}, {}};

std::string inserted(std::string_view source, const split_inline::Rewrite& plan) {
    return split_inline::apply_edits(source, plan.edits);
}

} // namespace

TEST_CASE("insert_members - after the member before it, above the first of its own group, or under a new heading") {
    constexpr std::string_view  source = "class c {\n"
                                         "  public:\n"
                                         "    c();\n"
                                         "\n"
                                         "    // The value.\n"
                                         "    int value() const;\n"
                                         "};\n";
    const split_inline::Rewrite plan =
        split_inline::insert_members(source, {whole(source, {"c();", "int value"})}, {kDraft});
    // Four of the draft's public members are missing. The private one and
    // the function after the class are not the class's to have.
    CHECK(plan.moved == 4);
    CHECK(plan.refusals.empty());
    CHECK(inserted(source, plan) == "class c {\n"
                                    "  public:\n"
                                    "    c();\n"
                                    "    explicit c(int);\n"
                                    "    c(const c&) = delete;\n"
                                    "\n"
                                    "    bool has_value() const;\n"
                                    "    // The value.\n"
                                    "    int value() const;\n"
                                    "\n"
                                    "    // \\ref{c.mod}, modifiers\n"
                                    "    void reset();\n"
                                    "};\n");
}

TEST_CASE("insert_members - a class with all the draft's members gets nothing") {
    constexpr std::string_view  source = "class c {\n"
                                         "    c();\n"
                                         "    explicit c(int);\n"
                                         "    c(const c&) = delete;\n"
                                         "    bool has_value() const;\n"
                                         "    int value() const;\n"
                                         "    void reset();\n"
                                         "};\n";
    const split_inline::Rewrite plan   = split_inline::insert_members(
        source,
        {whole(source, {"c();", "explicit c(int);", "c(const c&)", "bool has_value", "int value", "void reset"})},
        {kDraft});
    CHECK(plan.edits.empty());
    CHECK(plan.refusals.empty());
}

TEST_CASE("insert_members - what is not C++ in the draft, or has nothing to be placed by, is reported") {
    // `see below` in the second declaration, as the importer marks it.
    std::string                 text = "class c {\npublic:\n  // [c.ctor], constructors\n  c();\n  c(see below);\n"
                                       "  // [c.observe], observers\n  bool has_value() const;\n};";
    const std::size_t           at   = text.find("see below");
    split_inline::DraftSynopsis draft{"c", {text, {{at, at + 9, ir::SpanKind::SeeBelow, {}}}}, {}};
    constexpr std::string_view  source = "class c {\n    bool has_value() const;\n};\n";
    const split_inline::Rewrite plan =
        split_inline::insert_members(source, {whole(source, {"bool has_value"})}, {draft});
    CHECK(plan.edits.empty());
    REQUIRE(plan.refusals.size() == 2);
    CHECK(plan.refusals[0].reason ==
          "c: `c()` has no member of its group in the class to be placed by, so it is not inserted");
    CHECK(plan.refusals[1].reason == "c: `c(see below)` holds `see below` in the draft, so it is not inserted");
}

TEST_CASE("insert_members - with stubs, a member the draft describes is written as a marked definition") {
    // The draft's items describe `explicit c(int)`, the deleted copy and
    // `reset`; `has_value` has no item.
    split_inline::DraftSynopsis draft = kDraft;
    draft.items = {{"explicit c(int);", {}}, {"c(const c&) = delete;", {}}, {"void reset();", {}}};
    constexpr std::string_view  source = "class c {\n"
                                         "  public:\n"
                                         "    c();\n"
                                         "    int value() const;\n"
                                         "};\n";
    const split_inline::Rewrite plan =
        split_inline::insert_members(source, {whole(source, {"c();", "int value"})}, {draft}, /*stubs=*/true);
    CHECK(inserted(source, plan) == "class c {\n"
                                    "  public:\n"
                                    "    c();\n"
                                    "    //! \\asdraft\n"
                                    "    explicit c(int) { std::unreachable(); }\n"
                                    "    //! \\asdraft\n"
                                    "    c(const c&) = delete;\n"
                                    "    bool has_value() const;\n"
                                    "    int value() const;\n"
                                    "\n"
                                    "    // \\ref{c.mod}, modifiers\n"
                                    "    //! \\asdraft\n"
                                    "    void reset() { std::unreachable(); }\n"
                                    "};\n");
}

TEST_CASE("insert_members - a described declaration that is not C++ is a detached item of the draft's") {
    // `cv` in the second constructor, as the importer marks a placeholder.
    std::string                 text = "class c {\npublic:\n  // [c.ctor], constructors\n  c();\n  c(cv int*);\n};";
    const std::size_t           at   = text.find("cv");
    split_inline::DraftSynopsis draft{"c", {text, {{at, at + 2, ir::SpanKind::Placeholder, {}}}}, {}};
    draft.items                                       = {{"c(cv int* p);", {}}};
    constexpr std::string_view                 source = "class c {\n    c();\n};\n";
    const std::vector<split_inline::ClassBody> classes{whole(source, {"c();"})};

    // The insert pass leaves it to the detached items, and says nothing.
    CHECK(split_inline::insert_members(source, classes, {draft}, /*stubs=*/true).refusals.empty());
    const std::vector<split_inline::Detached> items = split_inline::verbatim_items(source, classes, {draft});
    REQUIRE(items.size() == 1);
    CHECK(items[0].stable == "c.ctor");
    CHECK(items[0].block == "//! \\asdraft\n//! \\verbatim-itemdecl\n//! c(cv int* p);\n");
    CHECK(items[0].shown == "c: `c(cv int*)` holds the placeholder `cv`");
}

TEST_CASE("insert_members - a detached item goes at the end of its group's section, once") {
    const std::vector<split_inline::Detached> items{
        {"c.ctor", "//! \\asdraft\n//! \\verbatim-itemdecl\n//! c(cv int* p);\n", 1, "c: `c(cv int*)` holds `cv`"},
        {"c.none",
         "//! \\asdraft\n//! \\verbatim-itemdecl\n//! void f(see below);\n",
         1,
         "c: `void f(see below)` holds `see below`"},
    };
    constexpr std::string_view  text = "namespace n {\n"
                                       "\n"
                                       "// \\rSec3[c.ctor]{Constructors}\n"
                                       "\n"
                                       "inline c::c() {\n"
                                       "}\n"
                                       "\n"
                                       "} // namespace n\n";
    const split_inline::Rewrite plan = split_inline::place_detached(text, items);
    CHECK(plan.moved == 1);
    REQUIRE(plan.refusals.size() == 1);
    CHECK(plan.refusals[0].reason == "c: `void f(see below)` holds `see below` in the draft, and the header has no "
                                     "section for it to be written in, so it is not written");
    const std::string written = split_inline::apply_edits(text, plan.edits);
    CHECK(written == "namespace n {\n"
                     "\n"
                     "// \\rSec3[c.ctor]{Constructors}\n"
                     "\n"
                     "inline c::c() {\n"
                     "}\n"
                     "\n"
                     "//! \\asdraft\n"
                     "//! \\verbatim-itemdecl\n"
                     "//! c(cv int* p);\n"
                     "\n"
                     "} // namespace n\n");
    // What is there already is not written again.
    CHECK(split_inline::place_detached(written, {items[0]}).edits.empty());
}
