// tools/tidy/specgen_census_check.cpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The loop-expression census (docs/plans/loop-expression-review.md, stage
// "census"): one report-only check, `specgen-census`, that lists the places
// where the "No raw loops" doctrine (docs/CODING_RULES.md) is met by the
// letter and perhaps not by the spirit. It is not a gate and `style` does not
// run it; the `census` target does, and tools/tidy/census-report.py turns
// what it prints into docs/plans/loop-expression-census.md.
//
// Every finding is one warning whose message is `census <kind>: <fields>`,
// the fields `name=value` separated by "; ". Four kinds:
//
//   iota       a use of std::views::iota, with how each integer lambda
//              parameter of the statement using it is itself used
//   for-each   a call of std::ranges::for_each or std::for_each, with what
//              its lambda writes through the variables it captures
//   neighbour  a subscript at `i + n` or `i - n` for a literal `n`, and
//              whether what it reads is a character
//   loop       a loop statement, with its marker's reason
//
// This file registers its own module, so the gate checks in
// specgen_tidy_module.cpp are untouched by it.

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyModule.h"

#include <clang/AST/ASTContext.h>
#include <clang/AST/ASTTypeTraits.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/LambdaCapture.h>
#include <clang/AST/OperationKinds.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/StmtCXX.h>
#include <clang/AST/Type.h>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <clang/ASTMatchers/ASTMatchers.h>
#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/Lambda.h>
#include <clang/Basic/OperatorKinds.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>

#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringExtras.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::tidy {

namespace {

constexpr llvm::StringRef kMarker = "substrate generic algorithm";

// How much of an expression a report quotes.
constexpr std::size_t kQuoted = 110;

// `text` on one line, its runs of whitespace single spaces, cut to kQuoted.
std::string one_line(llvm::StringRef text) {
    llvm::SmallVector<llvm::StringRef, 16> words;
    llvm::SplitString(text, words);
    std::string joined = llvm::join(words, " ");
    if (joined.size() > kQuoted)
        joined = joined.substr(0, kQuoted - 3) + "...";
    return joined;
}

std::string source_of(const clang::ASTContext& context, clang::SourceRange range) {
    return one_line(clang::Lexer::getSourceText(
        clang::CharSourceRange::getTokenRange(range), context.getSourceManager(), context.getLangOpts()));
}

bool is_lambda_call(const clang::FunctionDecl* function) {
    const auto* method = llvm::dyn_cast<clang::CXXMethodDecl>(function);
    return method != nullptr && method->getParent()->isLambda();
}

// The named function `node` is written in: a lambda's own call operator is
// looked through, since the census groups sites by the function a reader
// would open.
std::string enclosing_function(clang::ASTContext& context, const clang::DynTypedNode& node) {
    const auto parents = context.getParents(node);
    if (parents.empty())
        return "(namespace scope)";
    const clang::DynTypedNode& parent = parents[0];
    if (const auto* function = parent.get<clang::FunctionDecl>(); function != nullptr && !is_lambda_call(function)) {
        const auto* method = llvm::dyn_cast<clang::CXXMethodDecl>(function);
        return method != nullptr
                   ? std::format("{}::{}", method->getParent()->getNameAsString(), function->getNameAsString())
                   : function->getNameAsString();
    }
    return enclosing_function(context, parent);
}

template <class Node>
std::string function_of(clang::ASTContext& context, const Node& node) {
    return enclosing_function(context, clang::DynTypedNode::create(node));
}

// Is an lvalue expression rooted in `this`: `d_out`, `this->d_out.items`?
bool rooted_in_this(const clang::Expr* expr) {
    expr = expr->IgnoreParenImpCasts();
    if (llvm::isa<clang::CXXThisExpr>(expr))
        return true;
    if (const auto* member = llvm::dyn_cast<clang::MemberExpr>(expr))
        return rooted_in_this(member->getBase());
    if (const auto* subscript = llvm::dyn_cast<clang::ArraySubscriptExpr>(expr))
        return rooted_in_this(subscript->getBase());
    if (const auto* call = llvm::dyn_cast<clang::CXXOperatorCallExpr>(expr))
        return call->getNumArgs() > 0 && call->getOperator() == clang::OO_Subscript && rooted_in_this(call->getArg(0));
    return false;
}

// The variable an lvalue expression is rooted in: `out` for `out`,
// `out.items`, `out[i].text`, `out.back().text` and `*out`.
const clang::ValueDecl* root_variable(const clang::Expr* expr) {
    expr = expr->IgnoreParenImpCasts();
    if (const auto* ref = llvm::dyn_cast<clang::DeclRefExpr>(expr))
        return ref->getDecl();
    if (const auto* member = llvm::dyn_cast<clang::MemberExpr>(expr))
        return root_variable(member->getBase());
    if (const auto* subscript = llvm::dyn_cast<clang::ArraySubscriptExpr>(expr))
        return root_variable(subscript->getBase());
    if (const auto* call = llvm::dyn_cast<clang::CXXOperatorCallExpr>(expr)) {
        const clang::OverloadedOperatorKind op = call->getOperator();
        return call->getNumArgs() > 0 && (op == clang::OO_Subscript || op == clang::OO_Star || op == clang::OO_Arrow)
                   ? root_variable(call->getArg(0))
                   : nullptr;
    }
    if (const auto* call = llvm::dyn_cast<clang::CXXMemberCallExpr>(expr)) {
        const clang::Expr* object = call->getImplicitObjectArgument();
        return object != nullptr ? root_variable(object) : nullptr;
    }
    if (const auto* unary = llvm::dyn_cast<clang::UnaryOperator>(expr))
        return unary->getOpcode() == clang::UO_Deref ? root_variable(unary->getSubExpr()) : nullptr;
    return nullptr;
}

// What a lambda body does to the variables it captured by reference, to its
// own parameters (written `element`) and to the object it is a member
// function of (written `this`). A non-const member call counts as a write,
// which over-reports the accessors that have a non-const overload (`back`,
// `begin`); the census is read by a person, and a missed write would mislead
// where an extra one does not.
class WriteCollector : public clang::RecursiveASTVisitor<WriteCollector> {
  public:
    WriteCollector(std::set<const clang::ValueDecl*> captured, std::set<const clang::ValueDecl*> parameters)
        : d_captured(std::move(captured)), d_parameters(std::move(parameters)) {}

    bool VisitBinaryOperator(clang::BinaryOperator* op) {
        if (op->isAssignmentOp())
            record(op->getLHS(), op->getOpcodeStr().str());
        return true;
    }

    bool VisitUnaryOperator(clang::UnaryOperator* op) {
        if (op->isIncrementDecrementOp())
            record(op->getSubExpr(), clang::UnaryOperator::getOpcodeStr(op->getOpcode()).str());
        return true;
    }

    bool VisitCXXMemberCallExpr(clang::CXXMemberCallExpr* call) {
        const clang::CXXMethodDecl* method = call->getMethodDecl();
        const clang::Expr*          object = call->getImplicitObjectArgument();
        if (method != nullptr && object != nullptr && !method->isConst())
            record(object, std::format(".{}", method->getNameAsString()));
        return true;
    }

    bool VisitCXXOperatorCallExpr(clang::CXXOperatorCallExpr* call) {
        if (call->getNumArgs() == 0)
            return true;
        const clang::OverloadedOperatorKind op = call->getOperator();
        if (call->isAssignmentOp() || op == clang::OO_PlusPlus || op == clang::OO_MinusMinus ||
            op == clang::OO_LessLess)
            record(call->getArg(0), clang::getOperatorSpelling(op));
        else if (op == clang::OO_Call)
            record(call->getArg(0), "()");
        return true;
    }

    std::string report() const { return d_writes.empty() ? "(none)" : llvm::join(d_writes, ", "); }

  private:
    void record(const clang::Expr* target, const std::string& how) {
        const std::string_view  gap  = how.starts_with('.') ? "" : " ";
        const clang::ValueDecl* root = root_variable(target);
        if (root != nullptr && d_captured.contains(root))
            d_writes.insert(std::format("{}{}{}", root->getNameAsString(), gap, how));
        else if (root != nullptr && d_parameters.contains(root))
            d_writes.insert(std::format("element{}{}", gap, how));
        else if (rooted_in_this(target))
            d_writes.insert(std::format("this{}{}", gap, how));
    }

    std::set<const clang::ValueDecl*> d_captured;
    std::set<const clang::ValueDecl*> d_parameters;
    std::set<std::string>             d_writes;
};

// Does a lambda body return a value? Asked only of a generic lambda, whose
// return type is not deduced until it is instantiated.
class ValueReturnFinder : public clang::RecursiveASTVisitor<ValueReturnFinder> {
  public:
    // A lambda inside the body returns for itself.
    bool TraverseLambdaExpr(clang::LambdaExpr*) { return true; }
    bool VisitReturnStmt(clang::ReturnStmt* statement) {
        d_found = d_found || statement->getRetValue() != nullptr;
        return true;
    }
    bool found() const { return d_found; }

  private:
    bool d_found = false;
};

// How one integer lambda parameter is used.
struct IndexUse {
    std::string name;
    unsigned    uses       = 0; // every mention
    unsigned    subscripts = 0; // `xs[i]`
    unsigned    neighbours = 0; // `xs[i + 1]`, `xs[i - 1]`
};

bool is_index_type(clang::QualType type) {
    const clang::QualType value = type.getNonReferenceType();
    return value->isIntegerType() && !value->isBooleanType() && !value->isAnyCharacterType() &&
           !value->isEnumeralType();
}

// The parameter a subscript's index names, and whether it is offset by a
// literal: `i` gives {i, false}, `i + 1` gives {i, true}.
std::optional<std::pair<const clang::ValueDecl*, bool>> index_variable(const clang::Expr* index) {
    index = index->IgnoreParenImpCasts();
    if (const auto* ref = llvm::dyn_cast<clang::DeclRefExpr>(index))
        return std::pair{ref->getDecl(), false};
    const auto* offset = llvm::dyn_cast<clang::BinaryOperator>(index);
    if (offset == nullptr || !offset->isAdditiveOp())
        return std::nullopt;
    const auto* base = llvm::dyn_cast<clang::DeclRefExpr>(offset->getLHS()->IgnoreParenImpCasts());
    if (base == nullptr || !llvm::isa<clang::IntegerLiteral>(offset->getRHS()->IgnoreParenImpCasts()))
        return std::nullopt;
    return std::pair{base->getDecl(), true};
}

// Every integer parameter of every lambda under a statement, and its uses.
class IndexUseCollector : public clang::RecursiveASTVisitor<IndexUseCollector> {
  public:
    bool VisitParmVarDecl(clang::ParmVarDecl* parameter) {
        const auto* owner = llvm::dyn_cast_or_null<clang::FunctionDecl>(parameter->getDeclContext());
        if (owner != nullptr && is_lambda_call(owner) && is_index_type(parameter->getType()))
            d_uses.try_emplace(parameter, IndexUse{parameter->getNameAsString()});
        return true;
    }

    bool VisitDeclRefExpr(clang::DeclRefExpr* ref) {
        if (const auto found = d_uses.find(ref->getDecl()); found != d_uses.end())
            ++found->second.uses;
        return true;
    }

    bool VisitArraySubscriptExpr(clang::ArraySubscriptExpr* subscript) {
        count(subscript->getIdx());
        return true;
    }

    bool VisitCXXOperatorCallExpr(clang::CXXOperatorCallExpr* call) {
        if (call->getOperator() == clang::OO_Subscript && call->getNumArgs() == 2)
            count(call->getArg(1));
        return true;
    }

    std::string report() const {
        if (d_uses.empty())
            return "(no integer lambda parameter)";
        return d_uses | std::views::values | std::views::transform([](const IndexUse& use) {
                   return std::format("{}: {} uses, {} as subscript, {} as neighbour",
                                      use.name,
                                      use.uses,
                                      use.subscripts,
                                      use.neighbours);
               }) |
               std::views::join_with(std::string(" / ")) | std::ranges::to<std::string>();
    }

  private:
    void count(const clang::Expr* index) {
        const auto named = index_variable(index);
        if (!named)
            return;
        const auto found = d_uses.find(named->first);
        if (found == d_uses.end())
            return;
        ++(named->second ? found->second.neighbours : found->second.subscripts);
    }

    std::map<const clang::ValueDecl*, IndexUse> d_uses;
};

// Does a statement mention `variable`?
class MentionFinder : public clang::RecursiveASTVisitor<MentionFinder> {
  public:
    explicit MentionFinder(const clang::ValueDecl* variable) : d_variable(variable) {}
    bool VisitDeclRefExpr(clang::DeclRefExpr* ref) {
        d_found = d_found || ref->getDecl() == d_variable;
        return true;
    }
    bool found() const { return d_found; }

  private:
    const clang::ValueDecl* d_variable;
    bool                    d_found = false;
};

// The statement directly inside a compound statement that `node` is part of,
// and that compound statement.
struct Placed {
    const clang::Stmt*         statement;
    const clang::CompoundStmt* block;
};

std::optional<Placed> enclosing_statement(clang::ASTContext& context, const clang::DynTypedNode& node) {
    const auto parents = context.getParents(node);
    if (parents.empty())
        return std::nullopt;
    const clang::DynTypedNode& parent = parents[0];
    const auto*                self   = node.get<clang::Stmt>();
    const auto*                block  = parent.get<clang::CompoundStmt>();
    if (self != nullptr && block != nullptr)
        return Placed{self, block};
    return enclosing_statement(context, parent);
}

// The statements an iota's indices can reach: the one it is written in, and
// where that one only names the range (`const auto indices = iota(...)`),
// the later statements of the block that mention the name.
std::vector<const clang::Stmt*> reach_of(const Placed& placed) {
    std::vector<const clang::Stmt*> reach{placed.statement};
    const auto*                     declared = llvm::dyn_cast<clang::DeclStmt>(placed.statement);
    if (declared == nullptr || !declared->isSingleDecl())
        return reach;
    const auto* variable = llvm::dyn_cast<clang::VarDecl>(declared->getSingleDecl());
    if (variable == nullptr)
        return reach;
    std::ranges::copy(placed.block->body() | std::views::filter([&](const clang::Stmt* sibling) {
                          if (sibling == placed.statement)
                              return false;
                          MentionFinder finder(variable);
                          finder.TraverseStmt(const_cast<clang::Stmt*>(sibling));
                          return finder.found();
                      }),
                      std::back_inserter(reach));
    return reach;
}

// A marker's reason: what follows the marker, down to the loop.
std::string cleaned_reason(llvm::StringRef text) {
    llvm::SmallVector<llvm::StringRef, 8> lines;
    text.split(lines, '\n');
    std::string       joined = lines | std::views::transform([](llvm::StringRef line) {
                             llvm::StringRef trimmed = line.trim(" \t");
                             trimmed.consume_front("//");
                             trimmed.consume_front("/*");
                             trimmed.consume_front("*");
                             trimmed.consume_back("*/");
                             return trimmed.trim(" \t").str();
                               }) |
                               std::views::filter([](const std::string& line) { return !line.empty(); }) |
                               std::views::join_with(' ') | std::ranges::to<std::string>();
    const std::size_t first  = joined.find_first_not_of(":;,. -");
    return first == std::string::npos ? "(no reason given)" : joined.substr(first);
}

bool is_comment_line(llvm::StringRef line) {
    const llvm::StringRef trimmed = line.ltrim(" \t");
    return trimmed.starts_with("//") || trimmed.starts_with("/*") || trimmed.starts_with("*");
}

// Where the marker is, in the contiguous comment lines that end just before
// `begin`, a line's first offset.
std::optional<std::size_t> marker_above(llvm::StringRef buffer, std::size_t begin) {
    if (begin == 0)
        return std::nullopt;
    const std::size_t     previous = buffer.rfind('\n', begin - 1) + 1;
    const llvm::StringRef line     = buffer.slice(previous, begin - 1);
    if (!is_comment_line(line))
        return std::nullopt;
    if (const std::size_t at = line.find(kMarker); at != llvm::StringRef::npos)
        return previous + at;
    return marker_above(buffer, previous);
}

std::string reason_at(const clang::SourceManager& sm, clang::SourceLocation site) {
    const auto [file, offset]    = sm.getDecomposedLoc(site);
    bool                  broken = false;
    const llvm::StringRef buffer = sm.getBufferData(file, &broken);
    if (broken)
        return "(unreadable)";
    const std::size_t line_begin = buffer.rfind('\n', offset) + 1;
    const std::size_t found_end  = buffer.find('\n', offset);
    const std::size_t line_end   = found_end == llvm::StringRef::npos ? buffer.size() : found_end;
    if (const std::size_t at = buffer.slice(line_begin, line_end).find(kMarker); at != llvm::StringRef::npos)
        return cleaned_reason(buffer.slice(line_begin + at + kMarker.size(), line_end));
    if (const auto at = marker_above(buffer, line_begin))
        return cleaned_reason(buffer.slice(*at + kMarker.size(), line_begin));
    return "(unmarked)";
}

std::string loop_kind(const clang::Stmt* loop) {
    if (llvm::isa<clang::ForStmt>(loop))
        return "for";
    if (llvm::isa<clang::CXXForRangeStmt>(loop))
        return "range-for";
    if (llvm::isa<clang::WhileStmt>(loop))
        return "while";
    return "do";
}

// The lambda an argument is: written in place, or a local variable
// initialized with one (`const auto keep = [&](...) {...};`).
const clang::LambdaExpr* as_lambda(const clang::Expr* argument) {
    const clang::Expr* spelled = argument->IgnoreUnlessSpelledInSource();
    if (const auto* lambda = llvm::dyn_cast<clang::LambdaExpr>(spelled))
        return lambda;
    const auto* named = llvm::dyn_cast<clang::DeclRefExpr>(spelled);
    if (named == nullptr)
        return nullptr;
    const auto* variable = llvm::dyn_cast<clang::VarDecl>(named->getDecl());
    return variable != nullptr && variable->hasInit()
               ? llvm::dyn_cast<clang::LambdaExpr>(variable->getInit()->IgnoreUnlessSpelledInSource())
               : nullptr;
}

// The lambda a call is handed, if it is handed one.
const clang::LambdaExpr* lambda_argument(const clang::CallExpr& call) {
    const auto arguments = call.arguments();
    // An operator call's first argument is the function object itself.
    const auto handed = std::ranges::subrange(
        arguments.begin() + (llvm::isa<clang::CXXOperatorCallExpr>(call) ? 1 : 0), arguments.end());
    const auto found = std::ranges::find_if(handed, [](const clang::Expr* a) { return as_lambda(a) != nullptr; });
    return found == handed.end() ? nullptr : as_lambda(*found);
}

// What kind of variable a neighbour read is indexed by.
std::string index_kind(clang::ASTContext& context, const clang::ValueDecl* variable) {
    if (const auto* parameter = llvm::dyn_cast<clang::ParmVarDecl>(variable)) {
        const auto* owner = llvm::dyn_cast_or_null<clang::FunctionDecl>(parameter->getDeclContext());
        return owner != nullptr && is_lambda_call(owner) ? "lambda parameter" : "function parameter";
    }
    const auto* local = llvm::dyn_cast<clang::VarDecl>(variable);
    if (local == nullptr)
        return "other";
    const auto declared = context.getParents(*local);
    if (declared.empty() || declared[0].get<clang::DeclStmt>() == nullptr)
        return "other";
    const auto holders = context.getParents(declared[0]);
    return !holders.empty() && holders[0].get<clang::ForStmt>() != nullptr ? "for index" : "local";
}

} // namespace

class CensusCheck : public clang::tidy::ClangTidyCheck {
  public:
    using clang::tidy::ClangTidyCheck::ClangTidyCheck;

    void registerMatchers(clang::ast_matchers::MatchFinder* finder) override {
        using namespace clang::ast_matchers;
        // A loop is matched once, in the template it is written in. The
        // expression kinds are matched in instantiations as well: what is
        // a call of `std::views::iota` once the types are known can be an
        // unresolved name in the template itself, and would go uncounted.
        // Each instantiation reports the same place, and the report keeps
        // one. A template nothing instantiates is the census's blind spot.
        const auto written = unless(isInTemplateInstantiation());

        finder->addMatcher(declRefExpr(to(varDecl(hasName("::std::ranges::views::iota")))).bind("iota"), this);

        finder->addMatcher(
            cxxOperatorCallExpr(
                hasOverloadedOperatorName("()"),
                hasArgument(0, ignoringParenImpCasts(declRefExpr(to(varDecl(hasName("::std::ranges::for_each")))))))
                .bind("for-each"),
            this);
        finder->addMatcher(callExpr(callee(functionDecl(hasName("::std::for_each")))).bind("for-each"), this);

        const auto offset = ignoringParenImpCasts(
            binaryOperator(hasAnyOperatorName("+", "-"),
                           hasLHS(ignoringParenImpCasts(declRefExpr(to(valueDecl().bind("index"))))),
                           hasRHS(ignoringParenImpCasts(integerLiteral()))));
        finder->addMatcher(arraySubscriptExpr(hasIndex(offset)).bind("neighbour"), this);
        finder->addMatcher(
            cxxOperatorCallExpr(hasOverloadedOperatorName("[]"), hasArgument(1, offset)).bind("neighbour"), this);

        finder->addMatcher(forStmt(written).bind("loop"), this);
        finder->addMatcher(cxxForRangeStmt(written).bind("loop"), this);
        finder->addMatcher(whileStmt(written).bind("loop"), this);
        finder->addMatcher(doStmt(written).bind("loop"), this);
    }

    void check(const clang::ast_matchers::MatchFinder::MatchResult& result) override {
        clang::ASTContext& context = *result.Context;
        if (const auto* iota = result.Nodes.getNodeAs<clang::DeclRefExpr>("iota"))
            report_iota(context, *iota);
        if (const auto* call = result.Nodes.getNodeAs<clang::CallExpr>("for-each"))
            report_for_each(context, *call);
        if (const auto* read = result.Nodes.getNodeAs<clang::Expr>("neighbour"))
            report_neighbour(context, *read, *result.Nodes.getNodeAs<clang::ValueDecl>("index"));
        if (const auto* loop = result.Nodes.getNodeAs<clang::Stmt>("loop"))
            report_loop(context, *loop);
    }

  private:
    void report(const clang::ASTContext& context, clang::SourceLocation at, const std::string& message) {
        const clang::SourceLocation site = context.getSourceManager().getExpansionLoc(at);
        if (site.isValid())
            diag(site, "%0") << message;
    }

    void report_iota(clang::ASTContext& context, const clang::DeclRefExpr& iota) {
        const clang::DynTypedNode node   = clang::DynTypedNode::create(iota);
        const auto                placed = enclosing_statement(context, node);
        IndexUseCollector         uses;
        std::string               written = "(not in a block)";
        if (placed) {
            // substrate generic algorithm: effect walk; one traversal per
            // statement the range reaches, into the collector.
            for (const clang::Stmt* statement : reach_of(*placed))
                uses.TraverseStmt(const_cast<clang::Stmt*>(statement));
            written = source_of(context, placed->statement->getSourceRange());
        }
        report(context,
               iota.getBeginLoc(),
               std::format("census iota: function={}; statement={}; indices={}",
                           enclosing_function(context, node),
                           written,
                           uses.report()));
    }

    void report_for_each(clang::ASTContext& context, const clang::CallExpr& call) {
        const clang::LambdaExpr* lambda   = lambda_argument(call);
        std::string              callable = "(not a lambda)";
        std::string              writes   = "(unknown)";
        if (lambda != nullptr) {
            WriteCollector collector(lambda->captures() | std::views::filter([](const clang::LambdaCapture& c) {
                                         return c.capturesVariable() && c.getCaptureKind() == clang::LCK_ByRef;
                                     }) | std::views::transform([](const clang::LambdaCapture& c) {
                                         return static_cast<const clang::ValueDecl*>(c.getCapturedVar());
                                     }) | std::ranges::to<std::set>(),
                                     lambda->getCallOperator()->parameters() |
                                         std::views::transform([](const clang::ParmVarDecl* parameter) {
                                             return static_cast<const clang::ValueDecl*>(parameter);
                                         }) |
                                         std::ranges::to<std::set>());
            collector.TraverseStmt(lambda->getBody());
            writes = collector.report();
            ValueReturnFinder returns;
            returns.TraverseStmt(lambda->getBody());
            const clang::QualType returned = lambda->getCallOperator()->getReturnType();
            const bool is_void = returned->isVoidType() ||
                                 ((returned->isUndeducedType() || returned->isDependentType()) && !returns.found());
            const bool by_ref  = std::ranges::any_of(lambda->captures(), [](const clang::LambdaCapture& c) {
                return c.getCaptureKind() == clang::LCK_ByRef || c.capturesThis();
            });
            callable           = std::format("lambda, {}, {}",
                                             by_ref ? "captures by reference" : "captures nothing by reference",
                                             is_void ? "returns void" : "returns a value");
        }
        const clang::DynTypedNode node = clang::DynTypedNode::create(call);
        const unsigned            first =
            llvm::isa<clang::CXXOperatorCallExpr>(call) ? 1U : 0U; // an operator call's first argument is the object
        report(context,
               call.getBeginLoc(),
               std::format("census for-each: function={}; range={}; callable={}; writes={}",
                           enclosing_function(context, node),
                           call.getNumArgs() > first ? source_of(context, call.getArg(first)->getSourceRange())
                                                     : std::string("(none)"),
                           callable,
                           writes));
    }

    void report_neighbour(clang::ASTContext& context, const clang::Expr& read, const clang::ValueDecl& index) {
        report(context,
               read.getBeginLoc(),
               std::format("census neighbour: function={}; read={}; index={}; index-kind={}; element={}",
                           function_of(context, read),
                           source_of(context, read.getSourceRange()),
                           index.getNameAsString(),
                           index_kind(context, &index),
                           read.getType().getNonReferenceType()->isAnyCharacterType() ? "character" : "other"));
    }

    void report_loop(clang::ASTContext& context, const clang::Stmt& loop) {
        const clang::SourceManager& sm   = context.getSourceManager();
        const clang::SourceLocation site = sm.getExpansionLoc(loop.getBeginLoc());
        if (site.isInvalid())
            return;
        report(context,
               site,
               std::format("census loop: function={}; kind={}; reason={}",
                           function_of(context, loop),
                           loop_kind(&loop),
                           reason_at(sm, site)));
    }
};

class CensusModule : public clang::tidy::ClangTidyModule {
  public:
    void addCheckFactories(clang::tidy::ClangTidyCheckFactories& factories) override {
        factories.registerCheck<CensusCheck>("specgen-census");
    }
};

static clang::tidy::ClangTidyModuleRegistry::Add<CensusModule>
    specgen_census_registration("specgen-census-module", "beman.specgen loop-expression census (report only)");

} // namespace beman::specgen::tidy
