// src/beman/specgen/frontend/build_document.cpp                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/build_document.hpp>

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/document_build.hpp>
#include <beman/specgen/frontend/code_context.hpp>
#include <beman/specgen/parse/parser.hpp>
#include <beman/specgen/foundation/fold_left_short.hpp>
#include <beman/specgen/frontend/attach.hpp>
#include <beman/specgen/frontend/body_uses.hpp>
#include <beman/specgen/frontend/build_failure.hpp>
#include <beman/specgen/frontend/classify.hpp>
#include <beman/specgen/frontend/compile_args.hpp>
#include <beman/specgen/frontend/decl_projections.hpp>
#include <beman/specgen/frontend/declaration_masks.hpp>
#include <beman/specgen/frontend/directive_sets.hpp>
#include <beman/specgen/frontend/docblock_lookup.hpp>
#include <beman/specgen/frontend/document_files.hpp>
#include <beman/specgen/frontend/draft_format.hpp>
#include <beman/specgen/frontend/file_views.hpp>
#include <beman/specgen/frontend/foreign_names.hpp>
#include <beman/specgen/frontend/header_synopsis.hpp>
#include <beman/specgen/frontend/inclass_items.hpp>
#include <beman/specgen/frontend/macro_spellings.hpp>
#include <beman/specgen/frontend/parse_header.hpp>
#include <beman/specgen/frontend/record_members.hpp>
#include <beman/specgen/frontend/source_file.hpp>
#include <beman/specgen/frontend/source_files.hpp>
#include <beman/specgen/frontend/specified_macros.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/lower.hpp>
#include <beman/specgen/rsec.hpp>
#include <beman/specgen/section_markers.hpp>

#include <clang/AST/ASTConcept.h>
#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclFriend.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/NestedNameSpecifierBase.h>
#include <clang/AST/RawCommentList.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/TypeBase.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Basic/LangOptions.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/PreprocessingRecord.h>
#include <clang/Tooling/Core/Replacement.h>

#include <llvm/ADT/FoldingSet.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <expected>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::frontend {

namespace foundation = beman::specgen::foundation;
namespace parse      = beman::specgen::parse;

using grammar::parse_ref;
using grammar::parse_rsec;
using grammar::section_end_fence;
using grammar::SectionEndFence;
using grammar::SectionHeader;

namespace {

namespace ir = beman::specgen::ir;

namespace db = beman::specgen::document_build;

// The markers a source file's definitions carry act on the header's synopsis
// just as a definition's in the header do (issue #149), so they join the same
// pre-pass sets.
void merge_source_markers(const SourceMarkupMap&        source_markup,
                          std::set<const clang::Decl*>& omit_set,
                          DeclarationMaskMap&           mask_map,
                          FreestandingMap&              freestanding_map,
                          ConstraintsStated&            constraints_stated) {
    std::ranges::for_each(source_markup, [&](const auto& entry) {
        const auto& [decl, markup] = entry;
        if (suppresses_generated_entity(markup->attached.directives))
            omit_set.insert(decl);
        if (const std::optional<DeclarationMask> mask = declaration_mask(markup->attached.directives))
            mask_map.emplace(decl, *mask);
        if (markup->attached.directives.freestanding_deleted)
            freestanding_map.emplace(decl, FreestandingKind::Deleted);
        else if (markup->attached.directives.freestanding)
            freestanding_map.emplace(decl, FreestandingKind::Freestanding);
        // A definition in a source file gets its item like any other, and
        // its itemdecl drops the clause on the same terms (issue #281).
        if (!markup->attached.directives.constraints_in_decl &&
            !suppresses_generated_entity(markup->attached.directives))
            constraints_stated.insert(decl);
    });
}

// What the declarations own of the document's comments, in document offsets.
struct OwnedComments {
    // The docblock ranges some declaration consumed -- top-level decls and
    // class members alike, since every comment in the file becomes a RawItem.
    // classify() leaves attached markup to its declaration's event, avoiding
    // duplicate nodes and diagnostics (issues #4, #216).
    AttachedCommentRanges attached;
    // The function bodies, whose comments extraction strips rather than
    // leaving as document wording awaiting an owner (design §1).
    AttachedCommentRanges bodies;
};

OwnedComments owned_comments(const std::vector<clang::Decl*>&                decls,
                             const std::vector<const clang::NamespaceDecl*>& marked_namespaces,
                             const clang::SourceManager&                     sm,
                             const DocumentFiles&                            doc) {
    OwnedComments owned;
    const auto    note_attached_docblock = [&](const clang::Decl* decl) {
        const clang::RawComment* rc = attached_raw_comment(decl);
        if (rc == nullptr || !is_docblock_comment(rc->getRawText(sm)))
            return;
        const auto [begin_file, begin] = sm.getDecomposedLoc(sm.getFileLoc(rc->getBeginLoc()));
        const auto [end_file, end]     = sm.getDecomposedLoc(rc->getEndLoc());
        if (begin_file == end_file && doc.contains(begin_file))
            owned.attached.emplace_back(doc.offset_in(begin_file, begin), doc.offset_in(end_file, end));
    };
    const auto note_declaration = [&](const clang::Decl* decl) {
        note_attached_docblock(decl);
        const clang::FunctionDecl* fn = member_function_or_template(decl);
        if (fn == nullptr)
            return;
        // A FriendDecl's template owns its markup even when Clang cannot
        // attach that comment to the friend wrapper (requires-expressions).
        note_attached_docblock(fn);
        if (fn->getBody() == nullptr)
            return;
        const clang::Stmt* body        = fn->getBody();
        const auto [begin_file, begin] = sm.getDecomposedLoc(sm.getFileLoc(body->getBeginLoc()));
        const auto [end_file, end]     = sm.getDecomposedLoc(body->getEndLoc());
        if (begin_file == end_file && doc.contains(begin_file))
            owned.bodies.emplace_back(doc.offset_in(begin_file, begin), doc.offset_in(end_file, end));
    };
    // substrate generic algorithm: effect walk: record ownership for each processed declaration.
    for (const clang::Decl* decl : decls) {
        note_declaration(decl);
        if (const clang::CXXRecordDecl* record = as_record_decl(decl);
            record != nullptr && record->isThisDeclarationADefinition())
            // substrate generic algorithm: effect walk: class members feed the same ownership collector.
            for (const RealRecordMember& member : real_record_members(record))
                note_declaration(member.decl);
    }
    // substrate generic algorithm: cursor scan: namespace markup is consumed by the specified pre-pass.
    for (const clang::NamespaceDecl* ns : marked_namespaces)
        note_attached_docblock(ns);
    return owned;
}

// Every declaration and every comment of the document, in document order
// (design §3.2): stage 1's input.
std::vector<RawItem> collect_raw_items(const std::vector<clang::Decl*>&   decls,
                                       const std::vector<SpecifiedMacro>& macros,
                                       const AttachedCommentRanges&       body_ranges,
                                       const clang::ASTContext&           ctx,
                                       const clang::SourceManager&        sm,
                                       const DocumentFiles&               doc) {
    std::vector<RawItem> raw_items;
    raw_items.reserve(decls.size());
    raw_items.append_range(decls | std::views::transform([&](clang::Decl* decl) {
                               return RawItem{doc.offset(sm, decl->getBeginLoc()), decl, {}};
                           }));
    raw_items.append_range(macros | std::views::transform([](const SpecifiedMacro& macro) {
                               return RawItem{macro.offset, nullptr, {}, &macro};
                           }));
    const auto collect_comments = [&](clang::FileID file) {
        if (const std::map<unsigned, clang::RawComment*>* comments = ctx.Comments.getCommentsInFile(file)) {
            // substrate generic algorithm: effect walk: one RawComment expands to one or
            // more RawItems, so this is a flat-map into the existing event
            // buffer.
            for (const auto& [offset, comment] : *comments) {
                const unsigned position = doc.offset_in(file, offset);
                // Body comments are deliberately stripped by extraction, not
                // document wording awaiting an owner (design §1).
                if (std::ranges::any_of(body_ranges, [position](const auto& r) {
                        return position >= r.first && position <= r.second;
                    }))
                    continue;
                append_structure_comment_items(raw_items, position, comment->getRawText(sm).str());
            }
        }
    };
    collect_comments(doc.main());
    // substrate generic algorithm: effect walk: a for_each-shaped walk driving
    // collect_comments' side effect over the followed files.
    for (const DocumentFiles::Part& part : doc.parts())
        collect_comments(part.file);
    // Same ordering contract as collect_interleaved (design §3.2).
    std::stable_sort(
        raw_items.begin(), raw_items.end(), [](const RawItem& a, const RawItem& b) { return a.offset < b.offset; });
    return raw_items;
}

// Of a comment in a gathered region, the lines that are semantic there: draft
// `\ref` group headers, which also update `current_ref`, and comments the
// author marked for the synopsis (issue #280), without their marker. Markup,
// Doxygen, and namespace-closing comments are source scaffolding and do not
// enter the gathered node.
std::string region_comment_lines(std::string_view comment_text, std::string& current_ref) {
    std::string refs;
    std::size_t line_begin = 0;
    // substrate generic algorithm: cursor scan: scan physical lines so only exact draft
    // Ref headers survive from a possibly merged RawComment.
    while (line_begin <= comment_text.size()) {
        const std::size_t      newline  = comment_text.find('\n', line_begin);
        const std::size_t      line_end = newline == std::string_view::npos ? comment_text.size() : newline;
        const std::string_view line     = comment_text.substr(line_begin, line_end - line_begin);
        if (const llvm::StringRef comment = llvm::StringRef{line}.ltrim(" \t");
            line_vocabulary(comment) == CommentVocabulary::Draft) {
            if (const std::optional<std::string> ref = parse_ref(line)) {
                current_ref = *ref;
                if (!refs.empty())
                    refs.push_back('\n');
                refs.append(line);
            } else if (const auto marker = synopsis_comment_marker(comment)) {
                // A comment the author marked for the synopsis, kept as in a
                // class body. It heads no group, so the standing `\ref` is
                // unchanged.
                if (!refs.empty())
                    refs.push_back('\n');
                refs.append(comment.substr(0, marker->first));
                refs.append(comment.substr(marker->second));
            }
        }
        if (newline == std::string_view::npos)
            break;
        line_begin = newline + 1;
    }
    return refs;
}

// Stage 1 over the whole translation unit (decision document-build-stages):
// each raw item classified into its event, in source order -- except that a
// header synopsis, an ordinary .syn section whose source range is closed by
// an exact Doxygen `/// END [stable]` line, is folded into one ordinary
// SynopsisDecl before the pipeline goes clang-free. No header-shaped IR node
// or backend path is needed.
class EventFold {
  public:
    EventFold(const UnitContext& unit, bool drop_parameter_names, std::span<const RawItem> raw_items)
        : unit_(unit), drop_parameter_names_(drop_parameter_names), raw_items_(raw_items) {}

    std::vector<db::DocEvent> run() &&;

  private:
    // Where a header synopsis's region ends: the item holding its END fence.
    struct RegionEnd {
        std::size_t     index;
        SectionEndFence fence;
    };

    // What one gathered region accumulates as the fold walks it.
    struct Region {
        db::SynopsisDecl gathered;
        // The furthest end offset of any declaration this fold has consumed.
        // A comment before it sits *inside* that declaration's extracted
        // text -- an in-class `\ref` group header, most commonly -- and the
        // extraction already carries it, so appending it again as a
        // standalone group header rendered it twice (issue #31).
        unsigned consumed_end = 0;
        // What a folded-in declaration keeps that the gathered node cannot
        // hold. For a class: its class-general paragraph (design §5.2) and its
        // own description (issue #18), when an `\at` on the class has not
        // routed them out through `pending` already (issue #98) -- unrouted,
        // both belong beside their class's synopsis, in whatever section is
        // open, and the gathered node has one slot for each while a region may
        // hold several classes, so they travel on as their own events instead
        // of being merged (issue #41). For a namespace entity: its whole
        // wording, when nothing routes it elsewhere (issue #69). Pushed after
        // the gathered node, in source order, which is where their offsets
        // place them anyway.
        std::vector<db::DocEvent> extras;
        // The stable name of the `\ref` group header standing over the
        // declaration being folded, or empty. The in-class equivalent
        // (collect_inclass_items) reads the same headers out of the class
        // body; here the fold walks past them in source order, so the last one
        // seen is the one in force.
        std::string current_ref;
        // The region's code, by nested namespace (design §3.5, issue #209): a
        // declaration in a specified namespace below the document's own goes
        // into that namespace's block, and the blocks open and close in source
        // order, which is what the enclosing `namespace std {` then indents.
        NamespaceRuns runs;
        // Whether the region holds an authored synopsis and nothing gathered
        // (issue #284). A detached `\verbatim-synopsis` in an otherwise empty
        // region *is* the header synopsis, the author's whole text with its
        // own namespace, as it is in a section of any other name; it used to
        // be wrapped in a second `namespace std {`. Beside gathered
        // declarations it stays what it was, a payload appended to their code
        // inside the one enclosure.
        bool authored_synopsis = false;
        bool gathered_code     = false;
    };

    db::DocEvent classify_one(const RawItem& item) const { return classify(item, unit_); }
    void append_deduction_guides(db::DocEvent& event, const clang::Decl* decl, std::span<const RawItem> after) const;
    void boundary_diagnostic(const RawItem& opener, std::string message);
    std::expected<RegionEnd, std::string> region_end(std::size_t open, const SectionHeader& header) const;
    void        gather_region(std::size_t open, const SectionHeader& header, const RegionEnd& end);
    void        fold_declaration(Region& region, const RawItem& item);
    void        fold_class_synopsis(Region& region, db::SynopsisDecl& synopsis, const std::string& nested);
    void        fold_entity_wording(Region&                         region,
                                    db::ItemDecl&                   item_decl,
                                    const RawItem&                  item,
                                    const lowering::ItemDirectives& directives,
                                    const std::string&              nested);
    void        fold_comment(Region& region, const RawItem& item);
    std::string comment_namespace(const RawItem& item) const;

    const UnitContext&        unit_;
    bool                      drop_parameter_names_;
    std::span<const RawItem>  raw_items_;
    std::vector<db::DocEvent> events_;
};

// The draft writes a class template's deduction guides in the class's
// synopsis, after the class and inside the same namespace (issue #384): the
// guides declared right after a class template, before the next declaration
// of anything else or the next structure comment, join its extracted
// synopsis. A gathered header synopsis writes them as its own declarations
// instead, and an authored synopsis is left as written.
void EventFold::append_deduction_guides(db::DocEvent&            event,
                                        const clang::Decl*       decl,
                                        std::span<const RawItem> after) const {
    auto*       synopsis = std::get_if<db::SynopsisDecl>(&event);
    const auto* tmpl     = llvm::dyn_cast_if_present<clang::ClassTemplateDecl>(decl);
    if (synopsis == nullptr || synopsis->exact || synopsis->synopsis.code.text.empty() || tmpl == nullptr ||
        synopsis->synopsis.declared)
        return;
    const auto guide_of = [&](const RawItem& item) {
        const clang::Decl* candidate = item.decl;
        if (const auto* fn_tmpl = llvm::dyn_cast_if_present<clang::FunctionTemplateDecl>(candidate))
            candidate = fn_tmpl->getTemplatedDecl();
        const auto* guide = llvm::dyn_cast_if_present<clang::CXXDeductionGuideDecl>(candidate);
        return guide != nullptr && guide->getDeducedTemplate()->getCanonicalDecl() == tmpl->getCanonicalDecl();
    };
    const auto structure = [](const RawItem& item) {
        return item.decl == nullptr &&
               (parse_rsec(item.comment_text).has_value() || section_end_fence(item.comment_text).has_value());
    };
    const auto run = std::ranges::find_if(
        after, [&](const RawItem& item) { return item.decl != nullptr ? !guide_of(item) : structure(item); });
    // substrate generic algorithm: effect walk: appends each declaration of the run to the synopsis.
    std::ranges::for_each(std::ranges::subrange(after.begin(), run), [&](const RawItem& item) {
        if (item.decl != nullptr && !suppresses_generated_entity(docblock_directives(item.decl, unit_.code.sm)))
            append_synopsis_code(
                synopsis->synopsis.code,
                extract_header_declaration(item.decl, unit_.code, {.drop_parameter_names = drop_parameter_names_}));
    });
}

void EventFold::boundary_diagnostic(const RawItem& opener, std::string message) {
    const auto [file, local] = unit_.doc.locate(opener.offset);
    events_.push_back(db::Ignored{{db::Diagnostic{beman::specgen::Severity::Warning,
                                                  unit_.code.sm.getLineNumber(file, local),
                                                  std::move(message),
                                                  diagnostic_file_name(unit_.code.sm, file)}}});
}

// The END fence that closes the header synopsis opened at `open`, or why
// there is none: the first structural conflict, or no fence at all.
std::expected<EventFold::RegionEnd, std::string> EventFold::region_end(std::size_t          open,
                                                                       const SectionHeader& header) const {
    // The first comment after the opener that opens a section or closes one.
    const auto bounds = [](const RawItem& candidate) {
        return candidate.decl == nullptr &&
               (parse_rsec(candidate.comment_text) || section_end_fence(candidate.comment_text));
    };
    const auto found = std::ranges::find_if(raw_items_.subspan(open + 1), bounds);
    if (found == raw_items_.end())
        return std::unexpected(std::format("header synopsis [{}] has no matching END", header.stable));
    if (const auto nested = parse_rsec(found->comment_text); nested)
        return std::unexpected(std::format(
            "header synopsis [{}] is not closed before section [{}]", header.stable, nested->value.stable));
    const auto end = section_end_fence(found->comment_text);
    if (end->stable != header.stable)
        return std::unexpected(
            std::format("header synopsis [{}] has mismatched END [{}]", header.stable, end->stable));
    return RegionEnd{static_cast<std::size_t>(found - raw_items_.begin()), *end};
}

std::vector<db::DocEvent> EventFold::run() && {
    // substrate generic algorithm: cursor scan: a stateful source-order fold whose steps
    // consume either one ordinary item or a complete bounded synopsis range.
    for (std::size_t i = 0; i < raw_items_.size();) {
        const RawItem& opener = raw_items_[i];
        if (opener.macro != nullptr) {
            events_.push_back(db::Ignored{{db::Diagnostic{
                beman::specgen::Severity::Warning,
                opener.macro->line,
                "a \\specified macro outside a header synopsis region is written nowhere: only a `.syn` region "
                "shows a macro",
                opener.macro->file}}});
            ++i;
            continue;
        }
        std::optional<SectionHeader> header;
        if (opener.decl == nullptr)
            if (const auto parsed_header = parse_rsec(opener.comment_text))
                header = parsed_header->value;
        if (!header || !std::string_view(header->stable).ends_with(".syn")) {
            events_.push_back(classify_one(opener));
            append_deduction_guides(events_.back(), opener.decl, raw_items_.subspan(i + 1));
            ++i;
            continue;
        }

        const std::expected<RegionEnd, std::string> end = region_end(i, *header);
        events_.push_back(classify_one(opener));
        if (!end) {
            boundary_diagnostic(opener, end.error());
            ++i;
            continue;
        }
        gather_region(i, *header, *end);
        i = end->index + 1;
    }
    return std::move(events_);
}

void EventFold::gather_region(std::size_t open, const SectionHeader& header, const RegionEnd& end) {
    Region region;
    region.gathered.offset = raw_items_[open].offset + 1;
    // substrate generic algorithm: cursor scan: a source-order fold composing semantic
    // CodeText fragments while the outer cursor skips the consumed range.
    for (std::size_t j = open + 1; j <= end.index; ++j) {
        RawItem item = raw_items_[j];
        if (j == end.index)
            item.comment_text.resize(end.fence.line_begin);
        if (item.macro != nullptr) {
            region.runs.append_macro(item.macro->code);
            region.gathered_code = true;
        } else if (item.decl != nullptr) {
            fold_declaration(region, item);
        } else {
            fold_comment(region, item);
        }
    }
    // A gathered region is enclosed here, so a macro it specifies stands
    // outside the enclosure; an authored-only one is the author's own text.
    const bool authored_only      = region.authored_synopsis && !region.gathered_code;
    region.gathered.synopsis.code = region.runs.finish(authored_only ? std::string_view{} : "std");
    region.gathered.enclosed      = !authored_only;
    // An authored-only region is not a gathered one: it is the section it
    // would be under any other name, so its synopsis is left exactly as
    // written and its fence closes it (design §3.2). A helper written after
    // `/// END [x.syn]` then returns to the enclosing frame instead of
    // landing in the header synopsis's fragment. The gatherer consumed the
    // fence, so the close is pushed here. A gathered region's fence only
    // bounds the gather, as it always has: headers nest their class
    // subclauses beneath a gathered `.syn` section, and closing it would lift
    // every one of them out.
    region.gathered.exact = authored_only;
    events_.push_back(std::move(region.gathered));
    events_.append_range(std::move(region.extras));
    if (authored_only) {
        const RawItem& closer       = raw_items_[end.index];
        const unsigned fence_offset = closer.offset + static_cast<unsigned>(end.fence.line_begin);
        const auto [file, local]    = unit_.doc.locate(fence_offset);
        events_.push_back(db::SectionClose{
            header.stable, unit_.code.sm.getLineNumber(file, local), diagnostic_file_name(unit_.code.sm, file)});
    }
}

void EventFold::fold_declaration(Region& region, const RawItem& item) {
    const CodeContext& cc = unit_.code;
    region.consumed_end =
        std::max(region.consumed_end, unit_.doc.offset(cc.sm, cc.end_of_token(item.decl->getEndLoc())));
    const lowering::ItemDirectives directives = docblock_directives(item.decl, cc.sm);
    const std::string nested     = rendered_namespace(item.decl, cc.ns_drop_set, unit_.specified_set).definition;
    db::DocEvent      classified = classify_one(item);
    if (auto* synopsis = std::get_if<db::SynopsisDecl>(&classified);
        synopsis != nullptr && !synopsis->synopsis.code.text.empty()) {
        fold_class_synopsis(region, *synopsis, nested);
        return;
    }
    if (auto* ignored = std::get_if<db::Ignored>(&classified))
        region.gathered.diagnostics.append_range(std::move(ignored->diagnostics));
    if (auto* item_decl = std::get_if<db::ItemDecl>(&classified))
        fold_entity_wording(region, *item_decl, item, directives, nested);
    // Neither a declaration with internal linkage nor a namespace-scope
    // static_assert is the library's to specify: the first is the header's
    // own, and the second is the implementation checking itself, which the
    // draft's synopses never show (issue #494).
    if (!suppresses_generated_entity(directives) && !written_internal_linkage(item.decl) &&
        !llvm::isa<clang::StaticAssertDecl>(item.decl) && is_first_declaration(item.decl, cc.sm)) {
        // The marker masks the declaration here exactly as it does outside
        // the region (issue #55): a customization point object belongs in the
        // header synopsis, so a masked variable is inside one by
        // construction, and that is where the mask stopped being applied.
        region.gathered_code = true;
        AttachedItem marked;
        attach_docblock(marked, item.decl, cc.sm);
        const VariableMask mask = variable_seebelow_mask(item.decl, marked.directives, marked.grouping_line);
        std::optional<clang::SourceRange> see_below;
        if (marked.directives.seebelow && !marked.directives.seebelow_target)
            see_below = definition_mask_range(item.decl, cc);
        region.runs.append(
            extract_header_declaration(item.decl,
                                       cc,
                                       {.indent             = nested.empty() ? kNamespaceIndent : 2 * kNamespaceIndent,
                                        .constraints_stated = &unit_.synopsis.constraints_stated,
                                        .omit               = omit_target(marked.directives),
                                        .drop_parameter_names = drop_parameter_names_},
                                       {.unspecified = mask.unspecified, .see_below = see_below}),
            nested);
    }
}

// A class defined in the region: its synopsis joins the region's code.
void EventFold::fold_class_synopsis(Region& region, db::SynopsisDecl& synopsis, const std::string& nested) {
    // A class defined inside a nested block is formatted for one enclosure
    // and indented for two, so a line of its synopsis that reached the
    // draft's width lands two columns past it; a declaration extracted in
    // fold_declaration is formatted at the depth it will have. Classes a
    // header synopsis defines are rare enough (the draft's are forward
    // declarations) to take that rather than teach classify where it is
    // being called from.
    region.runs.append(std::move(synopsis.synopsis.code), nested);
    region.gathered_code = true;
    region.gathered.diagnostics.append_range(std::move(synopsis.diagnostics));
    // The class's routed in-class members ride along. They are not part of
    // the gathered synopsis -- build_tree scatters each to the `\rSec` its
    // `\ref` names, the same as for a class outside the region -- but the
    // fold owns the only event they can travel on, and taking the code alone
    // dropped them and their descriptions with it (issue #34), leaving the
    // target section empty.
    region.gathered.pending.append_range(std::move(synopsis.pending));
    // And the coverage roster, which the gathered node used to carry none
    // of: a class folded into a region was not coverage-checked at all, and
    // `--validate` could not say so because the evidence never reached it
    // (issue #45). Each entry names the class that declared it, so several
    // classes' entries share this node without a finding losing track of
    // whose member it is about.
    region.gathered.synopsis.roster.append_range(std::move(synopsis.synopsis.roster));
    // Only the class's own *unrouted* wording travels this way, in an event
    // built for it rather than the classified one with its taken fields left
    // behind: append_range over an rvalue container copies, so forwarding the
    // whole event would scatter every routed member and report every finding
    // a second time. An `\at` on the class emptied both fields into `pending`
    // before the fold saw them, so this pushes nothing then and the wording
    // rides the gathered node's own pending list to the section it named
    // (issue #98). build_tree pushes no node for the synopsis itself, whose
    // code really has been moved out.
    if (!synopsis.opening.empty() || synopsis.general || beman::specgen::ir::has_description(synopsis.descr) ||
        synopsis.descr_as_draft) {
        db::SynopsisDecl class_extra;
        class_extra.offset         = synopsis.offset;
        class_extra.opening        = std::move(synopsis.opening);
        class_extra.general        = std::move(synopsis.general);
        class_extra.descr          = std::move(synopsis.descr);
        class_extra.descr_as_draft = synopsis.descr_as_draft;
        class_extra.descr_covers   = std::move(synopsis.descr_covers);
        region.extras.push_back(std::move(class_extra));
    }
}

// A namespace entity's wording, when the region takes its declaration.
void EventFold::fold_entity_wording(Region&                         region,
                                    db::ItemDecl&                   item_decl,
                                    const RawItem&                  item,
                                    const lowering::ItemDirectives& directives,
                                    const std::string&              nested) {
    // A misspelled tag is a typo whether or not the wording it belongs to
    // finds a home, and this is the only place left to report it from.
    region.gathered.diagnostics.append_range(std::move(item_decl.diagnostics));
    // The region takes the declaration. It used to take the description with
    // it and drop it (issue #69) -- silently, and with no roster entry behind
    // it, so coverage could not report the loss either. A described entity's
    // wording travels instead, the way a folded-in class's members do: routed
    // by `\at`, else by the `\ref` group header standing over it, to the
    // section that should hold it. A range adaptor object is the case with no
    // way around this -- a variable with an initializer has no out-of-line
    // definition to carry its description into a later section, and moving
    // its declaration out of the region would take it out of the header
    // synopsis, where the draft puts it. Unrouted, the wording rides out
    // beside the synopsis, which is where it lexically is. A declaration with
    // nothing to say contributes only its declaration, exactly as before: a
    // masked customization point object is the common case.
    if (!beman::specgen::ir::has_description(item_decl.item.descr) && !item_decl.item.as_draft && !directives.also &&
        !item_decl.group_id && !item_decl.also_target &&
        !(item_decl.wants_join && function_or_template(item.decl) != nullptr))
        return;
    // An out-of-line member definition belongs to its class's group, not to
    // whatever namespace-scope header was last seen (issue #77): in the house
    // style the definition carries the wording, and its `\ref` group is
    // written in the class body beside the declaration.
    std::string inherited      = region.current_ref;
    std::string grouping_scope = std::format("gathered:{}", nested);
    if (const clang::FunctionDecl* fn = as_out_of_line_member(item.decl)) {
        const clang::FunctionDecl* in_class = fn->getFirstDecl();
        if (const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(in_class->getLexicalDeclContext())) {
            grouping_scope =
                std::format("gathered-record:{}", record->getCanonicalDecl()->getLocation().getRawEncoding());
            inherited =
                ClassRefGroups(record, unit_.code).section_for(unit_.code.file_offset(in_class->getBeginLoc()));
        }
    }
    const std::string section = directives.at_anchor.value_or(inherited);
    if (section.empty()) {
        region.extras.push_back(std::move(item_decl));
        return;
    }
    // The roster entry is what makes a route checkable: build_tree drops a
    // pending item whose section no `\rSec` opens, and the entry is the only
    // record that the request was made (§9's dangling-route rule, which reads
    // exactly this). Without it a typo in an `\at` or a `\ref` header loses
    // the wording as silently as not routing it at all did, and a namespace
    // entity has no other roster entry to be caught by.
    const auto* named = llvm::dyn_cast<clang::NamedDecl>(item.decl);
    region.gathered.synopsis.roster.push_back(ir::SynopsisEntry{
        named != nullptr ? named->getNameAsString() : std::string{},
        ir::Disposition::Routed,
        section,
        llvm::isa<clang::FunctionDecl>(item.decl) ? ir::MemberKind::Function : ir::MemberKind::Data});
    region.gathered.pending.push_back(db::PendingItem{section,
                                                      item_decl.placement_key,
                                                      std::move(item_decl.item),
                                                      item_decl.wants_join,
                                                      std::move(item_decl.group_id),
                                                      std::move(item_decl.also_target),
                                                      item_decl.grouping_line,
                                                      std::move(grouping_scope)});
}

// The nested namespace a comment is written in, as its block renders: a
// comment has no declaration whose context says so, so the namespaces are
// searched from the translation unit for the innermost one whose braces hold
// it. A linkage specification is searched through, as a namespace is.
std::string EventFold::comment_namespace(const RawItem& item) const {
    const auto with_decl = std::ranges::find_if(raw_items_, [](const RawItem& raw) { return raw.decl != nullptr; });
    if (with_decl == raw_items_.end())
        return {};
    const clang::SourceManager& sm       = unit_.code.sm;
    const auto [file, local]             = unit_.doc.locate(item.offset);
    const clang::SourceLocation at       = sm.getComposedLoc(file, local);
    const clang::DeclContext*   context  = with_decl->decl->getASTContext().getTranslationUnitDecl();
    const auto                  holds_at = [&](const clang::Decl* decl) {
        return llvm::isa<clang::NamespaceDecl, clang::LinkageSpecDecl>(decl) &&
               sm.isBeforeInTranslationUnit(decl->getBeginLoc(), at) &&
               sm.isBeforeInTranslationUnit(at, decl->getEndLoc());
    };
    // substrate generic algorithm: tree walk: a descent through nested scopes, one level
    // a step, until no scope at this level holds the comment.
    for (;;) {
        const auto decls = context->decls();
        const auto inner = std::ranges::find_if(decls, holds_at);
        if (inner == decls.end())
            break;
        context = llvm::cast<clang::DeclContext>(*inner);
    }
    return rendered_namespace_in(context, unit_.code.ns_drop_set, unit_.specified_set).definition;
}

void EventFold::fold_comment(Region& region, const RawItem& item) {
    if (item.comment_text.empty() || item.offset < region.consumed_end)
        return;

    db::DocEvent classified = classify_one(item);
    if (auto* ignored = std::get_if<db::Ignored>(&classified))
        region.gathered.diagnostics.append_range(std::move(ignored->diagnostics));
    if (std::holds_alternative<db::SectionProse>(classified)) {
        // Like class wording, detached prose follows the assembled synopsis
        // and retains its source order among wording nodes.
        region.extras.push_back(std::move(classified));
        return;
    }
    if (auto* synopsis = std::get_if<db::SynopsisDecl>(&classified)) {
        region.authored_synopsis = region.authored_synopsis || synopsis->exact;
        region.gathered_code     = region.gathered_code || !synopsis->exact;
        region.runs.append_comment(std::move(synopsis->synopsis.code), comment_namespace(item));
        region.gathered.diagnostics.append_range(std::move(synopsis->diagnostics));
        return;
    }
    std::string refs     = region_comment_lines(item.comment_text, region.current_ref);
    region.gathered_code = region.gathered_code || !refs.empty();
    region.runs.append_comment(header_comment_code(std::move(refs)), comment_namespace(item));
}

} // namespace

std::expected<db::BuildResult, BuildFailure> build_document(std::string_view    header_path,
                                                            const ParseOptions& options) {
    // A projection of the richer entry point, not a second parse and not a
    // second implementation (see DocumentBuild in build_document.hpp): the callers
    // that want only the document say so by calling this.
    return build_document_with_sources(header_path, options).transform([](DocumentBuild built) {
        return std::move(built.result);
    });
}

std::expected<DocumentBuild, BuildFailure> build_document_with_sources(std::string_view               header_path,
                                                                       const ParseOptions&            options,
                                                                       const std::vector<SourceFile>& source_files) {
    namespace ir = beman::specgen::ir;

    ParsedHeader parsed = parse_header(header_path, options);
    if (!parsed.ast)
        return std::unexpected(unparsed_header(header_path));
    // Distinct from the message above, and deliberately so — Clang did
    // build an AST here, but its own DiagnosticsEngine says the parse that
    // produced it hit an error, which buildASTFromCodeWithArgs's recovery can
    // paper over with a non-null ASTUnit (ParsedHeader's doc comment above has
    // the mechanism). Reported as a BuildFailure rather than swallowed: this
    // pipeline's extraction is lexical, so a header Clang could not fully
    // parse does not fail loudly with a missing type — it fails quietly with
    // a plausible-looking wrong one (an unlinked
    // out-of-line definition renders `gadget::`-qualified and the roster calls
    // it undocumented), and `generate`'s output is wording a reader will trust.
    if (parsed.had_error)
        return std::unexpected(BuildFailure{std::format(
            "Clang reported an error parsing '{}'; the parse is incomplete, so the wording generated from it "
            "would be unreliable",
            header_path)});

    clang::ASTContext&        ctx       = parsed.ast->getASTContext();
    clang::SourceManager&     sm        = parsed.ast->getSourceManager();
    const clang::FileID       main_file = sm.getMainFileID();
    const clang::LangOptions& lang_opts = parsed.ast->getLangOpts();

    // Which files this document is: the main file, and the ones it `#include`s
    // inside a gathered `.syn` region (issue #77).  Everything below orders and
    // compares *document* offsets, which are the same numbers as before for a
    // document that is one file.
    const DocumentFiles doc = DocumentFiles::discover(*parsed.ast, sm);

    std::vector<clang::Decl*> decls;
    // substrate generic algorithm: effect walk: same iterator-pair-turned-subrange,
    // for_each-shaped side effect as collect_interleaved's identical walk
    // above.
    for (clang::Decl* decl : std::ranges::subrange(parsed.ast->top_level_begin(), parsed.ast->top_level_end()))
        collect_top_level_decl(decl, sm, doc, decls);

    // Pre-passes: members to drop from every synopsis
    // (`\omit`/`\merge`) and exposition-only members (`\expos`) to render with an
    // `\exposid` span — both needed before the first extract_synopsis call below.
    // `\expos` alone reads a wider set than the document-structure walk
    // collected: the marked declaration may live in an included header while
    // the signature naming it is here (issue #36).
    std::vector<clang::Decl*> expos_decls = decls;
    // substrate generic algorithm: effect walk: the same iterator-pair-turned-subrange,
    // for_each-shaped side effect as the walk just above.
    for (clang::Decl* decl : std::ranges::subrange(parsed.ast->top_level_begin(), parsed.ast->top_level_end()))
        collect_expos_scope_decl(decl, sm, main_file, expos_decls);

    std::set<const clang::Decl*>                    omit_set           = build_omit_set(decls, sm);
    const std::map<const clang::Decl*, std::string> expos_set          = build_expos_set(expos_decls, sm);
    const std::optional<std::vector<std::string>>   paper_entities     = collect_paper_entities(decls, sm);
    DeclarationMaskMap                              mask_map           = build_mask_map(decls, sm);
    FreestandingMap                                 freestanding_map   = build_freestanding_map(decls, sm);
    ConstraintsStated                               constraints_stated = build_constraints_stated(decls, sm);
    const std::set<std::string>                     ns_drop_set        = build_namespace_drop_set(decls);
    const SkippedRanges                             skipped            = collect_skipped_ranges(*parsed.ast);
    const std::map<std::string, std::string>        macros = specifier_macros(parsed.ast->getPreprocessor());
    const CodeContext                               cc{{sm, lang_opts}, ns_drop_set, expos_set, skipped, macros};
    // The nested namespaces that render as interface rather than flatten
    // (design §3.5, issue #209), with the findings their docblocks drew.
    const SpecifiedNamespaces    specified     = build_specified_namespace_set(decls, ctx, sm);
    const std::set<std::string>& specified_set = specified.paths;

    // The source files' items (issue #149), each built in its own parse and
    // matched here to the declaration it defines. Their markers act on the
    // header's synopsis just as a definition's in the header do, so they join
    // the same pre-pass sets.
    std::set<std::string> document_paths{canonical_file_path(sm, doc.main(), header_path)};
    document_paths.insert_range(doc.parts() | std::views::transform([&](const DocumentFiles::Part& part) {
                                    return canonical_file_path(sm, part.file, header_path);
                                }));
    // fold_left_short: a source file that fails stops the build, and each one
    // that parses merges its harvest into what the ones before it found.
    std::expected<SourceHarvest, BuildFailure> harvested = foundation::fold_left_short(
        source_files,
        SourceHarvest{},
        [&](SourceHarvest found, const SourceFile& source) -> std::expected<SourceHarvest, BuildFailure> {
            return harvest_source_file(source, document_paths).transform([&](SourceHarvest harvest) {
                found.items.merge(harvest.items);
                found.unextracted_uses.append_range(std::move(harvest.unextracted_uses));
                found.diagnostics.append_range(std::move(harvest.diagnostics));
                found.sources.append_range(std::move(harvest.sources));
                return found;
            });
        });
    if (!harvested)
        return std::unexpected(std::move(harvested.error()));
    std::map<DeclPosition, SourceMarkup>&                    source_items       = harvested->items;
    std::vector<beman::specgen::document_build::Diagnostic>& source_diagnostics = harvested->diagnostics;
    std::vector<std::string>&                                source_reads       = harvested->sources;
    std::vector<std::pair<std::string, std::string>>&        source_uses        = harvested->unextracted_uses;
    const SourceMarkupMap                                    source_markup =
        match_source_markup(decls, sm, header_path, source_items, source_diagnostics);
    merge_source_markers(source_markup, omit_set, mask_map, freestanding_map, constraints_stated);

    // The macros the header specifies (issue #494), whose marker docblocks
    // are theirs and nobody's wording.
    const SpecifiedMacros specified_macros = collect_specified_macros(parsed.ast->getPreprocessor(), ctx, sm, doc);
    OwnedComments         owned            = owned_comments(decls, specified.marked, sm, doc);
    owned.attached.append_range(specified_macros.docblocks);
    const std::vector<RawItem> raw_items =
        collect_raw_items(decls, specified_macros.macros, owned.bodies, ctx, sm, doc);

    // The qualifiers ns_drop_set did *not* cover, collected before the
    // pipeline goes clang-free below and attached to the finished document.
    // It is document-level data, so it rides past build_tree rather than
    // through it — no DocEvent carries it and no node owns it.
    const std::vector<ir::ForeignNamespace> foreign = collect_foreign_namespaces(decls, ns_drop_set, specified_set);

    // The bare-name complement (issue #84), collected the same way and for
    // the same reason: a name whose declaration this run never documents,
    // found by where the reference actually resolves rather than by what the
    // use site wrote.
    const std::vector<ir::ForeignDeclaration> foreign_decls = collect_foreign_declarations(decls, expos_set, sm, doc);

    // And the members named by the bodies this pipeline never renders,
    // collected here for the same reason and carried the same way — the one
    // thing design §9's leakage checker needs that no node can hold.
    const std::vector<ir::BodyUse> body_uses = collect_unextracted_uses(decls, sm);

    // Everything classify() takes about this translation unit, as one value.
    const UnitContext         unit{cc,
                                   {omit_set,
                                    mask_map,
                                    freestanding_map,
                                    constraints_stated,
                                    options.keep_synopsis_comments,
                                    options.drop_synopsis_parameter_names,
                                    options.keep_private_members},
                                   doc,
                                   specified_set,
                                   owned.attached,
                                   source_markup};
    std::vector<db::DocEvent> events = EventFold(unit, options.drop_synopsis_parameter_names, raw_items).run();

    // Stages 2-3: build_tree() folds the `\rSec` frame stack into a tree,
    // grouping each frame's own `\also`/empty-descr followers onto their
    // primaries (via group_items()) in push order as that frame closes —
    // see document_build.hpp's top-of-file note for why stage 3 runs there
    // rather than as a separate pass over the finished tree. Both clang-free,
    // both unit-tested with synthetic events in
    // tests/beman/specgen/document_build.test.cpp.
    // Last, so a gathered region is enclosed once, as a whole, rather than
    // once per class folded into it.
    // A class in a specified nested namespace encloses as the draft writes
    // [fs.class.path]: `namespace std::filesystem {` (issue #209).
    std::ranges::for_each(events, [](db::DocEvent& event) {
        if (auto* synopsis = std::get_if<db::SynopsisDecl>(&event);
            synopsis != nullptr && !synopsis->exact && !synopsis->enclosed)
            enclose_in_namespace(synopsis->synopsis.code,
                                 synopsis->nested_namespace.empty() ? std::string("std")
                                                                    : "std::" + synopsis->nested_namespace);
    });

    db::BuildResult built               = db::build_tree(events);
    built.document.paper_entities       = paper_entities;
    built.document.foreign_namespaces   = foreign;
    built.document.foreign_declarations = foreign_decls;
    built.document.implementation_records =
        collect_implementation_records(decls, ns_drop_set, specified_set, expos_set, omit_set, sm);
    built.document.unextracted_uses = body_uses;
    // A source file's bodies join the header's, sorted and deduplicated as
    // the header's own are (issue #176).
    built.document.unextracted_uses.append_range(
        source_uses | std::views::transform([](const auto& use) { return ir::BodyUse{use.first, use.second}; }));
    std::ranges::sort(built.document.unextracted_uses, [](const ir::BodyUse& a, const ir::BodyUse& b) {
        return std::tie(a.function, a.member) < std::tie(b.function, b.member);
    });
    const auto duplicates =
        std::ranges::unique(built.document.unextracted_uses, [](const ir::BodyUse& a, const ir::BodyUse& b) {
            return a.function == b.function && a.member == b.member;
        });
    built.document.unextracted_uses.erase(duplicates.begin(), duplicates.end());
    // A specifier spelled through a macro is written as what it expands to in
    // this translation unit, as a deleted tail is (issue #349). Whether that is
    // the expansion the wording wants is the author's to settle with a `-D`.
    // Declarations were formatted with them expanded already (issue #488);
    // this catches what was not formatted here.
    expand_specifier_macros(built.document, macros);
    built.diagnostics.insert(built.diagnostics.begin(), source_diagnostics.begin(), source_diagnostics.end());
    built.diagnostics.insert(built.diagnostics.begin(), specified.diagnostics.begin(), specified.diagnostics.end());
    built.diagnostics.insert(
        built.diagnostics.begin(), specified_macros.diagnostics.begin(), specified_macros.diagnostics.end());
    std::vector<std::string> sources = parse_sources(header_path, *parsed.ast);
    sources.append_range(std::move(source_reads));
    return DocumentBuild{std::move(built), std::move(sources)};
}

} // namespace beman::specgen::frontend
