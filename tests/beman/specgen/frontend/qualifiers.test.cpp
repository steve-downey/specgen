// tests/beman/specgen/frontend/qualifiers.test.cpp               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/qualifiers.hpp>
#include <beman/specgen/frontend/qualifiers.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/Expr.h>
#include <clang/AST/Stmt.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>

#include <llvm/Support/Casting.h>

#include <algorithm>
#include <memory>
#include <ranges>
#include <set>
#include <string>

namespace frontend = beman::specgen::frontend;

// Every corpus header that writes `std::` or the header's own namespace, or
// marks a `detail::` helper `\expos`, exercises this through the
// build_document scenario tests (expos_uses.test.cpp, synopsis.test.cpp).
TEST_CASE("qualifiers - the header compiles on its own") { SUCCEED(); }

namespace {

// The qualified name `api::value` that `read` returns, where `api` imports
// `value` from a nested namespace.
const clang::DeclRefExpr* returned_reference(clang::ASTUnit& ast) {
    const auto decls = std::ranges::subrange(ast.top_level_begin(), ast.top_level_end());
    const auto read  = std::ranges::find_if(decls, [](const clang::Decl* decl) {
        const auto* function = llvm::dyn_cast<clang::FunctionDecl>(decl);
        return function != nullptr && function->getNameAsString() == "read";
    });
    if (read == decls.end())
        return nullptr;
    const auto* body = llvm::dyn_cast_or_null<clang::CompoundStmt>(llvm::cast<clang::FunctionDecl>(*read)->getBody());
    if (body == nullptr || body->size() != 1)
        return nullptr;
    const auto* ret = llvm::dyn_cast<clang::ReturnStmt>(body->body_front());
    return ret == nullptr ? nullptr : llvm::dyn_cast<clang::DeclRefExpr>(ret->getRetValue()->IgnoreImpCasts());
}

} // namespace

TEST_CASE("qualifiers - an import is judged by the whole path of the namespace that owns it") {
    const std::unique_ptr<clang::ASTUnit> ast =
        clang::tooling::buildASTFromCode("namespace outer::inner { inline int value = 0; }\n"
                                         "namespace api { using outer::inner::value; }\n"
                                         "int read() { return api::value; }\n",
                                         "snippet.hpp");
    REQUIRE(ast != nullptr);
    const clang::DeclRefExpr* ref = returned_reference(*ast);
    REQUIRE(ref != nullptr);

    CHECK(frontend::qualifier_namespace_name(ref->getQualifierLoc().getNestedNameSpecifier()) == "api");
    CHECK(frontend::imported_qualifier_is_droppable(
        ref->getDecl(), ref->getQualifierLoc(), std::set<std::string>{"outer::inner"}));
    CHECK_FALSE(frontend::imported_qualifier_is_droppable(
        ref->getDecl(), ref->getQualifierLoc(), std::set<std::string>{"inner::outer"}));
}
