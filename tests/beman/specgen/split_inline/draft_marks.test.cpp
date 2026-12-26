// tests/beman/specgen/split_inline/draft_marks.test.cpp           -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/draft_marks.hpp>
#include <beman/specgen/split_inline/draft_marks.hpp> // Re-inclusion verification

#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace split_inline = beman::specgen::split_inline;

namespace {

unsigned at(std::string_view source, std::string_view what, std::size_t from = 0) {
    const std::size_t found = source.find(what, from);
    REQUIRE(found != std::string_view::npos);
    return static_cast<unsigned>(found);
}

// The draft: three members with items, and one the synopsis only declares.
const split_inline::DraftSynopsis kDraft{"c",
                                         {"class c {\n"
                                          "public:\n"
                                          "  // [c.ctor], constructors\n"
                                          "  c();\n"
                                          "  explicit c(int);\n"
                                          "  // [c.observe], observers\n"
                                          "  bool has_value() const;\n"
                                          "  int value() const;\n"
                                          "};",
                                          {}},
                                         {{"c();", {}}, {"explicit c(int);", {}}, {"bool has_value() const;", {}}}};

constexpr std::string_view kSource = "class c {\n"
                                     "  public:\n"
                                     "    c();\n"
                                     "    explicit c(int);\n"
                                     "    bool has_value() const;\n"
                                     "    int  value() const;\n"
                                     "    void mine();\n"
                                     "};\n"
                                     "\n"
                                     "// A remark.\n"
                                     "inline c::c() {}\n"
                                     "\n"
                                     "//! \\effects Nothing.\n"
                                     "inline c::c(int) {}\n"
                                     "\n"
                                     "inline int c::value() const { return 0; }\n"
                                     "\n"
                                     "inline void c::mine() {}\n";

split_inline::ClassBody body_of(std::string_view source) {
    split_inline::ClassBody body;
    body.name      = "c";
    body.line      = 1;
    body.begin     = at(source, "{") + 1;
    body.end       = at(source, "};");
    body.functions = {at(source, "c();"),
                      at(source, "explicit c(int);"),
                      at(source, "bool has_value"),
                      at(source, "int  value"),
                      at(source, "void mine")};
    return body;
}

// A definition from `first` to the brace that closes it, of the member
// declared at `declared`.
split_inline::MemberDefinition definition(std::string_view source, std::string_view first, std::string_view declared) {
    const unsigned begin = at(source, first);
    return {begin, at(source, "}", begin) + 1, at(source, declared)};
}

} // namespace

TEST_CASE("draft_marks - a described member's definition is marked, and a docblock is left") {
    const std::vector<split_inline::MemberDefinition> definitions{
        definition(kSource, "inline c::c() {}", "c();"),
        definition(kSource, "inline c::c(int)", "c(int);"),
        definition(kSource, "inline int c::value", "int  value"),
        definition(kSource, "inline void c::mine", "mine();"),
    };
    const split_inline::Rewrite plan = split_inline::mark_as_draft(kSource, {body_of(kSource)}, definitions, {kDraft});
    // The default constructor is marked, under its comment. The converting
    // one has a docblock. `value` has no item in the draft and `mine` is not
    // in the draft at all. `has_value` has an item and no definition.
    CHECK(plan.moved == 1);
    REQUIRE(plan.refusals.size() == 1);
    CHECK(plan.refusals[0].line == 5);
    CHECK(plan.refusals[0].reason == "`bool has_value() const` is described in the draft, and has no definition in "
                                     "the header to write `\\asdraft` on");
    const std::string marked = split_inline::apply_edits(kSource, plan.edits);
    CHECK(marked.find("// A remark.\n//! \\asdraft\ninline c::c() {}\n") != std::string::npos);
    CHECK(marked.size() == kSource.size() + std::string_view("//! \\asdraft\n").size());

    // A fixed point: the marker is a docblock.
    const std::vector<split_inline::MemberDefinition> again{
        definition(marked, "inline c::c() {}", "c();"),
        definition(marked, "inline c::c(int)", "c(int);"),
    };
    CHECK(split_inline::mark_as_draft(marked, {body_of(marked)}, again, {kDraft}).moved == 0);
}

TEST_CASE("draft_marks - a defaulted member is marked in the class, and the others say why they are not") {
    constexpr std::string_view source  = "class c {\n"
                                         "    c() = default;\n"
                                         "    explicit c(int) {}\n"
                                         "    bool has_value() const;\n"
                                         "};\n";
    const auto                 body_in = [](std::string_view text) {
        split_inline::ClassBody body;
        body.name      = "c";
        body.begin     = at(text, "{") + 1;
        body.end       = at(text, "};");
        body.functions = {at(text, "c() ="), at(text, "explicit"), at(text, "bool")};
        return body;
    };
    const split_inline::Rewrite plan = split_inline::mark_as_draft(source, {body_in(source)}, {}, {kDraft});
    CHECK(plan.moved == 1);
    const std::string marked = split_inline::apply_edits(source, plan.edits);
    CHECK(marked == "class c {\n"
                    "    //! \\asdraft\n"
                    "    c() = default;\n"
                    "    explicit c(int) {}\n"
                    "    bool has_value() const;\n"
                    "};\n");
    REQUIRE(plan.refusals.size() == 2);
    CHECK(plan.refusals[0].reason == "`explicit c(int)` is described in the draft, and is defined in the class; "
                                     "`specgen header split` moves the definition out, where `\\asdraft` goes");
    CHECK(plan.refusals[1].line == 4);

    // A fixed point: the marker is a docblock.
    CHECK(split_inline::mark_as_draft(marked, {body_in(marked)}, {}, {kDraft}).moved == 0);
}

TEST_CASE("draft_marks - a draft with no items marks nothing") {
    const split_inline::DraftSynopsis none{"c", kDraft.code, {}};
    const split_inline::Rewrite       plan = split_inline::mark_as_draft(kSource, {body_of(kSource)}, {}, {none});
    CHECK(plan.edits.empty());
    CHECK(plan.refusals.empty());
}

TEST_CASE("join_items - the definitions of one item's declarations are one item, under one marker") {
    // The draft describes the two `get` in one item, const first.
    split_inline::DraftSynopsis draft{"c",
                                      {"class c {\n"
                                       "public:\n"
                                       "  // [c.observe], observers\n"
                                       "  const int* get() const;\n"
                                       "  int* get();\n"
                                       "  void set();\n"
                                       "};",
                                       {}},
                                      {{"const int* get() const;", {}}, {"int* get();", {}}, {"void set();", {}}}};
    draft.item_of                     = {0, 0, 1};
    constexpr std::string_view source = "class c {\n"
                                        "  public:\n"
                                        "    int*       get();\n"
                                        "    void       set();\n"
                                        "    const int* get() const;\n"
                                        "};\n"
                                        "\n"
                                        "//! \\asdraft\n"
                                        "inline int* c::get() { return nullptr; }\n"
                                        "\n"
                                        "//! \\asdraft\n"
                                        "inline void c::set() {}\n"
                                        "\n"
                                        "//! \\asdraft\n"
                                        "inline const int* c::get() const { return nullptr; }\n"
                                        "\n"
                                        "int after();\n";
    split_inline::ClassBody    body;
    body.name      = "c";
    body.line      = 1;
    body.begin     = at(source, "{") + 1;
    body.end       = at(source, "};");
    body.functions = {at(source, "int*       get"), at(source, "void       set"), at(source, "const int* get")};
    const std::vector<split_inline::MemberDefinition> definitions{
        definition(source, "inline int* c::get", "int*       get"),
        definition(source, "inline void c::set", "void       set"),
        definition(source, "inline const int* c::get", "const int* get"),
    };
    const split_inline::Rewrite plan = split_inline::join_items(source, {body}, definitions, {draft});
    CHECK(plan.moved == 1);
    const std::string joined = split_inline::apply_edits(source, plan.edits);
    CHECK(joined == "class c {\n"
                    "  public:\n"
                    "    int*       get();\n"
                    "    void       set();\n"
                    "    const int* get() const;\n"
                    "};\n"
                    "\n"
                    "//! \\asdraft\n"
                    "inline const int* c::get() const { return nullptr; }\n"
                    "\n"
                    "inline int* c::get() { return nullptr; }\n"
                    "\n"
                    "//! \\asdraft\n"
                    "inline void c::set() {}\n"
                    "\n"
                    "int after();\n");

    // A fixed point: the second has no marker of its own to join by.
    body.begin     = at(joined, "{") + 1;
    body.end       = at(joined, "};");
    body.functions = {at(joined, "int*       get"), at(joined, "void       set"), at(joined, "const int* get")};
    const std::vector<split_inline::MemberDefinition> again{
        definition(joined, "inline const int* c::get", "const int* get"),
        definition(joined, "inline int* c::get", "int*       get"),
        definition(joined, "inline void c::set", "void       set"),
    };
    CHECK(split_inline::join_items(joined, {body}, again, {draft}).edits.empty());
}

TEST_CASE("join_items - a docblock that says more than the marker is the author's, and stays") {
    split_inline::DraftSynopsis draft{"c",
                                      {"class c {\npublic:\n  const int* get() const;\n  int* get();\n};", {}},
                                      {{"const int* get() const;", {}}, {"int* get();", {}}}};
    draft.item_of                     = {0, 0};
    constexpr std::string_view source = "class c {\n"
                                        "    const int* get() const;\n"
                                        "    int*       get();\n"
                                        "};\n"
                                        "\n"
                                        "//! \\asdraft\n"
                                        "inline const int* c::get() const { return nullptr; }\n"
                                        "\n"
                                        "//! \\asdraft\n"
                                        "//! \\remarks Mine.\n"
                                        "inline int* c::get() { return nullptr; }\n";
    split_inline::ClassBody    body;
    body.name      = "c";
    body.begin     = at(source, "{") + 1;
    body.end       = at(source, "};");
    body.functions = {at(source, "const int* get"), at(source, "int*       get")};
    CHECK(split_inline::join_items(source,
                                   {body},
                                   {definition(source, "inline const int* c::get", "const int* get"),
                                    definition(source, "inline int* c::get", "int*       get")},
                                   {draft})
              .edits.empty());
}
