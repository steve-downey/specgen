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
    CHECK(items[0].shown == "c: `c(cv int*)` holds the placeholder `cv` in the draft");
}

TEST_CASE("insert_members - a detached item goes at its place in its group's section, once") {
    // The second and third items of [c.ctor], the draft having one before them.
    const std::vector<split_inline::Detached> items{
        {"c.ctor",
         "//! \\asdraft\n//! \\verbatim-itemdecl\n//! c(cv int* p);\n",
         1,
         "c: `c(cv int*)` holds `cv`",
         0,
         1,
         0},
        {"c.none",
         "//! \\asdraft\n//! \\verbatim-itemdecl\n//! void f(see below);\n",
         1,
         "c: `void f(see below)` holds `see below` in the draft",
         0,
         2,
         2},
    };
    constexpr std::string_view                 text = "class c {\n"
                                                      "};\n"
                                                      "\n"
                                                      "namespace n {\n"
                                                      "\n"
                                                      "// \\rSec3[c.ctor]{Constructors}\n"
                                                      "\n"
                                                      "inline c::c() {\n"
                                                      "}\n"
                                                      "\n"
                                                      "} // namespace n\n";
    const std::vector<split_inline::ClassBody> classes{whole(text.substr(0, text.find("namespace")), {})};
    const split_inline::Rewrite plan = split_inline::place_undeclared(text, classes, {}, {kDraft}, items);
    CHECK(plan.moved == 1);
    REQUIRE(plan.refusals.size() == 1);
    CHECK(plan.refusals[0].reason == "c: `void f(see below)` holds `see below` in the draft, and the header has no "
                                     "section [c.none] to write it in, so it is not written");
    const std::string written = split_inline::apply_edits(text, plan.edits);
    CHECK(written.ends_with("// \\rSec3[c.ctor]{Constructors}\n"
                            "\n"
                            "inline c::c() {\n"
                            "}\n"
                            "\n"
                            "//! \\asdraft\n"
                            "//! \\verbatim-itemdecl\n"
                            "//! c(cv int* p);\n"
                            "\n"
                            "} // namespace n\n"));
    // What is there already is not written again.
    CHECK(split_inline::place_undeclared(written, classes, {}, {kDraft}, {items[0]}).edits.empty());

    // With nothing before it in the draft it heads the section.
    split_inline::Detached first       = items[0];
    first.item                         = 0;
    const split_inline::Rewrite headed = split_inline::place_undeclared(text, classes, {}, {kDraft}, {first});
    CHECK(split_inline::apply_edits(text, headed.edits)
              .contains("// \\rSec3[c.ctor]{Constructors}\n\n//! \\asdraft\n//! \\verbatim-itemdecl\n"));
}

TEST_CASE("insert_members - a class with no member function takes the draft's, when it is asked to") {
    constexpr std::string_view source = "class c {\n  public:\n};\n";
    // As built for `conform --insert`, a class with nothing has nothing to place by.
    CHECK(split_inline::insert_members(source, {whole(source, {})}, {kDraft}).edits.empty());

    const split_inline::Rewrite plan =
        split_inline::insert_members(source, {whole(source, {})}, {kDraft}, /*stubs=*/false, /*fill_empty=*/true);
    CHECK(plan.refusals.empty());
    CHECK(plan.moved == 6);
    CHECK(inserted(source, plan) == "class c {\n"
                                    "  public:\n"
                                    "    // \\ref{c.ctor}, constructors\n"
                                    "    c();\n"
                                    "    explicit c(int);\n"
                                    "    c(const c&) = delete;\n"
                                    "\n"
                                    "    // \\ref{c.observe}, observers\n"
                                    "    bool has_value() const;\n"
                                    "    int value() const;\n"
                                    "\n"
                                    "    // \\ref{c.mod}, modifiers\n"
                                    "    void reset();\n"
                                    "};\n");
}

TEST_CASE("insert_members - a declaration that does not parse where it is written is left out, as one that is "
          "not C++") {
    constexpr std::string_view  source = "class c {\n  public:\n};\n";
    split_inline::DraftSynopsis draft  = kDraft;
    draft.unparsed.push_back({"int value() const", "unknown type name 'int'"});
    const split_inline::Rewrite plan =
        split_inline::insert_members(source, {whole(source, {})}, {draft}, /*stubs=*/false, /*fill_empty=*/true);
    CHECK(plan.moved == 5);
    REQUIRE(plan.refusals.size() == 1);
    CHECK(plan.refusals[0].reason == "c: `int value() const` does not parse in the class as it is written here "
                                     "(unknown type name 'int'), so it is not inserted");
}

TEST_CASE("class_shell - the head, an access specifier and the aliases, as the draft writes them") {
    std::string                 text = "namespace std {\n"
                                       "  // a comment above the head\n"
                                       "  template<class T, class A = int>\n"
                                       "  class c : public base<T> {\n"
                                       "  public:\n"
                                       "    using value_type     = T;\n"
                                       "    using iterator       = implementation-defined;  // see [c.iter]\n"
                                       "    using const_iterator = iterator;\n"
                                       "    template<class U>\n"
                                       "      using rebind = c<U>;\n"
                                       "\n"
                                       "    // [c.ctor], constructors\n"
                                       "    c();\n"
                                       "  private:\n"
                                       "    using hidden = int;\n"
                                       "  };\n"
                                       "}";
    const std::size_t           at   = text.find("implementation-defined");
    split_inline::DraftSynopsis draft{"c", {text, {{at, at + 22, ir::SpanKind::ImplDefined, {}}}}, {}};
    draft.unparsed.push_back({"using const_iterator = iterator", "unknown type name 'iterator'"});
    const split_inline::Shell shell = split_inline::class_shell(draft);
    CHECK(shell.text == "template<class T, class A = int> class c : public base<T> {\n"
                        "  public:\n"
                        "    using value_type = T;\n"
                        "    template<class U> using rebind = c<U>;\n"
                        "};\n");
    REQUIRE(shell.reports.size() == 2);
    CHECK(shell.reports[0] == "c: `using iterator = implementation-defined` holds `implementation-defined` in the "
                              "draft, so it is not written");
    CHECK(shell.reports[1] == "c: `using const_iterator = iterator` does not parse in the class as it is written "
                              "here (unknown type name 'iterator'), so it is not written");
}

TEST_CASE("class_shell - a struct has no access specifier, and a head that is not C++ is no class") {
    const split_inline::DraftSynopsis plain{"s", {"namespace std {\n  struct s {\n    int f();\n  };\n}", {}}, {}};
    CHECK(split_inline::class_shell(plain).text == "struct s {\n};\n");

    std::string                       text = "namespace std {\n  template<class R>\n  class c<R() cv> {\n  };\n}";
    const std::size_t                 at   = text.find("cv");
    const split_inline::DraftSynopsis odd{"c", {text, {{at, at + 2, ir::SpanKind::Placeholder, "cv"}}}, {}};
    const split_inline::Shell         shell = split_inline::class_shell(odd);
    CHECK(shell.text.empty());
    REQUIRE(shell.reports.size() == 1);
    CHECK(shell.reports[0] ==
          "c: the head of the class holds the placeholder `cv` in the draft, so the class is not written");
}

TEST_CASE("insert_members - the declarations of one item of the draft's that are not C++ are one detached item") {
    std::string                 text = "class c {\npublic:\n  // [c.iter], iterators\n  iterator begin();\n"
                                       "  const_iterator begin() const;\n  iterator end();\n};";
    split_inline::DraftSynopsis draft{"c", {text, {}}, {}};
    draft.items   = {{"iterator begin();", {}}, {"const_iterator begin() const;", {}}, {"iterator end();", {}}};
    draft.item_of = {0, 0, 1};
    // None parses in the class: its types are the implementation's.
    draft.unparsed = {{"iterator begin()", "unknown type name 'iterator'"},
                      {"const_iterator begin() const", "unknown type name 'const_iterator'"},
                      {"iterator end()", "unknown type name 'iterator'"}};
    constexpr std::string_view                 source = "class c {\n    c();\n};\n";
    const std::vector<split_inline::ClassBody> classes{whole(source, {"c();"})};
    const std::vector<split_inline::Detached>  items = split_inline::verbatim_items(source, classes, {draft});
    REQUIRE(items.size() == 2);
    CHECK(items[0].block == "//! \\asdraft\n//! \\verbatim-itemdecl\n//! iterator begin();\n"
                            "//! const_iterator begin() const;\n");
    CHECK(items[1].block == "//! \\asdraft\n//! \\verbatim-itemdecl\n//! iterator end();\n");
}

TEST_CASE("insert_members - an item with a declaration that is not C++ is detached whole") {
    // One item of the draft's describes both; `cv` is in the second alone.
    std::string       text = "class c {\npublic:\n  // [c.ctor], constructors\n  c();\n  c(int);\n  c(cv int*);\n};";
    const std::size_t at   = text.find("cv");
    split_inline::DraftSynopsis draft{"c", {text, {{at, at + 2, ir::SpanKind::Placeholder, {}}}}, {}};
    draft.items                                       = {{"c(int n);", {}}, {"c(cv int* p);", {}}};
    draft.item_of                                     = {0, 0};
    constexpr std::string_view                 source = "class c {\n  public:\n    c();\n};\n";
    const std::vector<split_inline::ClassBody> classes{whole(source, {"c();"})};

    // The one that is C++ is declared in the class, with no stub and no
    // marker: the detached item describes it.
    const split_inline::Rewrite plan = split_inline::insert_members(source, classes, {draft}, /*stubs=*/true);
    CHECK(plan.refusals.empty());
    CHECK(inserted(source, plan) == "class c {\n  public:\n    c();\n    c(int);\n};\n");
    const std::vector<split_inline::Detached> items = split_inline::verbatim_items(source, classes, {draft});
    REQUIRE(items.size() == 1);
    CHECK(items[0].block == "//! \\asdraft\n//! \\verbatim-itemdecl\n//! c(int n);\n//! c(cv int* p);\n");
    CHECK(items[0].shown == "c: `c(cv int*)` holds the placeholder `cv` in the draft");
}
