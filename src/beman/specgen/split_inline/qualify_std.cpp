// src/beman/specgen/split_inline/qualify_std.cpp          -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/qualify_std.hpp>

#include <beman/specgen/split_inline/edits.hpp>

#include <clang/AST/ASTConcept.h>
#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/NestedNameSpecifierBase.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/TemplateName.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/Support/Casting.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Inclusions/StandardLibrary.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

namespace {

namespace stdlib = clang::tooling::stdlib;

// Whether `context` is `std` or inside it.
bool in_std(const clang::DeclContext* context) {
    return context != nullptr && (context->isStdNamespace() || in_std(context->getParent()));
}

// The namespace a qualifier of namespaces opens with, and what stands
// before that.
clang::NamespaceAndPrefix outermost(clang::NamespaceAndPrefix parts) {
    if (parts.Prefix && parts.Prefix.getKind() == clang::NestedNameSpecifier::Kind::Namespace)
        return outermost(parts.Prefix.getAsNamespaceAndPrefix());
    return parts;
}

// Whether `decl` is a tag of the library's: a class that is no template
// and holds nothing, or an object of one.
bool is_tag(const clang::NamedDecl* decl) {
    if (const auto* object = llvm::dyn_cast<clang::VarDecl>(decl))
        return is_tag(object->getType()->getAsCXXRecordDecl());
    const auto* record = llvm::dyn_cast_or_null<clang::CXXRecordDecl>(decl);
    return record != nullptr && record->hasDefinition() && record->getDescribedClassTemplate() == nullptr &&
           !llvm::isa<clang::ClassTemplateSpecializationDecl>(record) && record->isEmpty() &&
           record->getNumBases() == 0;
}

class StdNames : public clang::RecursiveASTVisitor<StdNames> {
  public:
    StdNames(const clang::ASTContext& ctx, const std::vector<std::string>& own)
        : sm_(ctx.getSourceManager()), own_(own) {}

    std::set<unsigned>    at;
    std::set<std::string> headers;
    std::set<std::string> unknown;
    std::set<Bare>        bare;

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
        // What the C library declares in the global namespace and the draft
        // names as `std`'s, `size_t`: found there, and gone with the header
        // that happened to declare it, so it is `std`'s here too.
        if (decl != nullptr && !qualifier && in_main(name) && decl->getIdentifier() != nullptr &&
            decl->getDeclContext()->isTranslationUnit() && sm_.isInSystemHeader(decl->getLocation())) {
            if (const auto symbol = stdlib::Symbol::named("std::", decl->getName())) {
                if (const auto header = symbol->header())
                    headers.insert(header->name().str());
                at.insert(sm_.getFileOffset(name));
            }
            return true;
        }
        if (decl == nullptr || !in_std(decl->getDeclContext()) || !in_main(name))
            return true;
        if (const auto symbol = recognizer_(decl)) {
            if (const auto header = symbol->header()) {
                if (std::ranges::contains(own_, header->name()) && !is_tag(decl)) {
                    bare.insert({decl->getNameAsString(), header->name().str()});
                    return true;
                }
                headers.insert(header->name().str());
            }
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
        const clang::NamespaceAndPrefix parts = outermost(outer.getAsNamespaceAndPrefix());
        const clang::SourceLocation     begin = qualifier.getBeginLoc();
        if (!parts.Prefix && parts.Namespace != nullptr && in_std(parts.Namespace->getDeclContext()) && in_main(begin))
            at.insert(sm_.getFileOffset(begin));
        return true;
    }

    bool in_main(clang::SourceLocation loc) const {
        return loc.isValid() && loc.isFileID() && sm_.getFileID(loc) == sm_.getMainFileID();
    }

    const clang::SourceManager&     sm_;
    const std::vector<std::string>& own_;
    stdlib::Recognizer              recognizer_;
};

} // namespace

Qualified qualify_std(clang::ASTUnit& ast, const std::vector<std::string>& own) {
    StdNames names(ast.getASTContext(), own);
    names.TraverseDecl(ast.getASTContext().getTranslationUnitDecl());
    Qualified out;
    std::ranges::transform(
        names.at, std::back_inserter(out.edits), [](unsigned offset) { return Edit{offset, offset, "std::"}; });
    out.headers.assign(names.headers.begin(), names.headers.end());
    out.unknown.assign(names.unknown.begin(), names.unknown.end());
    out.bare.assign(names.bare.begin(), names.bare.end());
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
        i = static_cast<std::size_t>(std::ranges::find_if_not(text.substr(begin), word) - text.begin());
        const std::string_view name = text.substr(begin, i - begin);
        // substrate generic algorithm: effect walk: adds the headers of the name in each scope that has it.
        std::ranges::for_each(kScopes, [&](std::string_view scope) {
            if (const auto symbol = stdlib::Symbol::named(scope, name))
                headers.insert_range(symbol->headers() |
                                     std::views::transform([](stdlib::Header header) { return header.name().str(); }));
        });
    }
    return {headers.begin(), headers.end()};
}

} // namespace beman::specgen::split_inline
