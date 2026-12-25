// src/smd/algorithms_check/no_raw_for_each.cpp                     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <smd/algorithms_check/no_raw_for_each.hpp>

#include <smd/algorithms_check/marker.hpp>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyDiagnosticConsumer.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/LambdaCapture.h>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <clang/ASTMatchers/ASTMatchers.h>
#include <clang/Basic/Lambda.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/StringRef.h>

#include <algorithm>
#include <format>
#include <optional>
#include <string>

namespace {

// Does a lambda capture anything by reference, `this` included?
bool captures_by_reference(const clang::LambdaExpr& lambda) {
    return lambda.getCaptureDefault() == clang::LCD_ByRef ||
           std::ranges::any_of(lambda.captures(), [](const clang::LambdaCapture& capture) {
               return capture.capturesThis() || capture.getCaptureKind() == clang::LCK_ByRef;
           });
}

} // namespace

smd::algorithms_check::NoRawForEachCheck::NoRawForEachCheck(llvm::StringRef                name,
                                                            clang::tidy::ClangTidyContext* context)
    : clang::tidy::ClangTidyCheck(name, context),
      d_marker(Options.get("Marker", "substrate generic algorithm")),
      d_kinds_option(Options.get("Kinds", "implements;scatter;effect walk;tree walk;cursor scan;awaiting rewrite")),
      d_kinds(split_list(d_kinds_option)),
      d_implements_kind(Options.get("ImplementsKind", "implements")) {}

void smd::algorithms_check::NoRawForEachCheck::storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) {
    Options.store(options, "Marker", d_marker);
    Options.store(options, "Kinds", d_kinds_option);
    Options.store(options, "ImplementsKind", d_implements_kind);
}

void smd::algorithms_check::NoRawForEachCheck::registerMatchers(clang::ast_matchers::MatchFinder* finder) {
    using namespace clang::ast_matchers;
    // A lambda written in place, or a variable initialized with one, passed
    // by reference or copied.
    const auto named_lambda = declRefExpr(to(varDecl(hasInitializer(ignoringImplicit(lambdaExpr().bind("lambda"))))));
    const auto lambda       = ignoringImplicit(anyOf(
        lambdaExpr().bind("lambda"), named_lambda, cxxConstructExpr(hasArgument(0, ignoringImplicit(named_lambda)))));
    const auto written_once = unless(isInTemplateInstantiation());
    // std::ranges::for_each is an object, called through its operator();
    // its callable follows the range, or the iterator and sentinel, and a
    // defaulted projection may follow the callable.
    finder->addMatcher(
        cxxOperatorCallExpr(
            written_once,
            hasArgument(0, ignoringParenImpCasts(declRefExpr(to(varDecl(hasName("::std::ranges::for_each")))))),
            anyOf(hasArgument(2, lambda), hasArgument(3, lambda)))
            .bind("call"),
        this);
    finder->addMatcher(callExpr(written_once,
                                callee(functionDecl(hasName("::std::for_each"))),
                                anyOf(allOf(argumentCountIs(3), hasArgument(2, lambda)),
                                      allOf(argumentCountIs(4), hasArgument(3, lambda))))
                           .bind("call"),
                       this);
}

void smd::algorithms_check::NoRawForEachCheck::check(const clang::ast_matchers::MatchFinder::MatchResult& result) {
    const auto* call   = result.Nodes.getNodeAs<clang::Expr>("call");
    const auto* lambda = result.Nodes.getNodeAs<clang::LambdaExpr>("lambda");
    if (call == nullptr || lambda == nullptr || !captures_by_reference(*lambda) ||
        !lambda->getCallOperator()->getReturnType()->isVoidType())
        return;
    const clang::SourceManager& sm   = *result.SourceManager;
    const clang::SourceLocation site = sm.getExpansionLoc(call->getBeginLoc());
    if (site.isInvalid())
        return;
    const std::string form =
        d_kinds.empty() ? std::format("// {}: <reason>", d_marker) : std::format("// {}: <kind> <reason>", d_marker);
    const std::optional<llvm::StringRef> line = marker_line(sm, site, d_marker);
    if (!line) {
        diag(site, "%0") << std::format("for_each with a lambda that captures by reference and returns nothing is a "
                                        "raw loop; make it a fold or a transform, or mark it '{}' on its line or in "
                                        "the comment block directly above it",
                                        form);
        return;
    }
    if (!reason_has_kind(*line, d_marker, d_kinds, d_implements_kind))
        diag(site, "%0") << std::format("the marker's reason does not open with its kind; write '{}', the kind one "
                                        "of {}",
                                        form,
                                        spelled_kinds(d_kinds, d_implements_kind));
}
