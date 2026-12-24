// src/smd/algorithms_check/no_raw_link_walk.cpp                    -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <smd/algorithms_check/no_raw_link_walk.hpp>

#include <smd/algorithms_check/marker.hpp>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyDiagnosticConsumer.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/AST/Decl.h>
#include <clang/AST/OperationKinds.h>
#include <clang/AST/Stmt.h>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <clang/ASTMatchers/ASTMatchers.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringRef.h>

#include <format>
#include <optional>
#include <string>

smd::algorithms_check::NoRawLinkWalkCheck::NoRawLinkWalkCheck(llvm::StringRef                name,
                                                              clang::tidy::ClangTidyContext* context)
    : clang::tidy::ClangTidyCheck(name, context),
      d_marker(Options.get("Marker", "substrate generic algorithm")),
      d_implements_kind(Options.get("ImplementsKind", "implements")),
      d_suggestion(Options.get("Suggestion",
                               "make the chain a range of its nodes, written once, and ask the question with a "
                               "named algorithm over that range")) {}

void smd::algorithms_check::NoRawLinkWalkCheck::storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) {
    Options.store(options, "Marker", d_marker);
    Options.store(options, "ImplementsKind", d_implements_kind);
    Options.store(options, "Suggestion", d_suggestion);
}

void smd::algorithms_check::NoRawLinkWalkCheck::registerMatchers(clang::ast_matchers::MatchFinder* finder) {
    using namespace clang::ast_matchers;

    // The condition binds the pointer: tested against null, either as a
    // truth value or with `!=`, alone or as an operand of `&&`.
    const auto pointer = declRefExpr(to(varDecl(hasType(pointerType())).bind("node")));
    const auto null = ignoringParenImpCasts(anyOf(cxxNullPtrLiteralExpr(), gnuNullExpr(), integerLiteral(equals(0))));
    const auto tested = expr(ignoringParens(expr(anyOf(
        implicitCastExpr(hasCastKind(clang::CK_PointerToBoolean), hasSourceExpression(ignoringParenImpCasts(pointer))),
        binaryOperator(hasOperatorName("!="),
                       anyOf(allOf(hasLHS(ignoringParenImpCasts(pointer)), hasRHS(null)),
                             allOf(hasLHS(null), hasRHS(ignoringParenImpCasts(pointer)))))))));
    const auto condition =
        expr(ignoringParens(expr(anyOf(tested, binaryOperator(hasOperatorName("&&"), hasEitherOperand(tested))))));

    // The step assigns the pointer the next node, reached from the pointer.
    // A standard-library call steps a cursor (std::next, std::find), except
    // std::invoke, which calls the project's own step.
    const auto standard = functionDecl(isInStdNamespace(), unless(hasName("::std::invoke")));
    const auto node     = ignoringParenImpCasts(declRefExpr(to(varDecl(equalsBoundNode("node")))));
    const auto link     = expr(ignoringParenImpCasts(anyOf(memberExpr(hasObjectExpression(node)),
                                                           cxxMemberCallExpr(on(node)),
                                                           callExpr(unless(callee(standard)), hasAnyArgument(node)))));
    const auto next =
        expr(ignoringParenImpCasts(anyOf(link, callExpr(unless(callee(standard)), hasAnyArgument(link)))));
    const auto step = binaryOperator(isAssignmentOperator(), hasLHS(node), hasRHS(next));
    // The body may be the step itself, which hasDescendant does not see.
    const auto steps = stmt(anyOf(step, hasDescendant(step)));

    finder->addMatcher(forStmt(unless(isInTemplateInstantiation()),
                               hasCondition(condition),
                               anyOf(hasIncrement(step), hasBody(steps)))
                           .bind("walk"),
                       this);
    finder->addMatcher(
        whileStmt(unless(isInTemplateInstantiation()), hasCondition(condition), hasBody(steps)).bind("walk"), this);
    finder->addMatcher(
        doStmt(unless(isInTemplateInstantiation()), hasCondition(condition), hasBody(steps)).bind("walk"), this);
}

void smd::algorithms_check::NoRawLinkWalkCheck::check(const clang::ast_matchers::MatchFinder::MatchResult& result) {
    const auto* walk = result.Nodes.getNodeAs<clang::Stmt>("walk");
    const auto* node = result.Nodes.getNodeAs<clang::VarDecl>("node");
    if (walk == nullptr || node == nullptr)
        return;
    const clang::SourceManager& sm   = *result.SourceManager;
    const clang::SourceLocation site = sm.getExpansionLoc(walk->getBeginLoc());
    if (site.isInvalid())
        return;
    const std::optional<llvm::StringRef> line = marker_line(sm, site, d_marker);
    if (line && reason_has_kind(*line, d_marker, {d_implements_kind}, d_implements_kind))
        return;
    diag(site, "%0") << std::format("a walk along the links from '{}'; {}, or, if this loop is that range, mark it "
                                    "'// {}: {} <name> <reason>'",
                                    node->getName().str(),
                                    d_suggestion,
                                    d_marker,
                                    d_implements_kind);
}
