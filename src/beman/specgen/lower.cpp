// src/beman/specgen/lower.cpp                                      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/lower.hpp>

#include <beman/specgen/docblock.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/ir.hpp>

#include <algorithm>
#include <cstddef>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::lowering {

namespace {

using beman::specgen::foundation::overloaded;

std::string replace_all(std::string_view text, std::string_view from, std::string_view to) {
    return text | std::views::split(from) | std::views::join_with(to) | std::ranges::to<std::string>();
}

// The words of a term between its code: text, and the named requirements
// written among it, `\oldconcept{X}`.
void append_words(std::vector<ir::TermPiece>& out, std::string_view words) {
    constexpr std::string_view macro = "\\oldconcept{";
    const std::size_t          at    = words.find(macro);
    const std::size_t          close = at == std::string_view::npos ? at : words.find('}', at);
    if (close == std::string_view::npos) {
        if (!words.empty())
            out.emplace_back(ir::TextInline{std::string(words)});
        return;
    }
    if (at != 0)
        out.emplace_back(ir::TextInline{std::string(words.substr(0, at))});
    out.emplace_back(ir::OldConceptRef{std::string(words.substr(at + macro.size(), close - at - macro.size()))});
    append_words(out, words.substr(close + 1));
}

// A term's words, backticks marking the code in them, as text and code pieces.
// The code's names are raw until the front end resolves them, as a code
// inline's are.
std::vector<ir::TermPiece> term_pieces(std::string_view body) {
    std::vector<ir::TermPiece> out;
    bool                       code = false;
    // A backtick that is text, one of a quotation mark's two or an escaped
    // one, is put aside while the others split the words.
    constexpr char    quote   = '\x01';
    constexpr char    escaped = '\x02';
    const std::string marked =
        replace_all(replace_all(body, "``", std::string(1, quote)), "\\`", std::string(1, escaped));
    // substrate generic algorithm: cursor scan: a split on backticks that alternates the
    // kind of each piece.
    for (const auto part : marked | std::views::split('`')) {
        const std::string piece =
            replace_all(replace_all(std::string_view(part.begin(), part.end()), std::string_view(&quote, 1), "``"),
                        std::string_view(&escaped, 1),
                        "`");
        if (code)
            out.emplace_back(ir::CodeInline{ir::CodeText{piece, {}}});
        else
            append_words(out, piece);
        code = !code;
    }
    return out;
}

ir::Paragraph lower_paragraph(const grammar::ProseParagraph& para) {
    return para | std::views::transform([](const grammar::ProseInline& piece) -> ir::Inline {
               return std::visit(
                   overloaded{
                       [](const grammar::InlineText& text) -> ir::Inline { return ir::TextInline{text.text}; },
                       [](const grammar::InlineCode& code) -> ir::Inline {
                           // An escape the draft's listings use, `@\exposid{x}@`, is the span it
                           // stands for, as it is in a `\codeblock`: what a description of the
                           // draft's says of a name the header does not declare, or of a
                           // placeholder. Otherwise an empty span table: names are raw until the
                           // front end resolves them.
                           if (!code.code.contains('@'))
                               return ir::CodeInline{ir::CodeText{code.code, {}}};
                           ir::CodeText read = draft_import::parse_listing(code.code);
                           read.origin       = {};
                           return ir::CodeInline{std::move(read)};
                       },
                       [](const grammar::InlineRef& ref) -> ir::Inline {
                           return ir::RefInline{
                               .stable_name = ref.stable_name, .bare = ref.bare, .equation = ref.equation};
                       },
                       [](const grammar::InlinePlaceholder& p) -> ir::Inline {
                           return ir::PlaceholderInline{.text = p.text, .cv_qualifier = p.cv_qualifier};
                       },
                       [](const grammar::InlineOldConcept& c) -> ir::Inline {
                           return ir::OldConceptRef{c.name, {}, c.form};
                       },
                       [](const grammar::InlineConcept& c) -> ir::Inline {
                           return ir::ConceptRef{
                               .name = c.name, .exposition = c.exposition, .hints = {}, .index = c.index};
                       },
                       [](const grammar::InlineTableRef& t) -> ir::Inline { return ir::TableRef{t.stable_name}; },
                       [](const grammar::InlineTerm& t) -> ir::Inline {
                           if (t.role == ir::TermRole::AdjectiveDefinition) {
                               ir::TermInline term =
                                   ir::adjective_definition(ir::TextInline{t.body}, term_pieces(t.second));
                               term.index = t.third;
                               return term;
                           }
                           return ir::TermInline{
                               .content = term_pieces(t.body), .role = t.role, .index = t.second, .adjective = 0};
                       },
                       [](const grammar::InlinePhrase& p) -> ir::Inline {
                           return ir::PhraseInline{
                               .phrase = p.phrase, .index = p.index, .bare = false, .name = p.name};
                       },
                       [](const grammar::InlineElementName& e) -> ir::Inline {
                           return ir::ElementNameInline{e.element};
                       },
                       [](const grammar::InlineIndex& index) -> ir::Inline { return ir::IndexInline{index.latex}; },
                       [](const grammar::InlineMath& m) -> ir::Inline { return m.read; },
                       [](const grammar::InlineTcode& t) -> ir::Inline { return ir::CodeInline{t.code}; },
                       [](const grammar::InlineHeader& h) -> ir::Inline { return h.header; },
                       // The footnote's inlines are lowered as a paragraph's
                       // are; the grammar holds none that a footnote cannot.
                       [](const grammar::InlineFootnote& f) -> ir::Inline {
                           const auto words =
                               f.content | std::views::transform([](const grammar::FootnoteProse& prose) {
                                   return std::visit([](const auto& v) -> grammar::ProseInline { return v; }, prose);
                               }) |
                               std::ranges::to<grammar::ProseParagraph>();
                           return ir::FootnoteInline{lower_paragraph(words) |
                                                     std::views::transform([](const ir::Inline& inline_) {
                                                         return ir::footnote_piece(inline_).value();
                                                     }) |
                                                     std::ranges::to<std::vector>()};
                       },
                       [](const grammar::InlineRange& r) -> ir::Inline {
                           return ir::RangeInline{r.kind, r.first, r.last};
                       },
                       // Code that is one span, as the draft importer reads the
                       // same macro, so the backends write it as they write that.
                       [](const grammar::InlineMacroName& m) -> ir::Inline {
                           const std::string text = "__" + m.name + "__";
                           return ir::CodeInline{
                               ir::CodeText{text, {ir::Span{0, text.size(), ir::SpanKind::Mname, m.name}}}};
                       },
                       [](const grammar::InlineVerbatim& v) -> ir::Inline {
                           return ir::CodeInline{ir::CodeText{
                               v.text,
                               {ir::Span{0, v.text.size(), ir::SpanKind::Verbatim, std::string(1, v.delimiter)}}}};
                       },
                       [](const grammar::InlineKeyword& k) -> ir::Inline {
                           return ir::CodeInline{
                               ir::CodeText{k.name, {ir::Span{0, k.name.size(), ir::SpanKind::Keyword, k.name}}}};
                       },
                   },
                   piece);
           }) |
           std::ranges::to<ir::Paragraph>();
}

// A body, of an element, a list item or a table cell.
ir::DescriptionBody lower_body(const grammar::DescriptionBody& body);

// A list item, or a table cell, which is the same.
ir::ListItem lower_item(const grammar::ListItem& item) {
    return ir::ListItem{lower_paragraph(item.text), lower_body(item.blocks)};
}

template <class Block>
struct LeafBodyLowerer {
    Block operator()(const grammar::BodyParagraph&) const;
    Block operator()(const grammar::Itemize&) const;
    Block operator()(const grammar::Table2D&) const;
    Block operator()(const grammar::Table1D&) const;
    Block operator()(const grammar::AuthoredCode&) const;
    Block operator()(const grammar::Formula& formula) const {
        return ir::Formula{formula.label, formula.tex, ir::Change::Same, formula.opens_paragraph};
    }
    Block operator()(const grammar::EnvironmentBlock& block) const {
        return ir::EnvironmentBlock{block.environment, block.text, ir::Change::Same, block.opens_paragraph};
    }
    Block operator()(const grammar::Table&) const;
};

template <class Block>
Block LeafBodyLowerer<Block>::operator()(const grammar::BodyParagraph& p) const {
    return ir::BodyParagraph{lower_paragraph(p.text), p.continuation};
}
template <class Block>
Block LeafBodyLowerer<Block>::operator()(const grammar::Itemize& list) const {
    return ir::Itemize{list.items | std::views::transform(lower_item) | std::ranges::to<std::vector>(),
                       ir::Change::Same,
                       list.opens_paragraph};
}
template <class Block>
Block LeafBodyLowerer<Block>::operator()(const grammar::Table2D& table) const {
    return ir::Table2D{.stable_name     = table.stable_name,
                       .caption         = lower_paragraph(table.caption),
                       .column1         = lower_paragraph(table.column1),
                       .column2         = lower_paragraph(table.column2),
                       .rows            = table.rows | std::views::transform([](const grammar::Table2DRow& row) {
                                   return ir::Table2DRow{lower_paragraph(row.header),
                                                         lower_paragraph(row.cell1),
                                                         lower_paragraph(row.cell2)};
                                          }) |
                                          std::ranges::to<std::vector>(),
                       .opens_paragraph = table.opens_paragraph};
}
template <class Block>
Block LeafBodyLowerer<Block>::operator()(const grammar::Table1D& table) const {
    return ir::Table1D{.stable_name     = table.stable_name,
                       .caption         = lower_paragraph(table.caption),
                       .column1         = lower_paragraph(table.column1),
                       .column2         = lower_paragraph(table.column2),
                       .rows            = table.rows | std::views::transform([](const grammar::Table1DRow& row) {
                                   return ir::Table1DRow{lower_paragraph(row.cell1), lower_paragraph(row.cell2)};
                                          }) |
                                          std::ranges::to<std::vector>(),
                       .opens_paragraph = table.opens_paragraph};
}

template <class Block>
Block LeafBodyLowerer<Block>::operator()(const grammar::Table& table) const {
    const auto lower_rows = [](const std::vector<grammar::TableRow>& rows) {
        return rows | std::views::transform([](const grammar::TableRow& row) {
                   return ir::TableRow{row.cells | std::views::transform(lower_item) | std::ranges::to<std::vector>(),
                                       row.rule};
               }) |
               std::ranges::to<std::vector>();
    };
    return ir::Table{.environment     = table.environment,
                     .option          = table.option,
                     .stable_name     = table.stable_name,
                     .caption         = lower_paragraph(table.caption),
                     .layout          = table.layout,
                     .top             = table.top,
                     .continued       = table.continued,
                     .header          = lower_rows(table.header),
                     .rows            = lower_rows(table.rows),
                     .change          = ir::Change::Same,
                     .opens_paragraph = table.opens_paragraph};
}

template <class Block>
Block LeafBodyLowerer<Block>::operator()(const grammar::AuthoredCode& code) const {
    return ir::AuthoredCode{code.code, ir::Change::Same, code.opens_paragraph};
}

ir::InformativeBody lower_informative_body(const grammar::InformativeBody&);
ir::InformativeBody lower_informative_body(const grammar::InformativeBody& body) {
    return body | std::views::transform([](const grammar::InformativeBlock& block) {
               return std::visit(overloaded{LeafBodyLowerer<ir::InformativeBlock>{}}, block);
           }) |
           std::ranges::to<ir::InformativeBody>();
}

struct BodyLowerer : LeafBodyLowerer<ir::BodyBlock> {
    using LeafBodyLowerer<ir::BodyBlock>::operator();
    ir::BodyBlock operator()(const grammar::Note&) const;
    ir::BodyBlock operator()(const grammar::Example&) const;
};

ir::BodyBlock BodyLowerer::operator()(const grammar::Note& note) const {
    return ir::Note{lower_informative_body(note.body), ir::Change::Same, note.opens_paragraph, note.tail};
}
ir::BodyBlock BodyLowerer::operator()(const grammar::Example& example) const {
    return ir::Example{lower_informative_body(example.body), ir::Change::Same, example.opens_paragraph, example.tail};
}

ir::DescriptionBody lower_body(const grammar::DescriptionBody& body) {
    return body | std::views::transform([](const grammar::BodyBlock& block) {
               return std::visit(overloaded{BodyLowerer{}}, block);
           }) |
           std::ranges::to<ir::DescriptionBody>();
}

ir::DescriptionElement lower_element(const grammar::Element& element) {
    return ir::DescriptionElement{.kind      = element.kind,
                                  .body      = lower_body(element.body),
                                  .derived   = false,
                                  .conjuncts = {},
                                  .coverage  = element.coverage | std::views::transform(lower_paragraph) |
                                               std::ranges::to<std::vector>()};
}

// An extraction marker contributes an element whose prose is empty and whose
// code is a placeholder; the front end fills the code from the definition body.
void append_extraction(ir::ItemDescr& descr, ir::ElementKind kind) {
    ir::DescriptionElement element;
    element.kind = kind;
    element.body.push_back(ir::EquivalentTo{});
    descr.elements.push_back(std::move(element));
}

} // namespace

std::string exposid_name(std::string_view identifier) {
    std::string name(identifier.substr(0, identifier.find_last_not_of('_') + 1));
    std::ranges::replace(name, '_', '-');
    return name;
}

Lowered lower(const grammar::Docblock& block) {
    Lowered out;

    out.descr.leading = lower_body(block.leading);

    out.descr.elements = block.elements | std::views::transform(lower_element) | std::ranges::to<std::vector>();

    // The grammar rejects \effects with \effects-equiv, so this cannot collide
    // with an authored element of the same kind. \returns-expr leaves no
    // placeholder: its element is a bare expression, not an Equivalent to:
    // block, and only the front end can tell whether the body is one
    // `return E;` (issue #143).
    if (block.markers.effects_equiv)
        append_extraction(out.descr, ir::ElementKind::Effects);

    // ItemDirectives is grammar::Markers (decision marker-registry): a plain
    // copy, not a field-by-field transcription that could drift from it.
    out.directives       = block.markers;
    out.inherited_covers = block.kind_covers | std::views::transform([](const grammar::KindCover& cover) {
                               return ir::InheritedCover{cover.kind, lower_paragraph(cover.claim)};
                           }) |
                           std::ranges::to<std::vector>();

    // Authored order is irrelevant; [structure.specifications] order is not.
    ir::canonicalize(out.descr);
    return out;
}

} // namespace beman::specgen::lowering
