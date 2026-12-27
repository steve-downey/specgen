// tests/beman/specgen/frontend/draft_format.test.cpp             -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/draft_format.hpp>
#include <beman/specgen/frontend/draft_format.hpp> // Re-inclusion verification

#include <beman/specgen/ir.hpp>
#include <beman/specgen/span_sentinels.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>
#include <ranges>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace frontend = beman::specgen::frontend;
namespace ir       = beman::specgen::ir;
using beman::specgen::span_sentinels::span_sentinel;
using beman::specgen::span_sentinels::SpanInfo;

// The goldens own the draft style's full effect; these pin the rules the
// style exists for, one at a time, on text small enough to read.

TEST_CASE("draft_format - references attach to the type and qualifiers go left") {
    CHECK(frontend::format_draft("void f(T const &x);", 0) == "void f(const T& x);");
}

TEST_CASE("draft_format - a requires-clause goes on its own indented line") {
    CHECK(frontend::format_draft("template <class T> requires C<T> void f(T x);", 0) ==
          "template<class T>\n  requires C<T>\nvoid f(T x);");
}

TEST_CASE("draft_format - an expression fragment keeps its layout and gains the draft's spelling") {
    CHECK(frontend::format_expr_fragment("requires(T const & t) { t.f(); }") == "requires(const T& t) { t.f(); }");
    CHECK(frontend::format_expr_fragment("is_integral_v<T>") == "is_integral_v<T>");
}

TEST_CASE("draft_format - formatting recovers the sentinels it was given") {
    const std::map<std::string, SpanInfo> sentinels = {
        {span_sentinel(0), SpanInfo{ir::SpanKind::ExposId, "val", "val"}},
    };
    const ir::CodeText code = frontend::format_and_recover("int  " + span_sentinel(0) + "( );", sentinels);
    CHECK(code.text == "int val();");
    REQUIRE(code.spans.size() == 1);
    CHECK(code.spans[0].payload == "val");
}

TEST_CASE("draft_format - a record template keeps its head on a line of its own") {
    CHECK(frontend::format_and_recover("template <class T> class box { };", {}, "class").text ==
          "template<class T>\nclass box {};");
}

TEST_CASE("draft_format - item declarations use the approved template layout") {
    CHECK(frontend::format_draft("template<class T> void f(T const&);", 0, frontend::DraftContext::ItemDecl) ==
          "template<class T>\n  void f(const T&);");
    CHECK(frontend::format_draft("template<class T> requires C<T> void f(T);", 0, frontend::DraftContext::ItemDecl) ==
          "template<class T>\n  requires C<T>\n  void f(T);");
    CHECK(frontend::format_draft(
              "template<class T> static constexpr bool callable = true;", 0, frontend::DraftContext::ItemDecl) ==
          "template<class T>\n  static constexpr bool callable = true;");
    CHECK(frontend::format_draft(
              "template<template<class> class C, class T> using value = C<T>;", 0, frontend::DraftContext::ItemDecl) ==
          "template<template<class> class C, class T>\n  using value = C<T>;");
    CHECK(frontend::format_draft("template<class T> class box;", 0, frontend::DraftContext::ItemDecl) ==
          "template<class T>\n  class box;");
}

// A member template defined outside its class template has two heads, and
// the declaration is indented under both.
TEST_CASE("draft_format - an item declaration under two template heads is indented as one") {
    CHECK(frontend::format_draft(
              "template<class T> template<class U> void box<T>::put(U);", 0, frontend::DraftContext::ItemDecl) ==
          "template<class T>\ntemplate<class U>\n  void box<T>::put(U);");
}

// The two-column indent under a template head is part of the width: the
// declaration below is 101 columns on one line, 103 indented, and breaks so that
// the indented line ends inside the limit (issue #446).
TEST_CASE("draft_format - item declarations fit the draft's width after indentation") {
    const auto text =
        frontend::format_draft("template<class T, class U, class... Args> constexpr explicit "
                               "move_only_function(in_place_type_t<T>, initializer_list<U> ilist, Args&&... args);",
                               0,
                               frontend::DraftContext::ItemDecl);
    CHECK(text == "template<class T, class U, class... Args>\n"
                  "  constexpr explicit move_only_function(in_place_type_t<T>, initializer_list<U> ilist,\n"
                  "                                        Args&&... args);");
}

// A concept whose requires-expression takes a long parameter list: at 120
// columns it stayed on one 117-column line, which the mpark/wg21 PDF cut off
// at the page edge (issue #446).
TEST_CASE("draft_format - a long concept definition breaks inside the draft's width") {
    const auto text = frontend::format_draft(
        "template<typename C> concept text_decoder = semiregular<C> && requires(C& c, const unsigned char*& iter, "
        "const unsigned char* sentinel) { { c.decode_one(iter, sentinel) } -> same_as<decode_result>; };",
        0,
        frontend::DraftContext::ItemDecl);
    CHECK(std::ranges::all_of(text | std::views::split('\n'), [](auto line) {
        return std::cmp_less_equal(std::ranges::distance(line), frontend::kDraftColumnLimit);
    }));
    CHECK(text.starts_with("template<typename C>\n  concept text_decoder = "));
}

TEST_CASE("draft_format - item indentation precedes span recovery") {
    const std::map<std::string, SpanInfo> sentinels = {
        {span_sentinel(0), SpanInfo{ir::SpanKind::ExposId, "callable", "callable"}},
    };
    const auto code = frontend::format_and_recover("template<class T> bool " + span_sentinel(0) + ";",
                                                   sentinels,
                                                   std::nullopt,
                                                   0,
                                                   frontend::DraftContext::ItemDecl);
    CHECK(code.text == "template<class T>\n  bool callable;");
    REQUIRE(code.spans.size() == 1);
    CHECK(code.text.substr(code.spans.front().begin, code.spans.front().end - code.spans.front().begin) == "callable");
}

TEST_CASE("draft_format - an item declaration wider than the draft wraps") {
    const auto text =
        frontend::format_draft("template<class T> void configure(const T& first_parameter_with_a_long_name, const T& "
                               "second_parameter_with_a_long_name, const T& third_parameter_with_a_long_name, const "
                               "T& fourth_parameter_with_a_long_name);",
                               0,
                               frontend::DraftContext::ItemDecl);
    CHECK(std::ranges::all_of(text | std::views::split('\n'), [](auto line) {
        return std::cmp_less_equal(std::ranges::distance(line), frontend::kDraftColumnLimit);
    }));
    CHECK(std::ranges::count(text, '\n') > 1);
}

// The last line of this requires-clause, ending in a nested template-argument
// list, lands exactly on the limit, where clang-format ends the line and puts
// the declaration's `;` on a line of its own. Formatting a column narrower
// moves the break back inside the line (issue #157). The names are sized to
// kDraftColumnLimit: change the limit and this declaration has to be resized
// with it, as tests/corpus/spec_requires_terminator.hpp does.
TEST_CASE("draft_format - a `;` stranded at the column limit rejoins its line") {
    const auto text = frontend::format_draft(
        "template<class APPLICATIVE, class FUNCTION, class VALUES> void h(APPLICATIVE a, FUNCTION f, VALUES v) "
        "requires same_as<remove_cvref_t<VALUES>, int> && convertible_to<APPLICATIVE, "
        "remove_cvref_t<invoke_result_t<FUNCTION&, common_type_t<widget_set_t, VALUES>>>>;",
        0,
        frontend::DraftContext::ItemDecl);
    CHECK(text.ends_with("VALUES>>>>;"));
    CHECK(std::ranges::none_of(text | std::views::split('\n'), [](auto line) {
        const std::string_view view(line.begin(), line.end());
        return view.find_first_not_of(' ') != std::string_view::npos &&
               view.substr(view.find_first_not_of(' ')) == ";";
    }));
    CHECK(std::ranges::all_of(text | std::views::split('\n'), [](auto line) {
        return std::cmp_less_equal(std::ranges::distance(line), frontend::kDraftColumnLimit);
    }));
}

// The comment goes on a line ending in `=` only when that line is the same
// declaration's, and not an earlier one's (issue #481).
TEST_CASE("draft_format - an exposition-only comment stays with its own declaration") {
    const std::string alias =
        "using an_alias = first_of_t<some_rather_long_type_name, another_rather_long_type_name, a_third_long_type>;";
    const std::string member =
        "int a_member_name_long_enough_that_its_exposition_only_comment_cannot_follow_its_semicolon;";
    const std::string text =
        frontend::format_draft("struct s {\n" + alias + "\n" + member + " // exposition only\n};", 0);
    REQUIRE(text.contains("using an_alias =\n"));
    const std::string own_line(frontend::kDraftColumnLimit - std::string_view("// exposition only").size(), ' ');
    CHECK(text.contains(member + "\n" + own_line + "// exposition only\n"));
}

// The comment is placed by counting `;`s before and after layout, and both
// counts see the same comments, so this holds with or without the counting
// skipping them; it pins the result, not the skip.
TEST_CASE("draft_format - a `;` in a comment leaves an exposition-only comment where it was") {
    CHECK(frontend::format_draft("struct s {\nint a; // one; two; three\nint b; // exposition only\nint c;\n};", 0) ==
          "struct s {\n  int a; // one; two; three\n  int b; // exposition only\n  int c;\n};");
}
