// src/smd/algorithms_check/no_neighbour_read.cpp                   -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <smd/algorithms_check/no_neighbour_read.hpp>

#include <smd/algorithms_check/marker.hpp>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyDiagnosticConsumer.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/AST/ASTContext.h>
#include <clang/AST/ASTTypeTraits.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/Stmt.h>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <clang/ASTMatchers/ASTMatchers.h>
#include <clang/Basic/OperatorKinds.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <format>
#include <string>

namespace {

// Is an expression a range of indices from iota: the call itself, a pipeline
// that starts with one, or a local variable initialized with either?
bool headed_by_iota(const clang::Expr* expr) {
    expr = expr->IgnoreImplicit()->IgnoreParens();
    if (const auto* construct = llvm::dyn_cast<clang::CXXConstructExpr>(expr);
        construct != nullptr && construct->getNumArgs() == 1)
        return headed_by_iota(construct->getArg(0));
    if (const auto* reference = llvm::dyn_cast<clang::DeclRefExpr>(expr)) {
        const auto* variable = llvm::dyn_cast<clang::VarDecl>(reference->getDecl());
        return variable != nullptr && variable->hasLocalStorage() && variable->hasInit() &&
               headed_by_iota(variable->getInit());
    }
    const auto* call = llvm::dyn_cast<clang::CXXOperatorCallExpr>(expr);
    if (call == nullptr || call->getNumArgs() == 0)
        return false;
    if (call->getOperator() == clang::OO_Pipe)
        return headed_by_iota(call->getArg(0));
    const auto* object = llvm::dyn_cast<clang::DeclRefExpr>(call->getArg(0)->IgnoreParenImpCasts());
    return object != nullptr && object->getDecl()->getQualifiedNameAsString() == "std::ranges::views::iota";
}

// The node an expression is part of, past the implicit nodes and the copy
// that passing by value makes.
clang::DynTypedNode spelled_parent(clang::ASTContext& context, const clang::DynTypedNode& node) {
    const auto parents = context.getParents(node);
    if (parents.empty())
        return {};
    const clang::DynTypedNode& parent = parents[0];
    const auto*                expr   = parent.get<clang::Expr>();
    const bool                 implicit =
        expr != nullptr &&
        (llvm::isa<clang::ImplicitCastExpr,
                   clang::MaterializeTemporaryExpr,
                   clang::CXXBindTemporaryExpr,
                   clang::ParenExpr>(expr) ||
         (llvm::isa<clang::CXXConstructExpr>(expr) && !llvm::isa<clang::CXXTemporaryObjectExpr>(expr)));
    return implicit ? spelled_parent(context, parent) : parent;
}

// Is a lambda fed indices from iota: handed to a call that is also handed a
// range headed by one, or to an adaptor piped onto such a range?
bool fed_from_iota(clang::ASTContext& context, const clang::LambdaExpr& lambda) {
    const clang::DynTypedNode consumer = spelled_parent(context, clang::DynTypedNode::create(lambda));
    const auto*               call     = consumer.get<clang::CallExpr>();
    if (call == nullptr)
        return false;
    if (std::ranges::any_of(call->arguments(), [](const clang::Expr* argument) { return headed_by_iota(argument); }))
        return true;
    const auto* pipe = spelled_parent(context, consumer).get<clang::CXXOperatorCallExpr>();
    return pipe != nullptr && pipe->getOperator() == clang::OO_Pipe && pipe->getNumArgs() == 2 &&
           pipe->getArg(1)->IgnoreImplicit() == call && headed_by_iota(pipe->getArg(0));
}

// Is a subscript the target of a write: assigned, compound-assigned,
// incremented or decremented?
bool written(clang::ASTContext& context, const clang::Expr& subscript) {
    const auto parents = context.getParents(subscript);
    if (parents.empty())
        return false;
    if (const auto* binary = parents[0].get<clang::BinaryOperator>())
        return binary->isAssignmentOp() && binary->getLHS()->IgnoreParens() == &subscript;
    if (const auto* unary = parents[0].get<clang::UnaryOperator>())
        return unary->isIncrementDecrementOp();
    if (const auto* call = parents[0].get<clang::CXXOperatorCallExpr>())
        return call->isAssignmentOp() && call->getArg(0)->IgnoreParens() == &subscript;
    return false;
}

} // namespace

smd::algorithms_check::NoNeighbourReadCheck::NoNeighbourReadCheck(llvm::StringRef                name,
                                                                  clang::tidy::ClangTidyContext* context)
    : clang::tidy::ClangTidyCheck(name, context),
      d_marker(Options.get("Marker", "substrate generic algorithm")),
      d_suggestion(Options.get("Suggestion",
                               "walk the elements with their neighbours (adjacent, pairwise, slide or chunk_by) and "
                               "drop the index")) {}

void smd::algorithms_check::NoNeighbourReadCheck::storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) {
    Options.store(options, "Marker", d_marker);
    Options.store(options, "Suggestion", d_suggestion);
}

void smd::algorithms_check::NoNeighbourReadCheck::registerMatchers(clang::ast_matchers::MatchFinder* finder) {
    using namespace clang::ast_matchers;
    // An integer parameter of a lambda's call operator, plus or minus a
    // literal.
    const auto index     = parmVarDecl(hasType(qualType(isInteger(), unless(booleanType()), unless(isAnyCharacter()))),
                                       hasDeclContext(cxxMethodDecl(ofClass(cxxRecordDecl(isLambda())))))
                               .bind("index");
    const auto offset    = ignoringParenImpCasts(binaryOperator(hasAnyOperatorName("+", "-"),
                                                                hasLHS(ignoringParenImpCasts(declRefExpr(to(index)))),
                                                                hasRHS(ignoringParenImpCasts(integerLiteral()))));
    const auto in_lambda = hasAncestor(lambdaExpr().bind("lambda"));
    finder->addMatcher(
        arraySubscriptExpr(unless(isInTemplateInstantiation()), hasIndex(offset), in_lambda).bind("read"), this);
    finder->addMatcher(
        cxxOperatorCallExpr(
            unless(isInTemplateInstantiation()), hasOverloadedOperatorName("[]"), hasArgument(1, offset), in_lambda)
            .bind("read"),
        this);
}

void smd::algorithms_check::NoNeighbourReadCheck::check(const clang::ast_matchers::MatchFinder::MatchResult& result) {
    const auto* read   = result.Nodes.getNodeAs<clang::Expr>("read");
    const auto* index  = result.Nodes.getNodeAs<clang::ParmVarDecl>("index");
    const auto* lambda = result.Nodes.getNodeAs<clang::LambdaExpr>("lambda");
    if (read == nullptr || index == nullptr || lambda == nullptr)
        return;
    // The nearest lambda must be the one whose parameter indexes the read.
    if (index->getDeclContext() != lambda->getCallOperator())
        return;
    clang::ASTContext& context = *result.Context;
    if (written(context, *read) || !fed_from_iota(context, *lambda))
        return;
    const clang::SourceManager& sm   = *result.SourceManager;
    const clang::SourceLocation site = sm.getExpansionLoc(read->getBeginLoc());
    if (site.isInvalid() || marker_line(sm, site, d_marker))
        return;
    diag(site, "%0") << std::format("an index from iota reaches the element beside its own; {}, or mark it '// {}: "
                                    "<kind> <reason>' on its line or in the comment block directly above it",
                                    d_suggestion,
                                    d_marker);
}
