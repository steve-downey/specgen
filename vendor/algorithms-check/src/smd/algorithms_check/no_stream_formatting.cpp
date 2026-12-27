// src/smd/algorithms_check/no_stream_formatting.cpp                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <smd/algorithms_check/no_stream_formatting.hpp>

#include <smd/algorithms_check/marker.hpp>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyDiagnosticConsumer.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/AST/Expr.h>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <clang/ASTMatchers/ASTMatchers.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/StringRef.h>

#include <format>
#include <string>

smd::algorithms_check::NoStreamFormattingCheck::NoStreamFormattingCheck(llvm::StringRef                name,
                                                                        clang::tidy::ClangTidyContext* context)
    : clang::tidy::ClangTidyCheck(name, context),
      d_marker(Options.get("Marker", "stream formatting")),
      d_suggestion(Options.get("Suggestion",
                               "build the text with std::format and write it whole, or print it with "
                               "std::print")) {}

void smd::algorithms_check::NoStreamFormattingCheck::storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) {
    Options.store(options, "Marker", d_marker);
    Options.store(options, "Suggestion", d_suggestion);
}

void smd::algorithms_check::NoStreamFormattingCheck::registerMatchers(clang::ast_matchers::MatchFinder* finder) {
    using namespace clang::ast_matchers;
    const auto stream = hasType(hasUnqualifiedDesugaredType(
        recordType(hasDeclaration(cxxRecordDecl(isSameOrDerivedFrom(hasName("::std::basic_ostream")))))));
    const auto text_record =
        recordType(hasDeclaration(namedDecl(hasAnyName("::std::basic_string", "::std::basic_string_view"))));
    const auto buffer_record =
        recordType(hasDeclaration(cxxRecordDecl(isSameOrDerivedFrom(hasName("::std::basic_streambuf")))));
    // Text, or a buffer: the operand as written, before the decay of an
    // array to a pointer.
    const auto bytes = ignoringParenImpCasts(expr(hasType(
        qualType(anyOf(isAnyCharacter(),
                       hasUnqualifiedDesugaredType(anyOf(
                           text_record,
                           pointerType(pointee(anyOf(isAnyCharacter(), hasUnqualifiedDesugaredType(buffer_record)))),
                           arrayType(hasElementType(isAnyCharacter())))))))));
    finder->addMatcher(
        cxxOperatorCallExpr(unless(isInTemplateInstantiation()),
                            hasOverloadedOperatorName("<<"),
                            argumentCountIs(2),
                            hasArgument(0, expr(stream)),
                            hasArgument(1, expr(unless(bytes), unless(isTypeDependent())).bind("value")))
            .bind("insertion"),
        this);
}

void smd::algorithms_check::NoStreamFormattingCheck::check(
    const clang::ast_matchers::MatchFinder::MatchResult& result) {
    const auto* insertion = result.Nodes.getNodeAs<clang::Expr>("insertion");
    const auto* value     = result.Nodes.getNodeAs<clang::Expr>("value");
    if (insertion == nullptr || value == nullptr)
        return;
    const clang::SourceManager& sm   = *result.SourceManager;
    const clang::SourceLocation site = sm.getExpansionLoc(value->getBeginLoc());
    if (site.isInvalid() || marker_line(sm, site, d_marker))
        return;
    diag(site, "%0") << std::format("a stream formats a value of type '{}'; {}, or mark it '// {}: <reason>' on its "
                                    "line or in the comment block directly above it",
                                    value->IgnoreParenImpCasts()->getType().getAsString(),
                                    d_suggestion,
                                    d_marker);
}
