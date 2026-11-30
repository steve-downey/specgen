// tests/beman/specgen/frontend/decl_projections.test.cpp         -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/decl_projections.hpp>
#include <beman/specgen/frontend/decl_projections.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

// Exercised through the build_document scenario tests, which reach every
// projection on corpus declarations.
TEST_CASE("decl_projections - the header compiles on its own") { SUCCEED(); }

// A FriendDecl that names a type has no declaration, and getFriendDecl() says
// so with a null. The projection takes the null and answers that there is no
// function, where it used to hand it to a cast that requires a declaration
// (issue #480). The crash itself, on a parsed class, is the friend_type golden.
TEST_CASE("decl_projections - no declaration is no function") {
    CHECK(beman::specgen::frontend::function_or_template(nullptr) == nullptr);
}
