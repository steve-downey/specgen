// tests/beman/specgen/frontend/code_context.test.cpp             -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/code_context.hpp>
#include <beman/specgen/frontend/code_context.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

#include <clang/AST/DeclBase.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>

#include <map>
#include <memory>
#include <set>
#include <string>

namespace frontend = beman::specgen::frontend;

TEST_CASE("code_context - a context is a view of the four it was built from") {
    const std::unique_ptr<clang::ASTUnit> ast = clang::tooling::buildASTFromCode("struct s {};", "snippet.hpp");
    REQUIRE(ast != nullptr);
    const std::set<std::string>                     ns_drop_set{"std"};
    const std::map<const clang::Decl*, std::string> expos_set;

    const frontend::CodeContext cc{ast->getSourceManager(), ast->getLangOpts(), ns_drop_set, expos_set};

    CHECK(&cc.sm == &ast->getSourceManager());
    CHECK(&cc.lang_opts == &ast->getLangOpts());
    CHECK(&cc.ns_drop_set == &ns_drop_set);
    CHECK(&cc.expos_set == &expos_set);
}

TEST_CASE("code_context - one built from another with a member replaced shares the rest") {
    const std::unique_ptr<clang::ASTUnit> ast = clang::tooling::buildASTFromCode("struct s {};", "snippet.hpp");
    REQUIRE(ast != nullptr);
    const std::set<std::string>                     ns_drop_set;
    const std::map<const clang::Decl*, std::string> expos_set;
    const frontend::CodeContext cc{ast->getSourceManager(), ast->getLangOpts(), ns_drop_set, expos_set};

    // What attach_function does for a definition whose parameters are renamed.
    const std::map<const clang::Decl*, std::string> renamed{{nullptr, "renamed"}};
    const frontend::CodeContext                     body_cc{cc.sm, cc.lang_opts, cc.ns_drop_set, renamed};

    CHECK(&body_cc.sm == &cc.sm);
    CHECK(&body_cc.ns_drop_set == &cc.ns_drop_set);
    CHECK(&body_cc.expos_set == &renamed);
    CHECK(&cc.expos_set == &expos_set);
}
