// src/beman/specgen/frontend/classify.cpp                        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/classify.hpp>

#include <beman/specgen/frontend/declaration_trace.hpp>
#include <beman/specgen/foundation/linked.hpp>
#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/docblock.hpp>
#include <beman/specgen/document_build.hpp>
#include <beman/specgen/frontend/code_context.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/lower.hpp>
#include <beman/specgen/markers.hpp>
#include <beman/specgen/parse/parser.hpp>
#include <beman/specgen/rsec.hpp>
#include <beman/specgen/section_markers.hpp>
#include <beman/specgen/frontend/attach.hpp>
#include <beman/specgen/frontend/base_members.hpp>
#include <beman/specgen/frontend/class_head_mandates.hpp>
#include <beman/specgen/frontend/coverage_roster.hpp>
#include <beman/specgen/frontend/decl_projections.hpp>
#include <beman/specgen/frontend/declaration_masks.hpp>
#include <beman/specgen/frontend/directive_sets.hpp>
#include <beman/specgen/frontend/docblock_lookup.hpp>
#include <beman/specgen/frontend/document_files.hpp>
#include <beman/specgen/frontend/file_views.hpp>
#include <beman/specgen/frontend/inclass_items.hpp>
#include <beman/specgen/frontend/synopsis_extraction.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/RawCommentList.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Lex/Lexer.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <format>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::frontend {

using grammar::parse_rsec;
using grammar::rsec_tag_recognized;
using grammar::section_end_fence;
using grammar::SectionHeader;

namespace {

// classify() converts one RawItem into a document_build::DocEvent (decision
// document-build-stages' closed, clang-free variant): asking what kind of
// clang::Decl an item is is inherently Tier B and is quarantined in this
// file's rules, the only code downstream of RawItem collection that still
// touches a clang::Decl*. build_document() calls it once per RawItem and hands the
// resulting events to document_build::build_tree, clang-free from here on
// (see include/beman/specgen/document_build.hpp, including its top-of-file
// note on why \also/empty-descr grouping is decided partly here and partly
// inside build_tree rather than as a later pass over the finished tree).
namespace db = beman::specgen::document_build;

struct UnrecognizedSectionHeader {
    std::string stable_name;
    unsigned    line_offset = 0;
};

std::optional<UnrecognizedSectionHeader> unrecognized_section_header(std::string_view raw);

// Fold one attached item into its DocEvent: classify()'s shared tail for
// every top-level decl that becomes an ItemDecl — an out-of-line or free
// function definition, or a documented record declaration the header never
// defines. Kept out of classify() so both arms make the same
// `\omit`/`\merge` and grouping decisions rather than drifting apart.
beman::specgen::document_build::DocEvent item_decl_event(AttachedItem&& attached, const DocumentFiles& doc) {
    namespace db = beman::specgen::document_build;

    if (suppresses_generated_entity(attached.directives))
        // \omit / \merge (design §4.3): no itemdescr. Removal from the
        // synopsis is handled by the omit-set pre-pass (build_omit_set +
        // extract_synopsis), which ran before this decl was reached. The
        // docblock's own findings still travel: the entity is
        // unspecified deliberately, but a malformed marker in the block that
        // says so is not deliberate.
        return db::Ignored{std::move(attached.diagnostics)};

    // This is only the "does this item *want* to join" half of \also/
    // empty-descr grouping — a property of this item alone. Whether a join
    // actually happens depends on tree-adjacency context this function does
    // not have (is there a preceding primary in the same open \rSec frame,
    // in push order); that half belongs to document_build::build_tree, which
    // evaluates it before this item's descr is touched by anything, so a
    // follower that turns out to have no primary keeps its own content
    // (design §4.3; see document_build.hpp's top-of-file note for the two
    // review findings this split fixes: a follower's content must not be
    // discarded just because it *asked* to join, and the join must be
    // decided in push order, not the placement-key-sorted order the tree
    // ends up in).
    const bool named_grouping = attached.directives.group_id || attached.directives.also_target;
    const bool wants_join =
        !named_grouping &&
        (attached.directives.also || (!ir::has_description(attached.item.descr) && !attached.item.as_draft));

    return db::ItemDecl{doc.offset_in(attached.file, attached.inclass_offset),
                        wants_join,
                        std::move(attached.item),
                        std::move(attached.diagnostics),
                        std::move(attached.directives.group_id),
                        std::move(attached.directives.also_target),
                        attached.grouping_line};
}

// A record declaration that is not a definition. Three cases, none of which
// is the empty Synopsis node this used to produce (whose rendering was an
// empty code block — worse than nothing in a paper):
//
//  - The entity is defined elsewhere: the definition's own event carries the
//    synopsis, and this redeclaration is plumbing. No node, silent.
//  - Documented and never defined: an undefined class-template primary (or
//    plain record) whose declaration *is* the wording — an ordinary itemdecl
//    plus the docblock's description, through item_decl_event so
//    `\omit`/`\merge` and `\also` grouping mean what they mean everywhere
//    else.
//  - Undocumented and never defined: omitted, silent — the same treatment
//    every unmarked entity gets (design §6).
beman::specgen::document_build::DocEvent classify_record_declaration(const clang::NamedDecl*     decl,
                                                                     const clang::CXXRecordDecl* record,
                                                                     const CodeContext&          cc,
                                                                     const DocumentFiles&        doc) {
    namespace db = beman::specgen::document_build;

    if (record == nullptr || record->hasDefinition())
        return db::Ignored{};
    if (!has_docblock(decl, cc.sm))
        return db::Ignored{};
    return item_decl_event(attach_record_declaration(decl, record, cc), doc);
}

// Whether `decl` is a member of an `\omit`ted class, or of a class nested in
// one (issue #433). The class is left out of the wording whole, so its
// members' out-of-line definitions are too, documented or not; without this
// they arrived as items of their own, an undocumented run of them as one
// empty item of everyone's signatures.
bool member_of_omitted_class(const clang::Decl* decl, const clang::SourceManager& sm) {
    const clang::FunctionDecl* fn = function_or_template(decl);
    if (fn == nullptr)
        return false;
    const auto enclosing = [](const clang::CXXRecordDecl* record) {
        return llvm::dyn_cast<clang::CXXRecordDecl>(record->getParent());
    };
    return std::ranges::any_of(
        foundation::linked(llvm::dyn_cast<clang::CXXRecordDecl>(fn->getDeclContext()), enclosing),
        [&](const clang::CXXRecordDecl* record) {
            const clang::CXXRecordDecl* definition = record->getDefinition();
            if (definition == nullptr)
                return false;
            const clang::Decl* head = definition->getDescribedClassTemplate() != nullptr
                                          ? static_cast<const clang::Decl*>(definition->getDescribedClassTemplate())
                                          : definition;
            return docblock_directives(head, sm).omit;
        });
}

bool is_attached_comment(unsigned offset, const AttachedCommentRanges& ranges) {
    return std::ranges::any_of(
        ranges, [offset](const auto& range) { return offset >= range.first && offset <= range.second; });
}

// Recognize the other section-heading convention real headers use,
// `// 22.5.3.3 Destructor[optional.dtor]`. It cannot open a section because it
// carries no depth, but silently treating it as ordinary prose files every
// following declaration into the previous section.
//
// This is intentionally a warning heuristic, not a second section grammar.
// Requiring numbered heading text and a final multi-component dotted name
// avoids ordinary prose references (`[structure.specifications]`), synopsis
// group headers (`\ref{...}`), trailing references, and Doxygen's
// `/// END [optional.syn]`. RawComment merges consecutive `//` lines, so scan
// each physical line and retain its offset for the diagnostic location.
std::optional<UnrecognizedSectionHeader> unrecognized_section_header(std::string_view raw) {
    const auto is_name_char = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
               c == '+';
    };
    const auto is_dotted_name = [&](std::string_view name) {
        return name.contains('.') && name.front() != '.' && name.back() != '.' && !name.contains("..") &&
               std::ranges::all_of(name, [&](char c) { return c == '.' || is_name_char(c); });
    };

    std::size_t line_begin  = 0;
    unsigned    line_offset = 0;
    // substrate generic algorithm: cursor scan: scanning preserves both the byte position
    // in the merged RawComment and the physical-line offset used by the
    // diagnostic; views::split would discard the first and require a second
    // stateful pass to recover the latter.
    while (line_begin <= raw.size()) {
        const std::size_t newline  = raw.find('\n', line_begin);
        const std::size_t line_end = newline == std::string_view::npos ? raw.size() : newline;
        std::string_view  line     = raw.substr(line_begin, line_end - line_begin);

        const std::size_t first = line.find_first_not_of(" \t");
        if (first != std::string_view::npos) {
            line.remove_prefix(first);
            if (line_vocabulary(llvm::StringRef{line}) == CommentVocabulary::Draft && line.starts_with("//")) {
                line.remove_prefix(2);
                const std::size_t body_begin = line.find_first_not_of(" \t");
                if (body_begin != std::string_view::npos) {
                    line.remove_prefix(body_begin);
                    const std::size_t body_end = line.find_last_not_of(" \t\r");
                    line                       = line.substr(0, body_end + 1);
                    const std::size_t open     = line.rfind('[');
                    if (open != std::string_view::npos && line.ends_with(']') && line.front() >= '0' &&
                        line.front() <= '9') {
                        const std::string_view stable = line.substr(open + 1, line.size() - open - 2);
                        if (is_dotted_name(stable))
                            return UnrecognizedSectionHeader{std::string(stable), line_offset};
                    }
                }
            }
        }

        if (newline == std::string_view::npos)
            break;
        line_begin = newline + 1;
        ++line_offset;
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// The rules. classify() is a comment's rule or the first of the declaration
// rules below that claims the declaration; each is a function, and a new
// entity rule is a new function and a line in classify()'s table.
// ---------------------------------------------------------------------------

// A docblock that stands alone, or one attached to a declaration: the
// attached block is its declaration's to report, and a detached one is a
// verbatim itemdecl or synopsis, a section's prose, or a finding. Nothing
// when the comment is no docblock at all.
std::optional<db::DocEvent> detached_docblock_event(const RawItem& ev, const UnitContext& unit) {
    if (rsec_tag_recognized(ev.comment_text))
        return std::nullopt;
    const std::optional<std::size_t> start = docblock_start(ev.comment_text);
    if (!start)
        return std::nullopt;

    const std::string_view markup = std::string_view(ev.comment_text).substr(*start);
    grammar::ParseResult   parsed = grammar::parse_docblock(markup);
    // Attached to a declaration — and not `\omit`/`\merge`d away
    // there — the block is that declaration's own docblock: the
    // declaration's event substitutes the authored text and
    // reports the block's findings, and a second, standalone
    // node here was the duplication (issue #4). An
    // `\omit`/`\merge`d declaration contributes no node of its
    // own, so for that pairing the standalone node still speaks,
    // exactly as it does for a detached block whose entity is
    // never declared (spec_verbatim_record_merge.hpp).
    const bool verbatim  = parsed.block.verbatim_itemdecl || parsed.block.markers.verbatim_synopsis;
    const bool itemdescr = parsed.block.markers.itemdescr;
    const bool attached  = is_attached_comment(ev.offset, unit.attached_comments);
    if (attached && !itemdescr && (!verbatim || !suppresses_generated_entity(parsed.block.markers)))
        return db::Ignored{};
    const auto [file, local]          = unit.doc.locate(ev.offset);
    const std::string diagnostic_file = diagnostic_file_name(unit.code.sm, file);
    const unsigned    first_line =
        document_line(unit.code.sm, unit.doc, ev.offset) +
        static_cast<unsigned>(std::ranges::count(std::string_view(ev.comment_text).substr(0, *start), '\n'));
    std::vector<db::Diagnostic> diagnostics =
        parsed.diags | std::views::transform([&](const grammar::Diagnostic& diagnostic) {
            const unsigned line =
                diagnostic.line > 0 ? first_line + static_cast<unsigned>(diagnostic.line) - 1 : first_line;
            return db::Diagnostic{diagnostic.severity, line, diagnostic.message, diagnostic_file};
        }) |
        std::ranges::to<std::vector<db::Diagnostic>>();

    if (itemdescr) {
        // Attached, its declaration's event reports what else is wrong with it.
        if (attached)
            return db::Ignored{{db::Diagnostic{beman::specgen::Severity::Error,
                                               first_line,
                                               "\\itemdescr is a docblock of its own, and this one is on a "
                                               "declaration; leave a blank line under it",
                                               diagnostic_file}}};
        lowering::Lowered lowered = lowering::lower(parsed.block);
        ir::SpecItem      item;
        item.bare_itemdescr = true;
        item.descr          = std::move(lowered.descr);
        item.as_draft       = lowered.directives.asdraft;
        item.covers         = std::move(lowered.inherited_covers);
        item.descr_origin =
            docblock_origin(unit.code.sm, file, local + *start, local + std::string_view(ev.comment_text).size());
        return db::SectionProse{
            ev.offset, {}, std::move(diagnostics), first_line, diagnostic_file, false, std::move(item)};
    }
    if (parsed.block.verbatim_itemdecl) {
        lowering::Lowered lowered = lowering::lower(parsed.block);
        ir::SpecItem      item;
        item.decl.signatures.push_back(ir::CodeText{std::move(*parsed.block.verbatim_itemdecl), {}});
        item.descr    = std::move(lowered.descr);
        item.as_draft = lowered.directives.asdraft;
        item.covers   = std::move(lowered.inherited_covers);
        item.descr_origin =
            docblock_origin(unit.code.sm, file, local + *start, local + std::string_view(ev.comment_text).size());
        db::ItemDecl out{ev.offset, false, std::move(item), std::move(diagnostics)};
        out.detached = !attached;
        return out;
    }
    if (parsed.block.markers.verbatim_synopsis) {
        db::SynopsisDecl out;
        out.offset        = ev.offset;
        out.synopsis.code = ir::CodeText{parsed.block.verbatim_synopsis.value_or(""), {}};
        out.exact         = true;
        out.diagnostics   = std::move(diagnostics);
        return out;
    }
    // A detached `\asdraft` alone: the section's prose is the baseline's.
    if (grammar::Markers only_asdraft; parsed.block.markers.asdraft && parsed.block.leading.empty() &&
                                       parsed.block.elements.empty() && parsed.block.kind_covers.empty() &&
                                       ((only_asdraft.asdraft = true), parsed.block.markers == only_asdraft)) {
        // Where it stands, which is what `header expand` writes over.
        const auto [file, local] = unit.doc.locate(ev.offset);
        ir::SpecItem item;
        item.descr_origin =
            docblock_origin(unit.code.sm, file, local + *start, local + std::string_view(ev.comment_text).size());
        return db::SectionProse{
            ev.offset, {}, std::move(diagnostics), first_line, diagnostic_file, true, std::move(item)};
    }
    if (!parsed.block.kind_covers.empty() && !parsed.block.markers.asdraft)
        diagnostics.push_back({beman::specgen::Severity::Error,
                               first_line + static_cast<unsigned>(parsed.block.kind_covers.front().line) - 1,
                               "\\covers naming an element answers a derived element, and detached "
                               "prose has none",
                               diagnostic_file});
    if (!parsed.block.leading.empty() && parsed.block.elements.empty() && parsed.block.markers == grammar::Markers{}) {
        auto lowered = lowering::lower(parsed.block);
        return db::SectionProse{
            ev.offset, std::move(lowered.descr.leading), std::move(diagnostics), first_line, diagnostic_file};
    }
    if (ir::has_description(lowering::lower(parsed.block).descr) && !suppresses_generated_entity(parsed.block.markers))
        diagnostics.push_back({beman::specgen::Severity::Error,
                               first_line,
                               "a detached description has no declaration; attach its markup to the "
                               "declaration it describes",
                               diagnostic_file});
    return db::Ignored{std::move(diagnostics)};
}

// A comment: a docblock, a section's closing fence, a section header, or
// nothing the document's structure reads (design §3.2).
db::DocEvent comment_event(const RawItem& ev, const UnitContext& unit) {
    if (std::optional<db::DocEvent> docblock = detached_docblock_event(ev, unit))
        return std::move(*docblock);

    if (const auto end = section_end_fence(ev.comment_text); end && !std::string_view(end->stable).ends_with(".syn")) {
        const unsigned fence_offset = ev.offset + static_cast<unsigned>(end->line_begin);
        const auto [file, local]    = unit.doc.locate(fence_offset);
        return db::SectionClose{
            end->stable, unit.code.sm.getLineNumber(file, local), diagnostic_file_name(unit.code.sm, file)};
    }

    const parse::parse_result<SectionHeader> header = parse_rsec(ev.comment_text);
    if (!header) {
        if (rsec_tag_recognized(ev.comment_text)) {
            // The \rSec tag itself matched; the failure is in the
            // depth/[stable]/{title} grammar after it -- a malformed
            // \rSec. The comment still contributes no node (design
            // §3.2), but the fact is reported rather than silently
            // dropped. Two positions
            // are worth having: Diagnostic::offset locates the comment in
            // the file (what the driver prints as the location), while
            // the parse failure's own offset locates the bad character
            // inside it.
            const parse::parse_error& failure = header.error();
            // The comment's own line in the main file: RawItem carries a
            // byte offset (its place in the interleave), and the line is
            // what the driver prints.
            return db::Ignored{{db::Diagnostic{beman::specgen::Severity::Warning,
                                               document_line(unit.code.sm, unit.doc, ev.offset),
                                               std::format("malformed \\rSec marker: {} (comment offset {})",
                                                           failure.message,
                                                           failure.where.offset)}}};
        }
        if (const auto candidate = unrecognized_section_header(ev.comment_text)) {
            return db::Ignored{
                {db::Diagnostic{beman::specgen::Severity::Warning,
                                document_line(unit.code.sm, unit.doc, ev.offset) + candidate->line_offset,
                                std::format("unrecognized section header [{}]; use \\rSec<depth>[{}]{{title}}",
                                            candidate->stable_name,
                                            candidate->stable_name)}}};
        }
        return db::Ignored{}; // \ref group headers, license/SPDX text, or
                              // trailing braces (design §3.2): none of
                              // these are structure, and none are errors.
    }
    return db::SectionOpen{ev.offset, header->value.depth, header->value.stable, header->value.title};
}

// A marked namespace-scope concept or variable is a
// complete free-standing synopsis. The source spelling remains its IR
// name; only the rendered declaration identifier takes the exposid name.
//
// A *defined* class template, or a specialization of one, is the
// exception: it takes the ordinary class arms below, where extract_synopsis
// gives it its exposid name and `// exposition only` tail. The standalone
// arm copies the declaration's text through its semicolon, which for a
// class definition kept every member body, every `\omit`ted member, and
// every docblock and Doxygen comment in the class body, and collected none
// of its members' own wording.
std::optional<db::DocEvent> namespace_expos_synopsis(const RawItem& ev, const UnitContext& unit) {
    const clang::NamedDecl* namespace_expos = nullptr;
    if (is_namespace_expos_candidate(ev.decl) && !is_defined_record(ev.decl))
        namespace_expos = llvm::cast<clang::NamedDecl>(ev.decl);
    if (namespace_expos == nullptr || !unit.code.expos_set.contains(namespace_expos->getCanonicalDecl()))
        return std::nullopt;
    // The marker that brought it here is not the only one its docblock may
    // carry: bare `\seebelow` on a variable composes with `\expos` (issue
    // #38), and this arm used to read neither that nor the findings the
    // docblock's own parse produced.
    AttachedItem marked;
    attach_docblock(marked, ev.decl, unit.code.sm);
    const VariableMask mask = variable_seebelow_mask(ev.decl, marked.directives, marked.grouping_line);
    if (mask.diagnostic)
        marked.diagnostics.push_back(*mask.diagnostic);
    // The kinds whose *definition* is the implementation mask it the same
    // way (issue #50): an alias's RHS, an alias template's, a concept's
    // constraint-expression. Bare `\seebelow` only -- the targeted forms
    // have no meaning here either, and variable_seebelow_mask has already
    // said so for the kinds it speaks for.
    std::optional<clang::SourceRange> see_below;
    if (marked.directives.seebelow && !marked.directives.seebelow_target)
        see_below = definition_mask_range(ev.decl, unit.code);

    db::SynopsisDecl out;
    out.offset           = ev.offset;
    out.synopsis.name    = namespace_expos->getNameAsString();
    out.nested_namespace = rendered_namespace(namespace_expos, unit.code.ns_drop_set, unit.specified_set).definition;
    out.synopsis.code    = extract_namespace_expos_synopsis(
        namespace_expos, unit.code, {.unspecified = mask.unspecified, .see_below = see_below});
    // Its description renders beside that synopsis, the way a class's own
    // description does (design §4.3): the draft describes exposition-only
    // concepts and aliases in prose -- "the exposition-only concept ... is
    // satisfied when". The docblock was parsed for the directives above and
    // its description then discarded, which dropped that wording silently.
    out.descr       = std::move(marked.item.descr);
    out.diagnostics = std::move(marked.diagnostics);
    // `\asdraft` inherits the description by the synopsis's declaration,
    // since it is written beside the synopsis and is no item (issue #332).
    out.descr_as_draft     = marked.item.as_draft;
    out.descr_covers       = std::move(marked.item.covers);
    out.describes_synopsis = marked.item.as_draft;
    return out;
}

// A documented namespace-scope alias (template), variable (template), or
// concept is an ordinary wording item (design §6): the declaration
// itself is the itemdecl and the docblock's description follows, the
// way [concept.same] and [tuple.helper] write them. Marked `\expos` it
// took the standalone-synopsis arm above instead (every marked kind here
// is an expos candidate); undocumented it stays absent, like every other
// unannotated entity. Aliases route through attach_alias, whose masking
// rules (`\seebelow`/`\impdef`) and grouping apply at namespace scope
// exactly as they do in a class body.
std::optional<db::DocEvent> namespace_entity_item(const RawItem& ev, const UnitContext& unit) {
    if (const clang::NamedDecl* entity = as_namespace_entity(ev.decl);
        entity != nullptr && has_docblock(ev.decl, unit.code.sm)) {
        if (const auto* alias_tmpl = llvm::dyn_cast<clang::TypeAliasTemplateDecl>(entity))
            return item_decl_event(attach_alias(alias_tmpl->getTemplatedDecl(), unit.code, alias_tmpl), unit.doc);
        if (const auto* alias = llvm::dyn_cast<clang::TypeAliasDecl>(entity))
            return item_decl_event(attach_alias(alias, unit.code), unit.doc);
        return item_decl_event(
            attach_namespace_entity(
                entity, unit.code, declarator_qualifier(entity, unit.code.ns_drop_set, unit.specified_set)),
            unit.doc);
    }
    return std::nullopt;
}

// A class/struct/union definition heads a synopsis (design §3.4); a
// declaration that defines nothing goes through classify_record_declaration:
// an itemdecl when it is a documented undefined primary, no node at all
// otherwise, and never an empty Synopsis (which rendered as an empty code
// block).
//
// `head` is the declaration the class is written as and `record` the one its
// members hang off. For an ordinary class they are the same declaration. A
// class template is not itself a CXXRecordDecl: top-level iteration yields
// the ClassTemplateDecl, whose templated decl is the CXXRecordDecl carrying
// the members. The docblock, the namespace and the extraction range are read
// from `head`, so the synopsis starts at `template` and not at `class`; the
// members, the bases and the roster are read from `record`.
db::DocEvent record_event(const RawItem&              ev,
                          const clang::NamedDecl*     head,
                          const clang::CXXRecordDecl* record,
                          const UnitContext&          unit) {
    if (record == nullptr || !record->isThisDeclarationADefinition())
        return classify_record_declaration(head, record, unit.code, unit.doc);
    if (auto diagnostics = record_suppression_diagnostics(head, unit.code.sm))
        return db::Ignored{std::move(*diagnostics)};
    // An attached \verbatim-synopsis replaces the extracted synopsis text
    // (design §4.3, issue #4) — authored, span-free — while members,
    // roster, and derived class wording are collected exactly as for an
    // extracted one. The rest of the same docblock is the class's own
    // description, attached below.
    RecordDocblock   block = record_docblock(head, unit.code.sm);
    db::SynopsisDecl out;
    out.offset             = ev.offset;
    out.synopsis.name      = record->getNameAsString();
    out.nested_namespace   = rendered_namespace(head, unit.code.ns_drop_set, unit.specified_set).definition;
    out.diagnostics        = std::move(block.diagnostics);
    ir::CodeText extracted = extract_synopsis(record, unit.code, unit.synopsis, head);
    out.synopsis.as_draft  = block.synopsis_as_draft;
    // An authored or inherited synopsis is text nothing ties to the
    // declarations, so the code's own is kept beside it for the check.
    if (block.synopsis || block.synopsis_as_draft) {
        out.synopsis.declared       = extracted;
        out.synopsis.declared_bases = base_class_members(record, unit.code.lang_opts);
    }
    out.synopsis.code = block.synopsis ? ir::CodeText{std::move(*block.synopsis), {}} : std::move(extracted);
    collect_inclass_items(record, unit.code, unit.source_markup, out.pending, out.diagnostics);
    // After collection: the roster reads the routed sections
    // collect_inclass_items just decided.
    // Build the roster before core grouping so every declaration offset still
    // identifies its own routed declaration, including an \also follower.
    out.synopsis.roster = build_roster(record, unit.code.sm, unit.code.expos_set, unit.source_markup, out.pending);
    attach_class_description(out, std::move(block), record, unit.code);
    // After the description exists, and after grouping, which has no
    // opinion about it: `\at` on the class's own docblock sends both
    // halves of that wording to the section it names (issue #98).
    route_class_description(out, record, docblock_directives(head, unit.code.sm));
    return out;
}

std::optional<db::DocEvent> record_synopsis(const RawItem& ev, const UnitContext& unit) {
    const auto* record = llvm::dyn_cast<clang::CXXRecordDecl>(ev.decl);
    if (record == nullptr)
        return std::nullopt;
    return record_event(ev, record, record, unit);
}

std::optional<db::DocEvent> class_template_synopsis(const RawItem& ev, const UnitContext& unit) {
    const auto* tmpl = llvm::dyn_cast<clang::ClassTemplateDecl>(ev.decl);
    if (tmpl == nullptr)
        return std::nullopt;
    return record_event(ev, tmpl, tmpl->getTemplatedDecl(), unit);
}

// A namespace-scope function whose definition is in a source file (issue
// #175): its item was built in that file's parse and sits here, at the
// position of its declaration in this document, as if defined here.
std::optional<db::DocEvent> sourced_function_item(const RawItem& ev, const UnitContext& unit) {
    if (const clang::FunctionDecl* declared = declared_free_function(ev.decl)) {
        if (const auto sourced = unit.source_markup.find(declared->getCanonicalDecl());
            sourced != unit.source_markup.end()) {
            AttachedItem attached   = sourced->second->attached;
            attached.inclass_offset = unit.code.file_offset(ev.decl->getBeginLoc());
            attached.file           = unit.code.sm.getFileID(unit.code.sm.getFileLoc(ev.decl->getBeginLoc()));
            if (suppresses_generated_entity(attached.directives))
                return db::Ignored{std::move(attached.diagnostics)};
            return item_decl_event(std::move(attached), unit.doc);
        }
    }
    return std::nullopt;
}

// An out-of-line member of an `\omit`ted class is left out with its class
// (issue #433).
// A declaration written with internal linkage is not specified at all (issue
// #494). Its description is dropped, and saying so is a Warning: the author
// wrote it, and only the author knows whether the linkage or the description
// is the mistake.
std::optional<db::DocEvent> internal_linkage_entity(const RawItem& ev, const UnitContext& unit) {
    if (!written_internal_linkage(ev.decl))
        return std::nullopt;
    if (!has_docblock(ev.decl, unit.code.sm) ||
        suppresses_generated_entity(docblock_directives(ev.decl, unit.code.sm)))
        return db::Ignored{};
    const auto* named = llvm::dyn_cast<clang::NamedDecl>(ev.decl);
    return db::Ignored{{db::Diagnostic{
        beman::specgen::Severity::Warning,
        document_line(unit.code.sm, unit.doc, ev.offset),
        std::format("`{}` has internal linkage, so nothing outside the header can name it: it is not specified, "
                    "and its description is dropped",
                    named != nullptr ? named->getNameAsString() : std::string(ev.decl->getDeclKindName())),
        diagnostic_file_name(unit.code.sm, unit.code.sm.getFileID(unit.code.sm.getFileLoc(ev.decl->getBeginLoc())))}}};
}

std::optional<db::DocEvent> omitted_class_member(const RawItem& ev, const UnitContext& unit) {
    if (member_of_omitted_class(ev.decl, unit.code.sm))
        return db::Ignored{};
    return std::nullopt;
}

// Every other top-level declaration: a function definition is a spec item,
// and anything else is no node.
//
// \also/\omit (design §4.3, Model A — see build_spec_item): an omitted
// function definition contributes no node at all; a described overload
// starts a group and an \also/empty-descr follower joins its signature
// onto the group's primary instead of starting a new SpecItem. Only
// function-definition items participate — a non-function decl (empty
// SpecItem, is_function_def == false) can neither join nor act as a group
// primary.
db::DocEvent function_item(const RawItem& ev, const UnitContext& unit) {
    AttachedItem attached = build_spec_item(ev.decl, unit.code, unit.specified_set);
    if (!attached.is_function_def) {
        // A top-level decl no arm above turned into a node. Undocumented,
        // that is the ordinary fate of an unannotated entity (design §6),
        // and it stays silent. *Documented*, it means authored wording is
        // about to be dropped, and dropping it silently is the failure mode
        // a vocabulary header suffers worst — the header validates clean
        // while its descriptions vanish. An `\omit`/`\merge`/`\expos` marker
        // is the author asking for no itemdescr; anything else is an Error
        // naming the kind, so an unsupported entity kind is loud the first
        // time someone documents one.
        if (has_docblock(ev.decl, unit.code.sm)) {
            const beman::specgen::lowering::ItemDirectives dirs = docblock_directives(ev.decl, unit.code.sm);
            if (!suppresses_generated_entity(dirs) && !dirs.expos) {
                const unsigned line = document_line(unit.code.sm, unit.doc, ev.offset);
                // A documented function *declaration* is the one shape here
                // with a better answer than "unsupported": the markup
                // belongs at the definition, which is what places a
                // function's wording (design §3.3). A deduction guide is a
                // FunctionDecl that can never have one, so it stays with the
                // unsupported-kind report.
                const clang::FunctionDecl* fn = function_or_template(ev.decl);
                std::string message = fn != nullptr && !llvm::isa<clang::CXXDeductionGuideDecl>(fn)
                                          ? "a documented function declaration produces no wording; markup belongs at "
                                            "the definition, which places a function's wording (design §3.3)"
                                          : std::format("a documented {} produces no wording: unsupported entity kind",
                                                        ev.decl->getDeclKindName());
                return db::Ignored{{db::Diagnostic{
                    beman::specgen::Severity::Error,
                    line,
                    std::move(message),
                    diagnostic_file_name(unit.code.sm,
                                         unit.code.sm.getFileID(unit.code.sm.getFileLoc(ev.decl->getBeginLoc())))}}};
            }
        }
        return db::Ignored{};
    }
    return item_decl_event(std::move(attached), unit.doc);
}

} // namespace

const clang::FunctionDecl* declared_free_function(const clang::Decl* decl) {
    const clang::FunctionDecl* fn = function_or_template(decl);
    if (fn == nullptr || llvm::isa<clang::CXXMethodDecl>(fn) || fn->isThisDeclarationADefinition() ||
        !namespace_scope(fn->getDeclContext()) || !namespace_scope(fn->getLexicalDeclContext()))
        return nullptr;
    return fn;
}

db::DocEvent classify(const RawItem& ev, const UnitContext& unit) {
    if (ev.decl == nullptr)
        return comment_event(ev, unit);
    const DeclarationTrace trace("classifying", ev.decl, unit.code.sm);

    // The declaration rules, in the order they are asked. The order is part
    // of the rules: a marked exposition-only entity is a synopsis before it
    // can be a documented item, and a class is a synopsis before anything
    // that reads it as an ordinary declaration.
    using Rule = std::optional<db::DocEvent> (*)(const RawItem&, const UnitContext&);
    static constexpr std::array<Rule, 7> rules{
        namespace_expos_synopsis,
        internal_linkage_entity,
        namespace_entity_item,
        record_synopsis,
        class_template_synopsis,
        sourced_function_item,
        omitted_class_member,
    };
    // The first rule that claims the declaration answers for it; a rule after
    // a claim is not asked.
    std::optional<db::DocEvent> claimed = std::ranges::fold_left(
        rules, std::optional<db::DocEvent>{}, [&](std::optional<db::DocEvent> event, Rule rule) {
            return event ? std::move(event) : rule(ev, unit);
        });
    return claimed ? std::move(*claimed) : function_item(ev, unit);
}

} // namespace beman::specgen::frontend
