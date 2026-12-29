// tests/beman/specgen/split_inline/shape.test.cpp        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/shape.hpp>
#include <beman/specgen/split_inline/shape.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

#include <clang/Basic/Diagnostic.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace split_inline = beman::specgen::split_inline;

namespace {

std::vector<std::string> shape_of(std::string_view source) {
    const std::unique_ptr<clang::ASTUnit> ast =
        clang::tooling::buildASTFromCodeWithArgs(std::string(source), {"-std=c++2c", "-fsyntax-only"}, "snippet.hpp");
    REQUIRE(ast != nullptr);
    REQUIRE_FALSE(ast->getDiagnostics().hasErrorOccurred());
    return split_inline::shape(*ast);
}

} // namespace

TEST_CASE("shape - where a member is written, and where it is defined, is not part of it") {
    const std::vector<std::string> in_class    = shape_of(R"(namespace n {
struct c {
    int get() const { return a; }
    c() = default;
    int a = 0;
    long b = 0;
};
int twice(const c& x) { return x.get() * 2; }
}
)");
    const std::vector<std::string> out_of_line = shape_of(R"(namespace n {
struct c {
    c() = default;
    int get() const;
    int a = 0;
    long b = 0;
};
int twice(const c& x);
inline int c::get() const { return a; }
int twice(const c& x) { return x.get() * 2; }
}
)");
    CHECK(in_class == out_of_line);
    CHECK_FALSE(split_inline::shape_difference(in_class, out_of_line));
    CHECK(in_class == std::vector<std::string>{"class n::c { int a; long b; }",
                                               "function n::c::c : void ()",
                                               "function n::c::get : int () const",
                                               "function n::twice : int (const c &)"});
}

TEST_CASE("shape - data members in another order, or a declaration gone, is a difference") {
    const std::vector<std::string> before = shape_of("struct c { int a; long b; void f(); };");
    CHECK(split_inline::shape_difference(before, shape_of("struct c { long b; int a; void f(); };")) ==
          "lost `class c { int a; long b; }`");
    CHECK(split_inline::shape_difference(before, shape_of("struct c { int a; long b; };")) ==
          "lost `function c::f : void ()`");
    CHECK(split_inline::shape_difference(before, shape_of("struct c { int a; long b; void f(); void g(); };")) ==
          "gained `function c::g : void ()`");
}

TEST_CASE("shape - a type with no name is not named by where it is") {
    CHECK(shape_of("struct c {\n struct { int x; } s;\n};") == shape_of("struct c {\n\n\n struct { int x; } s;\n};"));
}
