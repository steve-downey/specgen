// tests/beman/specgen/split_inline/group_headings.test.cpp        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/group_headings.hpp>
#include <beman/specgen/split_inline/group_headings.hpp> // Re-inclusion verification

#include <beman/specgen/ir.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace split_inline = beman::specgen::split_inline;

namespace {

// The class `c` of `source`, with a member function at each of `functions`:
// what begins a declaration, each found once and in order.
split_inline::ClassBody
whole(std::string_view source, const std::vector<std::string_view>& functions, std::string name = "c") {
    split_inline::ClassBody body;
    body.name        = std::move(name);
    body.line        = 1;
    body.begin       = static_cast<unsigned>(source.find('{') + 1);
    body.end         = static_cast<unsigned>(source.rfind('}'));
    std::size_t from = body.begin;
    for (const std::string_view function : functions) { // test fixture
        from = source.find(function, from);
        REQUIRE(from != std::string_view::npos);
        body.functions.push_back(static_cast<unsigned>(from));
        from += function.size();
    }
    return body;
}

const split_inline::DraftSynopsis kDraft{"c",
                                         {"namespace std {\n"
                                          "  class c {\n"
                                          "  public:\n"
                                          "    // [c.ctor], constructors\n"
                                          "    c();\n"
                                          "    explicit c(int);\n"
                                          "\n"
                                          "    // [c.observe], observers\n"
                                          "    bool has_value() const;\n"
                                          "    int value() const;\n"
                                          "\n"
                                          "  private:\n"
                                          "    void helper();\n"
                                          "  };\n"
                                          "}",
                                          {}}};

} // namespace

TEST_CASE("group_headings - a heading above the first member of each of the draft's groups") {
    constexpr std::string_view    source = "class c {\n"
                                           "  public:\n"
                                           "    c();\n"
                                           "    explicit c(int);\n"
                                           "    void mine();\n"
                                           "    bool has_value() const;\n"
                                           "    int  value() const { return 0; }\n"
                                           "\n"
                                           "  private:\n"
                                           "    void helper();\n"
                                           "};\n";
    const split_inline::ClassBody body =
        whole(source, {"c();", "explicit c(int);", "void mine();", "bool has_value", "int  value", "void helper"});
    const split_inline::Rewrite plan = split_inline::head_groups(source, {body}, {kDraft});
    CHECK(plan.moved == 2);
    CHECK(plan.refusals.empty());
    // The header's own member and the draft's ungrouped one get no heading;
    // a heading after a member is set apart by a blank line.
    CHECK(split_inline::apply_edits(source, plan.edits) == "class c {\n"
                                                           "  public:\n"
                                                           "    // \\ref{c.ctor}, constructors\n"
                                                           "    c();\n"
                                                           "    explicit c(int);\n"
                                                           "    void mine();\n"
                                                           "\n"
                                                           "    // \\ref{c.observe}, observers\n"
                                                           "    bool has_value() const;\n"
                                                           "    int  value() const { return 0; }\n"
                                                           "\n"
                                                           "  private:\n"
                                                           "    void helper();\n"
                                                           "};\n");
}

TEST_CASE("group_headings - the heading goes over the comment lines above the member") {
    constexpr std::string_view  source = "class c {\n"
                                         "  public:\n"
                                         "    using t = int;\n"
                                         "    //! \\brief Makes one.\n"
                                         "    // And a remark.\n"
                                         "    c();\n"
                                         "};\n";
    const split_inline::Rewrite plan   = split_inline::head_groups(source, {whole(source, {"c();"})}, {kDraft});
    CHECK(split_inline::apply_edits(source, plan.edits) == "class c {\n"
                                                           "  public:\n"
                                                           "    using t = int;\n"
                                                           "\n"
                                                           "    // \\ref{c.ctor}, constructors\n"
                                                           "    //! \\brief Makes one.\n"
                                                           "    // And a remark.\n"
                                                           "    c();\n"
                                                           "};\n");
}

TEST_CASE("group_headings - a member away from its group is reported and stays") {
    constexpr std::string_view  source = "class c {\n"
                                         "  public:\n"
                                         "    c();\n"
                                         "    bool has_value() const;\n"
                                         "    explicit c(int);\n"
                                         "};\n";
    const split_inline::Rewrite plan =
        split_inline::head_groups(source, {whole(source, {"c();", "bool has_value", "explicit c(int);"})}, {kDraft});
    CHECK(plan.moved == 2);
    REQUIRE(plan.refusals.size() == 1);
    CHECK(plan.refusals[0].line == 5);
    CHECK(plan.refusals[0].reason ==
          "`explicit c(int)` is in the draft's group `constructors` ([c.ctor]), and is not with it");
    CHECK(split_inline::apply_edits(source, plan.edits) == "class c {\n"
                                                           "  public:\n"
                                                           "    // \\ref{c.ctor}, constructors\n"
                                                           "    c();\n"
                                                           "\n"
                                                           "    // \\ref{c.observe}, observers\n"
                                                           "    bool has_value() const;\n"
                                                           "    explicit c(int);\n"
                                                           "};\n");
}

TEST_CASE("group_headings - a heading the class has is the author's, and nothing is written twice") {
    constexpr std::string_view    source = "class c {\n"
                                           "  public:\n"
                                           "    // \\ref{c.ctor}, constructors\n"
                                           "    c();\n"
                                           "\n"
                                           "    bool has_value() const;\n"
                                           "};\n";
    const split_inline::ClassBody body   = whole(source, {"c();", "bool has_value"});
    const split_inline::Rewrite   plan   = split_inline::head_groups(source, {body}, {kDraft});
    CHECK(plan.moved == 1);
    const std::string once = split_inline::apply_edits(source, plan.edits);
    CHECK(once == "class c {\n"
                  "  public:\n"
                  "    // \\ref{c.ctor}, constructors\n"
                  "    c();\n"
                  "\n"
                  "    // \\ref{c.observe}, observers\n"
                  "    bool has_value() const;\n"
                  "};\n");
    // A fixed point: the second run finds both headings there.
    const split_inline::Rewrite again =
        split_inline::head_groups(once, {whole(once, {"c();", "bool has_value"})}, {kDraft});
    CHECK(again.moved == 0);
    CHECK(again.edits.empty());
}

TEST_CASE("group_headings - a class the draft has no synopsis of is left alone") {
    constexpr std::string_view  source = "class d {\n    d();\n};\n";
    const split_inline::Rewrite plan   = split_inline::head_groups(source, {whole(source, {"d();"}, "d")}, {kDraft});
    CHECK(plan.edits.empty());
    CHECK(plan.refusals.empty());
}

TEST_CASE("class_arguments - the template arguments a class's head gives its name") {
    constexpr std::string_view text = "namespace std {\n"
                                      "  template<class T> class optional;\n"
                                      "  template<class T>\n"
                                      "  class optional<T &> {\n"
                                      "  public:\n"
                                      "    optional<T&>& operator=(const optional<T&>&);\n"
                                      "  };\n"
                                      "  template<class T> struct hash<optional<T>> : base {\n"
                                      "  };\n"
                                      "  class plain final {\n"
                                      "  };\n"
                                      "}";
    // The forward declaration is no definition.
    CHECK(split_inline::class_arguments(text, "optional") == "<T&>");
    CHECK(split_inline::class_arguments(text, "hash") == "<optional<T>>");
    CHECK(split_inline::class_arguments(text, "plain").empty());
    CHECK(split_inline::class_arguments(text, "absent").empty());
}

TEST_CASE("draft_of - a partial specialization is not the class template") {
    const std::vector<split_inline::DraftSynopsis> drafts{
        {"optional", {"template<class T> class optional {\n  void f();\n};", {}}, {}},
        {"optional", {"template<class T> class optional<T&> {\n  void g();\n};", {}}, {}},
    };
    constexpr std::string_view source = "template <class T> class optional {\n    void f();\n};\n"
                                        "template <class T> class optional<T&> {\n    void g();\n};\n"
                                        "template <class T> class optional<T*> {\n    void h();\n};\n";
    const auto                 body   = [&](std::string_view member) {
        split_inline::ClassBody out;
        out.name  = "optional";
        out.begin = static_cast<unsigned>(source.rfind('{', source.find(member)) + 1);
        out.end   = static_cast<unsigned>(source.find("};", out.begin));
        return out;
    };
    CHECK(split_inline::draft_of(drafts, source, body("void f")) == &drafts[0]);
    CHECK(split_inline::draft_of(drafts, source, body("void g")) == &drafts[1]);
    CHECK(split_inline::draft_of(drafts, source, body("void h")) == nullptr);
}

TEST_CASE("draft_of - a head that holds a placeholder is of each specialization without its own") {
    const std::string head = "template<class R, class... ArgTypes>\n"
                             "class function_ref<R(ArgTypes...) cv noexcept(noex)> {\n  void f();\n};";
    const auto        at   = [&](std::string_view word) {
        const std::size_t begin = head.find(word);
        return beman::specgen::ir::Span{begin, begin + word.size(), beman::specgen::ir::SpanKind::Placeholder, {}};
    };
    const std::vector<split_inline::DraftSynopsis> drafts{
        {"function_ref", {head, {at("cv"), at("noex)")}}, {}},
        {"function_ref", {"template<class R> class function_ref<R() const> {\n  void g();\n};", {}}, {}},
    };
    CHECK(split_inline::head_is_pattern(drafts[0].code, "function_ref"));
    CHECK_FALSE(split_inline::head_is_pattern(drafts[1].code, "function_ref"));

    constexpr std::string_view source = "template <class S> class function_ref;\n"
                                        "template <class R> class function_ref<R()> {\n    void f();\n};\n"
                                        "template <class R> class function_ref<R() const> {\n    void g();\n};\n";
    const auto                 body   = [&](std::string_view member) {
        split_inline::ClassBody out;
        out.name  = "function_ref";
        out.begin = static_cast<unsigned>(source.rfind('{', source.find(member)) + 1);
        return out;
    };
    CHECK(split_inline::draft_of(drafts, source, body("void f")) == &drafts[0]);
    CHECK(split_inline::draft_of(drafts, source, body("void g")) == &drafts[1]);
}
