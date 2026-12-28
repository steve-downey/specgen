// src/beman/specgen/frontend/docblock_lookup.cpp                 -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/docblock_lookup.hpp>

#include <beman/specgen/markers.hpp>

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/docblock.hpp>
#include <beman/specgen/document_build.hpp>
#include <beman/specgen/frontend/file_views.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/lower.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/RawCommentList.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/ADT/StringRef.h>

#include <cstddef>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <algorithm>
#include <variant>

namespace beman::specgen::frontend {

namespace {

// Byte offset within `raw` (a RawComment::getRawText() string, decoration
// included) of the first line whose vocabulary `accept` takes, or nullopt if
// no line does.
//
// Clang merges consecutive `//` line comments into a single RawComment, so the
// Beman shape
//
//     // \ref{optional.dtor}, destructor
//     //! \merge
//     constexpr ~optional() requires ... = default;
//
// arrives as ONE comment whose first line is a draft-form `\ref` header and
// whose markup starts partway in. Returning the offset lets callers keep the
// `\ref` line in the synopsis while still parsing (and stripping) the `//!`
// part — checking only the first line would miss the markup entirely.
template <typename Accept>
std::optional<std::size_t> vocabulary_start(llvm::StringRef raw, Accept accept) {
    std::size_t line_begin = 0;
    // substrate generic algorithm: cursor scan: the function's own contract is a byte
    // offset into raw, so each line's starting offset must survive scanning
    // it -- views::split('\n') would hand back substrings and throw that
    // offset away, forcing the same bookkeeping back in through a side
    // channel.
    while (line_begin <= raw.size()) {
        std::size_t pos = raw.find_first_not_of(" \t", line_begin);
        if (pos == llvm::StringRef::npos)
            pos = raw.size();
        if (accept(line_vocabulary(raw.substr(pos))))
            return line_begin;
        const std::size_t newline = raw.find('\n', line_begin);
        if (newline == llvm::StringRef::npos)
            break;
        line_begin = newline + 1;
    }
    return std::nullopt;
}

} // namespace

CommentVocabulary line_vocabulary(llvm::StringRef rest) {
    if (rest.starts_with("//!") || rest.starts_with("/*!"))
        return CommentVocabulary::Markup;
    if (rest.starts_with("///") || rest.starts_with("/**"))
        return CommentVocabulary::Doxygen;
    return CommentVocabulary::Draft;
}

std::optional<std::size_t> docblock_start(llvm::StringRef raw) {
    return vocabulary_start(raw, [](CommentVocabulary v) { return v == CommentVocabulary::Markup; });
}

std::optional<std::size_t> stripped_comment_start(llvm::StringRef raw) {
    return vocabulary_start(raw, [](CommentVocabulary v) { return v != CommentVocabulary::Draft; });
}

std::optional<std::pair<std::size_t, std::size_t>> synopsis_comment_marker(llvm::StringRef comment) {
    static constexpr llvm::StringLiteral kMarker{"\\syn"};
    if (!comment.starts_with("//") && !comment.starts_with("/*"))
        return std::nullopt;
    const std::size_t begin = comment.find_first_not_of(" \t", 2);
    if (begin == llvm::StringRef::npos || !comment.substr(begin).starts_with(kMarker))
        return std::nullopt;
    const std::size_t after = begin + kMarker.size();
    if (after < comment.size() && llvm::StringRef(" \t\r\n").find(comment[after]) == llvm::StringRef::npos)
        return std::nullopt;
    const std::size_t end = comment.find_first_not_of(" \t", after);
    return std::pair{begin, end == llvm::StringRef::npos ? comment.size() : end};
}

bool is_docblock_comment(llvm::StringRef raw) { return docblock_start(raw).has_value(); }

beman::specgen::ir::NodeOrigin
raw_comment_origin(const clang::RawComment* rc, std::size_t markup_start, const clang::SourceManager& sm) {
    const auto [file, begin] = sm.getDecomposedLoc(sm.getFileLoc(rc->getBeginLoc()));
    return docblock_origin(sm, file, begin + markup_start, begin + rc->getRawText(sm).size());
}

std::vector<beman::specgen::document_build::Diagnostic>
docblock_diagnostics(const clang::RawComment*                rc,
                     std::size_t                             markup_start,
                     const std::vector<grammar::Diagnostic>& diags,
                     const clang::SourceManager&             sm) {
    if (diags.empty())
        return {};
    const unsigned first_line =
        sm.getSpellingLineNumber(rc->getBeginLoc().getLocWithOffset(static_cast<int>(markup_start)));
    const std::string file = diagnostic_file_name(sm, sm.getFileID(sm.getFileLoc(rc->getBeginLoc())));
    return diags | std::views::transform([&](const grammar::Diagnostic& d) {
               const unsigned line = d.line > 0 ? first_line + static_cast<unsigned>(d.line) - 1 : first_line;
               return beman::specgen::document_build::Diagnostic{d.severity, line, d.message, file};
           }) |
           std::ranges::to<std::vector<beman::specgen::document_build::Diagnostic>>();
}

bool lone_asdraft(const grammar::Docblock& block) {
    grammar::Markers only_asdraft;
    only_asdraft.asdraft = true;
    return block.markers == only_asdraft && block.leading.empty() && block.elements.empty() &&
           block.kind_covers.empty() && !block.verbatim_itemdecl;
}

namespace {

// The comment Clang's rules give the declaration.
const clang::RawComment* found_raw_comment(const clang::Decl* decl) {
    const clang::TemplateDecl* described = decl->getDescribedTemplate();
    const clang::Decl*         target    = described != nullptr ? described : decl;
    const clang::ASTContext&   ctx       = decl->getASTContext();
    const clang::RawComment*   found     = ctx.getRawCommentNoCache(target);
    if (found == nullptr || !found->isTrailingComment())
        return found;

    // A comment after the declaration, on its line (issue #296). Clang's
    // search looks behind the declaration first and takes a trailing comment
    // there in preference to the one before it; under -fparse-all-comments an
    // ordinary comment that follows code on its line is trailing, so
    // `int size_ = 0; // a note` made the note the member's comment and the
    // `//! \expos` above it was never read. Markup is what this lookup is
    // for, so a trailing comment that carries none gives way to a docblock
    // before the declaration, found by Clang's own rule for that half of the
    // search: the last comment that ends before the declaration, with none of
    // `;{}#@` between them.
    const clang::SourceManager& sm = ctx.getSourceManager();
    if (is_docblock_comment(found->getRawText(sm)))
        return found;
    const clang::SourceLocation begin = sm.getFileLoc(target->getBeginLoc());
    if (begin.isInvalid())
        return found;
    const std::map<unsigned, clang::RawComment*>* comments = file_comments(ctx, sm, begin);
    if (comments == nullptr)
        return found;
    const auto [file, decl_begin] = sm.getDecomposedLoc(begin);
    const auto after              = comments->lower_bound(decl_begin);
    if (after == comments->begin())
        return found;
    const clang::RawComment* before = std::prev(after)->second;
    const llvm::StringRef    raw    = before->getRawText(sm);
    const unsigned           end    = std::prev(after)->first + static_cast<unsigned>(raw.size());
    if (end > decl_begin || !is_docblock_comment(raw))
        return found;
    const llvm::StringRef between = sm.getBufferData(file).slice(end, decl_begin);
    return between.find_first_of(";{}#@") == llvm::StringRef::npos ? before : found;
}

// Whether `found` is a docblock that stands by itself for having a blank line
// under it, and so is not the declaration's below it: an `\itemdescr` one, or
// a lone `\asdraft`.
bool stands_alone(const clang::RawComment& found, const clang::Decl& decl) {
    const clang::SourceManager&      sm    = decl.getASTContext().getSourceManager();
    const llvm::StringRef            raw   = found.getRawText(sm);
    const std::optional<std::size_t> start = docblock_start(raw);
    if (!start)
        return false;
    const auto parsed = beman::specgen::grammar::parse_docblock(raw.substr(*start).str());
    if (!parsed.block.markers.itemdescr && !lone_asdraft(parsed.block))
        return false;
    const auto [comment_file, comment_end] = sm.getDecomposedLoc(found.getEndLoc());
    const auto [decl_file, decl_begin]     = sm.getDecomposedLoc(sm.getFileLoc(decl.getBeginLoc()));
    if (comment_file != decl_file || decl_begin <= comment_end)
        return false;
    // A blank line between is two line ends with nothing but blanks between.
    const std::string between =
        std::string_view(sm.getBufferData(decl_file)).substr(comment_end, decl_begin - comment_end) |
        std::views::filter([](char c) { return c != ' ' && c != '\t' && c != '\r'; }) | std::ranges::to<std::string>();
    return between.contains("\n\n");
}

} // namespace

const clang::RawComment* attached_raw_comment(const clang::Decl* decl) {
    const clang::RawComment*   found     = found_raw_comment(decl);
    const clang::TemplateDecl* described = decl->getDescribedTemplate();
    const clang::Decl&         target    = described != nullptr ? *described : *decl;
    return found != nullptr && stands_alone(*found, target) ? nullptr : found;
}

bool has_docblock(const clang::Decl* decl, const clang::SourceManager& sm) {
    const clang::RawComment* rc = attached_raw_comment(decl);
    return rc != nullptr && is_docblock_comment(rc->getRawText(sm));
}

beman::specgen::lowering::ItemDirectives docblock_directives(const clang::Decl* decl, const clang::SourceManager& sm) {
    if (const clang::RawComment* rc = attached_raw_comment(decl)) {
        const llvm::StringRef raw = rc->getRawText(sm);
        if (const std::optional<std::size_t> start = docblock_start(raw))
            return beman::specgen::lowering::lower(
                       beman::specgen::grammar::parse_docblock(raw.substr(*start).str()).block)
                .directives;
    }
    return {};
}

bool suppresses_generated_entity(const beman::specgen::lowering::ItemDirectives& directives) {
    return directives.omit || directives.merge || directives.elsewhere;
}

std::optional<std::vector<beman::specgen::document_build::Diagnostic>>
record_suppression_diagnostics(const clang::Decl* decl, const clang::SourceManager& sm) {
    const clang::RawComment* rc = attached_raw_comment(decl);
    if (rc == nullptr)
        return std::nullopt;
    const llvm::StringRef            raw   = rc->getRawText(sm);
    const std::optional<std::size_t> start = docblock_start(raw);
    if (!start)
        return std::nullopt;

    const grammar::ParseResult parsed  = grammar::parse_docblock(raw.substr(*start).str());
    const lowering::Lowered    lowered = lowering::lower(parsed.block);
    if (!suppresses_generated_entity(lowered.directives))
        return std::nullopt;
    return docblock_diagnostics(rc, *start, parsed.diags, sm);
}

RecordDocblock record_docblock(const clang::Decl* decl, const clang::SourceManager& sm) {
    const clang::RawComment* rc = attached_raw_comment(decl);
    if (rc == nullptr)
        return {};
    const llvm::StringRef            raw   = rc->getRawText(sm);
    const std::optional<std::size_t> start = docblock_start(raw);
    if (!start)
        return {};

    const grammar::ParseResult parsed = grammar::parse_docblock(raw.substr(*start).str());
    RecordDocblock             out;
    out.diagnostics = docblock_diagnostics(rc, *start, parsed.diags, sm);
    {
        lowering::Lowered lowered = lowering::lower(parsed.block);
        out.descr                 = std::move(lowered.descr);
        out.as_draft              = lowered.directives.asdraft;
        out.synopsis_as_draft     = lowered.directives.asdraft_synopsis;
        out.synopsis_here         = lowered.directives.synopsis_here;
        out.covers                = std::move(lowered.inherited_covers);
    }

    const auto reject = [&](std::string message) {
        const std::vector<grammar::Diagnostic> invalid{{beman::specgen::Severity::Error, 0, std::move(message)}};
        out.diagnostics.append_range(docblock_diagnostics(rc, *start, invalid, sm));
    };

    if (parsed.block.verbatim_itemdecl)
        reject("\\verbatim-itemdecl applies to a declaration; a class definition takes \\verbatim-synopsis");
    // An extraction marker (design §4.2) reads a *function definition's* body.
    // A class has none, so lowering's placeholder EquivalentTo is never filled
    // (`\returns-expr` leaves none, but is just as misplaced)
    // and its element would render as an "Equivalent to:" with an empty code
    // block under it -- design §9's blank box, one node over. Report it and
    // drop the placeholder, rather than print the box the Error is about.
    if (parsed.block.markers.effects_equiv || parsed.block.markers.returns_expr) {
        reject("an extraction marker applies to a function definition, not to a class definition");
        std::erase_if(out.descr.elements, [](const beman::specgen::ir::DescriptionElement& element) {
            return std::ranges::any_of(element.body, [](const beman::specgen::ir::BodyBlock& b) {
                const auto* e = std::get_if<beman::specgen::ir::EquivalentTo>(&b);
                return e != nullptr && e->code.text.empty();
            });
        });
    }
    if (parsed.block.markers.verbatim_synopsis)
        out.synopsis = parsed.block.verbatim_synopsis.value_or("");
    return out;
}

} // namespace beman::specgen::frontend
