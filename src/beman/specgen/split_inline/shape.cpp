// src/beman/specgen/split_inline/shape.cpp                        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/shape.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/PrettyPrinter.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/ASTUnit.h>
#include <llvm/ADT/STLForwardCompat.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace beman::specgen::split_inline {

namespace {

class Shape : public clang::RecursiveASTVisitor<Shape> {
  public:
    explicit Shape(const clang::ASTContext& ctx) : sm_(ctx.getSourceManager()), policy_(ctx.getPrintingPolicy()) {
        // A type with no name is named by where it is, which is what moves.
        policy_.AnonymousTagNameStyle = llvm::to_underlying(clang::PrintingPolicy::AnonymousTagMode::Plain);
    }

    std::set<std::string> lines;

    bool VisitCXXRecordDecl(const clang::CXXRecordDecl* record) {
        if (!in_main(record) || !record->isThisDeclarationADefinition() || record->isLambda())
            return true;
        const std::string bases =
            std::ranges::fold_left(record->bases(), std::string(), [&](std::string out, const auto& base) {
                return std::move(out) + std::format(" : {}", base.getType().getAsString(policy_));
            });
        const std::string fields =
            std::ranges::fold_left(record->fields(), std::string(), [&](std::string out, const clang::FieldDecl* f) {
                return std::move(out) +
                       std::format(" {} {};", f->getType().getAsString(policy_), f->getNameAsString());
            });
        lines.insert(std::format("class {}{} {{{} }}", name_of(record), bases, fields));
        return true;
    }

    bool VisitFunctionDecl(const clang::FunctionDecl* fn) {
        if (in_main(fn))
            lines.insert(std::format("function {} : {}", name_of(fn), fn->getType().getAsString(policy_)));
        return true;
    }

  private:
    std::string name_of(const clang::NamedDecl* decl) const {
        std::string              name;
        llvm::raw_string_ostream out(name);
        decl->printQualifiedName(out, policy_);
        return name;
    }

    bool in_main(const clang::Decl* decl) const {
        return !decl->isImplicit() && sm_.getFileID(sm_.getFileLoc(decl->getLocation())) == sm_.getMainFileID();
    }

    const clang::SourceManager& sm_;
    clang::PrintingPolicy       policy_;
};

} // namespace

std::vector<std::string> shape(clang::ASTUnit& ast) {
    Shape visitor(ast.getASTContext());
    visitor.TraverseDecl(ast.getASTContext().getTranslationUnitDecl());
    return {visitor.lines.begin(), visitor.lines.end()};
}

std::optional<std::string> shape_difference(const std::vector<std::string>& before,
                                            const std::vector<std::string>& after) {
    std::vector<std::string> lost;
    std::ranges::set_difference(before, after, std::back_inserter(lost));
    if (!lost.empty())
        return std::format("lost `{}`", lost.front());
    std::vector<std::string> gained;
    std::ranges::set_difference(after, before, std::back_inserter(gained));
    if (!gained.empty())
        return std::format("gained `{}`", gained.front());
    return std::nullopt;
}

} // namespace beman::specgen::split_inline
