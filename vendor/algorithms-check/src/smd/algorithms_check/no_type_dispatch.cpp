// src/smd/algorithms_check/no_type_dispatch.cpp                    -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <smd/algorithms_check/no_type_dispatch.hpp>

#include <smd/algorithms_check/marker.hpp>

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyDiagnosticConsumer.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/TypeLoc.h>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <clang/ASTMatchers/ASTMatchers.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>

#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>

#include <format>
#include <ranges>
#include <string>
#include <vector>

namespace {

// Whether an expression refers to what a generic lambda was handed: one of
// its call operator's parameters, or one of that operator's own template
// parameters, which sit at `depth`.
class refers_to_visited : public clang::RecursiveASTVisitor<refers_to_visited> {
  public:
    refers_to_visited(const clang::CXXMethodDecl* call_operator, unsigned depth)
        : d_call_operator(call_operator), d_depth(depth) {}

    bool VisitDeclRefExpr(const clang::DeclRefExpr* reference) {
        const auto* parameter = llvm::dyn_cast<clang::ParmVarDecl>(reference->getDecl());
        d_found               = d_found || (parameter != nullptr && parameter->getDeclContext() == d_call_operator);
        return !d_found;
    }

    bool VisitTemplateTypeParmTypeLoc(clang::TemplateTypeParmTypeLoc location) {
        d_found = d_found || location.getTypePtr()->getDepth() == d_depth;
        return !d_found;
    }

    bool found() const { return d_found; }

  private:
    const clang::CXXMethodDecl* d_call_operator;
    unsigned                    d_depth;
    bool                        d_found = false;
};

} // namespace

smd::algorithms_check::NoTypeDispatchCheck::NoTypeDispatchCheck(llvm::StringRef                name,
                                                                clang::tidy::ClangTidyContext* context)
    : clang::tidy::ClangTidyCheck(name, context),
      d_marker(Options.get("Marker", "type dispatch")),
      d_suggestion(Options.get("Suggestion",
                               "write the visitor as an overload set, one case per alternative, so that a missing "
                               "alternative is a compile error")),
      d_visit_functions(Options.get("VisitFunctions", "::std::visit")) {}

void smd::algorithms_check::NoTypeDispatchCheck::storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) {
    Options.store(options, "Marker", d_marker);
    Options.store(options, "Suggestion", d_suggestion);
    Options.store(options, "VisitFunctions", d_visit_functions);
}

void smd::algorithms_check::NoTypeDispatchCheck::registerMatchers(clang::ast_matchers::MatchFinder* finder) {
    using namespace clang::ast_matchers;
    const auto                         names = split_list(d_visit_functions);
    const std::vector<llvm::StringRef> visit_names(
        std::from_range, names | std::views::transform([](const std::string& n) { return llvm::StringRef(n); }));
    const auto visitor = ignoringImplicit(
        anyOf(lambdaExpr().bind("visitor"),
              declRefExpr(to(varDecl(hasInitializer(ignoringImplicit(lambdaExpr().bind("visitor"))))))));
    // A call to a visit function: resolved, or, in a template body where the
    // variant is dependent, still an unresolved name.
    const auto visit_call =
        callExpr(unless(isInTemplateInstantiation()),
                 anyOf(callee(functionDecl(hasAnyName(visit_names))),
                       callee(unresolvedLookupExpr(hasAnyDeclaration(namedDecl(hasAnyName(visit_names)))))),
                 hasArgument(0, visitor));
    const auto member_visit =
        cxxMemberCallExpr(unless(isInTemplateInstantiation()),
                          callee(cxxMethodDecl(hasName("visit"), ofClass(hasName("::std::variant")))),
                          hasArgument(0, visitor));
    finder->addMatcher(visit_call, this);
    finder->addMatcher(member_visit, this);
}

void smd::algorithms_check::NoTypeDispatchCheck::check(const clang::ast_matchers::MatchFinder::MatchResult& result) {
    using namespace clang::ast_matchers;
    const auto* visitor = result.Nodes.getNodeAs<clang::LambdaExpr>("visitor");
    if (visitor == nullptr || !visitor->isGenericLambda())
        return;
    const clang::CXXMethodDecl*        call_operator = visitor->getCallOperator();
    const clang::FunctionTemplateDecl* pattern       = call_operator->getDescribedFunctionTemplate();
    if (pattern == nullptr)
        return;
    const unsigned depth = pattern->getTemplateParameters()->getDepth();
    // The head of each chain: an `else if constexpr` is the same chain.
    const auto heads = match(findAll(ifStmt(isConstexpr(), unless(hasParent(ifStmt(isConstexpr())))).bind("if")),
                             *visitor->getBody(),
                             *result.Context);
    const clang::SourceManager& sm = *result.SourceManager;
    // substrate generic algorithm: effect walk, one diagnostic per chain
    for (const BoundNodes& head : heads) {
        const auto*       statement = head.getNodeAs<clang::IfStmt>("if");
        refers_to_visited refers(call_operator, depth);
        refers.TraverseStmt(const_cast<clang::Expr*>(statement->getCond()));
        const clang::SourceLocation site = sm.getExpansionLoc(statement->getBeginLoc());
        if (!refers.found() || site.isInvalid() || marker_line(sm, site, d_marker))
            continue;
        diag(site, "%0") << std::format("an 'if constexpr' chain over the type a visitor was handed; {}, or mark it "
                                        "'// {}: <reason>' on its line or in the comment block directly above it",
                                        d_suggestion,
                                        d_marker);
    }
}
