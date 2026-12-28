// src/beman/specgen/docblock_writer.cpp                           -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/docblock_writer.hpp>

#include <beman/specgen/backend/code_spans.hpp>
#include <beman/specgen/backend/draft_spans.hpp>
#include <beman/specgen/diff.hpp>
#include <beman/specgen/docblock.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/lower.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <functional>
#include <iterator>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::docblock_writer {

namespace {

using namespace std::string_view_literals;

// The widest line the writer makes, before decoration. A paragraph is broken
// at its spaces to fit; the reader joins the lines with one space each, so
// where the break falls changes nothing.
constexpr std::size_t kWidth = 96;

// The indentation of one level of list: an `\item` inside an item, and a
// `\codeblock` under one, are read as its by being indented past it.
constexpr std::size_t kStep = 2;

constexpr std::string_view kExpositionName = "exposition-only name in inline code";

// Where the markup goes, and what could not be said in it.
struct Sink {
    std::vector<std::string> lines;
    std::vector<Finding>     findings;
    // A tag waiting for the text of its first line: `\effects`, `\note`. A
    // paragraph that comes next starts on the tag's line; anything else leaves
    // the tag a line of its own.
    std::string head;

    void finding(std::string_view construct, std::string_view detail = {}) {
        findings.push_back(Finding{std::string(construct), std::string(detail)});
    }
    void line(std::string text) { lines.push_back(std::move(text)); }
    void blank(std::size_t count) { lines.insert(lines.end(), count, std::string{}); }
    void flush_head(std::size_t indent) {
        if (!head.empty())
            line(std::string(indent, ' ') + std::exchange(head, {}));
    }
};

// --- prose -------------------------------------------------------------------

// Text as a docblock's prose reads it back. A prose macro's name opens the
// macro, and the grammar has no way to write a backslash as text.
std::string write_text(Sink& sink, std::string_view text) {
    if (text.contains('\\'))
        sink.finding("backslash in prose", text);
    // A dollar sign opens mathematics, and is text as `\$`. One backtick opens
    // code, and is text as `\``; two are the draft's quotation mark and text as
    // they are.
    const auto write_run = [](auto&& run) {
        const std::string_view same(run.begin(), run.end());
        if (same.starts_with('`'))
            return std::string(same.substr(0, same.size() / 2 * 2)) + (same.size() % 2 == 0 ? "" : "\\`");
        if (same.starts_with('$'))
            return same | std::views::transform([](char) { return std::string_view("\\$"); }) | std::views::join |
                   std::ranges::to<std::string>();
        return std::string(same);
    };
    return text | std::views::chunk_by(std::ranges::equal_to{}) | std::views::transform(write_run) | std::views::join |
           std::ranges::to<std::string>();
}

std::string listing_text(const ir::CodeText& code);

// Code between backticks. A span of it is written in the draft's own `@...@`
// escape, as in a `\codeblock`, when the reader takes that back as the same
// spans; what it does not is said in a finding.
std::string write_code(Sink& sink, const ir::CodeInline& code) {
    // A keyword named as one, a predefined macro and characters taken as
    // they are are prose macros of their own.
    if (const auto spans = ir::without_typesetting(code.code).spans; spans.size() == 1 && spans.front().begin == 0 &&
                                                                     spans.front().end == code.code.text.size() &&
                                                                     !code.mathematics) {
        constexpr ir::SpanKind own[]{ir::SpanKind::Keyword, ir::SpanKind::Mname, ir::SpanKind::Verbatim};
        if (std::ranges::contains(own, spans.front().kind))
            return backend::draft_span_prose(spans.front(), code.code.text);
    }
    // Code and its subscripts in mathematics, as the draft writes them, which
    // is how a docblock's `$...$` reads them.
    if (code.mathematics && !code.code.spans.empty())
        return backend::draft_code_inline(code);
    // Mathematics with no span to say what in it is mathematics is a shape
    // the importer does not make, and a docblock has no way to write.
    if (code.mathematics)
        sink.finding("mathematics", code.code.text);
    const ir::CodeText plain = ir::without_typesetting(code.code);
    if (!plain.spans.empty() && !code.mathematics) {
        const std::string escaped = listing_text(code.code);
        ir::CodeText      read    = draft_import::parse_listing(escaped);
        if (read.text == plain.text && read.spans == plain.spans && !escaped.contains('`') && !escaped.contains('\n'))
            return std::format("`{}`", escaped);
    }
    // What backticks cannot hold -- a span beside an `@` of the code's own,
    // which would open an escape, or a backtick -- is the draft's own
    // `\tcode`, where the reader takes that back as the same code.
    if ((!plain.spans.empty() || plain.text.contains('`')) && !code.mathematics) {
        const std::string argument = backend::draft_code_argument(plain);
        const auto        read     = draft_import::parse_code_argument(argument);
        if (read && read->text == plain.text && read->spans == plain.spans && !argument.contains('\n'))
            return std::format("\\tcode{{{}}}", argument);
    }
    if (code.code.text.contains('`'))
        sink.finding("backtick in inline code", code.code.text);
    // Two backticks together are a quotation mark.
    if (code.code.text.empty())
        sink.finding("empty inline code");
    // substrate generic algorithm: effect walk: one finding per span the markup cannot carry.
    for (const ir::Span& span : plain.spans)
        if (span.kind == ir::SpanKind::ExposId)
            sink.finding(kExpositionName, span.payload);
        else
            sink.finding("span in inline code",
                         std::format("{} in `{}`", ir::span_kind_name(span.kind), code.code.text));
    return std::format("`{}`", code.code.text);
}

// One inline as markup. A named visitor: every inline kind there is passes
// through here, whichever variant holds it (decision visitation-rules).
struct InlineWriter {
    Sink& sink;

    std::string operator()(const ir::TextInline& v) const { return write_text(sink, v.text); }
    std::string operator()(const ir::CodeInline& v) const { return write_code(sink, v); }
    std::string operator()(const ir::RefInline& v) const {
        return std::format("\\{}{{{}}}", v.equation ? "eqref" : v.bare ? "ref" : "iref", v.stable_name);
    }
    std::string operator()(const ir::ConceptRef& v) const {
        if (v.exposition && !v.index.empty())
            return std::format("\\exposconceptx{{{}}}{{{}}}", v.name, v.index);
        return std::format("\\{}{{{}}}", v.exposition ? "exposconcept" : "libconcept", v.name);
    }
    std::string operator()(const ir::PlaceholderInline& v) const {
        if (v.cv_qualifier)
            return std::format("\\cvqual{{{}}}", v.text);
        return v.text == "cv" ? std::string("\\cv{}") : std::format("\\placeholder{{{}}}", v.text);
    }
    std::string operator()(const ir::OldConceptRef& v) const {
        return std::format("\\{}{{{}}}", ir::old_concept_macro(v.form), v.name);
    }
    std::string operator()(const ir::TableRef& v) const { return std::format("\\tref{{{}}}", v.stable_name); }
    std::string operator()(const ir::RawInline& v) const {
        sink.finding("raw LaTeX", v.latex);
        return v.latex;
    }
    std::string operator()(const ir::TermInline& v) const {
        return backend::draft_term_with(v, [this](const ir::TermPiece& piece) { return std::visit(*this, piece); });
    }
    // The draft's macro, with the empty group the reader knows it by where
    // it takes no argument.
    std::string operator()(const ir::PhraseInline& v) const {
        ir::PhraseInline braced = v;
        braced.bare             = false;
        return backend::draft_phrase(braced);
    }
    std::string operator()(const ir::MathInline& v) const { return backend::draft_math(v); }
    // The draft's macro, as it was written, which the reader takes back.
    std::string operator()(const ir::IndexInline& v) const { return v.latex; }
    // The draft's macro, which is an element's name anywhere but at the start
    // of a line (`write_prose`).
    std::string operator()(const ir::ElementNameInline& v) const {
        return std::format("\\{}", ir::element_name(v.element));
    }
    // The draft's macro, which a docblock reads; which index entry it makes
    // is not wording.
    std::string operator()(const ir::HeaderInline& v) const {
        return ir::header_macro_text(std::get<ir::HeaderInline>(ir::without_typesetting(ir::PlainInline{v})));
    }
    // The bounds as the draft writes a \tcode's argument, which is how a
    // docblock's range macro reads them.
    std::string operator()(const ir::RangeInline& v) const {
        const ir::RangeInline plain = std::get<ir::RangeInline>(ir::without_typesetting(ir::PlainInline{v}));
        return backend::draft_range(plain);
    }
    // The draft's inline form, which is read back as far as its braces
    // balance.
    std::string operator()(const ir::FootnoteInline& v) const {
        const std::string words =
            v.content |
            std::views::transform([this](const ir::FootnotePiece& piece) { return std::visit(*this, piece); }) |
            std::views::join | std::ranges::to<std::string>();
        if (grammar::footnote_close(words + "}") != words.size())
            sink.finding("unbalanced brace in a footnote", words);
        return std::format("\\footnote{{{}}}", words);
    }
    std::string operator()(const ir::ChangedInline& v) const {
        sink.finding("change mark");
        return v.inlines |
               std::views::transform([this](const ir::PlainInline& piece) { return std::visit(*this, piece); }) |
               std::views::join | std::ranges::to<std::string>();
    }
};

std::string write_paragraph(Sink& sink, const ir::Paragraph& paragraph) {
    return paragraph |
           std::views::transform([&](const ir::Inline& piece) { return std::visit(InlineWriter{sink}, piece); }) |
           std::views::join | std::ranges::to<std::string>();
}

// Whether text that begins with a backslash is a macro and its argument:
// `\libconcept{`, and not `\item` or a lone `\\`.
bool opens_macro(std::string_view text) {
    const auto name = text.substr(1);
    const auto end =
        std::ranges::find_if_not(name, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); });
    return end != name.begin() && end != name.end() && *end == '{';
}

// `text` over as many lines as it takes to keep each within the width, the
// first after `first` and the others after `rest`. A break replaces one space
// that stands between two words, the only place where the reader's joining
// space puts back exactly what was there. It comes before a backslash only if
// that opens a macro with an argument, which is how the reader tells a prose
// macro at the start of a line from a tag.
std::vector<std::string> wrap(std::string_view text, std::string first, std::string_view rest) {
    std::vector<std::string> out;
    std::string              current = std::move(first);
    std::size_t              pos     = 0;
    // substrate generic algorithm: cursor scan over the text, a line at a time; the position is the loop's state.
    while (text.size() - pos + current.size() > kWidth) {
        const auto breakable = [&](std::size_t i) {
            return text[i] == ' ' && i > pos && text[i - 1] != ' ' && i + 1 < text.size() && text[i + 1] != ' ' &&
                   (text[i + 1] != '\\' || opens_macro(text.substr(i + 1)));
        };
        const std::size_t limit  = pos + (kWidth > current.size() ? kWidth - current.size() : 0);
        const auto        within = std::views::iota(pos, std::min(limit + 1, text.size())) | std::views::reverse;
        const auto        beyond = std::views::iota(std::min(limit + 1, text.size()), text.size());
        auto              at     = std::ranges::find_if(within, breakable);
        std::size_t       cut    = text.size();
        if (at != within.end())
            cut = *at;
        else if (const auto later = std::ranges::find_if(beyond, breakable); later != beyond.end())
            cut = *later;
        if (cut == text.size())
            break;
        out.push_back(current + std::string(text.substr(pos, cut - pos)));
        current = std::string(rest);
        pos     = cut + 1;
    }
    out.push_back(current + std::string(text.substr(pos)));
    return out;
}

// A paragraph's lines, at `indent`, after the waiting tag if there is one.
void write_prose(Sink& sink, std::string_view text, std::size_t indent) {
    const std::string pad(indent, ' ');
    std::string       first = pad + std::exchange(sink.head, {});
    // With no tag before it on the line, the macro would be read as the tag
    // that starts an element. `wrap` breaks no line before one.
    if (first.size() == indent && grammar::element_macro_at(text))
        sink.finding("element name at the start of a line", text);
    if (first.size() > indent && !text.empty())
        first += ' ';
    std::ranges::copy(wrap(text, std::move(first), pad), std::back_inserter(sink.lines));
}

// --- code --------------------------------------------------------------------

// A listing as its author would type it: each span in the draft's own
// `@...@` escape, which is how the reader takes it back
// (`draft_import::parse_listing`).
std::string listing_text(const ir::CodeText& code) {
    return backend::render_code_spans(ir::without_typesetting(code),
                                      backend::draft_span_codeblock,
                                      backend::draft_span_escaped,
                                      backend::draft_change_codeblock,
                                      backend::draft_listing_text);
}

void write_code_block(Sink& sink, const ir::CodeText& code, std::size_t indent) {
    const std::string pad(indent, ' ');
    sink.flush_head(indent);
    sink.line(pad + "\\codeblock");
    std::ranges::copy(listing_text(code) | std::views::split('\n') | std::views::transform([&](auto&& part) {
                          const std::string_view text(part.begin(), part.end());
                          return text.empty() ? std::string{} : pad + std::string(text);
                      }),
                      std::back_inserter(sink.lines));
    sink.line(pad + "\\endcodeblock");
}

// A block whose lines are written as they are, each under the tag's
// indentation, between its two tags. The reader ends it at the closing tag, so
// one holding a line that reads as that tag cannot be written: it is left out,
// whole, and said.
void write_verbatim_block(
    Sink& sink, std::string_view open, std::string_view close, std::string_view text, std::size_t indent) {
    const std::string pad(indent, ' ');
    sink.flush_head(indent);
    auto lines = text | std::views::split('\n') |
                 std::views::transform([](auto&& part) { return std::string_view(part.begin(), part.end()); });
    if (std::ranges::any_of(lines, [&](std::string_view line) {
            const std::size_t first = line.find_first_not_of(" \t");
            return first != std::string_view::npos &&
                   line.substr(first, line.find_last_not_of(" \t") + 1 - first) == close;
        })) {
        sink.finding("block holds its own end tag", close);
        return;
    }
    sink.line(pad + std::string(open));
    std::ranges::copy(lines | std::views::transform([&](std::string_view line) {
                          return line.empty() ? std::string{} : pad + std::string(line);
                      }),
                      std::back_inserter(sink.lines));
    sink.line(pad + std::string(close));
}

// A formula: its label on the opening tag, and the mathematics as it is.
void write_formula(Sink& sink, const ir::Formula& formula, std::size_t indent) {
    write_verbatim_block(sink, std::format("\\formula{{{}}}", formula.label), "\\endformula", formula.tex, indent);
}

// A grammar, between `\bnf{ncbnf}` and `\endbnf`, or a program's output,
// between `\outputblock` and `\endoutputblock`.
void write_environment(Sink& sink, const ir::EnvironmentBlock& block, std::size_t indent) {
    if (ir::is_grammar_environment(block.environment))
        write_verbatim_block(sink, std::format("\\bnf{{{}}}", block.environment), "\\endbnf", block.text, indent);
    else if (block.environment == "outputblock")
        write_verbatim_block(sink, "\\outputblock", "\\endoutputblock", block.text, indent);
    else
        sink.finding("environment a docblock cannot say", block.environment);
}

// --- lists and tables --------------------------------------------------------

// What an `\item` holds after its prose, each written under it.
void write_item_blocks(Sink& sink, const ir::DescriptionBody& blocks, std::size_t indent);

void write_list(Sink& sink, const ir::Itemize& list, std::size_t indent) {
    sink.flush_head(indent);
    // substrate generic algorithm: tree walk: an item's blocks hold lists of their own.
    for (const ir::ListItem& item : list.items) {
        const std::string text = write_paragraph(sink, item.text);
        if (text.empty() && item.blocks.empty())
            sink.finding("list item without text");
        sink.head = "\\item";
        write_prose(sink, text, indent);
        write_item_blocks(sink, item.blocks, indent + kStep);
    }
}

// A line that is only a tag, at `indent`.
void write_tag(Sink& sink, std::string_view tag, std::size_t indent) {
    sink.line(std::string(indent, ' ') + std::string(tag));
}

void write_cell(Sink& sink, std::string_view tag, const ir::Paragraph& cell, std::size_t indent) {
    sink.head = std::string(tag);
    write_prose(sink, write_paragraph(sink, cell), indent);
}

// A cell of a `\table`, with its blocks written under it as an item's are.
void write_general_cell(Sink& sink, const ir::TableCell& cell, std::size_t indent) {
    write_cell(sink, "\\cell", cell.text, indent);
    // The reader reads no table inside a cell's.
    if (std::ranges::any_of(cell.blocks, [](const ir::BodyBlock& block) {
            return std::holds_alternative<ir::Table>(block) || std::holds_alternative<ir::Table1D>(block) ||
                   std::holds_alternative<ir::Table2D>(block);
        }))
        sink.finding("table in a table cell");
    write_item_blocks(sink, cell.blocks, indent + kStep);
}

void write_table(Sink& sink, const ir::Table2D& table, std::size_t indent) {
    if (table.floattable_columns)
        sink.finding("table column layout", *table.floattable_columns);
    sink.flush_head(indent);
    write_tag(
        sink, std::format("\\lib2dtab2[{}]{{{}}}", table.stable_name, write_paragraph(sink, table.caption)), indent);
    write_cell(sink, "\\column", table.column1, indent);
    write_cell(sink, "\\column", table.column2, indent);
    // substrate generic algorithm: effect walk: three lines of markup for each row.
    for (const ir::Table2DRow& row : table.rows) {
        write_cell(sink, "\\row", row.header, indent);
        write_cell(sink, "\\cell", row.cell1, indent);
        write_cell(sink, "\\cell", row.cell2, indent);
    }
    write_tag(sink, "\\endlib2dtab2", indent);
}

void write_table(Sink& sink, const ir::Table1D& table, std::size_t indent) {
    sink.flush_head(indent);
    write_tag(
        sink, std::format("\\libtab2[{}]{{{}}}", table.stable_name, write_paragraph(sink, table.caption)), indent);
    write_cell(sink, "\\column", table.column1, indent);
    write_cell(sink, "\\column", table.column2, indent);
    // substrate generic algorithm: effect walk: two lines of markup for each row.
    for (const ir::Table1DRow& row : table.rows) {
        write_cell(sink, "\\row", row.cell1, indent);
        write_cell(sink, "\\cell", row.cell2, indent);
    }
    write_tag(sink, "\\endlibtab2", indent);
}

void write_rule(Sink& sink, ir::TableRule rule, std::size_t indent) {
    if (rule != ir::TableRule::None)
        write_tag(sink, std::format("\\{}", ir::table_rule_name(rule)), indent);
}

// A rule the reader puts there itself is left to it: the `\topline` over a
// table's own headings, the `\capsep` under them, and the `\topline` over the
// ones a page break repeats.
void write_table(Sink& sink, const ir::Table& table, std::size_t indent) {
    const ir::TableEnvironment* environment = ir::table_environment(table.environment);
    const bool                  own = environment == nullptr || environment->headings == ir::TableHeadings::Own;
    sink.flush_head(indent);
    write_tag(sink,
              std::format("\\table{{{}}}{}{{{}}}{{{}}}{}",
                          table.environment,
                          table.option ? std::format("[{}]", *table.option) : std::string{},
                          write_paragraph(sink, table.caption),
                          table.stable_name,
                          table.layout ? std::format("{{{}}}", *table.layout) : std::string{}),
              indent);
    if (table.top != ir::TableRule::TopLine)
        write_rule(sink, table.top, indent);
    const bool other_repeat = table.continued != ir::TableRule::None && table.continued != ir::TableRule::TopLine;
    // substrate generic algorithm: effect walk: the headings of each row, and the rule under it.
    for (const auto& [index, row] : table.header | std::views::enumerate) {
        // substrate generic algorithm: effect walk: a line of markup or more for each heading.
        for (const ir::TableCell& cell : row.cells) {
            if (!cell.blocks.empty())
                sink.finding("block in a table heading");
            write_cell(sink, "\\column", cell.text, indent);
        }
        const bool last = index + 1 == std::ranges::ssize(table.header);
        if (!(own && last && row.rule == ir::TableRule::CapSep && !other_repeat))
            write_rule(sink, row.rule, indent);
    }
    if (other_repeat)
        write_rule(sink, table.continued, indent);
    // substrate generic algorithm: effect walk: the cells of each row, and the rule under it.
    for (const ir::TableRow& row : table.rows) {
        write_tag(sink, "\\row", indent);
        // substrate generic algorithm: effect walk: a line of markup or more for each cell.
        for (const ir::TableCell& cell : row.cells)
            write_general_cell(sink, cell, indent);
        write_rule(sink, row.rule, indent);
    }
    write_tag(sink, "\\endtable", indent);
}

// --- bodies ------------------------------------------------------------------

template <class Block>
void write_body(Sink& sink, const std::vector<Block>& body, bool numbered, std::size_t indent);

// One block of a body. The informative kinds are the leaves; a note and an
// example hold a body of them.
struct BlockWriter {
    Sink&       sink;
    std::size_t indent = 0;

    void operator()(const ir::BodyParagraph& v) const { write_prose(sink, write_paragraph(sink, v.text), indent); }
    void operator()(const ir::Itemize& v) const { write_list(sink, v, indent); }
    void operator()(const ir::Table2D& v) const { write_table(sink, v, indent); }
    void operator()(const ir::Table1D& v) const { write_table(sink, v, indent); }
    void operator()(const ir::Table& v) const { write_table(sink, v, indent); }
    void operator()(const ir::AuthoredCode& v) const { write_code_block(sink, v.code, indent); }
    void operator()(const ir::Formula& v) const { write_formula(sink, v, indent); }
    void operator()(const ir::EnvironmentBlock& v) const { write_environment(sink, v, indent); }
    // `Equivalent to:` and its code, which is the pair of blocks the reader
    // of wording takes for this one.
    void operator()(const ir::EquivalentTo& v) const {
        write_prose(sink, "Equivalent to:", indent);
        write_code_block(sink, v.code, indent);
    }
    void operator()(const ir::Note& v) const { informative(v.tail ? "tailnote" : "note", v.body); }
    void operator()(const ir::Example& v) const { informative(v.tail ? "tailexample" : "example", v.body); }

    void informative(std::string_view name, const ir::InformativeBody& body) const {
        sink.flush_head(indent);
        sink.head = std::format("\\{}", name);
        write_body(sink, body, false, indent);
        sink.flush_head(indent);
        write_tag(sink, std::format("\\end{}", name), indent);
    }
};

template <class Block>
bool is_paragraph(const Block& block) {
    return std::holds_alternative<ir::BodyParagraph>(block);
}
template <class Block>
bool is_list(const Block& block) {
    return std::holds_alternative<ir::Itemize>(block);
}
bool is_equivalent_to(const ir::BodyBlock& block) { return std::holds_alternative<ir::EquivalentTo>(block); }
bool is_equivalent_to(const ir::InformativeBlock&) { return false; }

// Whether a block opens a numbered paragraph of its own.
struct StartsParagraph {
    bool operator()(const ir::BodyParagraph& v) const { return !v.continuation; }
    bool operator()(const ir::EquivalentTo&) const { return true; }
    bool operator()(const ir::Itemize& v) const { return v.opens_paragraph; }
    bool operator()(const ir::Table2D& v) const { return v.opens_paragraph; }
    bool operator()(const ir::Table1D& v) const { return v.opens_paragraph; }
    bool operator()(const ir::AuthoredCode& v) const { return v.opens_paragraph; }
    bool operator()(const ir::Note& v) const { return v.opens_paragraph; }
    bool operator()(const ir::Example& v) const { return v.opens_paragraph; }
    bool operator()(const ir::Formula& v) const { return v.opens_paragraph; }
    bool operator()(const ir::Table& v) const { return v.opens_paragraph; }
    bool operator()(const ir::EnvironmentBlock& v) const { return v.opens_paragraph; }
};
template <class Block>
bool starts_paragraph(const Block& block) {
    return std::visit(StartsParagraph{}, block);
}

// Whether `block` is a further paragraph of the numbered paragraph the
// paragraph before it is in, which no number of blank lines says: a `\par`
// line does.
template <class Block>
bool continues_a_paragraph(const Block& before, const Block& block) {
    return is_paragraph(before) && is_paragraph(block) && !starts_paragraph(block);
}

// The blank lines that stand between two blocks of a body, which is where a
// docblock says whether the second opens a numbered paragraph of its own
// (design §4.1): two blank lines say it does, and after a list one blank line
// ends the last item so that prose can go on with the paragraph.
// The `\par` line before `block`. A paragraph that begins with an element's
// name takes the tag's line, at the start of a line of its own being where the
// macro would start an element.
template <class Block>
void write_par(Sink& sink, const Block& block, std::size_t indent) {
    const auto* paragraph = std::get_if<ir::BodyParagraph>(&block);
    if (paragraph != nullptr && !paragraph->text.empty() &&
        std::holds_alternative<ir::ElementNameInline>(paragraph->text.front()))
        sink.head = "\\par";
    else
        write_tag(sink, "\\par", indent);
}

template <class Block>
std::size_t blanks_between(Sink& sink, const Block& before, const Block& block, bool numbered) {
    const bool prose = is_paragraph(block) || is_equivalent_to(block);
    if (is_paragraph(before) && prose)
        return 1;
    if (starts_paragraph(block)) {
        if (!numbered && !prose)
            return 0;
        return 2;
    }
    if (is_list(before) && is_list(block))
        sink.finding("list directly after a list");
    return is_list(before) && prose ? 1 : 0;
}

template <class Block>
void write_body(Sink& sink, const std::vector<Block>& body, bool numbered, std::size_t indent) {
    // substrate generic algorithm: effect walk: each block after the blank lines its place calls for.
    for (const auto [i, block] : body | std::views::enumerate) {
        if (i > 0) {
            const Block& before = body[static_cast<std::size_t>(i) - 1];
            if (continues_a_paragraph(before, block))
                write_par(sink, block, indent);
            else
                sink.blank(blanks_between(sink, before, block, numbered));
        }
        std::visit(BlockWriter{sink, indent}, block);
    }
}

// Under an item a paragraph is said by the `\par` before it, so no blank line
// stands between its blocks. None of them is in a numbered paragraph, so none
// can be said to continue one.
void write_item_blocks(Sink& sink, const ir::DescriptionBody& blocks, std::size_t indent) {
    // substrate generic algorithm: tree walk: each block of one item, a list's items holding blocks of their own.
    for (const auto [i, block] : blocks | std::views::enumerate) {
        const auto* paragraph = std::get_if<ir::BodyParagraph>(&block);
        if (paragraph != nullptr && paragraph->continuation)
            sink.finding("paragraph continues a paragraph", "in a list item");
        if (paragraph != nullptr || is_equivalent_to(block))
            write_par(sink, block, indent);
        if (i > 0 && is_list(block) && is_list(blocks[static_cast<std::size_t>(i) - 1]))
            sink.finding("list directly after a list");
        std::visit(BlockWriter{sink, indent}, block);
    }
}

void write_element(Sink& sink, const ir::DescriptionElement& element) {
    if (element.derived)
        sink.finding("derived element", ir::element_name(element.kind));
    if (!element.coverage.empty())
        sink.finding("coverage claim", ir::element_name(element.kind));
    if (element.change != ir::Change::Same)
        sink.finding("change mark", ir::element_name(element.kind));
    // An element with no paragraph number of its own follows a `\par` line.
    if (!element.body.empty() && ir::is_continuation(element.body.front()))
        write_tag(sink, "\\par", 0);
    sink.head = std::format("\\{}", ir::element_name(element.kind));
    write_body(sink, element.body, true, 0);
    sink.flush_head(0);
}

// --- what the front end restores ---------------------------------------------

// A code inline of a docblock names an exposition-only member by either of
// its spellings, and the front end marks the name from the class the docblock
// is in (design §4.1). The mark is therefore not the docblock's to carry, and
// a description is compared without it where the question is what the markup
// alone says.
void drop_names(ir::CodeInline& code) {
    std::erase_if(code.code.spans, [](const ir::Span& span) { return span.kind == ir::SpanKind::ExposId; });
}

template <class Piece>
void drop_names_in_pieces(std::vector<Piece>& pieces) {
    // substrate generic algorithm: effect walk: each code piece of a term, a footnote or a marked run.
    for (Piece& piece : pieces)
        if (auto* code = std::get_if<ir::CodeInline>(&piece))
            drop_names(*code);
}

void drop_names(ir::Paragraph& paragraph) {
    // substrate generic algorithm: effect walk: each inline, and the pieces of the kinds that hold others.
    for (ir::Inline& piece : paragraph) {
        if (auto* code = std::get_if<ir::CodeInline>(&piece))
            drop_names(*code);
        else if (auto* term = std::get_if<ir::TermInline>(&piece))
            drop_names_in_pieces(term->content);
        else if (auto* footnote = std::get_if<ir::FootnoteInline>(&piece))
            drop_names_in_pieces(footnote->content);
        else if (auto* run = std::get_if<ir::ChangedInline>(&piece))
            drop_names_in_pieces(run->inlines);
    }
}

void drop_names(ir::DescriptionBody& body);

// The kinds of block that hold prose and are in a note as well as out of one.
template <class Block>
void drop_names_in_leaf(Block& block) {
    if (auto* paragraph = std::get_if<ir::BodyParagraph>(&block)) {
        drop_names(paragraph->text);
    } else if (auto* list = std::get_if<ir::Itemize>(&block)) {
        // substrate generic algorithm: tree walk: an item's blocks hold lists of their own.
        for (ir::ListItem& item : list->items) {
            drop_names(item.text);
            drop_names(item.blocks);
        }
    } else if (auto* table = std::get_if<ir::Table2D>(&block)) {
        drop_names(table->caption);
        drop_names(table->column1);
        drop_names(table->column2);
        // substrate generic algorithm: effect walk: the three cells of each row.
        for (ir::Table2DRow& row : table->rows) {
            drop_names(row.header);
            drop_names(row.cell1);
            drop_names(row.cell2);
        }
    } else if (auto* flat = std::get_if<ir::Table1D>(&block)) {
        drop_names(flat->caption);
        drop_names(flat->column1);
        drop_names(flat->column2);
        // substrate generic algorithm: effect walk: the two cells of each row.
        for (ir::Table1DRow& row : flat->rows) {
            drop_names(row.cell1);
            drop_names(row.cell2);
        }
    } else if (auto* general = std::get_if<ir::Table>(&block)) {
        drop_names(general->caption);
        const auto drop_in_rows = [](std::vector<ir::TableRow>& rows) {
            // substrate generic algorithm: effect walk: each cell of each row.
            for (ir::TableCell& cell : rows | std::views::transform(&ir::TableRow::cells) | std::views::join) {
                drop_names(cell.text);
                drop_names(cell.blocks);
            }
        };
        drop_in_rows(general->header);
        drop_in_rows(general->rows);
    }
}

void drop_names(ir::InformativeBody& body) {
    // substrate generic algorithm: effect walk: each block of a note or an example.
    for (ir::InformativeBlock& block : body)
        drop_names_in_leaf(block);
}

void drop_names(ir::DescriptionBody& body) {
    // substrate generic algorithm: tree walk: each block, and the body of a note or an example.
    for (ir::BodyBlock& block : body) {
        if (auto* note = std::get_if<ir::Note>(&block))
            drop_names(note->body);
        else if (auto* example = std::get_if<ir::Example>(&block))
            drop_names(example->body);
        else
            drop_names_in_leaf(block);
    }
}

ir::ItemDescr without_names(ir::ItemDescr descr) {
    drop_names(descr.leading);
    // substrate generic algorithm: effect walk: the body of each element.
    for (ir::DescriptionElement& element : descr.elements)
        drop_names(element.body);
    return descr;
}

bool same_wording(const ir::ItemDescr& written, const ir::ItemDescr& read);

// The wording of one description as the one item of a document, which is the
// shape the wording diff compares.
ir::Document as_document(const ir::ItemDescr& descr) {
    ir::Section section;
    section.stable_name = "written";
    section.title       = "Written";
    section.children.emplace_back(ir::SpecItem{.decl = {}, .descr = descr});
    ir::Document document;
    document.nodes.emplace_back(std::move(section));
    return document;
}

bool same_wording(const ir::ItemDescr& written, const ir::ItemDescr& read) {
    return !diff::has_marks(diff::compare(as_document(written), as_document(read), {.context = diff::Context::All}));
}

} // namespace

Written write_description(const ir::ItemDescr& descr) {
    Sink sink;
    write_body(sink, descr.leading, true, 0);
    // substrate generic algorithm: effect walk: each element under its tag.
    for (const ir::DescriptionElement& element : descr.elements)
        write_element(sink, element);
    return Written{sink.lines | std::views::join_with('\n') | std::ranges::to<std::string>(),
                   std::move(sink.findings)};
}

Written write_item(const ir::SpecItem& item) {
    Written written = write_description(item.descr);
    if (item.bare_itemdescr)
        written.text =
            written.text.empty() ? std::string("\\itemdescr") : std::format("\\itemdescr\n{}", written.text);
    return written;
}

std::string decorate(std::string_view markup, std::string_view indent) {
    if (markup.empty())
        return {};
    return markup | std::views::split('\n') | std::views::transform([&](auto&& part) {
               const std::string_view line(part.begin(), part.end());
               return std::format("{}//!{}{}\n", indent, line.empty() ? "" : " ", line);
           }) |
           std::views::join | std::ranges::to<std::string>();
}

std::string write_listing(const ir::CodeText& code) { return listing_text(code); }

RoundTrip round_trip(const ir::ItemDescr& descr) {
    RoundTrip out;
    out.written      = write_description(descr);
    auto parsed      = grammar::parse_docblock(decorate(out.written.text));
    out.diagnostics  = std::move(parsed.diags);
    out.read         = lowering::lower(parsed.block).descr;
    ir::ItemDescr in = descr;
    ir::canonicalize(in);
    out.same             = same_wording(in, out.read);
    out.same_given_names = out.same || same_wording(without_names(std::move(in)), out.read);
    return out;
}

} // namespace beman::specgen::docblock_writer
