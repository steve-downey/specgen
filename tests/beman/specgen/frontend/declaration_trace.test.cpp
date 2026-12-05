// tests/beman/specgen/frontend/declaration_trace.test.cpp        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/declaration_trace.hpp>
#include <beman/specgen/frontend/declaration_trace.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclFriend.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/Support/Casting.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <memory>
#include <ranges>
#include <string>

namespace frontend = beman::specgen::frontend;

namespace {
std::string printed(const frontend::DeclarationTrace& trace) {
    std::string              out;
    llvm::raw_string_ostream os(out);
    trace.print(os);
    return out;
}

// The first declaration in `scope` that `is` accepts, or null.
const clang::Decl* first_in(const clang::DeclContext* scope, auto is) {
    const auto decls = scope->decls();
    const auto found = std::ranges::find_if(decls, is);
    return found == decls.end() ? nullptr : *found;
}

// The first member that `is` accepts of the snippet's namespace's `nth`
// class, or null. The translation unit opens with Clang's implicit typedefs,
// so the namespace is looked up by kind, not by position.
const clang::Decl* member_of(const clang::ASTUnit& ast, long nth, auto is) {
    const auto* ns = llvm::dyn_cast_or_null<clang::NamespaceDecl>(
        first_in(ast.getASTContext().getTranslationUnitDecl(),
                 [](const clang::Decl* d) { return llvm::isa<clang::NamespaceDecl>(d); }));
    if (ns == nullptr)
        return nullptr;
    auto classes =
        ns->decls() | std::views::filter([](const clang::Decl* d) { return llvm::isa<clang::CXXRecordDecl>(d); });
    const auto* record = llvm::cast<clang::CXXRecordDecl>(*std::ranges::next(classes.begin(), nth));
    return first_in(record, is);
}
} // namespace

TEST_CASE("declaration_trace - says where the declaration is, what was being done, and its qualified name") {
    const std::unique_ptr<clang::ASTUnit> ast =
        clang::tooling::buildASTFromCode("namespace n {\nstruct s {\n  int value;\n};\n}\n", "trace.hpp");
    REQUIRE(ast != nullptr);
    const clang::Decl* value = member_of(*ast, 0, [](const clang::Decl* d) { return llvm::isa<clang::FieldDecl>(d); });
    REQUIRE(value != nullptr);
    const frontend::DeclarationTrace trace("placing in its class synopsis", value, ast->getSourceManager());
    CHECK(printed(trace) == "trace.hpp:3:7: placing in its class synopsis 'n::s::value'\n");
}

TEST_CASE("declaration_trace - names the kind of a declaration that has no name") {
    const std::unique_ptr<clang::ASTUnit> ast = clang::tooling::buildASTFromCode(
        "namespace n {\nstruct h;\nstruct s {\n  friend struct h;\n};\n}\n", "trace.hpp");
    REQUIRE(ast != nullptr);
    const clang::Decl* befriends =
        member_of(*ast, 1, [](const clang::Decl* d) { return llvm::isa<clang::FriendDecl>(d); });
    REQUIRE(befriends != nullptr);
    const frontend::DeclarationTrace trace("attaching the description of", befriends, ast->getSourceManager());
    CHECK(printed(trace) == "trace.hpp:4:10: attaching the description of a Friend declaration\n");
}

TEST_CASE("declaration_trace - without a declaration, says only what was being done") {
    const std::unique_ptr<clang::ASTUnit> ast = clang::tooling::buildASTFromCode("", "trace.hpp");
    REQUIRE(ast != nullptr);
    const frontend::DeclarationTrace trace("classifying", nullptr, ast->getSourceManager());
    CHECK(printed(trace) == "classifying\n");
}
