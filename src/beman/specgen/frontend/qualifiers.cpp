// src/beman/specgen/frontend/qualifiers.cpp                      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/qualifiers.hpp>

#include <beman/specgen/frontend/code_context.hpp>
#include <beman/specgen/foundation/linked.hpp>
#include <beman/specgen/ir.hpp>

#include <clang/AST/ASTConcept.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ExprConcepts.h>
#include <clang/AST/NestedNameSpecifierBase.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Basic/LangOptions.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <concepts>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::frontend {

namespace {

// The namespace that actually owns a referenced declaration. A using-
// declaration can make a std entity reachable through an implementation
// namespace, so this can intentionally differ from the qualifier written at
// the use site.
std::optional<std::string> declaration_namespace_name(const clang::NamedDecl* decl) {
    if (decl == nullptr)
        return std::nullopt;
    decl = decl->getUnderlyingDecl();
    if (const auto* specialization = llvm::dyn_cast<clang::VarTemplateSpecializationDecl>(decl))
        decl = specialization->getSpecializedTemplate();

    // Innermost first.
    const std::vector<std::string> parts =
        foundation::linked(decl->getDeclContext(),
                           [](const clang::DeclContext* context) { return context->getParent(); }) |
        std::views::transform(
            [](const clang::DeclContext* context) { return llvm::dyn_cast<clang::NamespaceDecl>(context); }) |
        std::views::filter(
            [](const clang::NamespaceDecl* ns) { return ns != nullptr && !ns->isAnonymousNamespace(); }) |
        std::views::transform([](const clang::NamespaceDecl* ns) { return ns->getNameAsString(); }) |
        std::ranges::to<std::vector>();
    if (parts.empty())
        return std::nullopt;
    return parts | std::views::reverse | std::views::join_with(std::string_view("::")) |
           std::ranges::to<std::string>();
}

// The draft writes `std::forward` and `std::move` qualified wherever library
// wording uses them, in code as in prose, though every other name inside
// namespace std is unqualified (issue #405). So the `std::` before a reference
// to one of these is kept. The test is on the declaration the reference
// resolves to, not on the spelling: a `forward` of the author's own keeps its
// qualifier only if it has one anyway.
bool draft_keeps_std_qualifier(const clang::NamedDecl* decl) {
    if (decl == nullptr)
        return false;
    const clang::NamedDecl* named = decl->getUnderlyingDecl();
    if (const auto* tmpl = llvm::dyn_cast<clang::FunctionTemplateDecl>(named))
        named = tmpl->getTemplatedDecl();
    const auto* function = llvm::dyn_cast<clang::FunctionDecl>(named);
    if (function == nullptr || !function->getIdentifier())
        return false;
    const std::string_view name = function->getName();
    return (name == "forward" || name == "move") && declaration_namespace_name(function) == "std";
}

// Collects the source ranges of droppable namespace qualifiers under a decl.
// RecursiveASTVisitor in this LLVM has no VisitNestedNameSpecifierLoc hook, so
// the traversal method itself is overridden.
class QualifierDropper : public clang::RecursiveASTVisitor<QualifierDropper> {
  public:
    QualifierDropper(const std::set<std::string>&                drop,
                     const Source&                               src,
                     std::vector<std::pair<unsigned, unsigned>>& out)
        : drop_(drop), sm_(src.sm), lang_opts_(src.lang_opts), out_(out) {}

    // RecursiveASTVisitor does not descend into a constructor's
    // explicit-specifier expression, so `explicit(std::is_convertible_v<U, T>)`
    // would keep its qualifier while the requires-clause beside it lost one.
    // Traverse it explicitly.
    bool TraverseCXXConstructorDecl(clang::CXXConstructorDecl* ctor) {
        if (ctor != nullptr) {
            if (const clang::Expr* expr = ctor->getExplicitSpecifier().getExpr())
                TraverseStmt(const_cast<clang::Expr*>(expr));
        }
        return clang::RecursiveASTVisitor<QualifierDropper>::TraverseCXXConstructorDecl(ctor);
    }

    bool TraverseNestedNameSpecifierLoc(clang::NestedNameSpecifierLoc nns) {
        if (nns) {
            const std::optional<std::string> name = qualifier_namespace_name(nns.getNestedNameSpecifier());
            if (name && drop_.count(*name) != 0) {
                const clang::SourceRange range = nns.getSourceRange();
                if (range.isValid() && range.getBegin().isFileID() && range.getEnd().isFileID()) {
                    const unsigned begin = sm_.getDecomposedLoc(range.getBegin()).second;
                    const unsigned end =
                        sm_.getDecomposedLoc(clang::Lexer::getLocForEndOfToken(range.getEnd(), 0, sm_, lang_opts_))
                            .second;
                    if (end > begin)
                        out_.emplace_back(begin, end);
                }
                return true; // the whole qualifier goes; do not descend into its prefix
            }
        }
        return clang::RecursiveASTVisitor<QualifierDropper>::TraverseNestedNameSpecifierLoc(nns);
    }

    bool VisitDeclRefExpr(clang::DeclRefExpr* expr) {
        if (expr == nullptr)
            return true;
        if (draft_keeps_std_qualifier(expr->getDecl()))
            keep(expr->getQualifierLoc());
        else
            add_imported(expr->getDecl(), expr->getQualifierLoc());
        return true;
    }

    bool VisitConceptSpecializationExpr(clang::ConceptSpecializationExpr* expr) {
        if (expr != nullptr)
            add_imported(expr->getNamedConcept(), expr->getNestedNameSpecifierLoc());
        return true;
    }

    bool VisitUnresolvedLookupExpr(clang::UnresolvedLookupExpr* expr) {
        if (expr == nullptr || !expr->getQualifierLoc())
            return true;
        if (expr->decls_begin() != expr->decls_end() && std::ranges::all_of(expr->decls(), [](clang::NamedDecl* decl) {
                return draft_keeps_std_qualifier(decl);
            })) {
            keep(expr->getQualifierLoc());
            return true;
        }
        const bool all_imported = expr->decls_begin() != expr->decls_end() &&
                                  std::ranges::all_of(expr->decls(), [&](clang::NamedDecl* decl) {
                                      return imported_qualifier_is_droppable(decl, expr->getQualifierLoc(), drop_);
                                  });
        if (all_imported)
            add_range(expr->getQualifierLoc());
        return true;
    }

    // The qualifiers to keep, which `TraverseNestedNameSpecifierLoc` may
    // have collected before the reference that owns them was visited, taken
    // back out.
    void drop_kept() {
        std::erase_if(out_, [this](const std::pair<unsigned, unsigned>& edit) { return kept_.contains(edit); });
    }

  private:
    void keep(clang::NestedNameSpecifierLoc qualifier) {
        if (const std::optional<std::pair<unsigned, unsigned>> range = offsets(qualifier))
            kept_.insert(*range);
    }

    std::optional<std::pair<unsigned, unsigned>> offsets(clang::NestedNameSpecifierLoc qualifier) const {
        if (!qualifier)
            return std::nullopt;
        const clang::SourceRange range = qualifier.getSourceRange();
        if (!range.isValid() || !range.getBegin().isFileID() || !range.getEnd().isFileID())
            return std::nullopt;
        const unsigned begin = sm_.getDecomposedLoc(range.getBegin()).second;
        const unsigned end =
            sm_.getDecomposedLoc(clang::Lexer::getLocForEndOfToken(range.getEnd(), 0, sm_, lang_opts_)).second;
        if (end <= begin)
            return std::nullopt;
        return std::pair{begin, end};
    }

    void add_imported(const clang::NamedDecl* decl, clang::NestedNameSpecifierLoc qualifier) {
        if (imported_qualifier_is_droppable(decl, qualifier, drop_))
            add_range(qualifier);
    }

    void add_range(clang::NestedNameSpecifierLoc qualifier) {
        if (const std::optional<std::pair<unsigned, unsigned>> range = offsets(qualifier))
            out_.push_back(*range);
    }

    const std::set<std::string>&                drop_;
    const clang::SourceManager&                 sm_;
    const clang::LangOptions&                   lang_opts_;
    std::vector<std::pair<unsigned, unsigned>>& out_;
    std::set<std::pair<unsigned, unsigned>>     kept_;
};

// Reference-resolved uses of namespace-scope exposition-only declarations.
// Each use carries its own qualifier range: marking detail::helper does not
// make the detail namespace globally visible or globally droppable.
class MarkedUseFinder : public clang::RecursiveASTVisitor<MarkedUseFinder> {
  public:
    MarkedUseFinder(const std::map<const clang::Decl*, std::string>& expos,
                    const Source&                                    src,
                    std::vector<MarkedUse>&                          out)
        : expos_(expos), sm_(src.sm), lang_opts_(src.lang_opts), out_(out) {}

    bool VisitDeclRefExpr(clang::DeclRefExpr* expr) {
        if (expr != nullptr)
            add(expr->getDecl(), expr->getNameInfo().getSourceRange(), expr->getQualifierLoc());
        return true;
    }

    // Every written mention of a concept, whichever spelling wrote it: the
    // `C<T>` of a requires-clause holds one of these, and so does the `C T` of
    // a constrained template parameter, where there is no
    // ConceptSpecializationExpr to visit at all -- the shorthand's constraint
    // hangs off the TemplateTypeParmDecl (issue #48). Visiting the reference
    // rather than the expression covers both from one hook, and covers each
    // exactly once.
    //
    // A concept that is not exposition-only is marked too, as the draft marks
    // every concept it names in code (issue #539); its qualifier stays.
    bool VisitConceptReference(clang::ConceptReference* ref) {
        if (ref == nullptr)
            return true;
        const clang::NamedDecl* named = ref->getNamedConcept();
        if (named != nullptr && !expos_.contains(named->getCanonicalDecl())) {
            const clang::SourceRange name_range = ref->getConceptNameInfo().getSourceRange();
            if (name_range.isValid() && !name_range.getBegin().isMacroID()) {
                const unsigned name_begin = sm_.getDecomposedLoc(name_range.getBegin()).second;
                const unsigned name_end =
                    sm_.getDecomposedLoc(clang::Lexer::getLocForEndOfToken(name_range.getEnd(), 0, sm_, lang_opts_))
                        .second;
                const std::string name = named->getNameAsString();
                out_.push_back(MarkedUse{.name_begin      = name_begin,
                                         .name_end        = name_end,
                                         .qualifier_begin = name_begin,
                                         .qualifier_end   = name_begin,
                                         .display         = name,
                                         .kind            = beman::specgen::ir::SpanKind::ConceptName});
            }
            return true;
        }
        add(named, ref->getConceptNameInfo().getSourceRange(), ref->getNestedNameSpecifierLoc());
        return true;
    }

    bool VisitUnresolvedLookupExpr(clang::UnresolvedLookupExpr* expr) {
        if (expr != nullptr) {
            // A dependent variable-template-id retains lookup candidates
            // rather than becoming a DeclRefExpr until instantiation.
            for (clang::NamedDecl* candidate : expr->decls()) { // substrate generic algorithm: effect walk
                add(candidate, expr->getNameInfo().getSourceRange(), expr->getQualifierLoc());
            }
        }
        return true;
    }

    // Type uses, for the exposition-only alias kinds: a plain alias is
    // written as a TypedefTypeLoc and an alias-template-id as a
    // TemplateSpecializationTypeLoc whose template name resolves to the
    // TypeAliasTemplateDecl — the same canonical decl the expos set keys.
    // Both carry their own qualifier loc on this LLVM, so a qualified
    // `detail::traverse_context_t<int>` drops its qualifier per use exactly
    // like the expression cases above.
    bool VisitTypedefTypeLoc(clang::TypedefTypeLoc tl) {
        add(tl.getDecl(), clang::SourceRange(tl.getNameLoc()), tl.getQualifierLoc());
        return true;
    }

    bool VisitTemplateSpecializationTypeLoc(clang::TemplateSpecializationTypeLoc tl) {
        add(tl.getTypePtr()->getTemplateName().getAsTemplateDecl(),
            clang::SourceRange(tl.getTemplateNameLoc()),
            tl.getQualifierLoc());
        return true;
    }

    // A class's exposition-only member type named through the class before
    // the declarator-id, where the class is not yet in scope: an out-of-line
    // member template's requires-clause writes `typename box<T>::value_kind`
    // (issue #487). Clang leaves that a dependent name, with no declaration,
    // so the member is looked up in the class the qualifier names. The use
    // takes `typename` and the qualifier with it, as the item's own class's
    // members are written everywhere else.
    bool VisitDependentNameTypeLoc(clang::DependentNameTypeLoc tl) {
        const clang::NestedNameSpecifier qualifier = tl.getTypePtr()->getQualifier();
        if (qualifier.getKind() != clang::NestedNameSpecifier::Kind::Type)
            return true;
        const clang::CXXRecordDecl* record = qualifier.getAsType()->getAsCXXRecordDecl();
        if (record == nullptr)
            if (const auto* specialization = qualifier.getAsType()->getAs<clang::TemplateSpecializationType>())
                if (const auto* tmpl = llvm::dyn_cast_or_null<clang::ClassTemplateDecl>(
                        specialization->getTemplateName().getAsTemplateDecl()))
                    record = tmpl->getTemplatedDecl();
        if (record == nullptr || record->getDefinition() == nullptr)
            return true;
        const auto found = record->getDefinition()->lookup(tl.getTypePtr()->getIdentifier());
        if (found.isSingleResult())
            add(found.front(),
                clang::SourceRange(tl.getNameLoc()),
                tl.getQualifierLoc(),
                tl.getElaboratedKeywordLoc());
        return true;
    }

    // An exposition-only enumeration or plain class is written as a
    // TagTypeLoc -- the type of a member, a parameter, or a variable (issues
    // #68, #142). Without this hook its own declaration rendered under its
    // exposid name while every use kept the real one, which is the wording
    // naming an entity the reader cannot see. A class template's uses are
    // template-ids, handled above.
    bool VisitTagTypeLoc(clang::TagTypeLoc tl) {
        add(tl.getDecl(), clang::SourceRange(tl.getNameLoc()), tl.getQualifierLoc());
        return true;
    }

    // A type named through a using-declaration -- `detail::helper_t` after
    // `namespace detail { using impl::helper_t; }` -- is a UsingTypeLoc whose
    // decl is the shadow, and nothing beneath it is traversed. An `\expos`
    // using-declaration puts its shadows in the set beside their targets, so
    // the shadow is what this looks up. Templates never needed it: their
    // TemplateName looks through the shadow to the template (issue #142).
    bool VisitUsingTypeLoc(clang::UsingTypeLoc tl) {
        add(tl.getDecl(), clang::SourceRange(tl.getNameLoc()), tl.getQualifierLoc());
        return true;
    }

    // A constructor is named by its class, and the draft writes an
    // exposition-only class's as `@\exposid{iterator}@(...)` (issue #434).
    // A destructor's `~iterator` is a type use and reaches VisitTagTypeLoc;
    // a constructor's name is a bare identifier with no TypeLoc behind it, so
    // it kept the C++ name while the destructor beside it did not.
    bool VisitCXXConstructorDecl(clang::CXXConstructorDecl* ctor) {
        if (ctor == nullptr || ctor->isImplicit())
            return true;
        add(ctor->getParent(), ctor->getNameInfo().getSourceRange(), {});
        return true;
    }

  private:
    // `keyword`, when valid, is a `typename` before the qualifier, which goes
    // with it.
    void add(const clang::NamedDecl*       decl,
             clang::SourceRange            name_range,
             clang::NestedNameSpecifierLoc qualifier,
             clang::SourceLocation         keyword = {}) {
        if (decl == nullptr)
            return;
        const clang::NamedDecl* marked_decl = decl;
        if (const auto* specialization = llvm::dyn_cast<clang::VarTemplateSpecializationDecl>(decl))
            marked_decl = specialization->getSpecializedTemplate();
        // A class template's own name inside its definition -- a constructor,
        // `~box_impl`, `box_impl&` -- names the pattern record, while the
        // set keys the template (issue #434).
        if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(marked_decl);
            record != nullptr && record->getDescribedClassTemplate() != nullptr &&
            !expos_.contains(record->getCanonicalDecl()))
            marked_decl = record->getDescribedClassTemplate();
        const auto found = expos_.find(marked_decl->getCanonicalDecl());
        if (found == expos_.end() || !name_range.isValid())
            return;

        const auto offset_after = [&](clang::SourceLocation loc) {
            return sm_.getDecomposedLoc(clang::Lexer::getLocForEndOfToken(loc, 0, sm_, lang_opts_)).second;
        };
        const unsigned name_begin = sm_.getDecomposedLoc(name_range.getBegin()).second;
        const unsigned name_end   = offset_after(name_range.getEnd());
        unsigned       qual_begin = name_begin;
        unsigned       qual_end   = name_begin;
        if (qualifier) {
            const clang::SourceRange range = qualifier.getSourceRange();
            if (range.isValid()) {
                qual_begin = sm_.getDecomposedLoc(range.getBegin()).second;
                qual_end   = offset_after(range.getEnd());
            }
        }
        if (keyword.isValid() && sm_.getDecomposedLoc(keyword).second < qual_begin)
            qual_begin = sm_.getDecomposedLoc(keyword).second;
        // A use of an exposition-only concept is one, as the draft writes it
        // (`\exposconcept`), and not only an exposition-only name.
        out_.push_back(MarkedUse{.name_begin      = name_begin,
                                 .name_end        = name_end,
                                 .qualifier_begin = qual_begin,
                                 .qualifier_end   = qual_end,
                                 .display         = found->second,
                                 .plain           = llvm::isa<clang::ParmVarDecl>(marked_decl),
                                 .kind            = llvm::isa<clang::ConceptDecl>(marked_decl)
                                                        ? beman::specgen::ir::SpanKind::ExposConcept
                                                        : beman::specgen::ir::SpanKind::ExposId});
    }

    const std::map<const clang::Decl*, std::string>& expos_;
    const clang::SourceManager&                      sm_;
    const clang::LangOptions&                        lang_opts_;
    std::vector<MarkedUse>&                          out_;
};

template <class AstNode>
std::vector<MarkedUse>
find_marked_uses(AstNode* root, const std::map<const clang::Decl*, std::string>& expos, const Source& src) {
    std::vector<MarkedUse> out;
    if (root != nullptr) {
        MarkedUseFinder finder(expos, src, out);
        if constexpr (std::derived_from<AstNode, clang::Decl>)
            finder.TraverseDecl(root);
        else
            finder.TraverseStmt(root);
    }
    return out;
}

// A use of an exposition-only entity deletes its *whole* qualifier, so a
// namespace-qualifier edit nested inside that range has nothing left to do --
// and doing it is worse than redundant. The apply loops scatter edits in
// descending offset order and skip anything inside a range already consumed
// (design 3.4), so the nested edit is taken first and its watermark then
// suppresses the deletion it sits inside. The name replacement is a separate,
// non-overlapping range and still lands, which is how `detail::` survives
// beside an exposid that was supposed to take it along.
//
// The shape that reaches this is a qualifier whose head is droppable and whose
// whole is not: `beman::transcoding::detail::` written by a specialization
// declared in another namespace, where writing it relative to the specified
// namespace is not an option. Written as `detail::` from inside, there is no
// prefix to strip, no nested edit, and the deletion has always worked -- which
// is how one entity came to render two ways in one synopsis.
//
// Only exposition-only uses are filtered. A qualifier on anything else is the
// leakage checker's business, and `std::ranges::` must still lose its `std::`.
void drop_edits_inside_expos_qualifiers(std::vector<std::pair<unsigned, unsigned>>& edits,
                                        const std::vector<MarkedUse>&               uses) {
    std::erase_if(edits, [&uses](const std::pair<unsigned, unsigned>& edit) {
        // substrate generic algorithm: a containment search over the uses, not
        // an index into them -- the qualifier ranges do not nest in each other.
        return std::ranges::any_of(uses, [&edit](const MarkedUse& use) {
            return use.qualifier_end > use.qualifier_begin && edit.first >= use.qualifier_begin &&
                   edit.second <= use.qualifier_end;
        });
    });
}

} // namespace

std::optional<std::string> qualifier_namespace_name(clang::NestedNameSpecifier qualifier) {
    std::vector<std::string> parts;
    // substrate generic algorithm: tree walk: each qualifier only yields its own prefix,
    // so the sequence of parts does not exist until this walk produces it --
    // an unfold over a linked structure, not a fold over a range that is
    // already there to iterate.
    while (qualifier.getKind() == clang::NestedNameSpecifier::Kind::Namespace) {
        const clang::NamespaceAndPrefix np    = qualifier.getAsNamespaceAndPrefix();
        const auto*                     named = llvm::dyn_cast_or_null<clang::NamedDecl>(np.Namespace);
        if (named == nullptr)
            return std::nullopt;
        parts.push_back(named->getNameAsString());
        qualifier = np.Prefix;
    }
    // Only a fully-resolved chain counts; anything rooted in a type or a
    // dependent specifier is left alone.
    if (qualifier.getKind() != clang::NestedNameSpecifier::Kind::Null &&
        qualifier.getKind() != clang::NestedNameSpecifier::Kind::Global)
        return std::nullopt;
    if (parts.empty())
        return std::nullopt;
    std::reverse(parts.begin(), parts.end());
    return parts | std::views::join_with(std::string_view("::")) | std::ranges::to<std::string>();
}

bool imported_qualifier_is_droppable(const clang::NamedDecl*       decl,
                                     clang::NestedNameSpecifierLoc qualifier,
                                     const std::set<std::string>&  drop) {
    if (decl == nullptr || !qualifier)
        return false;
    const std::optional<std::string> written = qualifier_namespace_name(qualifier.getNestedNameSpecifier());
    const std::optional<std::string> owner   = declaration_namespace_name(decl);
    return written && owner && !drop.contains(*written) && drop.contains(*owner);
}

std::vector<MarkedUse> marked_uses(clang::Decl* root, const CodeContext& cc) {
    return find_marked_uses(root, cc.expos_set, cc);
}

std::vector<MarkedUse> marked_uses(clang::Stmt* root, const CodeContext& cc) {
    return find_marked_uses(root, cc.expos_set, cc);
}

std::vector<std::pair<unsigned, unsigned>> namespace_qualifier_edits(clang::Stmt* root, const CodeContext& cc) {
    std::vector<std::pair<unsigned, unsigned>> out;
    if (root != nullptr && !cc.ns_drop_set.empty()) {
        QualifierDropper dropper(cc.ns_drop_set, cc, out);
        dropper.TraverseStmt(root);
        dropper.drop_kept();
        drop_edits_inside_expos_qualifiers(out, marked_uses(root, cc));
    }
    return out;
}

std::vector<std::pair<unsigned, unsigned>> namespace_qualifier_edits(clang::Decl* root, const CodeContext& cc) {
    std::vector<std::pair<unsigned, unsigned>> out;
    if (root != nullptr && !cc.ns_drop_set.empty()) {
        QualifierDropper dropper(cc.ns_drop_set, cc, out);
        dropper.TraverseDecl(root);
        dropper.drop_kept();
        drop_edits_inside_expos_qualifiers(out, marked_uses(root, cc));
    }
    return out;
}

} // namespace beman::specgen::frontend
