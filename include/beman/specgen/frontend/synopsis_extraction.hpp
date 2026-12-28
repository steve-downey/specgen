// include/beman/specgen/frontend/synopsis_extraction.hpp         -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// Subtractive synopsis extraction (design §3.4): a class's, or a
// namespace-scope declaration's, own text, with markup stripped, bodies
// spliced away, and the masks and rewrites applied as edits, then formatted
// in the draft's style.

#ifndef BEMAN_SPECGEN_FRONTEND_SYNOPSIS_EXTRACTION_HPP
#define BEMAN_SPECGEN_FRONTEND_SYNOPSIS_EXTRACTION_HPP

#include <beman/specgen/frontend/code_context.hpp>
#include <beman/specgen/frontend/declaration_masks.hpp>
#include <beman/specgen/frontend/directive_sets.hpp>
#include <beman/specgen/frontend/draft_format.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/span_sentinels.hpp>
#include <beman/specgen/synopsis_edits.hpp>

#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/Basic/LangOptions.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::frontend {

// What a class synopsis shows of the class it is extracted from: the marker
// pre-passes' answers (directive_sets.hpp) and the two rendering options. A
// view, like CodeContext, which says how the code it shows is spelled; a
// synopsis rule that needs a new pre-pass result adds a member here, not a
// parameter to extract_synopsis and to everything that calls it (issue #447).
struct SynopsisRules {
    // The canonical declarations of members to remove from the synopsis
    // entirely: `\omit`ted decls and `\merge`d twins (design §4.3), keyed on
    // getCanonicalDecl() so an out-of-line marker matches the in-class
    // declaration extract_synopsis walks.
    const std::set<const clang::Decl*>& omit_set;
    const DeclarationMaskMap&           mask_map;
    const FreestandingMap&              freestanding_map;
    const ConstraintsStated&            constraints_stated;
    bool                                keep_comments        = false;
    bool                                drop_parameter_names = false;
    bool                                keep_private         = false; // `ParseOptions::keep_private_members`
};

// Subtractive synopsis extraction (design §3.4): lex the class's own text out
// of the main file, then remove/splice exactly two things — nothing else —
// and (design §3.6 step 2) reformat the result with the draft
// FormatStyle. Token rewriting (§3.5, §3.6 step 1) is applied through the
// sentinel edits accumulated below.
//
// `record` supplies the member list to walk (bodies to splice, docblocks to
// strip) and, absent `head_decl`, the extraction range's begin location too.
// For an ordinary class that is the same decl either way. For a class
// template, `record` is the *templated* CXXRecordDecl (members still hang off
// it) but the synopsis has to start at the `template` keyword, which belongs
// to the enclosing ClassTemplateDecl — pass that as `head_decl` so the
// extraction range covers `template <...> ... class ... { ... };` whole.
//
// `cc.expos_set` maps a member's canonical declaration to its
// exposition-only display name (design §4.3, §3.5): such a member renders with
// its declared name replaced by an `\exposid` span and a trailing
// `// exposition only` comment.
beman::specgen::ir::CodeText extract_synopsis(const clang::CXXRecordDecl* record,
                                              const CodeContext&          cc,
                                              const SynopsisRules&        rules,
                                              const clang::Decl*          head_decl = nullptr);

// One extraction's accumulating output: the edits it makes to the source
// text it was given, and the spans its sentinels stand for (design §3.4,
// §3.6). Each extraction path used to declare the three side by side and
// pass all three to anything that adds to them (issue #447).
struct ExtractionEdits {
    std::vector<synopsis_edits::SynopsisEdit>       edits;
    std::map<std::string, span_sentinels::SpanInfo> sentinels;
    unsigned                                        span_n = 0;

    // A fresh sentinel, recorded as standing for `info`.
    std::string sentinel(span_sentinels::SpanInfo info);

    // `text` is the source from `text_begin` to `text_end`, possibly with
    // more appended; apply the edits to it back to front under the overlap
    // watermark (synopsis_edits.hpp), skipping an edit that reaches into
    // text an edit further right has already replaced. The edits are sorted
    // in place.
    void apply(std::string& text, unsigned text_begin, unsigned text_end);
};

// What a marked declaration's own spelling masks, as one value; each is
// absent unless the declaration's markers ask for it. `unspecified` and
// `see_below` are the same idea told about different halves of a
// declaration: the variable whose declared *type* is the implementation, and
// the range of an entity whose *definition* is.
struct DeclarationMasks {
    // The variable whose declared type bare `\seebelow` masks as the draft's
    // *unspecified* placeholder, with the initializer dropped (issue #24):
    // the customization-point-object shape, `inline constexpr unspecified
    // name;`.
    const clang::VarDecl* unspecified = nullptr;
    // An alias's right-hand side or a concept's constraint-expression,
    // masked as *see below* (issue #50).
    std::optional<clang::SourceRange> see_below{};
    // The static data member whose bare `\seebelow` drops its initializer
    // and nothing else (issue #148), as [numeric.limits.members] writes
    // `static constexpr bool is_specialized;`.
    const clang::VarDecl* uninitialized = nullptr;
    // The exposition-only static member whose initializer reads `= see
    // below` instead (issue #215), consistently with its class synopsis.
    const clang::VarDecl* initialized_below = nullptr;
};

// The masks applied to one extraction's edits: `text_begin` to `text_end`
// is the declaration's extent in `buffer`. Each is a dominant edit, so a
// qualifier drop or expos-use rewrite inside the masked spelling loses to
// the mask rather than tripping the watermark.
//
// Shared, because a declaration is extracted by more than one path and the
// masks must not be one of the things that differ: a variable folded into a
// gathered header synopsis goes through extract_header_declaration rather than
// extract_freestanding_declaration, and used to come out unmasked, initializer
// and `detail::` and all, with the leak then reported against the marked
// declaration (issue #55).
void add_declaration_masks(ExtractionEdits&        out,
                           const DeclarationMasks& masks,
                           llvm::StringRef         buffer,
                           unsigned                text_begin,
                           unsigned                text_end,
                           const Source&           src);

// How a free-standing declaration is written, apart from what it masks.
struct FreestandingForm {
    // The `\expos` standalone synopsis (extract_namespace_expos_synopsis):
    // the declared name rewritten as an `\exposid` span, the draft's
    // exposition-only comment appended, and the text indented inside
    // `namespace std {`.
    bool exposition = false;
    // A record declaration's tag, which keeps the draft's template-head line
    // break the same way extract_synopsis does.
    std::optional<std::string_view> record_tag{};
    // The specified namespace an itemdecl's declarator writes before its
    // name (design §3.5, issue #209); empty for none.
    std::string_view declarator_qualifier{};
    DraftContext     context = DraftContext::Synopsis;
};

// One free-standing namespace-scope declaration, extracted whole: the
// template head and initializer/constraint through the trailing semicolon,
// with the same qualifier drops and expos-use sentinels as class synopses.
// A documented namespace entity's itemdecl and a documented static data
// member's (attach_static_member) take it as written. A documented record
// declaration the header never defines (an undefined class-template primary
// -- classify_record_declaration) passes its `record_tag` and takes the text
// verbatim: the declaration *is* the wording, an itemdecl rather than a
// Synopsis.
beman::specgen::ir::CodeText extract_freestanding_declaration(const clang::NamedDecl* named,
                                                              const CodeContext&      cc,
                                                              const FreestandingForm& form,
                                                              const DeclarationMasks& masks = {});

// A free-standing exposition-only entity is already a complete
// definition, so it uses the ordinary Synopsis IR rather than inventing an
// itemdecl or a fragment-shaped node. Keep the declaration's template head and
// initializer/constraint through its semicolon, rewrite the declared name and
// any references to other exposition-only entities with the same sentinels as
// class synopses, and append the draft's exposition-only comment.
//
// `masks.unspecified` is the variable whose bare `\seebelow` composes with the
// `\expos` that brought it here (issue #38): the declared type is masked and
// the initializer dropped in the standalone synopsis, exactly as they are in an
// unmarked variable's itemdecl.
beman::specgen::ir::CodeText extract_namespace_expos_synopsis(const clang::NamedDecl* named,
                                                              const CodeContext&      cc,
                                                              const DeclarationMasks& masks = {});

} // namespace beman::specgen::frontend

#endif // BEMAN_SPECGEN_FRONTEND_SYNOPSIS_EXTRACTION_HPP
