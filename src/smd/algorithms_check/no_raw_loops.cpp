// src/smd/algorithms_check/no_raw_loops.cpp                        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <smd/algorithms_check/no_raw_loops.hpp>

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
#include <optional>
#include <string>

smd::algorithms_check::NoRawLoopsCheck::NoRawLoopsCheck(llvm::StringRef name, clang::tidy::ClangTidyContext* context)
    : clang::tidy::ClangTidyCheck(name, context),
      d_marker(Options.get("Marker", "substrate generic algorithm")),
      d_kinds_option(Options.get("Kinds", "implements;scatter;effect walk;tree walk;cursor scan;awaiting rewrite")),
      d_kinds(split_list(d_kinds_option)),
      d_implements_kind(Options.get("ImplementsKind", "implements")) {}

void smd::algorithms_check::NoRawLoopsCheck::storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) {
    Options.store(options, "Marker", d_marker);
    Options.store(options, "Kinds", d_kinds_option);
    Options.store(options, "ImplementsKind", d_implements_kind);
}

void smd::algorithms_check::NoRawLoopsCheck::registerMatchers(clang::ast_matchers::MatchFinder* finder) {
    using namespace clang::ast_matchers;
    // One site per loop as written: a loop in a template body is matched in
    // the template, not once per instantiation.
    finder->addMatcher(forStmt(unless(isInTemplateInstantiation())).bind("loop"), this);
    finder->addMatcher(cxxForRangeStmt(unless(isInTemplateInstantiation())).bind("loop"), this);
    finder->addMatcher(whileStmt(unless(isInTemplateInstantiation())).bind("loop"), this);
    finder->addMatcher(doStmt(unless(isInTemplateInstantiation())).bind("loop"), this);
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
