// tests/beman/specgen/code_tokens.test.cpp                           -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/code_tokens.hpp>
#include <beman/specgen/code_tokens.hpp> // Re-inclusion verification

#include <beman/specgen/ir.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <ranges>
#include <string>
#include <string_view>
#include <vector>

namespace ir     = beman::specgen::ir;
namespace tokens = beman::specgen::code_tokens;

namespace {

// Each token's text, with `|` after one that whitespace follows.
std::vector<std::string> cut(const ir::CodeText& code) {
    return tokens::tokens(code) | std::views::transform([&](const tokens::Token& t) {
               return code.text.substr(t.begin, t.end - t.begin) + (t.next > t.end ? "|" : "");
           }) |
           std::ranges::to<std::vector>();
}

ir::Span span(std::size_t begin, std::size_t end, ir::SpanKind kind, std::string payload = {}) {
    ir::Span out;
    out.begin   = begin;
    out.end     = end;
    out.kind    = kind;
    out.payload = std::move(payload);
    return out;
}

} // namespace

TEST_CASE("code_tokens - words, numbers and single characters, whitespace after") {
    CHECK(cut({"void  f(int x_1);\n", {}}) == std::vector<std::string>{"void|", "f", "(", "int|", "x_1", ")", ";|"});
    // `::` and `->` are two tokens each: the lexer knows characters, not C++.
    CHECK(cut({"a::b->c", {}}) == std::vector<std::string>{"a", ":", ":", "b", "-", ">", "c"});
    CHECK(cut({"", {}}).empty());
}

TEST_CASE("code_tokens - the extents cover the text, and leading whitespace is a token of no text") {
    const ir::CodeText               code{"  a b\n\tc ", {}};
    const std::vector<tokens::Token> all = tokens::tokens(code);
    REQUIRE(all.size() == 4);
    CHECK(all.front().blank());
    CHECK(all.front().begin == 0);
    CHECK(all.back().next == code.text.size());
    CHECK(std::ranges::adjacent_find(
              all, [](const tokens::Token& a, const tokens::Token& b) { return a.next != b.begin; }) == all.end());
    CHECK(std::ranges::count_if(all, &tokens::Token::blank) == 1);
}

TEST_CASE("code_tokens - a span is one token, whole, and joins nothing beside it") {
    // `see below` is two words and one token; `x` directly before a span, and
    // `y` directly after one, stay their own.
    const ir::CodeText code{"xsee belowy = T;",
                            {span(1, 10, ir::SpanKind::SeeBelow), span(14, 15, ir::SpanKind::Placeholder, "T")}};
    CHECK(cut(code) == std::vector<std::string>{"x", "see below", "y|", "=|", "T", ";"});
    const std::vector<tokens::Token> all = tokens::tokens(code);
    CHECK(all[0].span == nullptr);
    CHECK(all[1].span == &code.spans[0]);
    CHECK(all[4].span == &code.spans[1]);
}

TEST_CASE("code_tokens - the same token: its text and what is said of it") {
    const ir::Span expos = span(0, 1, ir::SpanKind::ExposId, "x");
    const ir::Span place = span(0, 1, ir::SpanKind::Placeholder, "x");
    const ir::Span index = span(0, 1, ir::SpanKind::LibraryIndex, "optional");
    ir::Span       twin  = expos;
    twin.no_correction   = true;
    CHECK(tokens::same("x", nullptr, "x", nullptr));
    CHECK_FALSE(tokens::same("x", nullptr, "y", nullptr));
    CHECK(tokens::same("x", &expos, "x", &expos));
    CHECK_FALSE(tokens::same("x", &expos, "x", nullptr));
    CHECK_FALSE(tokens::same("x", &expos, "x", &place));
    // An index entry around a name is the name, and a macro's form is typesetting.
    CHECK(tokens::same("x", &index, "x", nullptr));
    CHECK(tokens::same("x", &expos, "x", &twin));
}
