// tests/beman/specgen/split_inline/member_order.test.cpp          -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/member_order.hpp>
#include <beman/specgen/split_inline/member_order.hpp> // Re-inclusion verification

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

// The class `c` of `source`, with a member function at each of `functions`,
// each a declaration on one line that ends with its line.
split_inline::ClassBody whole(std::string_view source, const std::vector<std::string_view>& functions) {
    split_inline::ClassBody body;
    body.name  = "c";
    body.line  = 1;
    body.begin = static_cast<unsigned>(source.find('{') + 1);
    body.end   = static_cast<unsigned>(source.rfind('}'));
    for (const std::string_view function : functions) { // test fixture
        const std::size_t at = source.find(function);
        REQUIRE(at != std::string_view::npos);
        body.functions.push_back(static_cast<unsigned>(at));
        body.function_ends.push_back(static_cast<unsigned>(source.find('\n', at) - 1));
    }
    return body;
}

const split_inline::DraftSynopsis kDraft{"c",
                                         {"class c {\n"
                                          "public:\n"
                                          "  // [c.ctor], constructors\n"
                                          "  c();\n"
                                          "  explicit c(int);\n"
                                          "\n"
                                          "  // [c.observe], observers\n"
                                          "  bool has_value() const;\n"
                                          "  int value() const;\n"
                                          "};",
                                          {}},
                                         {}};

} // namespace

TEST_CASE(
    "member_order - the draft's order, headings above the first of each group, the class's own with the one above") {
    constexpr std::string_view source = "class c {\n"
                                        "  public:\n"
                                        "    // \\ref{c.observe}, observers\n"
                                        "    int value() const;\n"
                                        "    void mine();\n"
                                        "\n"
                                        "    // \\ref{c.ctor}, constructors\n"
                                        "    explicit c(int);\n"
                                        "    // Makes one.\n"
                                        "    c();\n"
                                        "    bool has_value() const;\n"
                                        "\n"
                                        "  private:\n"
                                        "    int v_;\n"
                                        "};\n";
    split_inline::ClassBody    body =
        whole(source, {"int value", "void mine", "explicit c(int)", "c();", "bool has_value"});
    body.fields                      = {static_cast<unsigned>(source.find("int v_"))};
    const split_inline::Rewrite plan = split_inline::order_members(source, {body}, {kDraft});
    CHECK(plan.refusals.empty());
    const std::string ordered = split_inline::apply_edits(source, plan.edits);
    CHECK(ordered == "class c {\n"
                     "  public:\n"
                     "    // \\ref{c.ctor}, constructors\n"
                     "    // Makes one.\n"
                     "    c();\n"
                     "    explicit c(int);\n"
                     "\n"
                     "    // \\ref{c.observe}, observers\n"
                     "    bool has_value() const;\n"
                     "    int value() const;\n"
                     "    void mine();\n"
                     "\n"
                     "  private:\n"
                     "    int v_;\n"
                     "};\n");
    // A fixed point.
    split_inline::ClassBody again =
        whole(ordered, {"c();", "explicit c(int)", "bool has_value", "int value", "void mine"});
    CHECK(split_inline::order_members(ordered, {again}, {kDraft}).edits.empty());
}

TEST_CASE("member_order - a data member among them leaves the run as written") {
    constexpr std::string_view source = "class c {\n"
                                        "    int value() const;\n"
                                        "    int v_;\n"
                                        "    c();\n"
                                        "};\n";
    split_inline::ClassBody    body   = whole(source, {"int value", "c();"});
    body.fields                       = {static_cast<unsigned>(source.find("int v_"))};
    const split_inline::Rewrite plan  = split_inline::order_members(source, {body}, {kDraft});
    CHECK(plan.edits.empty());
    REQUIRE(plan.refusals.size() == 1);
    CHECK(plan.refusals[0].reason ==
          "c: the data member `v_` stands among the members the draft orders, so they are not reordered");
}
