// tests/beman/specgen/frontend/code_context.test.cpp             -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/code_context.hpp>
#include <beman/specgen/frontend/code_context.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>

#include <llvm/Support/Casting.h>

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace frontend = beman::specgen::frontend;

TEST_CASE("code_context - a context is a view of what it was built from") {
    const std::unique_ptr<clang::ASTUnit> ast = clang::tooling::buildASTFromCode("struct s {};", "snippet.hpp");
    REQUIRE(ast != nullptr);
    const std::set<std::string>                     ns_drop_set{"std"};
    const std::map<const clang::Decl*, std::string> expos_set;
    const frontend::SkippedRanges                   skipped;
    const std::map<std::string, std::string>        macros;

    const frontend::CodeContext cc{
        {ast->getSourceManager(), ast->getLangOpts()}, ns_drop_set, expos_set, skipped, macros};

    CHECK(&cc.sm == &ast->getSourceManager());
    CHECK(&cc.lang_opts == &ast->getLangOpts());
    CHECK(&cc.ns_drop_set == &ns_drop_set);
    CHECK(&cc.expos_set == &expos_set);
    CHECK(&cc.skipped == &skipped);
}

TEST_CASE("code_context - one built from another with a member replaced shares the rest") {
    const std::unique_ptr<clang::ASTUnit> ast = clang::tooling::buildASTFromCode("struct s {};", "snippet.hpp");
    REQUIRE(ast != nullptr);
    const std::set<std::string>                     ns_drop_set;
    const std::map<const clang::Decl*, std::string> expos_set;
    const frontend::SkippedRanges                   skipped;
    const std::map<std::string, std::string>        macros;
    const frontend::CodeContext                     cc{
        {ast->getSourceManager(), ast->getLangOpts()}, ns_drop_set, expos_set, skipped, macros};

    // What attach_function does for a definition whose parameters are renamed.
    const std::map<const clang::Decl*, std::string> renamed{{nullptr, "renamed"}};
    const frontend::CodeContext body_cc{cc, cc.ns_drop_set, renamed, cc.skipped, cc.specifier_macros};

    CHECK(&body_cc.sm == &cc.sm);
    CHECK(&body_cc.ns_drop_set == &cc.ns_drop_set);
    CHECK(&body_cc.expos_set == &renamed);
    CHECK(&cc.expos_set == &expos_set);
}

TEST_CASE("code_context - a source reads offsets the way the SourceManager does") {
    const std::unique_ptr<clang::ASTUnit> ast =
        clang::tooling::buildASTFromCode("#define NAME widget\nstruct NAME {};", "snippet.hpp");
    REQUIRE(ast != nullptr);
    const frontend::Source src{ast->getSourceManager(), ast->getLangOpts()};
    const auto             decls = ast->getASTContext().getTranslationUnitDecl()->decls();
    const clang::Decl*     record =
        *std::ranges::find_if(decls, [](const clang::Decl* decl) { return !decl->isImplicit(); });

    // `struct` starts the second line; `NAME` is written after it, as a macro
    // whose expansion is spelled on the first.
    const clang::SourceLocation name = llvm::cast<clang::NamedDecl>(record)->getLocation();
    REQUIRE(name.isMacroID());
    CHECK(src.offset(record->getBeginLoc()) == 20);
    CHECK(src.token_end(record->getBeginLoc()) == 26);
    CHECK(src.file_offset(name) == 27);
    CHECK(src.offset(src.sm.getSpellingLoc(name)) == 13);
    CHECK(src.offset(src.end_of_token(record->getBeginLoc())) == 26);
}

TEST_CASE("code_context - a context is the source it reads from") {
    const std::unique_ptr<clang::ASTUnit> ast = clang::tooling::buildASTFromCode("struct s {};", "snippet.hpp");
    REQUIRE(ast != nullptr);
    const std::set<std::string>                     ns_drop_set;
    const std::map<const clang::Decl*, std::string> expos_set;
    const frontend::SkippedRanges                   skipped;
    const std::map<std::string, std::string>        macros;
    const frontend::CodeContext                     cc{
        {ast->getSourceManager(), ast->getLangOpts()}, ns_drop_set, expos_set, skipped, macros};

    const frontend::Source& src = cc;
    CHECK(&src.sm == &cc.sm);
    CHECK(&src.lang_opts == &cc.lang_opts);
}
