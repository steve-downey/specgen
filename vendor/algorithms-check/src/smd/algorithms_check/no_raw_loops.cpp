// src/smd/algorithms_check/no_raw_loops.cpp                        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <smd/algorithms_check/no_raw_loops.hpp>

#include <smd/algorithms_check/marker.hpp>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyDiagnosticConsumer.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/TemplateName.h>
#include <clang/AST/Type.h>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <clang/ASTMatchers/ASTMatchers.h>
#include <clang/ASTMatchers/ASTMatchersInternal.h>
#include <clang/ASTMatchers/ASTMatchersMacros.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>

#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

smd::algorithms_check::NoRawLoopsCheck::NoRawLoopsCheck(llvm::StringRef name, clang::tidy::ClangTidyContext* context)
    : clang::tidy::ClangTidyCheck(name, context),
      d_marker(Options.get("Marker", "substrate generic algorithm")),
      d_kinds_option(Options.get("Kinds", "implements;scatter;effect walk;tree walk;cursor scan;awaiting rewrite")),
      d_kinds(split_list(d_kinds_option)),
      d_implements_kind(Options.get("ImplementsKind", "implements")),
      d_error_types_option(Options.get("ErrorTypes", "::std::unexpected")),
      d_error_types(split_list(d_error_types_option)),
      d_short_circuit_suggestion(
          Options.get("ShortCircuitSuggestion", "fold over the sequence with a fold that stops at the first error")) {}

void smd::algorithms_check::NoRawLoopsCheck::storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) {
    Options.store(options, "Marker", d_marker);
    Options.store(options, "Kinds", d_kinds_option);
    Options.store(options, "ImplementsKind", d_implements_kind);
    Options.store(options, "ErrorTypes", d_error_types_option);
    Options.store(options, "ShortCircuitSuggestion", d_short_circuit_suggestion);
}

namespace {

// A type spelled with a template's name: `T<A>` with its arguments written,
// or `T` with them left to deduction. Either may still be dependent, and so
// has no declaration of its own yet.
AST_MATCHER_P(clang::Type, spells_template, clang::ast_matchers::internal::Matcher<clang::NamedDecl>, inner) {
    const clang::TemplateName name = llvm::isa<clang::TemplateSpecializationType>(Node)
                                         ? llvm::cast<clang::TemplateSpecializationType>(Node).getTemplateName()
                                     : llvm::isa<clang::DeducedTemplateSpecializationType>(Node)
                                         ? llvm::cast<clang::DeducedTemplateSpecializationType>(Node).getTemplateName()
                                         : clang::TemplateName();
    const clang::TemplateDecl* decl = name.isNull() ? nullptr : name.getAsTemplateDecl();
    return decl != nullptr && inner.matches(*decl, Finder, Builder);
}

} // namespace

void smd::algorithms_check::NoRawLoopsCheck::registerMatchers(clang::ast_matchers::MatchFinder* finder) {
    using namespace clang::ast_matchers;
    const std::vector<llvm::StringRef> error_names(
        std::from_range,
        d_error_types | std::views::transform([](const std::string& n) { return llvm::StringRef(n); }));
    const auto error_template = namedDecl(hasAnyName(error_names));
    // An error value: an object of one of the error templates, or, in a
    // template body where the argument is dependent, a construction spelled
    // with the template's name.
    const auto error_value =
        expr(anyOf(hasType(hasUnqualifiedDesugaredType(recordType(hasDeclaration(
                       classTemplateSpecializationDecl(hasSpecializedTemplate(classTemplateDecl(error_template))))))),
                   cxxUnresolvedConstructExpr(hasType(type(spells_template(error_template))))));
    // A return of an error from the loop's own function: a return in a lambda
    // inside the loop leaves only the lambda.
    const auto stops_at_error =
        optionally(hasDescendant(returnStmt(forCallable(equalsBoundNode("callable")),
                                            hasReturnValue(anyOf(error_value, hasDescendant(error_value))))
                                     .bind("failure")));
    const auto site = [&](auto loop) {
        // One site per loop as written: a loop in a template body is matched
        // in the template, not once per instantiation.
        return loop(unless(isInTemplateInstantiation()), forCallable(decl().bind("callable")), stops_at_error)
            .bind("loop");
    };
    finder->addMatcher(site(forStmt), this);
    finder->addMatcher(site(cxxForRangeStmt), this);
    finder->addMatcher(site(whileStmt), this);
    finder->addMatcher(site(doStmt), this);
}

void smd::algorithms_check::NoRawLoopsCheck::check(const clang::ast_matchers::MatchFinder::MatchResult& result) {
    const auto* loop = result.Nodes.getNodeAs<clang::Stmt>("loop");
    if (loop == nullptr)
        return;
    const clang::SourceManager& sm = *result.SourceManager;
    // The expansion location: a loop produced by a macro is a site at the
    // macro's use.
    const clang::SourceLocation site = sm.getExpansionLoc(loop->getBeginLoc());
    if (site.isInvalid())
        return;
    const std::string form =
        d_kinds.empty() ? std::format("// {}: <reason>", d_marker) : std::format("// {}: <kind> <reason>", d_marker);
    const std::optional<llvm::StringRef> line = marker_line(sm, site, d_marker);
    if (!line && result.Nodes.getNodeAs<clang::ReturnStmt>("failure") != nullptr) {
        diag(site, "%0") << std::format("raw loop that stops at its first error, outside a {}; {}, or mark it '{}' "
                                        "on the loop line or in the comment block directly above it",
                                        d_marker,
                                        d_short_circuit_suggestion,
                                        form);
        return;
    }
    if (!line) {
        diag(site, "%0") << std::format("raw loop outside a {}; convert it to a named algorithm, or mark it '{}' on "
                                        "the loop line or in the comment block directly above it",
                                        d_marker,
                                        form);
        return;
    }
    if (!reason_has_kind(*line, d_marker, d_kinds, d_implements_kind))
        diag(site, "%0") << std::format("the marker's reason does not open with its kind; write '{}', the kind one "
                                        "of {}",
                                        form,
                                        spelled_kinds(d_kinds, d_implements_kind));
}
