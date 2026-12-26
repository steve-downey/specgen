// src/beman/specgen/split_inline/qualify_std.cpp          -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/qualify_std.hpp>

#include <beman/specgen/split_inline/rewrite.hpp>

#include <clang/AST/ASTConcept.h>
#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/NestedNameSpecifier.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/TemplateName.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Inclusions/StandardLibrary.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

namespace {

namespace stdlib = clang::tooling::stdlib;

// Whether `context` is `std` or inside it.
bool in_std(const clang::DeclContext* context) {
    // substrate generic algorithm: a walk up a parent chain, which has no range.
    for (; context != nullptr; context = context->getParent())
        if (context->isStdNamespace())
            return true;
    return false;
}

class StdNames : public clang::RecursiveASTVisitor<StdNames> {
  public:
    explicit StdNames(const clang::ASTContext& ctx) : sm_(ctx.getSourceManager()) {}

    std::set<unsigned>    at;
    std::set<std::string> headers;
    std::set<std::string> unknown;

    bool VisitTypedefTypeLoc(clang::TypedefTypeLoc tl) {
        return note(tl.getDecl(), tl.getQualifierLoc(), tl.getNameLoc());
    }
    bool VisitUsingTypeLoc(clang::UsingTypeLoc tl) {
        return note(tl.getDecl(), tl.getQualifierLoc(), tl.getNameLoc());
    }
    bool VisitTagTypeLoc(clang::TagTypeLoc tl) { return note(tl.getDecl(), tl.getQualifierLoc(), tl.getNameLoc()); }
    bool VisitTemplateSpecializationTypeLoc(clang::TemplateSpecializationTypeLoc tl) {
        return note(
            tl.getTypePtr()->getTemplateName().getAsTemplateDecl(), tl.getQualifierLoc(), tl.getTemplateNameLoc());
    }
    bool VisitDeducedTemplateSpecializationTypeLoc(clang::DeducedTemplateSpecializationTypeLoc tl) {
        return note(
            tl.getTypePtr()->getTemplateName().getAsTemplateDecl(), tl.getQualifierLoc(), tl.getTemplateNameLoc());
    }
    bool VisitDeclRefExpr(clang::DeclRefExpr* expr) {
        return note(expr->getDecl(), expr->getQualifierLoc(), expr->getLocation());
    }
    bool VisitConceptReference(clang::ConceptReference* ref) {
        return note(ref->getNamedConcept(), ref->getNestedNameSpecifierLoc(), ref->getConceptNameLoc());
    }
    // A name of several declarations, in a template: one that argument-
    // dependent lookup may still decide (`swap(x, y)`) is left as written.
    bool VisitUnresolvedLookupExpr(clang::UnresolvedLookupExpr* expr) {
        if (expr->decls_begin() == expr->decls_end() || (expr->requiresADL() && !expr->hasExplicitTemplateArgs()))
            return true;
        return note(*expr->decls_begin(), expr->getQualifierLoc(), expr->getNameLoc());
    }

  private:
    bool note(const clang::NamedDecl* decl, clang::NestedNameSpecifierLoc qualifier, clang::SourceLocation name) {
        if (decl == nullptr || !in_std(decl->getDeclContext()) || !in_main(name))
            return true;
        if (const auto symbol = recognizer_(decl)) {
            if (const auto header = symbol->header())
                headers.insert(header->name().str());
        } else {
            unknown.insert(decl->getQualifiedNameAsString());
        }
        if (!qualifier) {
            at.insert(sm_.getFileOffset(name));
            return true;
        }
        // The namespace the qualifier opens with, when it is one of `std`'s.
        clang::NestedNameSpecifier outer = qualifier.getNestedNameSpecifier();
        if (outer.getKind() != clang::NestedNameSpecifier::Kind::Namespace)
            return true;
        clang::NamespaceAndPrefix parts = outer.getAsNamespaceAndPrefix();
        // substrate generic algorithm: a walk up a prefix chain, which has no range.
        while (parts.Prefix && parts.Prefix.getKind() == clang::NestedNameSpecifier::Kind::Namespace)
            parts = parts.Prefix.getAsNamespaceAndPrefix();
        const clang::SourceLocation begin = qualifier.getBeginLoc();
        if (!parts.Prefix && parts.Namespace != nullptr && in_std(parts.Namespace->getDeclContext()) && in_main(begin))
            at.insert(sm_.getFileOffset(begin));
        return true;
    }

    bool in_main(clang::SourceLocation loc) const {
        return loc.isValid() && loc.isFileID() && sm_.getFileID(loc) == sm_.getMainFileID();
    }

    const clang::SourceManager& sm_;
    stdlib::Recognizer          recognizer_;
};

} // namespace

Qualified qualify_std(clang::ASTUnit& ast) {
    StdNames names(ast.getASTContext());
    names.TraverseDecl(ast.getASTContext().getTranslationUnitDecl());
    Qualified out;
    std::ranges::transform(
        names.at, std::back_inserter(out.edits), [](unsigned offset) { return Edit{offset, offset, "std::"}; });
    out.headers.assign(names.headers.begin(), names.headers.end());
    out.unknown.assign(names.unknown.begin(), names.unknown.end());
    return out;
}

std::vector<std::string> headers_naming(std::string_view text) {
    // The namespaces of the library a synopsis names things of without `std::`.
    static constexpr std::array<std::string_view, 6> kScopes{
        "std::", "std::ranges::", "std::chrono::", "std::pmr::", "std::views::", "std::execution::"};
    const auto            word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
    std::set<std::string> headers;
    std::size_t           i = 0;
    // substrate generic algorithm: cursor scan: one identifier a step.
    while (i < text.size()) {
        if (!word(text[i])) {
            ++i;
            continue;
        }
        const std::size_t begin = i;
        while (i < text.size() && word(text[i]))
            ++i;
        const std::string_view name = text.substr(begin, i - begin);
        std::ranges::for_each(kScopes, [&](std::string_view scope) {
            if (const auto symbol = stdlib::Symbol::named(scope, name))
                std::ranges::for_each(symbol->headers(),
                                      [&](stdlib::Header header) { headers.insert(header.name().str()); });
        });
    }
    return {headers.begin(), headers.end()};
}

} // namespace beman::specgen::split_inline
