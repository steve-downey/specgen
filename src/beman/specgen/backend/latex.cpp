// src/beman/specgen/backend/latex.cpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The LaTeX backend, a direct algebra over backend::backend::RenderF
// (decision backend-direct-algebra). Every case
// below returns already-rendered text; nothing writes to an ambient
// std::ostream at all, which is what lets separators become a property of
// `views::join_with` rather than a `bool& first` thread or a
// `&para == &container.front()` identity test.
//
// That holds all the way out (decision format-print-output):
// `render_to_string` is the backend's whole surface, and there is no
// `render(..., std::ostream&)` overload beside it, because the only thing
// one could do is insert the string this algebra has already produced.
//
// Section depth is an inherited attribute -- it flows down while the fold
// itself computes up -- but it is resolved entirely inside the projection
// (`Seeded`/`project` below), not carried by the algebra's result type: a
// Section's own `\rSecN` header depends on *this* node's depth, which is
// known the moment its parent hands it a child seed, so it is rendered
// during descent, into `RenderF`'s `RenderedSectionF::header` (an honestly
// named field, unlike `ir::SectionF::stable_name`, which is not this
// backend's to repurpose -- see `backend/render_fold.hpp`). The algebra that
// follows is therefore a plain `RenderF<std::string> -> std::string`, with
// no per-node closures and no type erasure.

#include <beman/specgen/backend/latex.hpp>

#include <beman/specgen/backend/code_spans.hpp>
#include <beman/specgen/backend/draft_spans.hpp>
#include <beman/specgen/backend/section_title.hpp>
#include <beman/specgen/backend/render_fold.hpp>
#include <beman/specgen/foundation/enumeration.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/ir.hpp>

#include <beman/tree_algorithms/recursion_schemes.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <tuple>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::backend::latex {

namespace {

using beman::specgen::foundation::overloaded;

// --- span substitution: the shared substrate's escape hooks ---------------

// The escape function this backend plugs into `backend::render_code_spans`
// lives in `backend/draft_spans.hpp` as `draft_span_codeblock`, and the sharing is
// not tidying: the org backend emits the *same* bytes,
// because its `#+begin_codeblock`/`#+begin_itemdecl` special blocks export to
// the draft's own listings environments. Two backends writing one convention
// have to write it once, or the second silently drifts from the first.
// The prose half of the pair, `draft_span_prose`, is reached only through
// `backend::draft_code_inline` (and through `draft_span_codeblock` itself),
// so this backend never names it.
// The shared header says the rest.
using backend::draft_span_codeblock;

// Listing code is the author's own tokens; it is never re-escaped, and only
// its exposition-only comment is written as the draft's macro
// (`draft_listing_text`). The spans are substituted, via the shared substrate (backend/code_spans.hpp)
// -- and the wording diff's change runs, each closed in the draft's own
// `@\added{...}@` with the spans inside it in their escaped form, since the
// run has opened the `@...@` already (docs/plans/wording-diff.md). The run's
// own text is in that escape too, which is LaTeX text and not the listing, so
// it is escaped as code in a `\tcode` is: `T&` in an added run is `T\&`, not
// an alignment tab that stops the build (issue #410).
std::string render_code_codeblock(const ir::CodeText& code) {
    return backend::render_code_spans(code,
                                      draft_span_codeblock,
                                      backend::draft_span_escaped,
                                      backend::draft_change_codeblock,
                                      backend::draft_listing_text,
                                      backend::draft_layout_hint_listing,
                                      backend::draft_escape_code_text);
}

// A marked node or element in the draft's own environment for it,
// `addedblock` / `removedblock` (macros.tex); an unmarked one as it is.
std::string wrap_block(ir::Change change, std::string text) {
    const std::optional<std::string_view> environment = backend::draft_change_environment(change);
    if (!environment)
        return text;
    return std::format(
        "\\begin{{{}}}\n{}{}\\end{{{}}}\n", *environment, text, text.ends_with('\n') ? "" : "\n", *environment);
}

std::string render_codeblock(const ir::CodeText& code) {
    return "\\begin{codeblock}\n" + render_code_codeblock(code) + "\n\\end{codeblock}\n";
}

// --- prose ------------------------------------------------------------------

// Dispatches one Inline (a Paragraph's Piece) to its LaTeX prose rendering.
// Four alternatives (decision visitation-rules' >3 rule), so a named
// visitor struct rather than an overloaded-lambda set.
struct PieceRenderer {
    // Plain prose, with the draft's line-break hints where they sat, and the
    // characters LaTeX reserves escaped, in a table cell and out of one.
    std::string operator()(const ir::TextInline& v) const {
        return backend::draft_hinted_text(v.text, v.hints, backend::draft_escape_prose_text);
    }

    // A code inline, with the whole-span shortcut the draft's macros need.
    // Shared with the org backend for the reason the span escapes
    // above are (backend/draft_spans.hpp).
    std::string operator()(const ir::CodeInline& v) const { return backend::draft_code_inline(v); }

    // A cross-reference to another stable name: \iref, or \ref for the bare
    // number a sentence reads as a noun; \eqref to a formula.
    std::string operator()(const ir::RefInline& v) const {
        return (v.equation ? "\\eqref{" : v.bare ? "\\ref{" : "\\iref{") + v.stable_name + '}';
    }

    // A library concept name, rendered with \libconcept rather than \tcode;
    // an exposition-only one with \exposconcept.
    std::string operator()(const ir::ConceptRef& v) const { return backend::draft_concept(v); }

    // A placeholder name, italic: the draft's \placeholder, or \cv{} for the
    // one placeholder the draft gives its own macro, which also sets right in
    // math. A placeholder for cv-qualifiers is the draft's \cvqual.
    std::string operator()(const ir::PlaceholderInline& v) const { return backend::draft_placeholder(v); }

    // A C++17 named requirement, italic with its Cpp17 prefix.
    std::string operator()(const ir::OldConceptRef& v) const { return backend::draft_old_concept(v); }

    // A reference to a table by its stable name.
    std::string operator()(const ir::TableRef& v) const { return "\\tref{" + v.stable_name + '}'; }

    // Draft LaTeX the importer kept as written.
    std::string operator()(const ir::RawInline& v) const { return v.latex; }

    // A term and a fixed phrase, as the draft's macros (issue #355).
    std::string operator()(const ir::TermInline& v) const { return backend::draft_term(v); }
    std::string operator()(const ir::PhraseInline& v) const { return backend::draft_phrase(v); }
    std::string operator()(const ir::ElementNameInline& v) const {
        return std::format("\\{}", ir::element_name(v.element));
    }

    // An index entry, as the draft wrote it, and what ends it: its line, unless
    // something follows it there. `render_paragraph` starts its line.
    std::string operator()(const ir::IndexInline& v) const {
        std::string out = v.space_after ? v.latex + ' ' : v.latex;
        if (!v.before_text)
            out += v.no_percent ? "\n" : "%\n";
        return out;
    }

    // A header, as the draft's macro for it, which indexes and links it.
    std::string operator()(const ir::HeaderInline& v) const { return ir::header_macro_text(v); }

    // Mathematics, as the draft wrote it.
    std::string operator()(const ir::MathInline& v) const { return backend::draft_math(v); }

    // A range, as the draft's macro for its kind.
    std::string operator()(const ir::RangeInline& v) const { return backend::draft_range(v); }

    // A footnote, as the draft writes one, in running text (issue #401).
    // Defined below, after `render_paragraph`, which lays out the index
    // entries in one.
    std::string operator()(const ir::FootnoteInline& v) const;

    // A changed run of prose (the wording diff's mark): the draft's own
    // `\added{...}` / `\removed{...}` from macros.tex, around the run
    // rendered as it would be unmarked, the mark inside each `\tcode`.
    // Defined below, where it dispatches the run's `PlainInline`s -- a
    // different, non-recursive variant -- through this same visitor's other
    // cases.
    std::string operator()(const ir::ChangedInline& run) const;
};

// One stretch of a changed run: the pieces between code inlines, rendered and
// joined, or one code inline's `\tcode` argument.
struct RunSegment {
    bool        code = false;
    std::string text;
};

std::string PieceRenderer::operator()(const ir::ChangedInline& run) const {
    // wg21-latex's `\added` and `\removed` are ulem's `\uline` and `\sout`,
    // which take their argument apart word by word: a `\tcode` inside one is
    // set partly in the text font and loses characters. So the mark goes
    // inside the code instead, `\tcode{\removed{X}}`, which prints whole
    // (issue #411). The text between code inlines shares one mark, as the
    // whole run did before.
    constexpr std::string_view    tcode    = "\\tcode{";
    const std::vector<RunSegment> segments = std::ranges::fold_left(
        run.inlines, std::vector<RunSegment>{}, [&](std::vector<RunSegment> acc, const ir::PlainInline& piece) {
            std::string text = std::visit(overloaded{PieceRenderer{}}, piece);
            const auto* code = std::get_if<ir::CodeInline>(&piece);
            const bool coded = code != nullptr && !code->mathematics && text.starts_with(tcode) && text.ends_with('}');
            if (coded)
                acc.push_back({true, text.substr(tcode.size(), text.size() - tcode.size() - 1)});
            else if (!acc.empty() && !acc.back().code)
                acc.back().text += text;
            else
                acc.push_back({false, std::move(text)});
            return acc;
        });
    return segments | std::views::transform([&](const RunSegment& segment) {
               const std::string marked = backend::draft_change_prose(run.change, segment.text);
               return segment.code ? std::string(tcode) + marked + '}' : marked;
           }) |
           std::views::join | std::ranges::to<std::string>();
}

// Whether the break or space an index entry ends with stands for a space that
// the text after it has too.
bool ends_with_the_space(const ir::Inline& piece) {
    const auto* entry = std::get_if<ir::IndexInline>(&piece);
    return entry != nullptr && !entry->before_text && (entry->no_percent || entry->space_after);
}

// An index entry takes a line of its own, as the draft writes one: the space
// before it becomes the line's break, which TeX reads as the same space, and
// the `%` after it takes the break that follows. An entry at the end of a
// paragraph starts a line too; one set against a word stays there. One the
// source had in the middle of a line, or laid out otherwise, says so
// (`ir::IndexInline`).
std::string render_paragraph(const ir::Paragraph& para) {
    const auto is_index = [](const ir::Inline& piece) { return std::holds_alternative<ir::IndexInline>(piece); };
    const auto last     = std::ranges::find_last_if_not(para, is_index);
    const auto words    = last.empty() ? 0 : std::ranges::distance(para.begin(), last.begin()) + 1;
    return std::ranges::fold_left(
        std::views::enumerate(para), std::string{}, [&](std::string out, const auto& placed) {
            const auto& [at, piece] = placed;
            const auto* entry       = std::get_if<ir::IndexInline>(&piece);
            if (entry != nullptr && !entry->after_text && !out.empty() && out.back() != '\n') {
                if (out.back() == ' ')
                    out.back() = '\n';
                else if (entry->own_line)
                    out += "%\n";
                else if (at >= words)
                    out += '\n';
            }
            std::string written = std::visit(overloaded{PieceRenderer{}}, piece);
            if (at > 0 && ends_with_the_space(para[static_cast<std::size_t>(at) - 1]) && written.starts_with(' '))
                written.erase(0, 1);
            return out + written;
        });
}

std::string PieceRenderer::operator()(const ir::FootnoteInline& v) const {
    const ir::Paragraph words =
        v.content | std::views::transform([](const ir::FootnotePiece& piece) {
            return std::visit([](const auto& p) -> ir::Inline { return p; }, ir::plain_inline(piece));
        }) |
        std::ranges::to<ir::Paragraph>();
    // A footnote's words run on as written, unless an index entry among them
    // says how its source line stood.
    const auto laid_out = [](const ir::Inline& piece) {
        const auto* entry = std::get_if<ir::IndexInline>(&piece);
        return entry != nullptr && *entry != ir::IndexInline{entry->latex};
    };
    const std::string body = std::ranges::any_of(words, laid_out)
                                 ? render_paragraph(words)
                                 : words | std::views::transform([](const ir::Inline& p) {
                                       return std::visit(overloaded{PieceRenderer{}}, p);
                                   }) | std::views::join |
                                       std::ranges::to<std::string>();
    return "\\begin{footnote}" + body + "\\end{footnote}";
}

// `text` ending its line, which a paragraph that ends in an index entry has
// done already: a second break would end the paragraph.
std::string end_line(std::string text) {
    if (!text.ends_with('\n'))
        text += '\n';
    return text;
}

std::string render_table_field(const ir::Paragraph& paragraph) {
    // Text pieces are escaped before code macros are inserted; escaping the
    // assembled field would escape a code inline's \\& a second time.
    return render_paragraph(paragraph);
}

// A table the draft wrote as a `floattable` (issue #367) is written back in
// that form: the column specification it had, `\chdr`/`\rhdr` over the two
// columns, and `\lhdr` on each row.
std::string render_floattable(const ir::Table2D& table) {
    std::string out =
        std::format("\\begin{{floattable}}{{{}}}{{{}}}\n{{{}}}\n\\topline\n& \\chdr{{{}}} & \\rhdr{{{}}} "
                    "\\\\ \\capsep\n",
                    render_table_field(table.caption),
                    table.stable_name,
                    *table.floattable_columns,
                    render_table_field(table.column1),
                    render_table_field(table.column2));
    out += table.rows | std::views::transform([](const ir::Table2DRow& row) {
               return std::format("\\lhdr{{{}}} &\n  {} &\n  {} \\\\\n",
                                  render_table_field(row.header),
                                  render_table_field(row.cell1),
                                  render_table_field(row.cell2));
           }) |
           std::views::join | std::ranges::to<std::string>();
    return out + "\\end{floattable}\n";
}

std::string render_table(const ir::Table2D& table) {
    if (table.floattable_columns)
        return render_floattable(table);
    std::string       out  = std::format("\\begin{{lib2dtab2}}{{{}}}{{{}}}\n{{{}}}\n{{{}}}\n",
                                         render_table_field(table.caption),
                                         table.stable_name,
                                         render_table_field(table.column1),
                                         render_table_field(table.column2));
    const std::string rows = table.rows | std::views::transform([](const ir::Table2DRow& row) {
                                 return std::format("\\rowhdr{{{}}} &\n{} &\n{} \\\\\n",
                                                    render_table_field(row.header),
                                                    render_table_field(row.cell1),
                                                    render_table_field(row.cell2));
                             }) |
                             std::views::join_with(std::string_view{"\\rowsep\n\n"}) | std::ranges::to<std::string>();
    if (!rows.empty())
        out += '\n' + rows;
    return out + "\\end{lib2dtab2}\n";
}

// \libtab2's flat two-column table (issue #74): the draft's own
// [fs.enum.file.type]-shaped tables (`\begin{floattable}{...}{...}{lp{4.5in}}`
// with plain `\lhdr`/`\rhdr` headers) are exactly what the real `\libtab2`
// macro wraps, at the same 4.5in data-column width `LibEffTab` uses.
std::string render_flat_table(const ir::Table1D& table) {
    std::string       out = std::format("\\begin{{libtab2}}{{{}}}{{{}}}{{lp{{4.5in}}}}{{{}}}{{{}}}\n",
                                        render_table_field(table.caption),
                                        table.stable_name,
                                        render_table_field(table.column1),
                                        render_table_field(table.column2));
    const std::string rows =
        table.rows | std::views::transform([](const ir::Table1DRow& row) {
            return std::format("{} &\n{} \\\\\n", render_table_field(row.cell1), render_table_field(row.cell2));
        }) |
        std::views::join_with(std::string_view{"\\rowsep\n\n"}) | std::ranges::to<std::string>();
    if (!rows.empty())
        out += '\n' + rows;
    return out + "\\end{libtab2}\n";
}

std::string render_item_blocks(const ir::DescriptionBody& blocks);

// A rule of a table as the draft writes it, after `before`; nothing for none.
std::string render_rule(std::string_view before, ir::TableRule rule) {
    return rule == ir::TableRule::None ? std::string{} : std::format("{}\\{}", before, ir::table_rule_name(rule));
}

// A row of cells already LaTeX: an `&` ends each but the last, and the rule
// after the row is on the last one's line. A cell that ends a line, as one
// with a block in it does, needs no space before what follows.
std::string render_row(const std::vector<std::string>& cells, std::string_view separator, ir::TableRule rule) {
    std::string row = cells | std::views::transform([](const std::string& cell) {
                          return cell.empty() || cell.ends_with('\n') ? cell : cell + ' ';
                      }) |
                      std::views::join_with("&" + std::string(separator)) | std::ranges::to<std::string>();
    return row + "\\\\" + render_rule(" ", rule) + '\n';
}

// A cell of a row: its text, and its blocks on the lines after it, as the
// draft writes them in one (issue #367's form for an `\item`).
std::string render_table_cell(const ir::TableCell& cell) {
    if (cell.blocks.empty())
        return render_table_field(cell.text);
    return (cell.text.empty() ? std::string{} : render_table_field(cell.text) + '\n') +
           render_item_blocks(cell.blocks);
}

// The rows of a table's own headings, each cell in the macro of its place.
std::string render_heading_rows(const ir::Table& table) {
    const bool plain = ir::table_plain_headings(table.environment, table.layout);
    return table.header | std::views::transform([plain](const ir::TableRow& row) {
               const auto last  = static_cast<std::ptrdiff_t>(row.cells.size()) - 1;
               const auto cells = row.cells | std::views::enumerate | std::views::transform([&](const auto& entry) {
                                      const auto& [column, heading] = entry;
                                      const ir::Paragraph& cell     = heading.text;
                                      if (cell.empty())
                                          return std::string{};
                                      const std::string_view macro = plain            ? "hdstyle"
                                                                     : column == 0    ? "lhdr"
                                                                     : column == last ? "rhdr"
                                                                                      : "chdr";
                                      return std::format("\\{}{{{}}}", macro, render_table_field(cell));
                                  }) |
                                  std::ranges::to<std::vector>();
               return render_row(cells, " ", row.rule);
           }) |
           std::views::join | std::ranges::to<std::string>();
}

// Any other table: its environment, arguments and rules, as the draft has
// them. One that breaks across pages has its headings twice, once for the
// first page and once, under the caption again, for the rest.
std::string render_general_table(const ir::Table& table) {
    const ir::TableEnvironment* environment = ir::table_environment(table.environment);
    const bool        in_arguments = environment != nullptr && environment->headings == ir::TableHeadings::Arguments;
    const bool        breaks       = ir::table_breaks_pages(table.environment, table.option);
    const std::string headings     = in_arguments ? std::string{} : render_heading_rows(table);
    const std::string arguments = in_arguments
                                      ? table.header | std::views::transform(&ir::TableRow::cells) | std::views::join |
                                            std::views::transform([](const ir::TableCell& cell) {
                                                return '{' + render_table_field(cell.text) + '}';
                                            }) |
                                            std::views::join | std::ranges::to<std::string>()
                                      : std::string{};
    std::string       out       = std::format("\\begin{{{}}}{}{{{}}}{{{}}}\n",
                                              table.environment,
                                              table.option ? '[' + *table.option + ']' : std::string{},
                                              render_table_field(table.caption),
                                              table.stable_name);
    if (table.layout)
        out += std::format("{{{}}}{}\n", *table.layout, arguments);
    if (breaks)
        out += "\\\\" + render_rule(" ", table.top) + '\n';
    else if (table.top != ir::TableRule::None)
        out += render_rule("", table.top) + '\n';
    out += headings;
    if (breaks)
        out += std::format("\\endfirsthead\n\\continuedcaption\\\\\n{}{}\\endhead\n",
                           table.continued == ir::TableRule::None ? std::string{}
                                                                  : render_rule("", table.continued) + '\n',
                           headings);
    out += table.rows | std::views::transform([](const ir::TableRow& row) {
               return render_row(row.cells | std::views::transform(render_table_cell) | std::ranges::to<std::vector>(),
                                 "\n  ",
                                 row.rule);
           }) |
           std::views::join | std::ranges::to<std::string>();
    return out + std::format("\\end{{{}}}\n", table.environment);
}

// --- items --------------------------------------------------------------

std::string render_index(const ir::IndexEntry& entry) {
    return foundation::match(
        entry.kind,
        foundation::when<ir::IndexKind::Global>(
            [&] { return std::format("\\indexlibraryglobal{{{}}}%\n", entry.name); }),
        foundation::when<ir::IndexKind::Constructor>(
            [&] { return std::format("\\indexlibraryctor{{{}}}%\n", entry.name); }),
        foundation::when<ir::IndexKind::Destructor>(
            [&] { return std::format("\\indexlibrarydtor{{{}}}%\n", entry.name); }),
        foundation::when<ir::IndexKind::Member>(
            [&] { return std::format("\\indexlibrarymember{{{}}}{{{}}}%\n", entry.name, entry.parent); }),
        foundation::when<ir::IndexKind::MemberX>(
            [&] { return std::format("\\indexlibrarymemberx{{{}}}{{{}}}%\n", entry.name, entry.parent); }),
        foundation::when<ir::IndexKind::MemberExpos>(
            [&] { return std::format("\\indexlibrarymemberexpos{{{}}}{{{}}}%\n", entry.name, entry.parent); }),
        foundation::when<ir::IndexKind::Zombie>(
            [&] { return std::format("\\indexlibraryzombie{{{}}}%\n", entry.name); }),
        foundation::when<ir::IndexKind::Misc>(
            [&] { return std::format("\\indexlibrarymisc{{{}}}{{{}}}%\n", entry.name, entry.parent); }));
}

// One block's rendering and paragraph-boundary policy. Lists, tables, code,
// notes and examples belong to the preceding numbered paragraph unless they
// say they open one (`ir::opens_paragraph`); an extracted body starts one.
struct RenderedBodyBlock {
    std::string text;
    bool        starts_paragraph = false;
    bool        inline_label     = false;
};

struct LeafBodyRenderer {
    // Authored prose retains its paragraph boundary or explicit continuation.
    RenderedBodyBlock operator()(const ir::BodyParagraph& p) const;
    // Itemizations stay in the paragraph they enumerate.
    RenderedBodyBlock operator()(const ir::Itemize& list) const;
    // Every authored table remains in its source position.
    RenderedBodyBlock operator()(const ir::Table2D& t) const;
    RenderedBodyBlock operator()(const ir::Table1D& t) const;
    // Extraction retains its semantic introduction and its own paragraph.
    RenderedBodyBlock operator()(const ir::EquivalentTo& e) const;
    RenderedBodyBlock operator()(const ir::AuthoredCode& code) const;
    // A grammar or a program's output, as the draft's environment wrote it.
    RenderedBodyBlock operator()(const ir::EnvironmentBlock& block) const {
        return {std::format("\\begin{{{0}}}\n{1}\n\\end{{{0}}}\n", block.environment, block.text),
                block.opens_paragraph,
                false};
    }
    // A formula, as the draft's environment of that name.
    RenderedBodyBlock operator()(const ir::Formula& formula) const {
        return {std::format("\\begin{{formula}}{{{}}}\n{}\n\\end{{formula}}\n", formula.label, formula.tex),
                formula.opens_paragraph,
                false};
    }
    RenderedBodyBlock operator()(const ir::Table& t) const {
        return {render_general_table(t), t.opens_paragraph, false};
    }
};

RenderedBodyBlock LeafBodyRenderer::operator()(const ir::BodyParagraph& p) const {
    if (p.change == ir::Change::Elided)
        return {"[\\ldots]\n", false, false};
    return {end_line(render_paragraph(p.text)), !p.continuation, true};
}

std::string render_informative_body(const ir::InformativeBody& body);
// A list item's blocks, a note or an example among them (issue #389), each
// directly after the one before, as the draft writes them inside an `\item`.
std::string render_item_blocks(const ir::DescriptionBody& blocks);

// An item's blocks follow its paragraph with no blank line between them, as
// the draft writes a code block inside an `\item` (issue #367).
RenderedBodyBlock LeafBodyRenderer::operator()(const ir::Itemize& list) const {
    const std::string items = list.items | std::views::transform([](const ir::ListItem& item) {
                                  const auto* first =
                                      item.text.empty() ? nullptr : std::get_if<ir::IndexInline>(&item.text.front());
                                  const bool below = first != nullptr && first->own_line;
                                  return end_line((below ? "\\item\n" : "\\item ") + render_paragraph(item.text)) +
                                         render_item_blocks(item.blocks);
                              }) |
                              std::views::join | std::ranges::to<std::string>();
    return {"\\begin{itemize}\n" + items + "\\end{itemize}\n", list.opens_paragraph, false};
}

RenderedBodyBlock LeafBodyRenderer::operator()(const ir::Table2D& t) const {
    return {render_table(t), t.opens_paragraph, false};
}

RenderedBodyBlock LeafBodyRenderer::operator()(const ir::Table1D& t) const {
    return {render_flat_table(t), t.opens_paragraph, false};
}

RenderedBodyBlock LeafBodyRenderer::operator()(const ir::EquivalentTo& e) const {
    return {"Equivalent to:\n" + render_codeblock(e.code), true, true};
}

RenderedBodyBlock LeafBodyRenderer::operator()(const ir::AuthoredCode& code) const {
    return {render_codeblock(code.code), code.opens_paragraph, false};
}

std::string render_informative_body(const ir::InformativeBody& body) {
    return body | std::views::transform([](const ir::InformativeBlock& block) {
               return wrap_block(ir::block_change(block), std::visit(overloaded{LeafBodyRenderer{}}, block).text);
           }) |
           std::views::join_with('\n') | std::ranges::to<std::string>();
}

struct BodyRenderer : LeafBodyRenderer {
    using LeafBodyRenderer::operator();
    RenderedBodyBlock operator()(const ir::Note& note) const;
    RenderedBodyBlock operator()(const ir::Example& example) const;
};

// A note, or its `tail` form where the draft wrote that (issue #401).
RenderedBodyBlock BodyRenderer::operator()(const ir::Note& note) const {
    const std::string_view environment = note.tail ? "tailnote" : "note";
    return {
        std::format("\\begin{{{}}}\n{}\\end{{{}}}\n", environment, render_informative_body(note.body), environment),
        note.opens_paragraph,
        false};
}

RenderedBodyBlock BodyRenderer::operator()(const ir::Example& example) const {
    const std::string_view environment = example.tail ? "tailexample" : "example";
    return {
        std::format("\\begin{{{}}}\n{}\\end{{{}}}\n", environment, render_informative_body(example.body), environment),
        example.opens_paragraph,
        false};
}

// A blank line stands before a further paragraph that follows the item's text
// or another paragraph, which would otherwise run on from it.
std::string render_item_blocks(const ir::DescriptionBody& blocks) {
    return blocks | std::views::enumerate | std::views::transform([&](const auto& numbered) {
               const auto& [index, block] = numbered;
               const bool apart           = std::holds_alternative<ir::BodyParagraph>(block) &&
                                            (index == 0 || std::holds_alternative<ir::BodyParagraph>(
                                                               blocks[static_cast<std::size_t>(index) - 1]));
               return std::string(apart ? "\n" : "") +
                      wrap_block(ir::block_change(block), std::visit(overloaded{BodyRenderer{}}, block).text);
           }) |
           std::views::join | std::ranges::to<std::string>();
}

// The index entries that head an element's first paragraph stand above its
// macro, as the draft writes them: they, and the rest of the paragraph.
// `rendered` is `block` as written whole, which it stays where nothing heads it.
std::pair<std::string, std::string> above_the_label(const ir::BodyBlock& block, std::string rendered) {
    const auto* paragraph = std::get_if<ir::BodyParagraph>(&block);
    if (paragraph == nullptr || paragraph->change == ir::Change::Elided)
        return {std::string{}, std::move(rendered)};
    const ir::Paragraph& text = paragraph->text;
    // An entry that shares its line with the text stays with it, and one the
    // source had below the macro stays below.
    const auto entries =
        std::ranges::subrange(text.begin(), std::ranges::find_if_not(text, [](const ir::Inline& piece) {
                                  const auto* entry = std::get_if<ir::IndexInline>(&piece);
                                  return entry != nullptr && !entry->below_label;
                              }));
    const auto ends_line = std::ranges::find_last_if(
        entries, [](const ir::Inline& piece) { return !std::get<ir::IndexInline>(piece).before_text; });
    const auto words = ends_line.empty() ? text.begin() : std::next(ends_line.begin());
    if (words == text.begin() || words == text.end())
        return {std::string{}, std::move(rendered)};
    return {render_paragraph(ir::Paragraph(text.begin(), words)),
            end_line(render_paragraph(ir::Paragraph(words, text.end())))};
}

std::vector<std::string> body_blocks(const ir::DescriptionBody& body, std::optional<ir::ElementKind> kind);

std::vector<std::string> body_blocks(const ir::DescriptionBody& body, std::optional<ir::ElementKind> kind) {
    const std::string label  = kind ? std::format("\\{}\n", ir::element_name(*kind)) : std::string{};
    auto              blocks = std::ranges::fold_left(
        body, std::vector<std::string>{}, [&](std::vector<std::string> out, const ir::BodyBlock& block) {
            auto       rendered = std::visit(overloaded{BodyRenderer{}}, block);
            const bool first    = out.empty();
            // A marked block (the wording diff's) closes in its environment
            // alone: around its whole numbered paragraph when it opens one, so
            // the number is inside the mark, and around just itself when it
            // continues the paragraph before it.
            const ir::Change change = ir::block_change(block);
            if (change == ir::Change::Elided) {
                out.push_back(rendered.text);
            } else if (first || rendered.starts_paragraph) {
                const bool  numbered = !(first && kind && ir::is_continuation(block));
                std::string head;
                if (first && kind)
                    std::tie(head, rendered.text) = above_the_label(block, std::move(rendered.text));
                out.push_back(wrap_block(
                    change, (numbered ? "\\pnum\n" : "") + head + (first ? label : std::string{}) + rendered.text));
            } else {
                out.back() += wrap_block(change, rendered.text);
            }
            return out;
        });
    return blocks;
}

std::vector<std::string> element_blocks(const ir::DescriptionElement& element);
std::vector<std::string> element_blocks(const ir::DescriptionElement& element) {
    return body_blocks(element.body, element.kind);
}

// Canonicalization orders derived evidence before authored wording. Merge
// complete bodies so a list, continuation, or table never crosses its prose.
ir::DescriptionElement merge_element_group(std::ranges::range auto&& group) {
    ir::DescriptionElement out;
    out.kind = std::ranges::begin(group)->kind;
    out.body = ir::coalesce_itemizations(
        group |
        std::views::transform([](const ir::DescriptionElement& e) -> const ir::DescriptionBody& { return e.body; }) |
        std::views::join | std::ranges::to<ir::DescriptionBody>());
    return out;
}

std::vector<std::string> element_group_blocks(std::ranges::range auto&& group) {
    return element_blocks(merge_element_group(group));
}

std::string render_item(const ir::SpecItem& item) {
    std::string out =
        item.decl.index | std::views::transform(render_index) | std::views::join | std::ranges::to<std::string>();

    // No signatures means a description with no itemdecl -- a class's own
    // wording (design §6), which the draft writes as bare paragraphs in a
    // general subclause. An empty `itemdecl` environment would be the same
    // blank box design §9 rejects on a synopsis.
    if (!item.decl.signatures.empty()) {
        out += "\\begin{itemdecl}\n";
        out += item.decl.signatures |
               std::views::transform([](const ir::CodeText& sig) { return render_code_codeblock(sig) + '\n'; }) |
               std::views::join | std::ranges::to<std::string>();
        out += "\\end{itemdecl}\n";
    }

    if (!beman::specgen::ir::has_description(item.descr))
        return wrap_block(item.change, std::move(out));

    // A run of same-kind elements folds into one group (merge_element_group)
    // only when it shares one mark: an authored *Constraints* the diff added
    // beside a derived one it kept is two groups, each in its own block, at
    // the price of the label twice -- the honest rendering of that edit.
    // Joining a group's blocks first and the groups after is the same join
    // as joining every block flat, so an unmarked item renders as it did.
    std::vector<std::string> groups = body_blocks(item.descr.leading, std::nullopt);
    groups.append_range(item.descr.elements |
                        std::views::chunk_by([](const ir::DescriptionElement& a, const ir::DescriptionElement& b) {
                            return a.kind == b.kind && a.change == b.change;
                        }) |
                        std::views::transform([](auto&& group) {
                            return wrap_block(std::ranges::begin(group)->change,
                                              element_group_blocks(group) | std::views::join_with('\n') |
                                                  std::ranges::to<std::string>());
                        }) |
                        // An element with no body, the stand-in that an empty `\constraints` or a
                        // `\covers` leaves (issue #386), writes nothing, and no separator either.
                        std::views::filter([](const std::string& group) { return !group.empty(); }));

    const bool described = !item.decl.signatures.empty() || item.bare_itemdescr;
    if (!out.empty())
        out += '\n';
    if (described)
        out += "\\begin{itemdescr}\n";
    out += groups | std::views::join_with('\n') | std::ranges::to<std::string>();
    if (described)
        out += "\\end{itemdescr}\n";
    return wrap_block(item.change, std::move(out));
}

// --- the direct algebra over backend::backend::RenderF ---------------------
// (decision backend-direct-algebra)

// Inherited attribute carrier, handed down through `project` below (not
// through the algebra's result type -- see `Seeded`). `pnum_base` is never
// read anywhere in this file: LaTeX's `\pnum` is self-numbering. It is
// nonetheless incremented alongside depth on every descent, purely so this
// carrier's *shape* already matches what a backend's
// paragraph counter would need; its presence here means only "reserved for a
// future consumer of this carrier" and nothing else should be inferred from
// it.
struct RenderCtx {
    int depth;
    int pnum_base = 0;
};

// The fold's seed/handle type: a node paired with the RenderCtx its parent
// assigned it. This is what resolves depth *before* any node is visited,
// rather than threading it through the algebra's result type: by the time
// `project` unwraps a `Seeded`, it already knows that node's own depth.
struct Seeded {
    const ir::Node* node;
    RenderCtx       ctx;
};

// `Seeded`'s std::visit dispatch (decision visitation-rules: named struct,
// ir::Node has four
// alternatives), member state (`ctx`) rather than a capture -- the same
// shape ir_fold.hpp's own NodeProjector uses for this variant.
struct SeededProjector {
    RenderCtx ctx;

    // A subsection: this node's own `\rSecN[...]{...}` header depends on
    // `ctx.depth`, which is only available here, during descent -- not
    // later inside the algebra, which sees only an already-completed
    // RenderedSectionF<std::string> with no ambient context. So the header
    // is rendered now, into `RenderedSectionF::header` -- a field named for
    // exactly this, unlike `ir::SectionF::stable_name`, which stays the
    // frozen JSON field it must remain (see backend/render_fold.hpp).
    backend::RenderF<Seeded> operator()(const ir::Section& s) const {
        std::string header = std::format(
            "\\rSec{}[{}]{{{}}}\n", ctx.depth, s.stable_name, backend::render_section_title_draft(s.title));
        const RenderCtx     child_ctx{ctx.depth + 1, ctx.pnum_base};
        std::vector<Seeded> children =
            s.children |
            std::views::transform([&child_ctx](const ir::Node& child) { return Seeded{&child, child_ctx}; }) |
            std::ranges::to<std::vector>();
        return backend::RenderedSectionF<Seeded>{std::move(header), std::move(children), s.change};
    }

    // The three leaves render independently of depth, so -- exactly like
    // ir::node_project's own leaf cases -- they pass through unchanged.
    backend::RenderF<Seeded> operator()(const ir::Synopsis& v) const { return v; }
    backend::RenderF<Seeded> operator()(const ir::SpecItem& v) const { return v; }
    backend::RenderF<Seeded> operator()(const ir::FreeParagraph& v) const { return v; }
};

backend::RenderF<Seeded> project(const Seeded& seeded) {
    return std::visit(overloaded{SeededProjector{seeded.ctx}}, *seeded.node);
}

// Dispatches one already-rendered RenderF layer to its LaTeX text. Four
// alternatives (decision visitation-rules' >3 rule), so a named visitor
// struct. Depth has
// already been resolved by `project`, so every case here is a plain
// RenderF<std::string> -> std::string mapping: no context, no closures, no
// per-node allocation.
struct LatexAlgebra {
    // A subsection: `s.header` is the text `project` already rendered for
    // this node (see SeededProjector); join the already-rendered children
    // underneath it with a blank-line separator (the algebra's join-based
    // separation -- no `bool& first`, no recursion parameter threading
    // depth, no front-identity test).
    //
    // A marked section (the wording diff's) closes in its environment here,
    // where header and children are first seen together.
    std::string operator()(const backend::RenderedSectionF<std::string>& s) const {
        if (s.children.empty())
            return wrap_block(s.change, s.header);
        return wrap_block(
            s.change, s.header + "\n" + (s.children | std::views::join_with('\n') | std::ranges::to<std::string>()));
    }

    // A synopsis: its own codeblock, independent of section depth.
    std::string operator()(const ir::Synopsis& v) const { return wrap_block(v.change, render_codeblock(v.code)); }

    // A declared item: delegate to the item renderer, independent of depth.
    std::string operator()(const ir::SpecItem& v) const { return render_item(v); }

    // A free paragraph: one \pnum-numbered paragraph of prose. An elided one
    // (the wording diff's `items` context) is the ellipsis the draft's own
    // editing instructions write for wording left out, unnumbered.
    std::string operator()(const ir::FreeParagraph& v) const {
        if (v.change == ir::Change::Elided)
            return "[\\ldots]\n";
        return wrap_block(v.change, "\\pnum\n" + render_paragraph(v.text) + '\n');
    }
};

std::string render_layer(const backend::RenderF<std::string>& layer) {
    return std::visit(overloaded{LatexAlgebra{}}, layer);
}

std::string render_node_to_string(const ir::Node& node, const RenderCtx& ctx) {
    return beman::tree_algorithms::fold_with<std::string>(
        render_layer, backend::render_fmap, project, Seeded{&node, ctx});
}

} // namespace

// A top-level node rendered unmarked, beside the mark it carried: the
// document render closes the wrapper itself, so that a run of adjacent
// top-level nodes with one mark shares one environment -- a fragment that is
// wholly new is one `addedblock`, not one per node.
struct RenderedTop {
    ir::Change  change;
    std::string text;
};

// The line that gives a top-level section its draft number (issue #265):
// `\clausenumber{N}`, guarded so that output builds against draft macros that
// do not define it, or nothing when the node is not a section the options
// number.
std::string section_number_line(const ir::Node&                                         node,
                                const std::vector<std::pair<std::string, std::string>>& numbers) {
    const auto* section = std::get_if<ir::Section>(&node);
    if (section == nullptr)
        return {};
    const auto found = std::ranges::find(numbers, section->stable_name, &std::pair<std::string, std::string>::first);
    return found == numbers.end() ? std::string{}
                                  : std::format("\\ifdefined\\clausenumber\\clausenumber{{{}}}\\fi\n", found->second);
}

std::string render_to_string(const ir::Document& doc, const Options& options) {
    const RenderCtx ctx{options.base_section_depth};
    // Paper mode is the wording diff with an empty baseline
    // (docs/plans/wording-diff.md): every top-level node marked added, and
    // the marks then render exactly as a diff's would.
    const std::optional<std::vector<ir::Node>> marked =
        options.paper_mode ? std::optional{ir::all_marked(doc.nodes, ir::Change::Added)} : std::nullopt;
    const std::vector<ir::Node>&   nodes = marked ? *marked : doc.nodes;
    const std::vector<RenderedTop> rendered =
        nodes | std::views::transform([&ctx, &options](const ir::Node& node) {
            return RenderedTop{ir::change_of(node),
                               section_number_line(node, options.section_numbers) +
                                   render_node_to_string(ir::with_change(node,
                                                                         ir::change_of(node) == ir::Change::Elided
                                                                             ? ir::Change::Elided
                                                                             : ir::Change::Same),
                                                         ctx)};
        }) |
        std::ranges::to<std::vector>();
    return rendered |
           std::views::chunk_by([](const RenderedTop& a, const RenderedTop& b) { return a.change == b.change; }) |
           std::views::transform([](auto&& chunk) {
               return wrap_block(std::ranges::begin(chunk)->change,
                                 chunk | std::views::transform(&RenderedTop::text) | std::views::join_with('\n') |
                                     std::ranges::to<std::string>());
           }) |
           std::views::join_with('\n') | std::ranges::to<std::string>();
}

std::string render_to_string(const ir::SpecItem& item, const Options& options) {
    ir::SpecItem copy = item;
    if (options.paper_mode)
        copy.change = ir::Change::Added;
    return render_item(copy);
}

} // namespace beman::specgen::backend::latex
