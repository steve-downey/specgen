// include/beman/specgen/docblock.hpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen — docblock markup grammar. See docs/architecture.md §4.
// Sparse, unordered element tags mirroring the std description macros, plus
// structural markers. Pure string parser: no clang, no reference resolution —
// backtick spans carry raw names for the front end to resolve later.

#ifndef BEMAN_SPECGEN_DOCBLOCK_HPP
#define BEMAN_SPECGEN_DOCBLOCK_HPP

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/markers.hpp>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace beman::specgen::grammar {

// The one severity vocabulary (diagnostic.hpp), shared with the Phase-4
// validators; kept as a same-spelled alias so every existing
// `Severity::Error` use site in this file and its callers compiles
// unchanged.
using Severity = beman::specgen::Severity;

struct Diagnostic {
    Severity    severity = Severity::Error;
    int         line     = 0; // 1-based, within the docblock
    std::string message;
};

struct InlineText {
    std::string text;
};
struct InlineCode {
    std::string code;
}; // backticked; unresolved
struct InlineRef {
    std::string stable_name;
    bool        bare     = false;
    bool        equation = false;
}; // \iref{stable-name}, \ref{stable-name} (bare) and \eqref{label} (equation); may name an external subclause
struct InlinePlaceholder {
    std::string text;
    bool        cv_qualifier = false;
}; // \placeholder{x}, \cv{} (text "cv"), and \cvqual{x} (cv_qualifier)
struct InlineOldConcept {
    std::string        name;
    ir::OldConceptForm form = ir::OldConceptForm::Use;
}; // \oldconcept{X}, \defnoldconcept, \oldconceptname, \newoldconcept, \defnnewoldconcept
struct InlineConcept {
    std::string name;
    bool        exposition = false;
    std::string index      = {};
}; // \libconcept{c}, and \exposconcept{c} and \exposconceptx{c}{index} (exposition)
struct InlineTableRef {
    std::string stable_name;
}; // \tref{stable-name}
struct InlineTerm {
    std::string  body; // the words, backticks marking code in them
    ir::TermRole role = ir::TermRole::Term;
    // The second argument of the two macros that take one: the index entry of
    // \defnx{words}{index}, and the noun of \defnadj{adjective}{noun}.
    std::string second = {};
    std::string third  = {}; // the index entry of \defnadjx{adjective}{noun}{index}
}; // \term{x}, \defn{x}, \Fundescx{X} (issue #355); \grammarterm{x}, \fmtgrammarterm{x}, \defnx, \defnadj
struct InlinePhrase {
    ir::Phrase  phrase = ir::Phrase::ImplementationDefined;
    std::string index  = {};
    std::string name   = {}; // the second argument of \unicode{code point}{name}
}; // \impldef{index}, \ntbs{}, \ntmbs{} (issue #355), and the other fixed phrases
struct InlineKeyword {
    std::string name;
}; // \keyword{x}: a keyword of the language, named as one
struct InlineMacroName {
    std::string name;
}; // \mname{x}: the predefined macro __x__
struct InlineVerbatim {
    char        delimiter = '|';
    std::string text;
}; // \verb|x|: characters taken as they are
struct InlineMath {
    ir::Inline read; // a code inline that says `mathematics`, or an ir::MathInline
}; // $...$, and \bigoh{x}: read as the draft importer reads the same text
struct InlineTcode {
    ir::CodeText code;
}; // \tcode{...}: code with the draft's macros in it, read as the draft importer reads it
struct InlineHeader {
    ir::HeaderInline header;
}; // \libheader{x} and its kin: a library header, as the draft names one
struct InlineRange {
    ir::RangeKind kind = ir::RangeKind::HalfOpen;
    ir::CodeText  first;
    ir::CodeText  last;
}; // \range{a}{b} and its kin: the bounds are read as the draft reads a \tcode's argument
struct InlineElementName {
    ir::ElementKind element = ir::ElementKind::Effects;
}; // \returns and its kin away from the start of a line: an element's name
struct InlineIndex {
    std::string latex;
}; // \indextext{x} and the other index macros, as written
// The inlines a `\footnote{...}` holds: those of prose less the two a footnote
// cannot, a table reference and another footnote (`ir::FootnotePiece`).
using FootnoteProse = std::variant<InlineText,
                                   InlineCode,
                                   InlineRef,
                                   InlinePlaceholder,
                                   InlineOldConcept,
                                   InlineConcept,
                                   InlineTerm,
                                   InlinePhrase,
                                   InlineKeyword,
                                   InlineMacroName,
                                   InlineVerbatim,
                                   InlineRange,
                                   InlineMath,
                                   InlineHeader,
                                   InlineTcode,
                                   InlineElementName,
                                   InlineIndex>;
struct InlineFootnote {
    std::vector<FootnoteProse> content;
}; // \footnote{...}: the draft's footnote, in running text
using ProseInline = std::variant<InlineText,
                                 InlineCode,
                                 InlineRef,
                                 InlinePlaceholder,
                                 InlineOldConcept,
                                 InlineConcept,
                                 InlineTableRef,
                                 InlineTerm,
                                 InlinePhrase,
                                 InlineKeyword,
                                 InlineMacroName,
                                 InlineVerbatim,
                                 InlineRange,
                                 InlineMath,
                                 InlineHeader,
                                 InlineFootnote,
                                 InlineTcode,
                                 InlineElementName,
                                 InlineIndex>;
// The element's macro `text` begins with, `\returns`, and how long it is: an
// element's name where it does not start a docblock line.
struct ElementMacro {
    ir::ElementKind element;
    std::size_t     size;
};
std::optional<ElementMacro> element_macro_at(std::string_view text);
// Where the brace that closes a `\footnote{` is, in `words`, the text after
// that brace: braces balance, and those in a code span, in `$...$` or escaped
// with a backslash do not count. Nothing where the footnote does not end.
std::optional<std::size_t> footnote_close(std::string_view words);
using ProseParagraph = std::vector<ProseInline>;

struct Table2DRow {
    ProseParagraph header;
    ProseParagraph cell1;
    ProseParagraph cell2;
};

struct Table2D {
    std::string             stable_name;
    ProseParagraph          caption = {};
    ProseParagraph          column1 = {};
    ProseParagraph          column2 = {};
    std::vector<Table2DRow> rows    = {};
    // Set where the block opens a numbered paragraph of its own: two blank
    // decorated lines before it (ir::opens_paragraph).
    bool opens_paragraph = false;
};

// A draft flat two-column table (\libtab2): one row per entry, no row-heading
// column. This is what an enumeration's meanings table needs (issue #74) --
// \lib2dtab2 is a cross-product table (a row-heading column plus two data
// columns) and has nothing narrower to offer.
struct Table1DRow {
    ProseParagraph cell1;
    ProseParagraph cell2;
};

struct Table1D {
    std::string             stable_name;
    ProseParagraph          caption = {};
    ProseParagraph          column1 = {};
    ProseParagraph          column2 = {};
    std::vector<Table1DRow> rows    = {};
    // Set where the block opens a numbered paragraph of its own: two blank
    // decorated lines before it (ir::opens_paragraph).
    bool opens_paragraph = false;
};

struct ListItem;

// `\table{environment}[option]{caption}{label}{layout}` ... `\endtable`: any
// other table of the draft, an environment of its tables.tex with any number
// of columns (`ir::Table`, whose fields these are).
struct TableRow {
    // A cell is what an `\item` is: its prose, and the blocks written under it.
    std::vector<ListItem> cells;
    ir::TableRule         rule = ir::TableRule::None;
};

struct Table {
    std::string                environment = {};
    std::optional<std::string> option      = std::nullopt;
    std::string                stable_name = {};
    ProseParagraph             caption     = {};
    std::optional<std::string> layout      = std::nullopt;
    ir::TableRule              top         = ir::TableRule::None;
    ir::TableRule              continued   = ir::TableRule::None;
    std::vector<TableRow>      header      = {};
    std::vector<TableRow>      rows        = {};
    // Set where the block opens a numbered paragraph of its own: two blank
    // decorated lines before it (ir::opens_paragraph).
    bool opens_paragraph = false;
};

struct BodyParagraph {
    ProseParagraph text;
    bool           continuation = false;
};

struct ListItem;

struct Itemize {
    std::vector<ListItem> items;
    // Set where the block opens a numbered paragraph of its own: two blank
    // decorated lines before it (ir::opens_paragraph).
    bool opens_paragraph = false;
};

// `\formula{label}` ... `\endformula`: a displayed formula, its lines the
// mathematics as the draft writes it.
struct Formula {
    std::string label;
    std::string tex;
    // Set where the block opens a numbered paragraph of its own: two blank
    // decorated lines before it (ir::opens_paragraph).
    bool opens_paragraph = false;
};

// `\bnf{ncbnf}` ... `\endbnf`, a grammar, and `\outputblock` ...
// `\endoutputblock`, a program's output: the lines between, as the draft writes
// them.
struct EnvironmentBlock {
    std::string environment;
    std::string text;
    // Set where the block opens a numbered paragraph of its own: two blank
    // decorated lines before it (ir::opens_paragraph).
    bool opens_paragraph = false;
};

struct AuthoredCode {
    ir::CodeText code;
    // Set where the block opens a numbered paragraph of its own: two blank
    // decorated lines before it (ir::opens_paragraph).
    bool opens_paragraph = false;
};
using InformativeBlock =
    std::variant<BodyParagraph, Itemize, Table2D, Table1D, AuthoredCode, Formula, Table, EnvironmentBlock>;
using InformativeBody = std::vector<InformativeBlock>;
struct Note {
    InformativeBody body;
    // Set where the block opens a numbered paragraph of its own: two blank
    // decorated lines before it (ir::opens_paragraph).
    bool opens_paragraph = false;
    // The draft's `tailnote`, which no paragraph break follows.
    bool tail = false;
};
struct Example {
    InformativeBody body;
    // Set where the block opens a numbered paragraph of its own: two blank
    // decorated lines before it (ir::opens_paragraph).
    bool opens_paragraph = false;
    // The draft's `tailexample`, which no paragraph break follows.
    bool tail = false;
};
using BodyBlock = std::
    variant<BodyParagraph, Itemize, Table2D, Table1D, AuthoredCode, Note, Example, Formula, Table, EnvironmentBlock>;
using DescriptionBody = std::vector<BodyBlock>;

// One `\item`: its prose, and the blocks written under it, in order. A block
// is under the item when its tag is indented past the `\item` line: a
// `\codeblock` (issue #367), a list of `\item`s (issue #390), a `\formula`, a
// note, an example, a table, or a further paragraph after `\par`.
struct ListItem {
    ProseParagraph  text;
    DescriptionBody blocks = {};
};

struct Element {
    ir::ElementKind             kind = ir::ElementKind::Effects;
    DescriptionBody             body;
    int                         line     = 0;
    std::vector<ProseParagraph> coverage = {};
};

// `\covers constraints P`: coverage claimed for an element the docblock does
// not author, which `\asdraft` inherits.
struct KindCover {
    ir::ElementKind kind = ir::ElementKind::Constraints;
    ProseParagraph  claim;
    int             line = 0;
};

struct Docblock {
    std::vector<KindCover>     kind_covers;
    std::vector<Element>       elements;
    DescriptionBody            leading = {};
    Markers                    markers;
    std::optional<std::string> verbatim_synopsis;
    // Terminal exact-text override for one itemdecl code block. Multiple
    // declarations remain one payload; the parser does not guess C++ boundaries.
    std::optional<std::string> verbatim_itemdecl;
};

struct ParseResult {
    Docblock                block;
    std::vector<Diagnostic> diags;

    bool ok() const {
        return std::ranges::none_of(diags, [](const auto& d) { return d.severity == Severity::Error; });
    }
};

// Strip `//!` line decorations or a `/*! ... */` block decoration (with
// optional leading `*` per line). Lines without decoration pass through.
std::string strip_comment_decorations(std::string_view raw);

// Parse a markup block (decorated or already stripped).
ParseResult parse_docblock(std::string_view text);

} // namespace beman::specgen::grammar

#endif // BEMAN_SPECGEN_DOCBLOCK_HPP
