// src/beman/specgen/frontend/decl_projections.cpp                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/decl_projections.hpp>

#include <beman/specgen/frontend/code_context.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclFriend.h>
#include <clang/AST/DeclTemplate.h>
#include <llvm/Support/Casting.h>

#include <clang/AST/Attr.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Basic/Specifiers.h>
#include <clang/Basic/TokenKinds.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/Token.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

namespace beman::specgen::frontend {

const clang::FunctionDecl* as_out_of_line_member(const clang::Decl* decl) {
    const auto* fn = llvm::dyn_cast<clang::FunctionDecl>(decl);
    if (fn == nullptr)
        if (const auto* tmpl = llvm::dyn_cast<clang::FunctionTemplateDecl>(decl))
            fn = tmpl->getTemplatedDecl();
    if (fn == nullptr || !fn->isOutOfLine())
        return nullptr;
    const clang::FunctionDecl* first = fn->getFirstDecl();
    return first != fn && llvm::isa<clang::CXXRecordDecl>(first->getLexicalDeclContext()) ? fn : nullptr;
}

bool namespace_scope(const clang::DeclContext* context) { return context->getRedeclContext()->isFileContext(); }

bool written_internal_linkage(const clang::Decl* decl) {
    if (decl->isInAnonymousNamespace())
        return true;
    if (!namespace_scope(decl->getDeclContext()))
        return false;
    if (const clang::FunctionDecl* fn = function_or_template(decl))
        return fn->getStorageClass() == clang::SC_Static;
    const clang::Decl* templated = decl;
    if (const auto* var_template = llvm::dyn_cast<clang::VarTemplateDecl>(decl))
        templated = var_template->getTemplatedDecl();
    if (const auto* var = llvm::dyn_cast<clang::VarDecl>(templated))
        return var->getStorageClass() == clang::SC_Static;
    return false;
}

const clang::FunctionDecl* function_or_template(const clang::Decl* decl) {
    if (const auto* fn = llvm::dyn_cast_or_null<clang::FunctionDecl>(decl))
        return fn;
    if (const auto* tmpl = llvm::dyn_cast_or_null<clang::FunctionTemplateDecl>(decl))
        return tmpl->getTemplatedDecl();
    return nullptr;
}

clang::SourceLocation declared_name_location(const clang::NamedDecl* named) {
    if (const auto* tmpl = llvm::dyn_cast<clang::TemplateDecl>(named);
        tmpl != nullptr && tmpl->getTemplatedDecl() != nullptr)
        return tmpl->getTemplatedDecl()->getLocation();
    return named->getLocation();
}

namespace {

// The first `[` of the attribute-specifier that holds the attribute at
// `attribute`, found by reading tokens backwards to two adjacent `[`. Invalid
// when the tokens before it are not an attribute-specifier's: an attribute
// spelled through a macro, or one that is not in `[[` `]]` at all.
clang::SourceLocation specifier_opening(clang::SourceLocation attribute, const Source& src) {
    clang::SourceLocation at = attribute;
    // An attribute-specifier is short; a bound keeps a malformed one from
    // sending this to the top of the file.
    constexpr int kTokens = 32;
    // substrate generic algorithm: cursor scan: a bounded backward token scan that stops at
    // the first match or the first token that cannot be inside a specifier.
    for (int n = 0; n < kTokens; ++n) {
        const std::optional<clang::Token> token = clang::Lexer::findPreviousToken(at, src.sm, src.lang_opts, false);
        if (!token || token->isOneOf(clang::tok::semi, clang::tok::l_brace, clang::tok::r_brace))
            return {};
        at = token->getLocation();
        if (!token->is(clang::tok::l_square))
            continue;
        const std::optional<clang::Token> before = clang::Lexer::findPreviousToken(at, src.sm, src.lang_opts, false);
        if (before && before->is(clang::tok::l_square))
            return before->getLocation();
    }
    return {};
}

// Does `candidate`, a namespace-scope declaration, declare the same function
// as `befriended`, a friend declaration in a class template? A function
// matches as Clang would merge it. A function template cannot be asked that
// way: the friend's template parameters sit one level deeper than the
// namespace's, so no two are ever the same entity. It matches when its
// template parameter list is as long and its function type is spelled the
// same, which holds when both declarations name their parameters alike.
bool same_befriended_entity(const clang::NamedDecl* candidate, const clang::NamedDecl* befriended) {
    if (candidate == befriended || candidate->getFriendObjectKind() != clang::Decl::FOK_None ||
        candidate->getKind() != befriended->getKind())
        return false;
    const auto* candidate_template  = llvm::dyn_cast<clang::FunctionTemplateDecl>(candidate);
    const auto* befriended_template = llvm::dyn_cast<clang::FunctionTemplateDecl>(befriended);
    if (candidate_template == nullptr || befriended_template == nullptr)
        return candidate->getASTContext().isSameEntity(candidate, befriended);
    return candidate_template->getTemplateParameters()->size() ==
               befriended_template->getTemplateParameters()->size() &&
           candidate_template->getTemplatedDecl()->getType().getAsString() ==
               befriended_template->getTemplatedDecl()->getType().getAsString();
}

// A friend declaration inside a class template is in a dependent context, and
// Clang does not join it to the redeclaration chain of the namespace-scope
// function it names until the class is instantiated (issue #489). So when the
// chain says the friend is the only declaration, ask the namespace for a
// declaration of the same function. Null when there is none: a hidden friend.
const clang::FunctionDecl* dependent_friend_home(const clang::FunctionDecl* friend_fn) {
    if (!friend_fn->getLexicalDeclContext()->isDependentContext())
        return nullptr;
    const clang::NamedDecl* as_written =
        friend_fn->getDescribedFunctionTemplate() != nullptr
            ? static_cast<const clang::NamedDecl*>(friend_fn->getDescribedFunctionTemplate())
            : friend_fn;
    const auto found = friend_fn->getDeclContext()->getRedeclContext()->lookup(friend_fn->getDeclName());
    const auto match = std::find_if(found.begin(), found.end(), [&](const clang::NamedDecl* candidate) {
        return same_befriended_entity(candidate, as_written);
    });
    return match == found.end() ? nullptr : function_or_template(*match);
}

// The first declaration of `fn` that the header writes. An explicit
// specialization of a function template is chained after a declaration Clang
// made itself, for the implicit specialization the explicit one replaces,
// and that one has the primary template's source range: the template's text
// and its body (issue #493). It is not an authored declaration, so it is
// passed over.
const clang::FunctionDecl* first_written_declaration(const clang::FunctionDecl* fn, const clang::SourceManager& sm) {
    if (fn->getTemplateSpecializationKind() != clang::TSK_ExplicitSpecialization)
        return fn->getFirstDecl();
    std::vector<const clang::FunctionDecl*> written;
    std::ranges::copy_if(fn->redecls(), std::back_inserter(written), [](const clang::FunctionDecl* redecl) {
        return redecl->getTemplateSpecializationKind() == clang::TSK_ExplicitSpecialization;
    });
    return *std::ranges::min_element(written, [&](const clang::FunctionDecl* a, const clang::FunctionDecl* b) {
        return sm.isBeforeInTranslationUnit(a->getLocation(), b->getLocation());
    });
}

} // namespace

clang::SourceLocation declaration_begin(const clang::Decl* decl, const Source& src) {
    // `extern "C" void f();` is one declaration as written, though Clang
    // hangs the function under a LinkageSpecDecl whose range holds the
    // `extern "C"`: the declaration starts there (issue #493). One in a
    // braced block starts at its own first token.
    const auto*                 linkage = llvm::dyn_cast<clang::LinkageSpecDecl>(decl->getLexicalDeclContext());
    const clang::SourceLocation own =
        src.sm.getFileLoc(linkage != nullptr && !linkage->hasBraces() ? linkage->getBeginLoc() : decl->getBeginLoc());
    if (!decl->hasAttrs())
        return own;
    return std::ranges::fold_left(decl->attrs(), own, [&](clang::SourceLocation begin, const clang::Attr* attr) {
        const auto* inheritable = llvm::dyn_cast<clang::InheritableAttr>(attr);
        if (attr->isImplicit() || !attr->isStandardAttributeSyntax() ||
            (inheritable != nullptr && inheritable->isInherited()) || attr->getLocation().isInvalid() ||
            attr->getLocation().isMacroID())
            return begin;
        const clang::SourceLocation written = attr->getLocation();
        if (!src.sm.isWrittenInSameFile(written, own) || !src.sm.isBeforeInTranslationUnit(written, begin))
            return begin;
        const clang::SourceLocation opening = specifier_opening(written, src);
        return opening.isValid() && src.sm.isBeforeInTranslationUnit(opening, begin) ? opening : begin;
    });
}

const clang::FunctionDecl* home_declaration(const clang::FunctionDecl* fn, const clang::SourceManager& sm) {
    const clang::FunctionDecl* first = first_written_declaration(fn, sm);
    if (first->getFriendObjectKind() == clang::Decl::FOK_None)
        return first;
    const auto befriended = [](const clang::FunctionDecl* redecl) {
        const clang::Decl* as_written = redecl->getDescribedFunctionTemplate() != nullptr
                                            ? static_cast<const clang::Decl*>(redecl->getDescribedFunctionTemplate())
                                            : redecl;
        return as_written->getFriendObjectKind() != clang::Decl::FOK_None;
    };
    std::vector<const clang::FunctionDecl*> homes;
    std::ranges::copy_if(first->redecls(), std::back_inserter(homes), [&](const clang::FunctionDecl* redecl) {
        return !befriended(redecl);
    });
    const auto earliest =
        std::ranges::min_element(homes, [&](const clang::FunctionDecl* a, const clang::FunctionDecl* b) {
            return sm.isBeforeInTranslationUnit(a->getLocation(), b->getLocation());
        });
    if (earliest != homes.end())
        return *earliest;
    const clang::FunctionDecl* elsewhere = dependent_friend_home(first);
    return elsewhere == nullptr ? first : home_declaration(elsewhere, sm);
}

bool redeclared_friend(const clang::Decl* member, const clang::SourceManager& sm) {
    const auto* friend_decl = llvm::dyn_cast<clang::FriendDecl>(member);
    if (friend_decl == nullptr)
        return false;
    const clang::FunctionDecl* fn = function_or_template(friend_decl->getFriendDecl());
    return fn != nullptr && !fn->doesThisDeclarationHaveABody() && home_declaration(fn, sm) != fn;
}

bool is_first_declaration(const clang::Decl* decl, const clang::SourceManager& sm) {
    if (const auto* fn = llvm::dyn_cast<clang::FunctionDecl>(decl))
        return home_declaration(fn, sm) == fn;
    if (const auto* tmpl = llvm::dyn_cast<clang::FunctionTemplateDecl>(decl))
        return home_declaration(tmpl->getTemplatedDecl(), sm) == tmpl->getTemplatedDecl();
    if (const auto* var = llvm::dyn_cast<clang::VarDecl>(decl))
        return var->getFirstDecl() == var;
    return true;
}

std::pair<const clang::Decl*, const clang::Decl*> specialized_primary(const clang::Decl* decl) {
    if (const auto* record = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(decl))
        return {decl, record->getSpecializedTemplate()};
    if (const auto* variable = llvm::dyn_cast<clang::VarTemplateSpecializationDecl>(decl))
        return {decl, variable->getSpecializedTemplate()};
    return {decl, nullptr};
}

const clang::CXXRecordDecl* as_record_decl(const clang::Decl* decl) {
    if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(decl))
        return record;
    if (const auto* ct = llvm::dyn_cast<clang::ClassTemplateDecl>(decl))
        return ct->getTemplatedDecl();
    return nullptr;
}

const clang::FunctionDecl* member_as_function_or_friend(const clang::Decl* member) {
    if (const auto* friend_decl = llvm::dyn_cast<clang::FriendDecl>(member))
        return llvm::dyn_cast_or_null<clang::FunctionDecl>(friend_decl->getFriendDecl());
    return llvm::dyn_cast<clang::FunctionDecl>(member);
}

} // namespace beman::specgen::frontend
