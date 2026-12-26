// tests/beman/specgen/split_inline/expand_as_draft.test.cpp       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/expand_as_draft.hpp>
#include <beman/specgen/split_inline/expand_as_draft.hpp> // Re-inclusion verification

#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace split_inline = beman::specgen::split_inline;

namespace {

// The docblock of `source` that begins at its `nth` `//! \asdraft`, to the
// end of its last `//!` line, to be expanded into `markup`.
split_inline::Expansion
at(std::string_view source, std::string_view opening, std::string_view last, std::string markup) {
    const auto begin = static_cast<unsigned>(source.find(opening));
    const auto end   = static_cast<unsigned>(source.find(last, begin) + last.size());
    return {begin, end, "f", std::move(markup)};
}

} // namespace

TEST_CASE("expand_as_draft: the `\\asdraft` line becomes the description", "[split_inline][expand]") {
    const std::string                          source = "// \\rSec3[c.f]{F}\n"
                                                        "\n"
                                                        "//! \\asdraft\n"
                                                        "void c::f() {}\n"
                                                        "\n"
                                                        "struct d {\n"
                                                        "    //! \\asdraft\n"
                                                        "    d() = default;\n"
                                                        "};\n";
    const std::vector<split_inline::Expansion> expansions{
        at(source, "//! \\asdraft\nvoid", "\\asdraft", "\\effects Does `f`.\n\n\\returns `x`."),
        at(source, "//! \\asdraft\n    d()", "\\asdraft", "\\postconditions `*this` is empty."),
    };
    const split_inline::Rewrite rewrite = split_inline::expand_as_draft(source, expansions);
    CHECK(rewrite.refusals.empty());
    CHECK(rewrite.moved == 2);
    CHECK(split_inline::apply_edits(source, rewrite.edits) == "// \\rSec3[c.f]{F}\n"
                                                              "\n"
                                                              "//! \\effects Does `f`.\n"
                                                              "//!\n"
                                                              "//! \\returns `x`.\n"
                                                              "void c::f() {}\n"
                                                              "\n"
                                                              "struct d {\n"
                                                              "    //! \\postconditions `*this` is empty.\n"
                                                              "    d() = default;\n"
                                                              "};\n");
}

TEST_CASE("expand_as_draft: a detached item keeps its declaration under the description", "[split_inline][expand]") {
    const std::string           source  = "//! \\asdraft\n"
                                          "//! \\verbatim-itemdecl\n"
                                          "//! void f(@\\seebelow@);\n"
                                          "\n"
                                          "int x;\n";
    const split_inline::Rewrite rewrite = split_inline::expand_as_draft(
        source, {at(source, "//! \\asdraft", "void f(@\\seebelow@);", "\\effects Does `f`.")});
    CHECK(rewrite.refusals.empty());
    CHECK(split_inline::apply_edits(source, rewrite.edits) == "//! \\effects Does `f`.\n"
                                                              "//! \\verbatim-itemdecl\n"
                                                              "//! void f(@\\seebelow@);\n"
                                                              "\n"
                                                              "int x;\n");
}

TEST_CASE("expand_as_draft: what it does not expand is reported and left", "[split_inline][expand]") {
    const std::string                          source = "//! \\asdraft\n"
                                                        "//! \\remarks Mine.\n"
                                                        "void c::f() {}\n"
                                                        "\n"
                                                        "/*! \\asdraft */\n"
                                                        "void c::g() {}\n"
                                                        "\n"
                                                        "//! \\asdraft\n"
                                                        "void c::h() {}\n";
    const std::vector<split_inline::Expansion> expansions{
        at(source, "//! \\asdraft\n//! \\remarks", "Mine.", "\\effects Does `f`."),
        at(source, "/*! \\asdraft", "*/", "\\effects Does `g`."),
        at(source, "//! \\asdraft\nvoid c::h", "\\asdraft", ""),
    };
    const split_inline::Rewrite rewrite = split_inline::expand_as_draft(source, expansions);
    CHECK(rewrite.edits.empty());
    CHECK(rewrite.moved == 0);
    REQUIRE(rewrite.refusals.size() == 3);
    CHECK(rewrite.refusals[0].line == 1);
    CHECK(rewrite.refusals[0].reason ==
          "`f`: its docblock has markup of its own beside `\\asdraft`, so it is not expanded");
    CHECK(rewrite.refusals[1].line == 5);
    CHECK(rewrite.refusals[1].reason == "`f`: its docblock is not written in `//!` lines, so it is not expanded");
    CHECK(rewrite.refusals[2].line == 8);
    CHECK(rewrite.refusals[2].reason == "`f`: the draft describes it in no words, so it is not expanded");
}
