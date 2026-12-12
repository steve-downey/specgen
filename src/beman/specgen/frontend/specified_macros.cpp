// src/beman/specgen/frontend/specified_macros.cpp                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/specified_macros.hpp>

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/docblock.hpp>
#include <beman/specgen/document_build.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/lower.hpp>
#include <beman/specgen/markers.hpp>
#include <beman/specgen/frontend/docblock_lookup.hpp>
#include <beman/specgen/frontend/document_files.hpp>
#include <beman/specgen/frontend/file_views.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/AST/RawCommentList.h>
#include <clang/Basic/SourceLocation.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/PreprocessingRecord.h>
#include <clang/Lex/Preprocessor.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

namespace beman::specgen::frontend {

namespace {

namespace db = beman::specgen::document_build;
namespace ir = beman::specgen::ir;

bool is_blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

// The directive's text from the name on, each continued line joined to the
// one before it with a single space.
std::string joined(std::string_view written) {
    const auto trimmed = [](auto&& piece) {
        const std::string_view text(piece);
        const std::size_t      first = text.find_first_not_of(" \t\r");
        if (first == std::string_view::npos)
            return std::string_view{};
        return text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
    };
    return written | std::views::split(std::string_view("\\\n")) | std::views::transform(trimmed) |
           std::views::filter([](std::string_view piece) { return !piece.empty(); }) | std::views::join_with(' ') |
           std::ranges::to<std::string>();
}

// The comment on the lines directly above the directive that starts at
// `line_start`, if there is one: only blanks and one line break between.
const clang::RawComment*
comment_above(const clang::ASTContext& ctx, const clang::SourceManager& sm, clang::FileID file, unsigned line_start) {
    const std::map<unsigned, clang::RawComment*>* comments = ctx.Comments.getCommentsInFile(file);
    if (comments == nullptr)
        return nullptr;
    const auto after = comments->lower_bound(line_start);
    if (after == comments->begin())
        return nullptr;
    const clang::RawComment* rc     = std::prev(after)->second;
    const unsigned           end    = sm.getDecomposedLoc(rc->getEndLoc()).second;
    const llvm::StringRef    buffer = sm.getBufferData(file);
    if (end > line_start)
        return nullptr;
    const llvm::StringRef between = buffer.slice(end, line_start);
    if (between.count('\n') > 1 || !std::ranges::all_of(between, [](char c) { return c == '\n' || is_blank(c); }))
        return nullptr;
    return rc;
}

} // namespace

SpecifiedMacros collect_specified_macros(const clang::Preprocessor&  pp,
                                         const clang::ASTContext&    ctx,
                                         const clang::SourceManager& sm,
                                         const DocumentFiles&        doc) {
    SpecifiedMacros             out;
    clang::PreprocessingRecord* record = pp.getPreprocessingRecord();
    if (record == nullptr)
        return out;

    const auto read_one = [&](const clang::MacroDefinitionRecord* def) {
        const clang::SourceLocation name_loc = def->getLocation();
        if (!name_loc.isFileID())
            return;
        const auto [file, local] = sm.getDecomposedLoc(name_loc);
        if (!doc.contains(file))
            return;
        const llvm::StringRef buffer     = sm.getBufferData(file);
        const std::size_t     newline    = buffer.rfind('\n', local);
        const unsigned        line_start = newline == llvm::StringRef::npos ? 0 : static_cast<unsigned>(newline + 1);

        const clang::RawComment* rc = comment_above(ctx, sm, file, line_start);
        if (rc == nullptr)
            return;
        const llvm::StringRef            raw   = rc->getRawText(sm);
        const std::optional<std::size_t> start = docblock_start(raw);
        if (!start)
            return;
        const grammar::ParseResult parsed        = grammar::parse_docblock(raw.substr(*start).str());
        const lowering::Lowered    lowered       = lowering::lower(parsed.block);
        const auto [comment_file, comment_begin] = sm.getDecomposedLoc(rc->getBeginLoc());
        out.docblocks.emplace_back(doc.offset_in(comment_file, comment_begin),
                                   doc.offset_in(comment_file, sm.getDecomposedLoc(rc->getEndLoc()).second));
        out.diagnostics.append_range(docblock_diagnostics(rc, *start, parsed.diags, sm));
        grammar::Markers rest = lowered.directives;
        rest.specified        = false;
        if (!lowered.directives.specified || rest != grammar::Markers{} || ir::has_description(lowered.descr) ||
            parsed.block.verbatim_itemdecl) {
            const clang::SourceLocation at = rc->getBeginLoc().getLocWithOffset(static_cast<int>(*start));
            out.diagnostics.push_back(db::Diagnostic{beman::specgen::Severity::Error,
                                                     sm.getSpellingLineNumber(at),
                                                     "a macro accepts only \\specified: it has no wording of its own",
                                                     diagnostic_file_name(sm, file)});
            if (!lowered.directives.specified)
                return;
        }

        // From the name through the replacement's last token.
        const clang::SourceLocation last = def->getSourceRange().getEnd();
        const unsigned              end =
            sm.getDecomposedLoc(last).second + clang::Lexer::MeasureTokenLength(last, sm, pp.getLangOpts());
        const std::string name = def->getName()->getName().str();
        SpecifiedMacro    macro;
        macro.offset    = doc.offset_in(file, line_start);
        macro.code.text = "#define " + joined(std::string_view(buffer).substr(local, end - local));
        macro.code.spans.push_back(ir::Span{8, 8 + name.size(), ir::SpanKind::Macro, name});
        macro.line = sm.getSpellingLineNumber(name_loc);
        macro.file = diagnostic_file_name(sm, file);
        out.macros.push_back(std::move(macro));
    };
    // substrate generic algorithm: effect walk: a filter over the record's entities.
    for (const clang::PreprocessedEntity* entity : *record)
        if (const auto* def = llvm::dyn_cast_if_present<clang::MacroDefinitionRecord>(entity))
            read_one(def);
    std::ranges::sort(out.macros, {}, &SpecifiedMacro::offset);
    return out;
}

} // namespace beman::specgen::frontend
