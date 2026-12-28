// src/beman/specgen/frontend/expos_spellings.cpp                 -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/frontend/expos_spellings.hpp>

#include <beman/specgen/foundation/linked.hpp>
#include <beman/specgen/foundation/identifier.hpp>
#include <beman/specgen/frontend/record_members.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/span_sentinels.hpp>

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/RawCommentList.h>
#include <clang/AST/TypeLoc.h>
#include <llvm/Support/Casting.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::frontend {

using span_sentinels::span_sentinel;
using span_sentinels::SpanInfo;

std::map<std::string, std::string> expos_spellings(const clang::CXXRecordDecl*                      record,
                                                   const std::map<const clang::Decl*, std::string>& expos_set) {
    if (record == nullptr)
        return {};
    auto expos_members = real_record_members(record) | std::views::filter([&](const RealRecordMember& member) {
                             const auto* member_fn = member_function_or_template(member.decl);
                             const auto* named = member_fn != nullptr ? llvm::dyn_cast<clang::NamedDecl>(member_fn)
                                                                      : llvm::dyn_cast<clang::NamedDecl>(member.decl);
                             return named != nullptr && named->getIdentifier() != nullptr &&
                                    expos_set.contains(named->getCanonicalDecl());
                         });

    std::map<std::string, std::string> spellings;
    // substrate generic algorithm: scatter into a map keyed by data, the
    // same shape document_build.cpp's pending-bucket population is marked
    // for. Not `ranges::to<map>`: two overloads in one class can share a
    // written spelling, and assignment keeps the *last* of them, whereas
    // `ranges::to` selects map's from_range_t (insert) constructor and would
    // silently keep the first instead.
    for (const RealRecordMember& member : expos_members) {
        const auto* member_fn = member_function_or_template(member.decl);
        const auto* named =
            member_fn != nullptr ? llvm::cast<clang::NamedDecl>(member_fn) : llvm::cast<clang::NamedDecl>(member.decl);
        spellings[named->getName().str()] = expos_set.at(named->getCanonicalDecl());
    }
    return spellings;
}

std::set<std::string> taken_names(const clang::CXXRecordDecl*                      record,
                                  const std::map<const clang::Decl*, std::string>& expos_set,
                                  const clang::FunctionDecl*                       function) {
    std::set<std::string> taken;
    // The class and every class it is nested in: a nested class's wording can
    // name the enclosing class's members too, as `end()` on an iterator names
    // its view's (issue #432).
    // substrate generic algorithm: effect walk: an effect per enclosing class.
    for (const clang::CXXRecordDecl* scope : foundation::linked(record, [](const clang::CXXRecordDecl* r) {
             return llvm::dyn_cast<clang::CXXRecordDecl>(r->getParent());
         })) {
        if (scope->getIdentifier() != nullptr)
            taken.insert(scope->getName().str());
        taken.insert_range(
            real_record_members(scope) | std::views::transform([](const RealRecordMember& member) {
                const auto* member_fn = member_function_or_template(member.decl);
                return member_fn != nullptr ? llvm::dyn_cast<clang::NamedDecl>(member_fn)
                                            : llvm::dyn_cast<clang::NamedDecl>(member.decl);
            }) |
            std::views::filter([&](const clang::NamedDecl* named) {
                return named != nullptr && named->getIdentifier() != nullptr &&
                       !expos_set.contains(named->getCanonicalDecl());
            }) |
            std::views::transform([](const clang::NamedDecl* named) { return named->getName().str(); }));
    }
    if (function != nullptr)
        taken.insert_range(
            function->parameters() | std::views::filter([](const clang::ParmVarDecl* parameter) {
                return parameter->getIdentifier() != nullptr;
            }) |
            std::views::transform([](const clang::ParmVarDecl* parameter) { return parameter->getName().str(); }));
    return taken;
}

using foundation::is_identifier_char;

std::string apply_expos_sentinels(std::string                               text,
                                  const std::map<std::string, std::string>& spellings,
                                  unsigned&                                 span_n,
                                  std::map<std::string, SpanInfo>&          sentinels) {
    if (spellings.empty())
        return text;
    std::string out;
    out.reserve(text.size());
    std::size_t pos = 0;
    // substrate generic algorithm: cursor scan: a position-tracking left-to-right walk
    // that rewrites whole-identifier matches into sentinels is the
    // array-substitution primitive itself (the same shape backend/code_spans.hpp's
    // render_code_spans marks) -- there is no smaller unit to fold over.
    while (pos < text.size()) {
        if (!is_identifier_char(text[pos]) || (pos > 0 && is_identifier_char(text[pos - 1]))) {
            out += text[pos++];
            continue;
        }
        const std::size_t end = static_cast<std::size_t>(
            std::ranges::find_if_not(
                text.cbegin() + static_cast<std::ptrdiff_t>(pos), text.cend(), is_identifier_char) -
            text.cbegin());
        const std::string word = text.substr(pos, end - pos);
        if (const auto it = spellings.find(word); it != spellings.end()) {
            const std::string sentinel = span_sentinel(span_n++);
            sentinels[sentinel]        = SpanInfo{beman::specgen::ir::SpanKind::ExposId, it->second, it->second};
            out += sentinel;
        } else {
            out += word;
        }
        pos = end;
    }
    return out;
}

std::string apply_ref_sentinels(std::string text, unsigned& span_n, std::map<std::string, SpanInfo>& sentinels) {
    namespace ir                    = beman::specgen::ir;
    constexpr std::string_view kRef = "\\ref{";

    std::string out;
    out.reserve(text.size());
    std::size_t pos = 0;
    // substrate generic algorithm: cursor scan: a position-tracking left-to-right walk that
    // rewrites matches into sentinels is the array-substitution primitive
    // itself -- the same shape apply_expos_sentinels above is marked for.
    while (true) {
        const std::size_t at = text.find(kRef, pos);
        if (at == std::string::npos)
            break;
        const std::size_t newline    = text.rfind('\n', at);
        const std::size_t line_begin = newline == std::string::npos ? 0 : newline + 1;
        const std::size_t line_end   = std::min(text.find('\n', at), text.size());
        const std::size_t comment    = text.find("//", line_begin);
        const std::size_t close      = text.find('}', at + kRef.size());
        if (comment == std::string::npos || comment > at || close == std::string::npos || close > line_end) {
            // Not a cross-reference we can name: leave the text alone and
            // resume past this occurrence rather than rescanning it.
            out += text.substr(pos, at + kRef.size() - pos);
            pos = at + kRef.size();
            continue;
        }

        const std::string name     = text.substr(at + kRef.size(), close - at - kRef.size());
        const std::string sentinel = span_sentinel(span_n++);
        // The display text is what the draft *renders* -- `\ref{x}` sets
        // "[x]" -- so a reader of CodeText::text alone, and any backend that
        // ignored spans, still sees a cross-reference rather than a macro.
        sentinels[sentinel] = SpanInfo{ir::SpanKind::Ref, "[" + name + "]", name};
        out += text.substr(pos, at - pos);
        out += sentinel;
        pos = close + 1;
    }
    out += text.substr(pos);
    return out;
}

namespace {
namespace ir = beman::specgen::ir;

// One authored code span, with every use of an exposition-only member
// renamed (issue #286). A use is a whole identifier that is the member's
// written spelling, or the member's exposition name where that name is not
// `taken` by something else the wording can mean. The contents of string and
// character literals are text, not names.
//
// Three spellings are not uses (issue #432). A name already written in the
// mpark form, `$name$`, is the exposition name and becomes its span with the
// dollars dropped, so the rewrite is idempotent and every backend writes its
// own form. A name reached through `::` belongs to that scope, not to the
// class. And an exposition name followed directly by `<` is a template's
// name, not the member's: `decoder<int>` is not `decoder_`.
ir::CodeText rename_expos_uses(std::string_view                          text,
                               const std::map<std::string, std::string>& spellings,
                               const std::set<std::string>&              taken) {
    // Every name an author may wrap in dollars: either spelling, `taken` or
    // not, since `$name$` cannot mean anything but the exposition name.
    std::vector<std::pair<std::string_view, std::string_view>> dollared =
        spellings | std::views::transform([](const auto& spelling) {
            return std::pair<std::string_view, std::string_view>(spelling.first, spelling.second);
        }) |
        std::ranges::to<std::vector>();
    dollared.append_range(spellings | std::views::values | std::views::transform([](const std::string& display) {
                              return std::pair<std::string_view, std::string_view>(display, display);
                          }));
    std::ranges::sort(dollared, std::ranges::greater{}, [](const auto& name) { return name.first.size(); });
    const auto dollared_here = [&](std::size_t pos) -> std::optional<std::pair<std::string_view, std::string_view>> {
        if (text[pos] != '$')
            return std::nullopt;
        const auto found = std::ranges::find_if(dollared, [&](const auto& name) {
            return !name.first.empty() && text.substr(pos + 1).starts_with(name.first) &&
                   pos + 1 + name.first.size() < text.size() && text[pos + 1 + name.first.size()] == '$';
        });
        return found == dollared.end() ? std::nullopt : std::optional(*found);
    };
    const auto qualified = [&](std::size_t pos) { return pos >= 2 && text.substr(pos - 2, 2) == "::"; };

    // The exposition names an author may write directly, longest first so
    // `has-value` is tried before `has`.
    std::vector<std::string_view> displays =
        spellings | std::views::values |
        std::views::filter([&](const std::string& display) { return !display.empty() && !taken.contains(display); }) |
        std::views::transform([](const std::string& display) { return std::string_view(display); }) |
        std::ranges::to<std::vector>();
    std::ranges::sort(displays, std::ranges::greater{}, &std::string_view::size);

    // A kebab-case exposition name is not one identifier, so it is matched as
    // text between boundaries: no identifier character and no `-` on either
    // side, which keeps `has-value` out of `not-has-value`.
    const auto boundary     = [](char c) { return !is_identifier_char(c) && c != '-'; };
    const auto display_here = [&](std::size_t pos) -> std::optional<std::string_view> {
        if (pos > 0 && !boundary(text[pos - 1]))
            return std::nullopt;
        const auto found = std::ranges::find_if(displays, [&](std::string_view display) {
            return text.substr(pos).starts_with(display) &&
                   (pos + display.size() == text.size() ||
                    (boundary(text[pos + display.size()]) && text[pos + display.size()] != '<'));
        });
        return found == displays.end() ? std::nullopt : std::optional<std::string_view>(*found);
    };

    ir::CodeText out;
    const auto   add_span = [&out](std::string_view display) {
        const std::size_t begin = out.text.size();
        out.text += display;
        out.spans.push_back(ir::Span{begin, out.text.size(), ir::SpanKind::ExposId, std::string(display)});
    };
    std::size_t pos = 0;
    // substrate generic algorithm: cursor scan: the same position-tracking left-to-right
    // substitution walk as apply_expos_sentinels above, writing spans rather
    // than sentinels because authored prose is never reformatted.
    while (pos < text.size()) {
        const char c = text[pos];
        if (c == '"' || c == '\'') {
            // A literal, copied through its closing quote; an unterminated one
            // runs to the end of the span.
            std::size_t end = pos + 1;
            // substrate generic algorithm: cursor scan: a scan for the closing quote that
            // steps over backslash escapes, which no find primitive expresses.
            while (end < text.size() && text[end] != c)
                end += text[end] == '\\' ? 2 : 1;
            end = std::min(end + 1, text.size());
            out.text += text.substr(pos, end - pos);
            pos = end;
            continue;
        }
        if (const auto name = dollared_here(pos)) {
            add_span(name->second);
            pos += name->first.size() + 2;
            continue;
        }
        if (!is_identifier_char(c) || (pos > 0 && is_identifier_char(text[pos - 1]))) {
            out.text += text[pos++];
            continue;
        }
        const std::size_t end =
            static_cast<std::size_t>(std::ranges::find_if_not(text.substr(pos), is_identifier_char) - text.begin());
        if (qualified(pos)) {
            out.text += text.substr(pos, end - pos);
            pos = end;
        } else if (const auto it = spellings.find(std::string(text.substr(pos, end - pos))); it != spellings.end()) {
            add_span(it->second);
            pos = end;
        } else if (const std::optional<std::string_view> display = display_here(pos)) {
            add_span(*display);
            pos += display->size();
        } else {
            out.text += text.substr(pos, end - pos);
            pos = end;
        }
    }
    return out;
}

template <class Block>
struct ProseLeafRewriter {
    const std::map<std::string, std::string>& spellings;
    const std::set<std::string>&              taken;
    ir::Paragraph                             paragraph(ir::Paragraph) const;
    // A list item or a table cell: its own paragraph, and the blocks after it
    // (issue #367).
    ir::ListItem item(ir::ListItem) const;
    // A paragraph, list, and both table shapes carry semantic prose inlines.
    Block operator()(ir::BodyParagraph) const;
    Block operator()(ir::Itemize) const;
    Block operator()(ir::Table2D) const;
    Block operator()(ir::Table1D) const;
    // Authored code is verbatim and has no attached AST.
    Block operator()(ir::AuthoredCode) const;
    // A formula is mathematics, which names no exposition-only entity.
    Block operator()(ir::Formula formula) const { return formula; }
    // Nor does a grammar or a program's output.
    Block operator()(ir::EnvironmentBlock block) const { return block; }
    Block operator()(ir::Table) const;
};

template <class Block>
ir::Paragraph ProseLeafRewriter<Block>::paragraph(ir::Paragraph p) const {
    return std::move(p) | std::views::as_rvalue | std::views::transform([this](ir::Inline piece) {
               // A span that already carries spans was resolved against the
               // AST when it was extracted, and is left alone.
               if (auto* code = std::get_if<ir::CodeInline>(&piece); code != nullptr && code->code.spans.empty())
                   code->code = rename_expos_uses(code->code.text, spellings, taken);
               // The code in a term is prose's code too (issue #355), and so
               // is the code in a footnote.
               const auto rename = [this](auto& pieces) {
                   // substrate generic algorithm: effect walk: each code piece of a term or a footnote.
                   for (auto& p : pieces)
                       if (auto* code = std::get_if<ir::CodeInline>(&p); code != nullptr && code->code.spans.empty())
                           code->code = rename_expos_uses(code->code.text, spellings, taken);
               };
               if (auto* term = std::get_if<ir::TermInline>(&piece))
                   rename(term->content);
               if (auto* note = std::get_if<ir::FootnoteInline>(&piece))
                   rename(note->content);
               return piece;
           }) |
           std::ranges::to<ir::Paragraph>();
}

// A list item's blocks, a note or an example among them (issue #389).
ir::DescriptionBody rewrite_item_blocks(ir::DescriptionBody                       blocks,
                                        const std::map<std::string, std::string>& spellings,
                                        const std::set<std::string>&              taken);

template <class Block>
ir::ListItem ProseLeafRewriter<Block>::item(ir::ListItem given) const {
    given.text   = paragraph(std::move(given.text));
    given.blocks = rewrite_item_blocks(std::move(given.blocks), spellings, taken);
    return given;
}

template <class Block>
Block ProseLeafRewriter<Block>::operator()(ir::BodyParagraph p) const {
    p.text = paragraph(std::move(p.text));
    return p;
}

template <class Block>
Block ProseLeafRewriter<Block>::operator()(ir::Itemize list) const {
    list.items = std::move(list.items) | std::views::as_rvalue |
                 std::views::transform([this](ir::ListItem item) { return this->item(std::move(item)); }) |
                 std::ranges::to<std::vector>();
    return list;
}

template <class Block>
Block ProseLeafRewriter<Block>::operator()(ir::Table2D table) const {
    table.caption = paragraph(std::move(table.caption));
    table.column1 = paragraph(std::move(table.column1));
    table.column2 = paragraph(std::move(table.column2));
    table.rows    = std::move(table.rows) | std::views::as_rvalue | std::views::transform([this](ir::Table2DRow row) {
                     row.header = paragraph(std::move(row.header));
                     row.cell1  = paragraph(std::move(row.cell1));
                     row.cell2  = paragraph(std::move(row.cell2));
                     return row;
                    }) |
                    std::ranges::to<std::vector>();
    return table;
}

template <class Block>
Block ProseLeafRewriter<Block>::operator()(ir::Table1D table) const {
    table.caption = paragraph(std::move(table.caption));
    table.column1 = paragraph(std::move(table.column1));
    table.column2 = paragraph(std::move(table.column2));
    table.rows    = std::move(table.rows) | std::views::as_rvalue | std::views::transform([this](ir::Table1DRow row) {
                     row.cell1 = paragraph(std::move(row.cell1));
                     row.cell2 = paragraph(std::move(row.cell2));
                     return row;
                    }) |
                    std::ranges::to<std::vector>();
    return table;
}

template <class Block>
Block ProseLeafRewriter<Block>::operator()(ir::Table table) const {
    const auto rows = [this](std::vector<ir::TableRow> given) {
        return std::move(given) | std::views::as_rvalue | std::views::transform([this](ir::TableRow row) {
                   row.cells =
                       std::move(row.cells) | std::views::as_rvalue |
                       std::views::transform([this](ir::TableCell cell) { return this->item(std::move(cell)); }) |
                       std::ranges::to<std::vector>();
                   return row;
               }) |
               std::ranges::to<std::vector>();
    };
    table.caption = paragraph(std::move(table.caption));
    table.header  = rows(std::move(table.header));
    table.rows    = rows(std::move(table.rows));
    return table;
}

template <class Block>
Block ProseLeafRewriter<Block>::operator()(ir::AuthoredCode code) const {
    return code;
}

ir::InformativeBody
rewrite_informative(ir::InformativeBody, const std::map<std::string, std::string>&, const std::set<std::string>&);
ir::InformativeBody rewrite_informative(ir::InformativeBody                       body,
                                        const std::map<std::string, std::string>& spellings,
                                        const std::set<std::string>&              taken) {
    return std::move(body) | std::views::as_rvalue | std::views::transform([&](ir::InformativeBlock block) {
               return std::visit(foundation::overloaded{ProseLeafRewriter<ir::InformativeBlock>{spellings, taken}},
                                 std::move(block));
           }) |
           std::ranges::to<ir::InformativeBody>();
}

struct ProseExposRewriter : ProseLeafRewriter<ir::BodyBlock> {
    using ProseLeafRewriter<ir::BodyBlock>::operator();
    // Extracted code has already been resolved against its AST.
    ir::BodyBlock operator()(ir::EquivalentTo) const;
    ir::BodyBlock operator()(ir::Note) const;
    ir::BodyBlock operator()(ir::Example) const;
};

ir::BodyBlock ProseExposRewriter::operator()(ir::EquivalentTo code) const { return code; }
ir::BodyBlock ProseExposRewriter::operator()(ir::Note note) const {
    note.body = rewrite_informative(std::move(note.body), spellings, taken);
    return note;
}
ir::BodyBlock ProseExposRewriter::operator()(ir::Example example) const {
    example.body = rewrite_informative(std::move(example.body), spellings, taken);
    return example;
}

ir::DescriptionBody rewrite_item_blocks(ir::DescriptionBody                       blocks,
                                        const std::map<std::string, std::string>& spellings,
                                        const std::set<std::string>&              taken) {
    const ProseExposRewriter rewrite{{spellings, taken}};
    return std::move(blocks) | std::views::as_rvalue | std::views::transform([&](ir::BodyBlock b) {
               return std::visit(foundation::overloaded{rewrite}, std::move(b));
           }) |
           std::ranges::to<ir::DescriptionBody>();
}
} // namespace

void rewrite_prose_expos(ir::ItemDescr&                            descr,
                         const std::map<std::string, std::string>& spellings,
                         const std::set<std::string>&              taken) {
    if (spellings.empty())
        return;
    const ProseExposRewriter rewrite{{spellings, taken}};
    descr.leading = std::move(descr.leading) | std::views::as_rvalue | std::views::transform([&](ir::BodyBlock b) {
                        return std::visit(foundation::overloaded{rewrite}, std::move(b));
                    }) |
                    std::ranges::to<ir::DescriptionBody>();
    descr.elements =
        std::move(descr.elements) | std::views::as_rvalue | std::views::transform([&](ir::DescriptionElement e) {
            e.body     = std::move(e.body) | std::views::as_rvalue | std::views::transform([&](ir::BodyBlock b) {
                         return std::visit(foundation::overloaded{rewrite}, std::move(b));
                         }) |
                         std::ranges::to<ir::DescriptionBody>();
            e.coverage = std::move(e.coverage) | std::views::as_rvalue |
                         std::views::transform([&](ir::Paragraph p) { return rewrite.paragraph(std::move(p)); }) |
                         std::ranges::to<std::vector>();
            return e;
        }) |
        std::ranges::to<std::vector>();
}

} // namespace beman::specgen::frontend
