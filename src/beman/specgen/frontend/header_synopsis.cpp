// src/beman/specgen/frontend/header_synopsis.cpp                 -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/header_synopsis.hpp>

#include <beman/specgen/frontend/code_context.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/rsec.hpp>
#include <beman/specgen/section_markers.hpp>
#include <beman/specgen/span_sentinels.hpp>
#include <beman/specgen/synopsis_edits.hpp>
#include <beman/specgen/frontend/decl_projections.hpp>
#include <beman/specgen/frontend/directive_sets.hpp>
#include <beman/specgen/frontend/declaration_masks.hpp>
#include <beman/specgen/frontend/draft_format.hpp>
#include <beman/specgen/frontend/expos_spellings.hpp>
#include <beman/specgen/frontend/file_views.hpp>
#include <beman/specgen/frontend/macro_spellings.hpp>
#include <beman/specgen/frontend/qualifiers.hpp>
#include <beman/specgen/frontend/record_members.hpp>
#include <beman/specgen/frontend/requires_clauses.hpp>
#include <beman/specgen/frontend/synopsis_extraction.hpp>
#include <beman/specgen/frontend/classify.hpp>

#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclarationName.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/RawCommentList.h>
#include <clang/AST/Stmt.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Lex/Lexer.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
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

using grammar::rsec_tag_recognized;
using grammar::section_end_fence;
using span_sentinels::recover_sentinels;
using span_sentinels::span_sentinel;
using span_sentinels::SpanInfo;
using synopsis_edits::sort_back_to_front;
using synopsis_edits::SynopsisEdit;

void append_structure_comment_items(std::vector<RawItem>& out, unsigned raw_begin, std::string raw) {
    const std::size_t first = raw.find_first_not_of(" \t");
    if (first == std::string::npos || !std::string_view(raw).substr(first).starts_with("//")) {
        out.push_back(RawItem{raw_begin, nullptr, std::move(raw)});
        return;
    }

    std::size_t chunk_begin = 0;
    std::size_t line_begin  = 0;
    // substrate generic algorithm: cursor scan: a source-position-preserving partition at
    // structural lines; views::split would discard the byte offsets needed to
    // put the resulting events and diagnostics at their physical locations.
    while (line_begin < raw.size()) {
        const std::size_t      newline  = raw.find('\n', line_begin);
        const std::size_t      line_end = newline == std::string::npos ? raw.size() : newline;
        const std::string_view line(raw.data() + line_begin, line_end - line_begin);
        if (rsec_tag_recognized(line) || section_end_fence(line)) {
            if (chunk_begin < line_begin) {
                out.push_back(RawItem{raw_begin + static_cast<unsigned>(chunk_begin),
                                      nullptr,
                                      raw.substr(chunk_begin, line_begin - chunk_begin)});
            }

            std::size_t after_line = newline == std::string::npos ? raw.size() : newline + 1;
            // A formatter-wrapped `{title}` continues on the following plain
            // `//` lines (issue #8): while the brace is still open, extend
            // this item through each adjacent draft-form continuation — never
            // a `///`/`//!` line or another `\rSec` — so parse_rsec sees the
            // whole marker. A title the RawComment never closes stays
            // unterminated and draws the malformed-\rSec warning as before.
            const auto title_open = [&raw, line_begin](std::size_t end) {
                const std::string_view text(raw.data() + line_begin, end - line_begin);
                const auto             parsed = grammar::parse_rsec(text);
                return text.find('{') != std::string_view::npos && !parsed &&
                       parsed.error().where.offset == text.size();
            };
            // substrate generic algorithm: cursor scan: the same offset-preserving line
            // scan as the outer loop, consuming continuations until the
            // title closes or the run of plain `//` lines ends.
            while (after_line < raw.size() && title_open(after_line)) {
                const std::size_t next_newline = raw.find('\n', after_line);
                const std::size_t next_end     = next_newline == std::string::npos ? raw.size() : next_newline;
                std::string_view  next(raw.data() + after_line, next_end - after_line);
                const std::size_t lead = next.find_first_not_of(" \t");
                if (lead == std::string_view::npos)
                    break;
                next.remove_prefix(lead);
                if (!next.starts_with("//") || next.starts_with("///") || next.starts_with("//!") ||
                    rsec_tag_recognized(next))
                    break;
                after_line = next_newline == std::string::npos ? raw.size() : next_newline + 1;
            }
            out.push_back(RawItem{raw_begin + static_cast<unsigned>(line_begin),
                                  nullptr,
                                  raw.substr(line_begin, after_line - line_begin)});
            chunk_begin = after_line;
            line_begin  = after_line;
            continue;
        }

        if (newline == std::string::npos)
            break;
        line_begin = newline + 1;
    }

    if (chunk_begin < raw.size())
        out.push_back(RawItem{raw_begin + static_cast<unsigned>(chunk_begin), nullptr, raw.substr(chunk_begin)});
}

void enclose_in_namespace(beman::specgen::ir::CodeText& code, std::string_view name) {
    if (code.text.empty())
        return;
    std::string              text = std::format("namespace {} {{\n", name);
    std::vector<std::size_t> moved(code.text.size());
    bool                     line_start = true;
    // substrate generic algorithm: cursor scan: one pass building the indented text and
    // the old-to-new offset map the spans are rewritten through.
    for (std::size_t k = 0; k < code.text.size(); ++k) {
        const char c = code.text[k];
        if (line_start && c != '\n')
            text.append(kNamespaceIndent, ' ');
        moved[k] = text.size();
        text.push_back(c);
        line_start = c == '\n';
    }
    if (!text.ends_with('\n'))
        text.push_back('\n');
    text.push_back('}');
    // substrate generic algorithm: effect walk: moves each span to where its text now is.
    std::ranges::for_each(code.spans, [&moved](ir::Span& span) {
        const std::size_t begin = span.begin;
        span.begin              = moved[begin];
        span.end                = span.end > begin ? moved[span.end - 1] + 1 : span.begin;
    });
    code.text = std::move(text);
}

void NamespaceRuns::flush() {
    if (run_.text.empty())
        return;
    if (!current_.empty())
        enclose_in_namespace(run_, current_);
    append_synopsis_code(out_, std::move(run_));
    run_ = {};
}

void NamespaceRuns::append(beman::specgen::ir::CodeText part, std::string_view definition) {
    // The waiting comments are in source order, so those written in the
    // block that is open come first, then those between the blocks, then
    // those in the block that `part` opens.
    auto       waiting = std::ranges::subrange(deferred_);
    const auto take    = [&waiting](std::string_view in) {
        const auto end   = std::ranges::find_if(waiting, [in](const auto& comment) { return comment.second != in; });
        const auto taken = std::ranges::subrange(waiting.begin(), end);
        waiting          = std::ranges::subrange(end, waiting.end());
        return taken;
    };
    const auto into = [](beman::specgen::ir::CodeText& code, auto comments) {
        std::ranges::for_each(comments,
                              [&code](auto& comment) { append_synopsis_code(code, std::move(comment.first)); });
    };
    if (definition == current_) {
        into(run_, std::ranges::subrange(deferred_));
    } else {
        into(run_, take(current_));
        flush();
        current_ = std::string(definition);
        const auto opening =
            std::ranges::find_if(waiting, [definition](const auto& comment) { return comment.second == definition; });
        into(out_, std::ranges::subrange(waiting.begin(), opening));
        into(run_, std::ranges::subrange(opening, waiting.end()));
    }
    deferred_.clear();
    append_synopsis_code(run_, std::move(part));
}

void NamespaceRuns::append_comment(beman::specgen::ir::CodeText part, std::string_view definition) {
    deferred_.emplace_back(std::move(part), std::string(definition));
}

void NamespaceRuns::close_runs() {
    auto       waiting = std::ranges::subrange(deferred_);
    const auto closing =
        std::ranges::find_if(waiting, [this](const auto& comment) { return comment.second != current_; });
    std::ranges::for_each(std::ranges::subrange(waiting.begin(), closing),
                          [this](auto& comment) { append_synopsis_code(run_, std::move(comment.first)); });
    flush();
    current_.clear();
    std::ranges::for_each(std::ranges::subrange(closing, waiting.end()),
                          [this](auto& comment) { append_synopsis_code(out_, std::move(comment.first)); });
    deferred_.clear();
}

void NamespaceRuns::append_macro(beman::specgen::ir::CodeText part) {
    close_runs();
    if (!out_.text.empty())
        closed_.push_back(Segment{std::exchange(out_, {}), false});
    if (closed_.empty() || !closed_.back().macro) {
        closed_.push_back(Segment{std::move(part), true});
        return;
    }
    // One more line of the macros already written.
    ir::CodeText& lines = closed_.back().code;
    lines.text.push_back('\n');
    const std::size_t base = lines.text.size();
    lines.text += part.text;
    lines.spans.append_range(part.spans | std::views::transform([base](ir::Span span) {
                                 span.begin += base;
                                 span.end += base;
                                 return span;
                             }));
}

beman::specgen::ir::CodeText NamespaceRuns::finish(std::string_view outer) {
    close_runs();
    if (!out_.text.empty())
        closed_.push_back(Segment{std::move(out_), false});
    ir::CodeText assembled;
    // substrate generic algorithm: effect walk: encloses each segment in its namespaces and appends it.
    std::ranges::for_each(closed_, [&](Segment& segment) {
        if (!segment.macro && !outer.empty())
            enclose_in_namespace(segment.code, outer);
        append_synopsis_code(assembled, std::move(segment.code));
    });
    closed_.clear();
    return assembled;
}

void append_synopsis_code(beman::specgen::ir::CodeText& out, beman::specgen::ir::CodeText part) {
    if (part.text.empty())
        return;
    if (!out.text.empty() && !out.text.ends_with("\n\n")) {
        if (!out.text.ends_with('\n'))
            out.text.push_back('\n');
        out.text.push_back('\n');
    }
    const std::size_t base = out.text.size();
    out.text += part.text;
    out.spans.append_range(part.spans | std::views::transform([base](ir::Span span) {
                               span.begin += base;
                               span.end += base;
                               return span;
                           }));
}

beman::specgen::ir::CodeText extract_header_declaration(clang::Decl*                 decl,
                                                        const CodeContext&           cc,
                                                        const HeaderDeclarationForm& form,
                                                        const DeclarationMasks&      masks) {
    // From the attributes written before it (issue #492).
    const unsigned decl_begin = cc.offset(declaration_begin(decl, cc));
    // Through the `;`, which for a deleted or defaulted function is past a
    // tail the declaration's recorded end does not reach (issue #282): the
    // declaration used to stop at its parameter list, with no `= delete` and
    // no semicolon.
    const unsigned decl_end = member_declaration_end(decl, cc);

    const llvm::StringRef      buffer = file_buffer(cc.sm, cc.sm.getFileLoc(decl->getBeginLoc()));
    std::string                text   = buffer.substr(decl_begin, decl_end - decl_begin).str();
    ExtractionEdits            out;
    std::vector<SynopsisEdit>& edits = out.edits;

    // A body is never synopsis content (design §3.4).  A region that follows
    // its includes (issue #77) holds function *definitions* -- the header the
    // definitions are written in is the header being specified -- so the
    // splice extract_synopsis does inside a class body is needed here too.
    // `= default` and `= delete` are kept, as they are there.
    //
    // Nothing is edited inside the spliced range, per §3.4: the
    // descending-offset apply loop would take an inner edit first and its
    // overlap watermark would then suppress the splice, which is how a body
    // that named a droppable qualifier survived into the synopsis while a body
    // that named nothing spliced cleanly.
    std::optional<std::pair<unsigned, unsigned>> body_splice;
    if (const clang::FunctionDecl* fn = function_or_template(decl);
        fn != nullptr && fn->doesThisDeclarationHaveABody() && !fn->isDefaulted() && !fn->isDeleted())
        if (const clang::Stmt* body = fn->getBody(); body != nullptr && body->getSourceRange().isValid()) {
            const unsigned body_begin = cc.file_offset(body->getBeginLoc());
            if (body_begin > decl_begin && body_begin < decl_end) {
                body_splice = std::pair{body_begin, decl_end};
                edits.push_back(SynopsisEdit{body_begin, decl_end, ";"});
            }
        }
    // A deleted tail reads `= delete;` however it is spelled, as in a class
    // body, and like a body it is a replaced range no other edit may enter.
    if (const std::optional<DeletedTail> tail = deleted_tail(decl, cc)) {
        body_splice = std::pair{tail->begin, tail->end};
        edits.push_back(SynopsisEdit{tail->begin, tail->end, std::string(kDeletedTail)});
    }
    const auto outside_body = [&](unsigned begin, unsigned end) {
        return !body_splice || end <= body_splice->first || begin >= body_splice->second;
    };

    edits.append_range(
        namespace_qualifier_edits(decl, cc) | std::views::filter([&](const auto& range) {
            return range.first >= decl_begin && range.second <= decl_end && outside_body(range.first, range.second);
        }) |
        std::views::transform([](const auto& range) { return SynopsisEdit{range.first, range.second, ""}; }));
    // substrate generic algorithm: effect walk: a conditional edit fold over resolved
    // marked uses; each accepted use can contribute two source edits.
    for (const MarkedUse& use : marked_uses(decl, cc)) {
        if (use.name_begin < decl_begin || use.name_end > decl_end)
            continue;
        if (!outside_body(use.name_begin, use.name_end))
            continue;
        const std::string sentinel = out.sentinel(SpanInfo{use.kind, use.display, use.display});
        edits.push_back(SynopsisEdit{use.name_begin, use.name_end, sentinel});
        if (use.qualifier_end > use.qualifier_begin)
            edits.push_back(SynopsisEdit{use.qualifier_begin, use.qualifier_end, ""});
    }

    add_declaration_masks(out, masks, buffer, decl_begin, decl_end, cc);

    // A requires-clause the item declaration states as *Constraints* (issue
    // #281), removed as extract_synopsis removes a member's. Dominant, since
    // a qualifier or exposition-only edit may sit inside the clause.
    if (const clang::FunctionDecl* fn = function_or_template(decl);
        fn != nullptr && form.constraints_stated != nullptr &&
        form.constraints_stated->contains(fn->getCanonicalDecl())) {
        // substrate generic algorithm: effect walk: each dominant edit erases the edits
        // nested in it, which mutates the list it is added to.
        for (SynopsisEdit& removal : requires_clause_removals(fn, cc))
            if (removal.begin >= decl_begin && removal.end <= decl_end)
                add_dominant_edit(edits, std::move(removal));
    }

    const auto*                named    = llvm::dyn_cast<clang::NamedDecl>(decl);
    const clang::FunctionDecl* named_fn = named != nullptr ? llvm::dyn_cast<clang::FunctionDecl>(named) : nullptr;
    if (named != nullptr)
        if (const auto* tmpl = llvm::dyn_cast<clang::FunctionTemplateDecl>(named))
            named_fn = tmpl->getTemplatedDecl();
    // A deduction guide's AST name (`<deduction guide for X>`) and a
    // using-directive's (`<using-directive>`) are labels Clang gives them, not
    // spellings in the source, so an index sentinel would swap a source token
    // for the label: the guide's class name (issue #22), the last component of
    // the directive's namespace (issue #491). Both render verbatim and
    // unindexed, as the draft's header synopses show them.
    const clang::DeclarationName::NameKind name_kind =
        named != nullptr ? named->getDeclName().getNameKind() : clang::DeclarationName::Identifier;
    const bool unspelled = name_kind == clang::DeclarationName::CXXDeductionGuideName ||
                           name_kind == clang::DeclarationName::CXXUsingDirective;
    // A targeted `\omit` (issue #385), as in a class synopsis.
    if (form.omit && named_fn != nullptr)
        if (const auto omitted = omit_byte_range(named_fn, *form.omit, cc);
            omitted && omitted->first >= decl_begin && omitted->second <= decl_end)
            add_dominant_edit(edits, SynopsisEdit{omitted->first, omitted->second, ""});
    // `--synopsis-parameter-names drop` (issue #385), as in a class synopsis.
    if (form.drop_parameter_names && named_fn != nullptr)
        std::ranges::for_each(parameter_name_ranges(named_fn, cc), [&](const auto& name) {
            if (name.first >= decl_begin && name.second <= decl_end)
                edits.push_back(SynopsisEdit{name.first, name.second, ""});
        });
    if (named != nullptr && !unspelled && !named->getNameAsString().empty() && named->getLocation().isValid()) {
        // The name's own token: an alias template's getLocation() is its
        // `using` keyword, and indexing that wrote the name in its place
        // (issue #490).
        clang::SourceRange name_range{declared_name_location(named), declared_name_location(named)};
        if (named_fn != nullptr)
            name_range = named_fn->getNameInfo().getSourceRange();
        const unsigned name_begin = cc.offset(name_range.getBegin());
        const unsigned name_end   = cc.token_end(name_range.getEnd());
        if (name_begin >= decl_begin && name_end <= decl_end &&
            !std::ranges::any_of(edits, [&](const SynopsisEdit& edit) {
                return edits_overlap(edit, SynopsisEdit{name_begin, name_end, {}});
            })) {
            const std::string sentinel =
                out.sentinel(SpanInfo{ir::SpanKind::LibraryIndex, named->getNameAsString(), ""});
            edits.push_back(SynopsisEdit{name_begin, name_end, sentinel});
        }
    }

    out.apply(text, decl_begin, decl_end);
    return format_and_recover(
        expand_specifier_macros(std::move(text), cc.specifier_macros), out.sentinels, std::nullopt, form.indent);
}

beman::specgen::ir::CodeText header_comment_code(std::string text) {
    if (text.empty())
        return {};
    std::map<std::string, SpanInfo> sentinels;
    unsigned                        span_n = 0;
    text                                   = apply_ref_sentinels(std::move(text), span_n, sentinels);
    return recover_sentinels(std::move(text), sentinels);
}

} // namespace beman::specgen::frontend
