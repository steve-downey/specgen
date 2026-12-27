// src/beman/specgen/frontend/draft_format.cpp                    -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/draft_format.hpp>

#include <beman/specgen/foundation/after_last.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/span_sentinels.hpp>

#include <clang/Format/Format.h>
#include <clang/Tooling/Core/Replacement.h>
#include <llvm/Support/Error.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace beman::specgen::frontend {

namespace {

using span_sentinels::recover_sentinels;
using span_sentinels::resize_sentinels;
using span_sentinels::SpanInfo;

// Draft-tuned FormatStyle (design §3.6 step 2): start from the LLVM style and
// layer on the options that make the draft's template/requires/concept
// conventions come out right — templates get their own line, requires-clauses
// go on their own (indented) line rather than trailing the declaration, and
// concepts break before their body. The column limit and return-type penalty
// favor the tighter, name-and-type-together shape draft synopses use. Per
// design §3.6, tuned via golden-file diff rather than derived a priori.
clang::format::FormatStyle draft_format_style() {
    clang::format::FormatStyle style     = clang::format::getLLVMStyle();
    style.BreakTemplateDeclarations      = clang::format::FormatStyle::BTDS_MultiLine;
    style.SpaceAfterTemplateKeyword      = false;
    style.RequiresClausePosition         = clang::format::FormatStyle::RCPS_OwnLine;
    style.IndentRequiresClause           = true;
    style.BreakBeforeConceptDeclarations = clang::format::FormatStyle::BBCDS_Always;
    style.ColumnLimit                    = kDraftColumnLimit;
    style.PenaltyReturnTypeOnItsOwnLine  = 1000; // keep return type and name together
    // WG21 draft wording attaches references/pointers to the type (`const T&`,
    // `T*`), not the declarator; getLLVMStyle() defaults to the opposite.
    style.PointerAlignment = clang::format::FormatStyle::PAS_Left;
    // And it writes the qualifier on the left, always: `const T&`, never
    // `T const&`. Left unset, clang-format keeps whichever order the header
    // used, so the draft's spelling depended on the library's house style
    // (issue #39). A header may write either; the wording says `const T&`.
    //
    // QualifierOrder is set alongside, and has to be: clang-format derives it
    // from QualifierAlignment only while *parsing YAML*, so a style built in
    // code gets the enum and an empty order, and the fixer it gates then has
    // nothing to reorder by and silently does nothing.
    style.QualifierAlignment            = clang::format::FormatStyle::QAS_Left;
    style.QualifierOrder                = {"const", "volatile", "type"};
    style.KeepEmptyLines.AtStartOfBlock = false;
    return style;
}

// Run clang-format over `code` and apply its replacements, the same
// apply-or-fall-back shape smoke_check uses for its proof-of-life formatting
// call: if applyAllReplacements fails, consume the error and hand back the
// input unchanged rather than propagating a formatting failure into the IR.
std::string format_code(std::string_view code, const clang::format::FormatStyle& style) {
    const std::string                        text   = std::string(code);
    const std::vector<clang::tooling::Range> ranges = {clang::tooling::Range(0, static_cast<unsigned>(text.size()))};
    const clang::tooling::Replacements       replacements = clang::format::reformat(style, text, ranges);
    if (llvm::Expected<std::string> formatted = clang::tooling::applyAllReplacements(text, replacements))
        return *formatted;
    else
        llvm::consumeError(formatted.takeError());
    return text;
}

// Whether some line of `text` holds nothing but a `;`.
bool has_lone_semicolon(std::string_view text) {
    return std::ranges::any_of(std::views::split(text, '\n'), [](auto line) {
        const std::string_view view(line.begin(), line.end());
        const std::size_t      first = view.find_first_not_of(" \t");
        return first != std::string_view::npos && view.substr(first) == ";";
    });
}

// The draft's qualifier order applied to a fragment whose layout is already
// what the wording wants. Expression text -- a derived conjunct, an
// *Equivalent to:* body -- is taken from source verbatim and never reflowed,
// so a header writing `T const&` put `T const&` in a Constraints element while
// the itemdecl above it, which does go through clang-format, said `const T&`
// (issue #39). ColumnLimit 0 keeps the reflow off while the qualifier fixer
// runs: with no limit clang-format honours the input's own line breaks.
clang::format::FormatStyle qualifier_style() {
    clang::format::FormatStyle style = draft_format_style();
    style.ColumnLimit                = 0;
    return style;
}

constexpr std::string_view expr_context_prefix = "auto beman_specgen_expr = ";

constexpr std::string_view expos_comment = "// exposition only";

// The `;`s of `code` outside its line comments, as offsets.
std::vector<std::size_t> semicolons(std::string_view code) {
    return code | std::views::split('\n') | std::views::transform([code](auto piece) {
               const std::string_view line(piece.begin(), piece.end());
               const std::string_view live = line.substr(0, line.find("//"));
               const auto             at   = static_cast<std::size_t>(live.data() - code.data());
               return std::views::enumerate(live) |
                      std::views::filter([](const auto& entry) { return std::get<1>(entry) == ';'; }) |
                      std::views::transform(
                          [at](const auto& entry) { return at + static_cast<std::size_t>(std::get<0>(entry)); });
           }) |
           std::views::join | std::ranges::to<std::vector>();
}

// `code` without its ` // exposition only` comments, and for each, how many
// `;`s precede it, its own included: the declaration it ends, which
// formatting keeps.
std::pair<std::string, std::vector<std::size_t>> take_expos_comments(std::string code) {
    const std::string        tail = std::format(" {}", expos_comment);
    std::vector<std::size_t> after;
    std::size_t              at = code.find(tail);
    // substrate generic algorithm: cursor scan: a find-and-erase scan whose position is its state.
    while (at != std::string::npos) {
        after.push_back(semicolons(std::string_view(code).substr(0, at)).size());
        code.erase(at, tail.size());
        at = code.find(tail, at);
    }
    return {std::move(code), std::move(after)};
}

// Put each comment back after its declaration's `;`, where the draft puts it
// (issue #481). The code was laid out without it, as the draft lays out an
// exposition-only declaration, and the comment is never split: after the
// `;` when it fits there; else on the declaration's line that ends in `=`,
// for an alias, variable or concept whose definition breaks there, when it
// fits on that line; else on a line of its own after the declaration,
// right-aligned to `limit`. Sentinels are the width of what they stand for,
// so a line's length is its rendered width.
std::string restore_expos_comments(const std::string& text, const std::vector<std::size_t>& after, unsigned limit) {
    if (after.empty())
        return text;
    std::vector<std::string> lines =
        std::views::split(text, '\n') |
        std::views::transform([](auto line) { return std::string(line.begin(), line.end()); }) |
        std::ranges::to<std::vector>();
    // The line holding each `;`.
    const std::vector<std::size_t> semis   = semicolons(text);
    const auto                     line_of = [&](std::size_t offset) {
        return static_cast<std::size_t>(std::ranges::count(std::string_view(text).substr(0, offset), '\n'));
    };
    const auto ends_before = [](const std::string& code) {
        const std::size_t first = code.find_first_not_of(" \t");
        const std::size_t last  = code.find_last_not_of(" \t");
        return first == std::string::npos || code.substr(first).starts_with("//") ||
               std::string_view(";{}:").contains(code[last]);
    };
    // Lines to add, each after the line it follows, last first so that the
    // indices of the others hold.
    std::vector<std::pair<std::size_t, std::string>> own_lines;
    // The lines whose comment went after the `;`, which consecutive ones
    // align, as clang-format aligns trailing comments.
    std::vector<std::size_t> trailing;
    // substrate generic algorithm: effect walk: places each comment on its line, or collects the line for alignment.
    std::ranges::for_each(
        after | std::views::filter([&](std::size_t k) { return k > 0 && k <= semis.size(); }), [&](std::size_t k) {
            const std::size_t index   = line_of(semis[k - 1]);
            std::string&      closing = lines[index];
            if (closing.size() + 1 + expos_comment.size() <= limit) {
                trailing.push_back(index);
                return;
            }
            const auto declaration = foundation::after_last(std::span(lines).first(index), ends_before);
            const auto equals      = std::ranges::find_if(declaration, [](const std::string& line) {
                const std::size_t last = line.find_last_not_of(" \t");
                return last != std::string::npos && line[last] == '=';
            });
            if (equals != declaration.end() && equals->size() + 1 + expos_comment.size() <= limit) {
                *equals += std::format(" {}", expos_comment);
                return;
            }
            const std::size_t pad = limit > expos_comment.size() ? limit - expos_comment.size() : 0;
            own_lines.emplace_back(index, std::string(pad, ' ') + std::string(expos_comment));
        });
    // Each run of consecutive lines takes its comments at one column, past
    // its longest line, where that leaves them within the limit.
    std::ranges::sort(trailing);
    std::ranges::for_each(
        trailing | std::views::chunk_by([](std::size_t a, std::size_t b) { return b == a + 1; }), [&](auto run) {
            const std::size_t widest =
                std::ranges::max(run | std::views::transform([&](std::size_t at) { return lines[at].size(); }));
            const bool aligned = widest + 1 + expos_comment.size() <= limit;
            std::ranges::for_each(run, [&](std::size_t at) {
                const std::size_t column = aligned ? widest : lines[at].size();
                lines[at] += std::string(column - lines[at].size() + 1, ' ') + std::string(expos_comment);
            });
        });
    std::ranges::sort(own_lines, std::ranges::greater{}, &std::pair<std::size_t, std::string>::first);
    std::ranges::for_each(own_lines, [&](auto& own) {
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(own.first) + 1, std::move(own.second));
    });
    return lines | std::views::join_with('\n') | std::ranges::to<std::string>();
}

// clang-format leaves a template's declaration at column zero, after its
// head and any indented requires-clause. Indent that declaration as a unit;
// the formatter has already resolved nested parameter and expression syntax.
// This operates on one extracted item declaration, never an entire synopsis.
std::string indent_template_declaration(std::string text);

std::string indent_template_declaration(std::string text) {
    if (!text.starts_with("template<"))
        return text;
    // The declaration starts on the first line after the head that is not
    // indented, not blank, and not the head of another template.
    const auto starts_declaration = [](std::string_view line) {
        return !line.empty() && line.front() != ' ' && line.front() != '\t' && !line.starts_with("template<");
    };
    auto       lines       = std::string_view(text) | std::views::split('\n') | std::views::drop(1) |
                             std::views::transform([](auto line) { return std::string_view(line); });
    const auto declaration = std::ranges::find_if(lines, starts_declaration);
    if (declaration == lines.end())
        return text;
    const auto        pos  = static_cast<std::size_t>((*declaration).data() - text.data());
    const std::string tail = std::string_view(text).substr(pos) | std::views::split('\n') |
                             std::views::transform([](auto line) {
                                 return std::format("  {}", std::string_view(line.begin(), line.end()));
                             }) |
                             std::views::join_with('\n') | std::ranges::to<std::string>();
    text.replace(pos, std::string::npos, tail);
    return text;
}

} // namespace

std::string format_draft(std::string_view code, unsigned indent, DraftContext context) {
    clang::format::FormatStyle style    = draft_format_style();
    const bool                 itemdecl = context == DraftContext::ItemDecl;
    if (itemdecl) {
        style.BreakTemplateDeclarations = clang::format::FormatStyle::BTDS_Yes;
        if (code.starts_with("template"))
            indent += 2;
    }
    style.ColumnLimit             = style.ColumnLimit > indent ? style.ColumnLimit - indent : 1;
    const unsigned column         = style.ColumnLimit;
    auto [code_only, expos_after] = take_expos_comments(std::string(code));
    const auto finish             = [itemdecl, column, &expos_after](std::string text) {
        text = restore_expos_comments(text, expos_after, column);
        return itemdecl ? indent_template_declaration(std::move(text)) : text;
    };
    const std::string formatted = format_code(code_only, style);
    if (!has_lone_semicolon(formatted))
        return finish(formatted);
    const unsigned limit = style.ColumnLimit;
    // substrate generic algorithm: effect walk: a bounded retry whose every attempt is a full reformat.
    for (unsigned narrower = 1; narrower <= 8 && narrower < limit; ++narrower) {
        style.ColumnLimit = limit - narrower;
        std::string again = format_code(code_only, style);
        if (!has_lone_semicolon(again))
            return finish(std::move(again));
    }
    return finish(formatted);
}

ir::CodeText format_and_recover(std::string                            text,
                                const std::map<std::string, SpanInfo>& sentinels,
                                std::optional<std::string_view>        record_tag,
                                unsigned                               indent,
                                DraftContext                           context) {
    auto [sized_text, sized] = resize_sentinels(std::move(text), sentinels);
    std::string formatted    = format_draft(sized_text, indent, context);

    // BTDS_MultiLine matches the draft for function templates, but considers a
    // record head short even when its body is not and joins `template<...>` to
    // `class`/`struct`. The AST gives this path the record tag, so preserve
    // that one draft line break without guessing at arbitrary formatted code.
    if (context == DraftContext::Synopsis && record_tag && !record_tag->empty() &&
        formatted.starts_with("template<")) {
        const std::size_t line_end = formatted.find('\n');
        const std::size_t pos      = formatted.rfind(std::format(" {} ", *record_tag), line_end);
        if (pos != std::string::npos && pos < line_end)
            formatted[pos] = '\n';
    }
    return recover_sentinels(std::move(formatted), sized);
}

std::string format_expr_fragment(const std::string& text) {
    std::string formatted = format_code(std::format("{}{};", expr_context_prefix, text), qualifier_style());
    // Should the wrapper not come back intact, format the fragment on its own
    // rather than guess at where it now starts and ends: format_code already
    // degrades to its input when clang-format fails, and this keeps that the
    // only failure mode.
    if (!formatted.starts_with(expr_context_prefix) || !formatted.ends_with(';'))
        return format_code(text, qualifier_style());
    formatted.pop_back();
    formatted.erase(0, expr_context_prefix.size());
    return formatted;
}

} // namespace beman::specgen::frontend
