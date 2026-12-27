// src/smd/algorithms_check/no_raw_switch.cpp                       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <smd/algorithms_check/no_raw_switch.hpp>

#include <smd/algorithms_check/marker.hpp>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyDiagnosticConsumer.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/AST/Stmt.h>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <clang/ASTMatchers/ASTMatchers.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/StringRef.h>

#include <format>
#include <string>

smd::algorithms_check::NoRawSwitchCheck::NoRawSwitchCheck(llvm::StringRef name, clang::tidy::ClangTidyContext* context)
    : clang::tidy::ClangTidyCheck(name, context),
      d_marker(Options.get("Marker", "enumeration eliminator")),
      d_suggestion(Options.get("Suggestion",
                               "use an exhaustive table or match over the enumerators so that a missing enumerator "
                               "is a compile error")) {}

void smd::algorithms_check::NoRawSwitchCheck::storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) {
    Options.store(options, "Marker", d_marker);
    Options.store(options, "Suggestion", d_suggestion);
}

void smd::algorithms_check::NoRawSwitchCheck::registerMatchers(clang::ast_matchers::MatchFinder* finder) {
    using namespace clang::ast_matchers;
    finder->addMatcher(
        switchStmt(unless(isInTemplateInstantiation()),
                   // An unscoped enumeration is promoted to int in the condition.
                   hasCondition(ignoringImpCasts(expr(hasType(hasUnqualifiedDesugaredType(enumType()))))))
            .bind("switch"),
        this);
}

void smd::algorithms_check::NoRawSwitchCheck::check(const clang::ast_matchers::MatchFinder::MatchResult& result) {
    const auto* statement = result.Nodes.getNodeAs<clang::SwitchStmt>("switch");
    if (statement == nullptr)
        return;
    const clang::SourceManager& sm   = *result.SourceManager;
    const clang::SourceLocation site = sm.getExpansionLoc(statement->getBeginLoc());
    if (site.isInvalid() || marker_line(sm, site, d_marker))
        return;
    diag(site, "%0") << std::format("switch over an enumeration; {}, or mark it '// {}: <reason>' on the switch "
                                    "line or in the comment block directly above it",
                                    d_suggestion,
                                    d_marker);
}
