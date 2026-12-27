// src/smd/algorithms_check/no_index_only_iota.cpp                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <smd/algorithms_check/no_index_only_iota.hpp>

#include <smd/algorithms_check/marker.hpp>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyDiagnosticConsumer.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/Type.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <clang/ASTMatchers/ASTMatchers.h>
#include <clang/Basic/OperatorKinds.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>

#include <format>
#include <string>

namespace {

bool names(const clang::Expr* expr, const clang::ValueDecl* variable) {
    const auto* reference = llvm::dyn_cast<clang::DeclRefExpr>(expr->IgnoreParenImpCasts());
    return reference != nullptr && reference->getDecl() == variable;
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

// How an index parameter is used in a lambda's body: every mention, and the
// mentions that are a plain subscript that is read.
class IndexReads : public clang::RecursiveASTVisitor<IndexReads> {
  public:
    IndexReads(clang::ASTContext& context, const clang::ValueDecl* index) : d_context(context), d_index(index) {}

    bool VisitDeclRefExpr(const clang::DeclRefExpr* reference) {
        d_uses += reference->getDecl() == d_index ? 1 : 0;
        return true;
    }

    bool VisitArraySubscriptExpr(const clang::ArraySubscriptExpr* subscript) {
        d_reads += names(subscript->getIdx(), d_index) && !written(d_context, *subscript) ? 1 : 0;
        return true;
    }

    bool VisitCXXOperatorCallExpr(const clang::CXXOperatorCallExpr* call) {
        d_reads += call->getOperator() == clang::OO_Subscript && call->getNumArgs() == 2 &&
                           names(call->getArg(1), d_index) && !written(d_context, *call)
                       ? 1
                       : 0;
        return true;
    }

    bool only_reads() const { return d_uses > 0 && d_uses == d_reads; }

  private:
    clang::ASTContext&      d_context;
    const clang::ValueDecl* d_index;
    unsigned                d_uses  = 0;
    unsigned                d_reads = 0;
};

} // namespace

smd::algorithms_check::NoIndexOnlyIotaCheck::NoIndexOnlyIotaCheck(llvm::StringRef                name,
                                                                  clang::tidy::ClangTidyContext* context)
    : clang::tidy::ClangTidyCheck(name, context),
      d_marker(Options.get("Marker", "substrate generic algorithm")),
      d_suggestion(Options.get("Suggestion",
                               "transform or walk the elements themselves, zipping the ranges if there are several, "
                               "and drop the index")) {}

void smd::algorithms_check::NoIndexOnlyIotaCheck::storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) {
    Options.store(options, "Marker", d_marker);
    Options.store(options, "Suggestion", d_suggestion);
}

void smd::algorithms_check::NoIndexOnlyIotaCheck::registerMatchers(clang::ast_matchers::MatchFinder* finder) {
    using namespace clang::ast_matchers;
    // The standard's range adaptors and algorithms are objects, called
    // through their `operator()`.
    const auto object = [](llvm::StringRef name) {
        return ignoringParenImpCasts(declRefExpr(to(varDecl(hasName(name)))));
    };
    const auto iota =
        ignoringImplicit(cxxOperatorCallExpr(hasArgument(0, object("::std::ranges::views::iota"))).bind("iota"));
    // A lambda written in place, or a variable initialized with one, passed
    // by reference or copied.
    const auto named_lambda = declRefExpr(to(varDecl(hasInitializer(ignoringImplicit(lambdaExpr().bind("lambda"))))));
    const auto lambda       = ignoringImplicit(anyOf(
        lambdaExpr().bind("lambda"), named_lambda, cxxConstructExpr(hasArgument(0, ignoringImplicit(named_lambda)))));
    const auto transform    = object("::std::ranges::views::transform");
    const auto written_once = unless(isInTemplateInstantiation());
    // iota(...) | views::transform(f)
    finder->addMatcher(
        cxxOperatorCallExpr(written_once,
                            hasOverloadedOperatorName("|"),
                            hasArgument(0, iota),
                            hasArgument(1,
                                        ignoringImplicit(cxxOperatorCallExpr(
                                            argumentCountIs(2), hasArgument(0, transform), hasArgument(1, lambda))))),
        this);
    // views::transform(iota(...), f)
    finder->addMatcher(
        cxxOperatorCallExpr(
            written_once, argumentCountIs(3), hasArgument(0, transform), hasArgument(1, iota), hasArgument(2, lambda)),
        this);
    // ranges::for_each(iota(...), f)
    finder->addMatcher(cxxOperatorCallExpr(written_once,
                                           // a defaulted projection may follow the lambda
                                           hasArgument(0, object("::std::ranges::for_each")),
                                           hasArgument(1, iota),
                                           hasArgument(2, lambda)),
                       this);
}

void smd::algorithms_check::NoIndexOnlyIotaCheck::check(const clang::ast_matchers::MatchFinder::MatchResult& result) {
    const auto* iota   = result.Nodes.getNodeAs<clang::Expr>("iota");
    const auto* lambda = result.Nodes.getNodeAs<clang::LambdaExpr>("lambda");
    if (iota == nullptr || lambda == nullptr)
        return;
    const clang::CXXMethodDecl* call_operator = lambda->getCallOperator();
    if (call_operator->getNumParams() != 1)
        return;
    const clang::ParmVarDecl* index = call_operator->getParamDecl(0);
    const clang::QualType     type  = index->getType().getNonReferenceType();
    if (!type->isIntegerType() || type->isBooleanType() || type->isAnyCharacterType())
        return;
    IndexReads reads(*result.Context, index);
    reads.TraverseStmt(lambda->getBody());
    const clang::SourceManager& sm   = *result.SourceManager;
    const clang::SourceLocation site = sm.getExpansionLoc(iota->getBeginLoc());
    if (!reads.only_reads() || site.isInvalid() || marker_line(sm, site, d_marker))
        return;
    diag(site, "%0") << std::format("the indices from iota are used only to read elements; {}, or mark it '// {}: "
                                    "<kind> <reason>' on its line or in the comment block directly above it",
                                    d_suggestion,
                                    d_marker);
}
