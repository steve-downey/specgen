// tests/beman/specgen/draft_import.test.cpp                         -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/backend/latex.hpp>
#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/ir.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <format>
#include <fstream>
#include <ranges>
#include <sstream>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using namespace beman::specgen;
using draft_import::import_sections;
using draft_import::Options;

std::string read_corpus(std::string_view name) {
    std::ifstream      in(std::string(BEMAN_SPECGEN_CORPUS_DIR) + "/standard-slices/" + std::string(name),
                          std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

bool has_diag(const draft_import::Result& r, Severity severity, std::string_view needle) {
    return std::ranges::any_of(r.diagnostics, [&](const draft_import::Diagnostic& d) {
        return d.severity == severity && d.message.find(needle) != std::string::npos;
    });
}

const ir::Section& only_section(const draft_import::Result& r) {
    REQUIRE(r.document.nodes.size() == 1);
    return std::get<ir::Section>(r.document.nodes.front());
}

const ir::SpecItem& item_at(const ir::Section& s, std::size_t i) { return std::get<ir::SpecItem>(s.children.at(i)); }

// A paragraph's words, its code inlines as their text: enough to say which
// paragraph it is.
std::string prose_of(const ir::Paragraph& p) {
    return p | std::views::transform([](const ir::Inline& piece) {
               if (const auto* text = std::get_if<ir::TextInline>(&piece))
                   return text->text;
               if (const auto* code = std::get_if<ir::CodeInline>(&piece))
                   return code->code.text;
               return std::string{};
           }) |
           std::views::join | std::ranges::to<std::string>();
}

std::string trim_copy(std::string_view s) {
    const auto is_space = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && is_space(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && is_space(s.back()))
        s.remove_suffix(1);
    return std::string(s);
}

// `\~` is the accent macro the draft writes for a tilde in code; the backend
// writes the same character as `\textasciitilde{}`.
std::string one_tilde_spelling(std::string text) {
    for (std::string::size_type at = 0; (at = text.find("\\~", at)) != std::string::npos;)
        text.replace(at, 2, "\\textasciitilde{}");
    return text;
}

// What the importer is allowed to change in a round trip: line breaks inside a
// paragraph, blank lines, `%` line joiners, comment lines, index entries
// that are not library index entries, and the spelling of a tilde in code.
// Everything else has to come back as it went in, the line-break hints inside
// code and the choice between a macro and its no-italic-correction twin
// included.
std::vector<std::string> normalize(std::string_view tex) {
    std::vector<std::string> out;
    bool                     verbatim = false;
    bool                     joining  = false; // the previous output line is a prose run
    std::istringstream       in{std::string(tex)};
    for (std::string raw; std::getline(in, raw);) {
        std::string line = trim_copy(raw);
        if (!verbatim && (line.empty() || line.starts_with('%') || line.starts_with("\\index"))) {
            joining = line.empty() && joining ? false : joining;
            continue;
        }
        if (!verbatim && line.ends_with('%'))
            line.pop_back();
        if (!verbatim)
            line = one_tilde_spelling(line);
        const bool opens =
            !verbatim && (line.starts_with("\\begin{codeblock}") || line.starts_with("\\begin{itemdecl}"));
        const bool closes = verbatim && (line.starts_with("\\end{codeblock}") || line.starts_with("\\end{itemdecl}"));
        if (verbatim || opens || closes) {
            out.push_back(verbatim && !closes ? raw.substr(0, raw.find_last_not_of(" \t") + 1) : line);
            verbatim = !closes && (verbatim || opens);
            joining  = false;
            continue;
        }
        const bool structural =
            line.starts_with("\\begin{") || line.starts_with("\\end{") || line.starts_with("\\pnum") ||
            line.starts_with("\\rSec") ||
            (line.size() > 1 && line.front() == '\\' && ir::element_from_name(line.substr(1)).has_value());
        if (structural) {
            out.push_back(line);
            joining = false;
            continue;
        }
        if (joining)
            out.back() += ' ' + line;
        else
            out.push_back(line);
        joining = true;
    }
    return out;
}

} // namespace

TEST_CASE("draft_import - a subclause with its subsections, items, and index entries") {
    constexpr std::string_view tex = R"(\rSec2[demo]{Demo}

\rSec3[demo.ctor]{Constructors}

\indexlibraryctor{demo}%
\begin{itemdecl}
demo() noexcept;
demo(nullptr_t) noexcept;
\end{itemdecl}

\begin{itemdescr}
\pnum
\ensures
\tcode{*this} has no target object.
\end{itemdescr}

\rSec3[demo.other]{Other}
\pnum
Text.
\rSec2[next]{Next}
)";
    const auto                 r   = import_sections(tex, Options{{"demo"}});
    CHECK(r.diagnostics.empty());
    const auto& demo = only_section(r);
    CHECK(demo.stable_name == "demo");
    CHECK(demo.title == "Demo");
    REQUIRE(demo.children.size() == 2);

    const auto& ctor = std::get<ir::Section>(demo.children[0]);
    CHECK(ctor.stable_name == "demo.ctor");
    REQUIRE(ctor.children.size() == 1);
    const auto& item = item_at(ctor, 0);
    REQUIRE(item.decl.signatures.size() == 2);
    CHECK(item.decl.signatures[0].text == "demo() noexcept;");
    CHECK(item.decl.signatures[1].text == "demo(nullptr_t) noexcept;");
    REQUIRE(item.decl.index.size() == 1);
    CHECK(item.decl.index[0].kind == ir::IndexKind::Constructor);
    CHECK(item.decl.index[0].name == "demo");
    REQUIRE(item.descr.elements.size() == 1);
    CHECK(item.descr.elements[0].kind == ir::ElementKind::Ensures);

    const auto& other = std::get<ir::Section>(demo.children[1]);
    CHECK(other.stable_name == "demo.other");
}

TEST_CASE("draft_import - a specialization's constructor and destructor are of the class's name") {
    // The draft indexes them by the specialization; the declarations a
    // header makes are named by the class, and items pair by name.
    constexpr std::string_view tex = R"(\rSec2[demo.void]{Specialization}

\indexlibraryctor{demo<void>}%
\begin{itemdecl}
demo() noexcept;
\end{itemdecl}

\begin{itemdescr}
\pnum
\ensures
Nothing.
\end{itemdescr}

\indexlibrarydtor{demo<void>}%
\begin{itemdecl}
~demo();
\end{itemdecl}

\begin{itemdescr}
\pnum
\effects
None.
\end{itemdescr}

\indexlibrarymember{swap}{demo<void>}%
\begin{itemdecl}
void swap(demo&);
\end{itemdecl}

\begin{itemdescr}
\pnum
\effects
None.
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"demo.void"}});
    CHECK(r.diagnostics.empty());
    const auto& section = only_section(r);
    REQUIRE(section.children.size() == 3);
    CHECK(item_at(section, 0).decl.index[0].name == "demo<void>");
    CHECK(item_at(section, 0).decl.entities == std::vector<std::string>{"demo"});
    CHECK(item_at(section, 1).decl.entities == std::vector<std::string>{"~demo"});
    CHECK(item_at(section, 2).decl.entities == std::vector<std::string>{"swap"});
}

TEST_CASE("draft_import - a name the source lacks is an error and adds no node") {
    const auto r = import_sections("\\rSec2[a]{A}\n", Options{{"missing", "a"}});
    CHECK(has_diag(r, Severity::Error, "no subclause"));
    REQUIRE(r.document.nodes.size() == 1);
    CHECK(std::get<ir::Section>(r.document.nodes.front()).stable_name == "a");
}

TEST_CASE("draft_import - inline macros become inline kinds") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
Meets \oldconcept{Destructible} for \cv{}\tcode{\&} and \placeholder{ref}, see \iref{y} and \libconcept{c};
\tcode{\exposid{is-callable-from}<VT>} and \exposid{z} and \seebelow.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& item = item_at(only_section(r), 0);
    REQUIRE(item.descr.leading.size() == 1);
    const auto& para = std::get<ir::BodyParagraph>(item.descr.leading.front()).text;
    CHECK(std::get<ir::OldConceptRef>(para[1]).name == "Destructible");
    CHECK(std::get<ir::PlaceholderInline>(para[3]).text == "cv");
    const auto& amp = std::get<ir::CodeInline>(para[4]).code;
    CHECK(amp.text == "&");
    CHECK(std::get<ir::PlaceholderInline>(para[6]).text == "ref");
    CHECK(std::get<ir::RefInline>(para[8]) == ir::RefInline{"y"});
    CHECK(std::get<ir::ConceptRef>(para[10]) == ir::ConceptRef{"c"});
    const auto& expos = std::get<ir::CodeInline>(para[12]).code;
    CHECK(expos.text == "is-callable-from<VT>");
    REQUIRE(expos.spans.size() == 1);
    CHECK(expos.spans[0].kind == ir::SpanKind::ExposId);
    CHECK(expos.spans[0].end == 16);
    const auto& bare = std::get<ir::CodeInline>(para[14]).code;
    CHECK(bare.spans.size() == 1);
    CHECK(bare.spans[0].kind == ir::SpanKind::ExposId);
    CHECK(std::get<ir::CodeInline>(para[16]).code.spans[0].kind == ir::SpanKind::SeeBelow);
}

TEST_CASE("draft_import - a bare \\ref, an exposition-only concept and a cv-qualifier placeholder are kinds") {
    // Each is the kind its nearest relative already imports to, with the one thing
    // that tells them apart: `\ref` is `\iref` without the parentheses, `\exposconcept`
    // a concept that is exposition-only, `\cvqual` a placeholder for cv-qualifiers.
    // None is reported, and the LaTeX backend writes each macro back as it was read.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
Within subclause~\ref{y}, a type that satisfies \exposconcept{constexpr-param} for some \cvqual{cv2}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    REQUIRE(para.size() == 7);
    CHECK(std::get<ir::RefInline>(para[1]) == ir::RefInline{.stable_name = "y", .bare = true});
    CHECK(std::get<ir::ConceptRef>(para[3]) == ir::ConceptRef{.name = "constexpr-param", .exposition = true});
    CHECK(std::get<ir::PlaceholderInline>(para[5]) == ir::PlaceholderInline{.text = "cv2", .cv_qualifier = true});
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains(
        "Within subclause~\\ref{y}, a type that satisfies \\exposconcept{constexpr-param} for some \\cvqual{cv2}."));
}

// A concept the draft names in code is a span of its own, its use and its
// definition apart, in a listing and in a \tcode alike (issue #539).
TEST_CASE("draft_import - a concept marked in code is a concept span") {
    constexpr std::string_view tex  = R"(\rSec3[x]{X}
\begin{itemdecl}
template<class T>
  concept @\deflibconcept{same_as}@ = @\libconcept{copyable}@<T>;
\end{itemdecl}
\begin{itemdescr}
\pnum
\tcode{\libconcept{same_as}<T, U>} holds.
\end{itemdescr}
)";
    const auto                 r    = import_sections(tex, Options{{"x"}});
    const auto&                item = item_at(only_section(r), 0);
    const auto&                sig  = item.decl.signatures.at(0);
    CHECK(sig.text == "template<class T>\n  concept same_as = copyable<T>;");
    REQUIRE(sig.spans.size() == 2);
    CHECK(sig.spans[0].kind == ir::SpanKind::ConceptDefinition);
    CHECK(sig.spans[1].kind == ir::SpanKind::ConceptName);
    CHECK(sig.text.substr(sig.spans[1].begin, sig.spans[1].end - sig.spans[1].begin) == "copyable");
}

// A macro a synopsis specifies is a span of its own (issue #494).
TEST_CASE("draft_import - a macro marked in code is a macro span") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\begin{itemdecl}
#define @\libmacro{errno}@ 0
\end{itemdecl}
\begin{itemdescr}
\pnum
Expands to zero.
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    const auto&                sig = item_at(only_section(r), 0).decl.signatures.at(0);
    CHECK(sig.text == "#define errno 0");
    REQUIRE(sig.spans.size() == 1);
    CHECK(sig.spans[0].kind == ir::SpanKind::Macro);
    CHECK(sig.text.substr(sig.spans[0].begin, sig.spans[0].end - sig.spans[0].begin) == "errno");
}

TEST_CASE("draft_import - a keyword named in prose is code that is one keyword span") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\begin{itemdecl}
void f();
\end{itemdecl}
\begin{itemdescr}
\pnum
\remarks
The expression inside \keyword{explicit} is \keyword{true}.
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& text = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.elements.at(0).body.at(0)).text;
    REQUIRE(text.size() == 5);
    const auto& code = std::get<ir::CodeInline>(text[1]).code;
    CHECK(code.text == "explicit");
    CHECK(code.spans == std::vector{ir::Span{0, 8, ir::SpanKind::Keyword, "explicit"}});
    CHECK(std::get<ir::CodeInline>(text[3]).code.spans.at(0).kind == ir::SpanKind::Keyword);
}

TEST_CASE("draft_import - an exposition-only concept in code is a span of its own kind") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\begin{itemdecl}
template<@\exposconcept{simd-integral}@ I> void f(I);
\end{itemdecl}
\begin{itemdescr}
\pnum
\constraints
\tcode{\exposconcept{different-from}<P, pair>} is \tcode{true}, and
\tcode{\exposconceptx{explicitly-convert\-ible-to}{explicitly-convertible-to}<T>} is modeled.
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& item = item_at(only_section(r), 0);
    const auto& decl = item.decl.signatures.at(0);
    CHECK(decl.text == "template<simd-integral I> void f(I);");
    CHECK(decl.spans == std::vector{ir::Span{9, 22, ir::SpanKind::ExposConcept, "simd-integral"}});
    const auto& text = std::get<ir::BodyParagraph>(item.descr.elements.at(0).body.at(0)).text;
    const auto& code = std::get<ir::CodeInline>(text.at(0)).code;
    CHECK(code.text == "different-from<P, pair>");
    CHECK(code.spans == std::vector{ir::Span{0, 14, ir::SpanKind::ExposConcept, "different-from"}});
    // The name is the second argument; the first is how it is set.
    const auto& set = std::get<ir::CodeInline>(text.at(4)).code;
    CHECK(set.text == "explicitly-convertible-to<T>");
    CHECK(set.spans == std::vector{ir::Span{0, 25, ir::SpanKind::ExposConcept, "explicitly-convertible-to"}});
}

TEST_CASE("draft_import - escapes in a listing become spans, and an unknown escape stays the author's") {
    constexpr std::string_view tex  = R"(\rSec3[x]{X}
\begin{itemdecl}
template<class VT> static constexpr bool @\exposid{is-callable-from}@ = @\seebelow@; // \expos
void f() @\cv{}@ @\added{x}@; // \ref{y}
\end{itemdecl}
)";
    const auto                 r    = import_sections(tex, Options{{"x"}});
    const auto&                sigs = item_at(only_section(r), 0).decl.signatures;
    REQUIRE(sigs.size() == 2);
    REQUIRE(sigs[0].spans.size() == 2);
    CHECK(sigs[0].spans[0].kind == ir::SpanKind::ExposId);
    CHECK(sigs[0].spans[1].kind == ir::SpanKind::SeeBelow);
    // The exposition-only comment reads as the words a generated synopsis has (issue #353).
    CHECK(sigs[0].text.ends_with("; // exposition only"));
    REQUIRE(sigs[1].spans.size() == 2);
    CHECK(sigs[1].spans[0].kind == ir::SpanKind::Placeholder);
    CHECK(sigs[1].spans[0].payload == "cv");
    CHECK(sigs[1].text.find("@\\added{x}@") != std::string::npos);
    CHECK(sigs[1].spans[1].kind == ir::SpanKind::Ref);
    CHECK(sigs[1].spans[1].payload == "y");
}

TEST_CASE("draft_import - mathematics in a listing's escape is the spans it is in a \\tcode") {
    const ir::CodeText listing = draft_import::parse_listing("get<@$i$@>(T@$_i$@, @$\\dotsc$@, @$\\rho$@)");
    const auto         coded   = draft_import::parse_code_argument("get<$i$>(T$_i$, $\\dotsc$, $\\rho$)");
    REQUIRE(coded);
    CHECK(listing.text == "get<i>(T_i, ..., \\rho)");
    CHECK(listing.text == coded->text);
    CHECK(listing.spans == coded->spans);
    REQUIRE(listing.spans.size() == 4);
    CHECK(listing.spans[0].kind == ir::SpanKind::MathVariable);
    CHECK(listing.spans[1].kind == ir::SpanKind::Subscript);
    CHECK(listing.spans[2].kind == ir::SpanKind::Ellipsis);
    CHECK(listing.spans[3].kind == ir::SpanKind::Math);
    // Mathematics that does not close stays the author's own escape.
    CHECK(draft_import::parse_listing("f(@$i@)").text == "f(@$i@)");
    CHECK(draft_import::parse_listing("f(@$i@)").spans.empty());
}

TEST_CASE("draft_import - an escaped ampersand, percent or hash in prose is the character") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
R\&D, 50\% of it, item \#1, and \{ as written.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.at(0)).text;
    CHECK(std::get<ir::TextInline>(para.at(0)).text == "R&D, 50% of it, item #1, and \\{ as written.");
}

TEST_CASE("draft_import - only the macro \\expos in a listing is the words exposition only") {
    const auto code = draft_import::parse_listing("int a; // \\expos\nint b; // \\expos.\nint c; // \\exposition\n");
    CHECK(code.text == "int a; // exposition only\nint b; // exposition only.\nint c; // \\exposition\n");
}

// Issue #513: the one reading of a typed listing that the differ, inheritance
// and the draft edit share.
TEST_CASE("draft_import - a typed listing is read for its escapes, a backslash macro among them") {
    const ir::CodeText cv = draft_import::read_typed_listing(ir::CodeText{.text = "R f() @\\cv{}@;", .spans = {}});
    CHECK(cv == draft_import::parse_listing("R f() @\\cv{}@;"));

    const ir::CodeText ref =
        draft_import::read_typed_listing(ir::CodeText{.text = "// \\ref{x}\nclass x;", .spans = {}});
    CHECK(ref == draft_import::parse_listing("// \\ref{x}\nclass x;"));
    CHECK_FALSE(ref.spans.empty());
}

TEST_CASE("draft_import - a listing with spans, or nothing to read, is taken as it is") {
    const ir::CodeText plain{.text = "class x;", .spans = {}};
    CHECK(draft_import::read_typed_listing(plain) == plain);

    const ir::CodeText spanned{.text = "// \\ref{x}", .spans = {{3, 10, ir::SpanKind::LibraryIndex, ""}}};
    CHECK(draft_import::read_typed_listing(spanned) == spanned);
}

TEST_CASE("draft_import - elements, Equivalent to, lists, notes, and continuations") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\begin{itemdecl}
void f();
\end{itemdecl}
\begin{itemdescr}
\pnum
\effects
Equivalent to:
\begin{codeblock}
return f();
\end{codeblock}

\pnum
\returns
If
\begin{itemize}
\item
a, or
\item
b,
\end{itemize}
then \tcode{x}.
\begin{note}
Careful.
\end{note}
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& descr = item_at(only_section(r), 0).descr;
    REQUIRE(descr.elements.size() == 2);
    CHECK(descr.elements[0].kind == ir::ElementKind::Effects);
    REQUIRE(descr.elements[0].body.size() == 1);
    CHECK(std::get<ir::EquivalentTo>(descr.elements[0].body[0]).code.text == "return f();");

    const auto& returns = descr.elements[1].body;
    REQUIRE(returns.size() == 4);
    CHECK_FALSE(std::get<ir::BodyParagraph>(returns[0]).continuation);
    CHECK(std::get<ir::Itemize>(returns[1]).items.size() == 2);
    CHECK(std::get<ir::BodyParagraph>(returns[2]).continuation);
    CHECK(std::holds_alternative<ir::Note>(returns[3]));
}

TEST_CASE("draft_import - a synopsis names the one class it declares") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\begin{codeblock}
namespace std {
  template<class R, class... ArgTypes>
  class demo<R(ArgTypes...)> {
  public:
    demo() noexcept;
  };
}
\end{codeblock}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    const auto&                syn = std::get<ir::Synopsis>(only_section(r).children.at(0));
    CHECK(syn.name == "demo");
    CHECK(syn.code.text.starts_with("namespace std {"));
}

TEST_CASE("draft_import - what the IR has no kind for is kept as raw LaTeX and reported") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
A \textsc{thing} costs $\cedef n$.
\begin{tokens}
foo
\end{tokens}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(has_diag(r, Severity::Warning, "\\textsc has no IR kind"));
    CHECK(has_diag(r, Severity::Warning, "mathematics holding \\cedef is kept as raw LaTeX"));
    CHECK(has_diag(r, Severity::Warning, "tokens environment"));
    for (const auto& d : r.diagnostics)
        CHECK(d.section == "x");
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    CHECK(std::holds_alternative<ir::RawInline>(para[1]));
    CHECK(std::get<ir::RawInline>(para[1]).latex == "\\textsc{thing}");
}

TEST_CASE("draft_import - a range macro is a range, and one with a bound it cannot read stays raw") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
In \range{result - $N$}{result}, \crange{a}{b}, \brange{a}{b}, \orange{a}{b} and \countedrange{p}{n}; not \range{\frac{1}{2}}{b}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    REQUIRE(para.size() == 13);
    const auto& half = std::get<ir::RangeInline>(para.at(1));
    CHECK(half.kind == ir::RangeKind::HalfOpen);
    CHECK(half.first.text == "result - N");
    CHECK(half.first.spans == std::vector{ir::Span{9, 10, ir::SpanKind::MathVariable, "N"}});
    CHECK(half.last.text == "result");
    CHECK(std::get<ir::RangeInline>(para.at(3)).kind == ir::RangeKind::Closed);
    CHECK(std::get<ir::RangeInline>(para.at(5)).kind == ir::RangeKind::OpenClosed);
    CHECK(std::get<ir::RangeInline>(para.at(7)).kind == ir::RangeKind::Open);
    CHECK(std::get<ir::RangeInline>(para.at(9)).kind == ir::RangeKind::Counted);
    CHECK(std::get<ir::RawInline>(para.at(11)).latex == "\\range{\\frac{1}{2}}{b}");

    const std::string rendered = backend::latex::render_to_string(r.document);
    CHECK(rendered.contains("In \\range{result - $N$}{result}, \\crange{a}{b}, \\brange{a}{b}, \\orange{a}{b} and "
                            "\\countedrange{p}{n}; not \\range{\\frac{1}{2}}{b}."));
}

TEST_CASE("draft_import - a grammar term, an indexed definition and an adjective definition are terms") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
A \grammarterm{type-id}, a \fmtgrammarterm{width}, the \defnx{contained value}{contained value!\idxcode{optional}} and a \defnadj{contiguous}{container}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    REQUIRE(para.size() == 9);
    CHECK(std::get<ir::TermInline>(para.at(1)) == ir::TermInline{{ir::TextInline{"type-id"}}, ir::TermRole::Grammar});
    CHECK(std::get<ir::TermInline>(para.at(3)).role == ir::TermRole::FormatGrammar);
    CHECK(std::get<ir::TermInline>(para.at(5)).role == ir::TermRole::Definition);
    CHECK(std::get<ir::TermInline>(para.at(5)).index == "contained value!\\idxcode{optional}");
    CHECK(std::get<ir::TermInline>(para.at(7)) ==
          ir::adjective_definition(ir::TextInline{"contiguous"}, {ir::TextInline{"container"}}));

    const std::string rendered = backend::latex::render_to_string(r.document);
    CHECK(rendered.contains("A \\grammarterm{type-id}, a \\fmtgrammarterm{width}, the \\defnx{contained "
                            "value}{contained value!\\idxcode{optional}} and a \\defnadj{contiguous}{container}."));
}

TEST_CASE("draft_import - mathematics every backend can set is mathematics, and the rest stays raw") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
At most $N \log N$ steps for $i$, or \bigoh{\tcode{last - first}}; not $\state{x}{i}$.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(has_diag(r, Severity::Warning, "mathematics holding \\state is kept as raw LaTeX"));
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    REQUIRE(para.size() == 9);
    CHECK(std::get<ir::MathInline>(para.at(1)) == ir::MathInline{"N \\log N"});
    CHECK(std::get<ir::CodeInline>(para.at(3)).mathematics);
    CHECK(std::get<ir::MathInline>(para.at(5)) ==
          ir::MathInline{.tex = "\\bigoh{\\tcode{last - first}}", .bare = true});
    CHECK(std::get<ir::RawInline>(para.at(7)).latex == "$\\state{x}{i}$");

    const std::string rendered = backend::latex::render_to_string(r.document);
    CHECK(rendered.contains(
        "At most $N \\log N$ steps for $i$, or \\bigoh{\\tcode{last - first}}; not $\\state{x}{i}$."));
}

TEST_CASE("draft_import - a header named in prose is a header, and comes back as written") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
The header \libheaderdef{vector}, \libheader{new}, \libheaderref{array}, \libdeprheaderref{strstream},
\libheaderrefx{assert.h}{support.c.headers} and \libnoheader{ciso646}; not \libheaderx{a}{b}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(has_diag(r, Severity::Warning, "\\libheaderx has no IR kind"));
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    CHECK(std::get<ir::HeaderInline>(para.at(1)) == ir::HeaderInline{"vector", ir::HeaderRole::Defined, ""});
    CHECK(std::get<ir::HeaderInline>(para.at(3)) == ir::HeaderInline{"new", ir::HeaderRole::Named, ""});
    CHECK(std::get<ir::HeaderInline>(para.at(5)) == ir::HeaderInline{"array", ir::HeaderRole::Named, "array.syn"});
    CHECK(std::get<ir::HeaderInline>(para.at(7)).ref == "depr.strstream.syn");
    CHECK(std::get<ir::HeaderInline>(para.at(9)).ref == "support.c.headers");
    CHECK(std::get<ir::HeaderInline>(para.at(11)).role == ir::HeaderRole::Absent);

    const std::string rendered = backend::latex::render_to_string(r.document);
    CHECK(rendered.contains(
        "The header \\libheaderdef{vector}, \\libheader{new}, \\libheaderref{array}, \\libdeprheaderref{strstream}, "
        "\\libheaderrefx{assert.h}{support.c.headers} and \\libnoheader{ciso646}; not \\libheaderx{a}{b}."));
}

TEST_CASE("draft_import - a term and a fixed phrase are inline kinds, and come back as written") {
    // Issue #355, from [expected.bad] and [expected.object.general].
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
An \impldef{return value of \tcode{what}} \ntbs{}, a \term{valid value type for \tcode{expected}}, the \Fundescx{Effects}, \defn{a term}, \ntmbs, and \term{a \placeholder{p}}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(has_diag(r, Severity::Warning, "\\term holds what a term cannot"));
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    CHECK(std::get<ir::PhraseInline>(para.at(1)) ==
          ir::PhraseInline{ir::Phrase::ImplementationDefined, "return value of \\tcode{what}"});
    CHECK(std::get<ir::PhraseInline>(para.at(3)).phrase == ir::Phrase::Ntbs);
    const auto& term = std::get<ir::TermInline>(para.at(5));
    REQUIRE(term.content.size() == 2);
    CHECK(std::get<ir::TextInline>(term.content[0]).text == "valid value type for ");
    CHECK(std::get<ir::CodeInline>(term.content[1]).code.text == "expected");
    CHECK(std::get<ir::TermInline>(para.at(7)).role == ir::TermRole::ElementName);
    CHECK(std::get<ir::TermInline>(para.at(9)).role == ir::TermRole::Definition);
    CHECK(std::get<ir::PhraseInline>(para.at(11)).phrase == ir::Phrase::Ntmbs);

    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains("An \\impldef{return value of \\tcode{what}} \\ntbs{}, a \\term{valid value type for "
                            "\\tcode{expected}}, the \\Fundescx{Effects}, \\defn{a term}, \\ntmbs, and "
                            "\\term{a \\placeholder{p}}."));
}

TEST_CASE("draft_import - words the draft only sets in italics are a term of that role") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
Has the property \textit{p}, or \textit{algorithm\tcode{_copy}}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    const auto& p    = std::get<ir::TermInline>(para.at(1));
    CHECK(p.role == ir::TermRole::Italic);
    CHECK(std::get<ir::TextInline>(p.content.front()).text == "p");
    CHECK(std::get<ir::TermInline>(para.at(3)).content.size() == 2);
    CHECK(backend::latex::render_to_string(r.document)
              .contains("Has the property \\textit{p}, or \\textit{algorithm\\tcode{_copy}}."));
}

TEST_CASE("draft_import - the elements [structure.specifications] does not list are elements") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\begin{itemdecl}
void* f();
\end{itemdecl}
\begin{itemdescr}
\pnum
\required
Return a non-null pointer.

\pnum
\default
Loops.

\pnum
\ctype \tcode{Ptr}.
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& descr = item_at(only_section(r), 0).descr;
    REQUIRE(descr.elements.size() == 3);
    CHECK(descr.elements.at(0).kind == ir::ElementKind::Required);
    CHECK(descr.elements.at(1).kind == ir::ElementKind::Default);
    CHECK(descr.elements.at(2).kind == ir::ElementKind::Type);
    const std::string rendered = backend::latex::render_to_string(r.document);
    CHECK(rendered.contains("\\required\n"));
    CHECK(rendered.contains("\\default\n"));
    CHECK(rendered.contains("\\ctype\n"));
}

TEST_CASE("draft_import - the C++ name, a reference to ISO C and a citation are fixed phrases") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
A \Cpp{} program, as \Cpp, cites\supercite{blas1}.
\xrefc{7.24.6}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    CHECK(std::get<ir::PhraseInline>(para.at(1)) == ir::PhraseInline{ir::Phrase::Cpp});
    CHECK(std::get<ir::PhraseInline>(para.at(3)) == ir::PhraseInline{ir::Phrase::Cpp, {}, true});
    CHECK(std::get<ir::PhraseInline>(para.at(5)) == ir::PhraseInline{ir::Phrase::Citation, "blas1"});
    CHECK(std::get<ir::PhraseInline>(para.at(7)) == ir::PhraseInline{ir::Phrase::IsoC, "7.24.6"});
    // The argument such a phrase prints is wording.
    CHECK(std::get<ir::PhraseInline>(ir::without_typesetting(ir::PlainInline{std::get<ir::PhraseInline>(para.at(7))}))
              .index == "7.24.6");
    const std::string rendered = backend::latex::render_to_string(r.document);
    CHECK(rendered.contains("A \\Cpp{} program, as \\Cpp, cites\\supercite{blas1}."));
    CHECK(rendered.contains("\\xrefc{7.24.6}"));
}

TEST_CASE("draft_import - the corpus slices round-trip through the LaTeX backend") {
    for (const auto& [file, section] : {std::pair{"func.wrap.move.slice", "func.wrap.move"},
                                        std::pair{"func.wrap.ref.slice", "func.wrap.ref"},
                                        std::pair{"optional.ctor.slice", "optional.ctor"},
                                        std::pair{"optional.assign.slice", "optional.assign"}}) {
        CAPTURE(file);
        const std::string source = read_corpus(file);
        REQUIRE_FALSE(source.empty());
        const auto r = import_sections(source, Options{{section}});
        REQUIRE_FALSE(std::ranges::any_of(r.diagnostics, [](const auto& d) { return d.severity == Severity::Error; }));
        const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
        const auto        want     = normalize(source);
        const auto        got      = normalize(rendered);
        // Compare in step and stop at the first difference, so a mismatch
        // names the line rather than only the count.
        const auto [g, w] = std::ranges::mismatch(got, want);
        if (g != got.end() && w != want.end()) {
            CHECK(*g == *w);
        }
        CHECK(got.size() == want.size());
    }
}

TEST_CASE("draft_import - a library table, and a reference to it") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\begin{itemdecl}
void f();
\end{itemdecl}
\begin{itemdescr}
\pnum
\effects
See \tref{x.tab}.
\begin{lib2dtab2}{\tcode{f} effects}{x.tab}
{\tcode{a} is set}
{\tcode{a} is not set}

\rowhdr{\tcode{b} is set} &
assigns \& more &
no effect \\
\rowsep

\rowhdr{\tcode{b} is not set} &
destroys it &
creates it \\
\end{lib2dtab2}
\begin{libtab2}{names}{x.flat}{lp{4.5in}}{Name}{Meaning}
\tcode{one} & first \\ \rowsep
\tcode{two} & second \\
\end{libtab2}
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& body = item_at(only_section(r), 0).descr.elements.at(0).body;
    REQUIRE(body.size() == 3);
    const auto& ref = std::get<ir::BodyParagraph>(body[0]).text;
    CHECK(std::get<ir::TableRef>(ref[1]).stable_name == "x.tab");

    const auto& grid = std::get<ir::Table2D>(body[1]);
    CHECK(grid.stable_name == "x.tab");
    REQUIRE(grid.rows.size() == 2);
    CHECK(std::get<ir::CodeInline>(grid.rows[0].header[0]).code.text == "b");
    // A cell's `&` is plain text again: the LaTeX backend escapes it.
    CHECK(std::get<ir::TextInline>(grid.rows[0].cell1[0]).text == "assigns & more");
    CHECK(std::get<ir::TextInline>(grid.rows[1].cell2[0]).text == "creates it");

    const auto& flat = std::get<ir::Table1D>(body[2]);
    CHECK(flat.stable_name == "x.flat");
    REQUIRE(flat.rows.size() == 2);
    CHECK(std::get<ir::TextInline>(flat.rows[1].cell2[0]).text == "second");
}

TEST_CASE("draft_import - a placeholder in \\tcode keeps its \\tcode when written back") {
    // `\exposid` and `\seebelow` set the code font themselves, so the LaTeX backend
    // writes a code run that is one of them bare. `\placeholder` sets italic, and the
    // draft's `\tcode{\placeholder{x}}` is monospace italic: it is written as read.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
Within, \tcode{\placeholder{call-args}} is a pack and \exposid{z} is not.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    REQUIRE(r.diagnostics.empty());
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains("\\tcode{\\placeholder{call-args}} is a pack and \\exposid{z} is not"));
}

TEST_CASE("draft_import - \\cvqual and \\opt in code are spans, in a \\tcode and in a listing") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
Of the form \tcode{R(G::*)(A...) \cvqual{cv2} \opt{\&} noexcept(E)}, as in:
\begin{codeblock}
is_convertible_v<int @\cv{}@&, int @\cvqual{cv2}@&> @\opt{noexcept}@
\end{codeblock}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    const auto& code    = std::get<ir::CodeInline>(std::get<ir::BodyParagraph>(leading.at(0)).text.at(1)).code;
    CHECK(code.text == "R(G::*)(A...) cv2 & noexcept(E)");
    REQUIRE(code.spans.size() == 2);
    CHECK(code.spans[0] == ir::Span{14, 17, ir::SpanKind::CvQualifier, "cv2"});
    // The span covers the code that may be absent, with its escape resolved.
    CHECK(code.spans[1] == ir::Span{18, 19, ir::SpanKind::Optional, ""});
    const auto& listing = std::get<ir::AuthoredCode>(leading.at(1)).code;
    CHECK(listing.text == "is_convertible_v<int cv&, int cv2&> noexcept");
    REQUIRE(listing.spans.size() == 3);
    CHECK(listing.spans[1] == ir::Span{30, 33, ir::SpanKind::CvQualifier, "cv2"});
    CHECK(listing.spans[2] == ir::Span{36, 44, ir::SpanKind::Optional, ""});
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains("Of the form \\tcode{R(G::*)(A...) \\cvqual{cv2} \\opt{\\&} noexcept(E)}, as in:"));
    CHECK(rendered.contains("is_convertible_v<int @\\cv{}@&, int @\\cvqual{cv2}@&> @\\opt{noexcept}@\n"));
}

TEST_CASE("draft_import - a span says which form of its macro the draft wrote, where the context would not") {
    // The draft has a no-italic-correction twin of each italic macro and chooses by
    // hand. The plain form is what this tool writes, in a \tcode and in a listing
    // alike (issue #341), so the twin is what is recorded, and the wording comes back
    // out as the draft spells it (issue #306).
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
The type \tcode{R(*)(\exposidnc{B}, \exposid{c}) noexcept(\placeholdernc{noex})}, and \exposidnc{z}, \placeholdernc{p}, \exposconceptnc{k} and \seebelownc.
\begin{codeblock}
bool @\exposid{a}@ = @\exposidnc{b}@(@\placeholdernc{noex}@, @\placeholder{q}@) @\seebelownc@;
\end{codeblock}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    const auto& para    = std::get<ir::BodyParagraph>(leading.at(0)).text;
    const auto& code    = std::get<ir::CodeInline>(para.at(1)).code;
    REQUIRE(code.spans.size() == 3);
    CHECK(code.spans[0].no_correction == std::optional<bool>{true});
    CHECK(code.spans[1].no_correction == std::nullopt);
    CHECK(code.spans[2].no_correction == std::optional<bool>{true});
    CHECK(std::get<ir::CodeInline>(para.at(3)).code.spans.at(0).no_correction == std::optional<bool>{true});
    CHECK(std::get<ir::PlaceholderInline>(para.at(5)).no_correction);
    CHECK(std::get<ir::ConceptRef>(para.at(7)) ==
          ir::ConceptRef{.name = "k", .exposition = true, .no_correction = true});
    CHECK(std::get<ir::CodeInline>(para.at(9)).code.spans.at(0).no_correction == std::optional<bool>{true});
    const auto& listing = std::get<ir::AuthoredCode>(leading.at(1)).code;
    REQUIRE(listing.spans.size() == 5);
    CHECK(listing.spans[0].no_correction == std::nullopt);
    CHECK(listing.spans[1].no_correction == std::optional<bool>{true});
    CHECK(listing.spans[2].no_correction == std::optional<bool>{true});
    CHECK(listing.spans[3].no_correction == std::nullopt);
    CHECK(listing.spans[4].no_correction == std::optional<bool>{true});

    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(
        rendered.contains("The type \\tcode{R(*)(\\exposidnc{B}, \\exposid{c}) noexcept(\\placeholdernc{noex})}, and "
                          "\\exposidnc{z}, \\placeholdernc{p}, \\exposconceptnc{k} and \\seebelownc."));
    CHECK(rendered.contains("bool @\\exposid{a}@ = @\\exposidnc{b}@(@\\placeholdernc{noex}@, @\\placeholder{q}@) "
                            "@\\seebelownc@;\n"));
}

TEST_CASE("draft_import - a line-break hint in code is kept beside the text, and written back where it was") {
    // The hint is not code, so the text and a span's name are clean; and it is not
    // dropped, so the LaTeX comes back as the draft has it (issue #306). The spaces
    // after `\newline` are TeX's to discard and are not code either.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
With \tcode{std::forward<Args>\brk{}(args)...}, \tcode{ilist, std::for\-ward<Args>(args)...},
\tcode{remove_cvref_t<ArgTypes>::\newline
value...}, \exposid{bound-en\-tity}, \exposid{bound-\brk{}entity} and \tcode{x.\exposid{thunk-\brk ptr}}.
\begin{codeblock}
R (*@\exposid{thunk-\brk{}ptr}@)(int);
\end{codeblock}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    const auto& para    = std::get<ir::BodyParagraph>(leading.at(0)).text;
    const auto  code_at = [&](std::size_t i) -> const ir::CodeText& {
        return std::get<ir::CodeInline>(para.at(i)).code;
    };
    using Hints = std::vector<ir::LayoutHint>;
    CHECK(code_at(1).text == "std::forward<Args>(args)...");
    CHECK(code_at(1).hints == Hints{{18, ir::LayoutHintKind::Break, true}});
    CHECK(code_at(3).text == "ilist, std::forward<Args>(args)...");
    CHECK(code_at(3).hints == Hints{{15, ir::LayoutHintKind::Hyphen}});
    CHECK(code_at(5).text == "remove_cvref_t<ArgTypes>::value...");
    CHECK(code_at(5).hints == Hints{{26, ir::LayoutHintKind::NewLine}});
    CHECK(code_at(7).text == "bound-entity");
    CHECK(code_at(7).spans.at(0).payload == "bound-entity");
    CHECK(code_at(7).hints == Hints{{8, ir::LayoutHintKind::Hyphen}});
    CHECK(code_at(9).hints == Hints{{6, ir::LayoutHintKind::Break, true}});
    CHECK(code_at(11).text == "x.thunk-ptr");
    CHECK(code_at(11).spans.at(0) == ir::Span{2, 11, ir::SpanKind::ExposId, "thunk-ptr"});
    CHECK(code_at(11).hints == Hints{{8, ir::LayoutHintKind::Break}});
    const auto& listing = std::get<ir::AuthoredCode>(leading.at(1)).code;
    CHECK(listing.text == "R (*thunk-ptr)(int);");
    CHECK(listing.spans.at(0) == ir::Span{4, 13, ir::SpanKind::ExposId, "thunk-ptr"});
    CHECK(listing.hints == Hints{{10, ir::LayoutHintKind::Break, true}});

    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains(
        "With \\tcode{std::forward<Args>\\brk{}(args)...}, \\tcode{ilist, std::for\\-ward<Args>(args)...}, "
        "\\tcode{remove_cvref_t<ArgTypes>::\\newline value...}, \\exposid{bound-en\\-tity}, "
        "\\exposid{bound-\\brk{}entity} and \\tcode{x.\\exposid{thunk-\\brk ptr}}."));
    CHECK(rendered.contains("R (*@\\exposid{thunk-\\brk{}ptr}@)(int);\n"));
}

TEST_CASE("draft_import - a variable and a subscript written as mathematics in a \\tcode are spans") {
    // The draft writes an index into code as mathematics. It is not code: as
    // text the dollar signs were escaped and printed (issue #311).
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
The element is \tcode{std::forward<T$_i$>(get<$i$>(u))}, for \tcode{T$_{10}$} and \tcode{T$_{N}$}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    const auto& code = std::get<ir::CodeInline>(para.at(1)).code;
    CHECK(code.text == "std::forward<T_i>(get<i>(u))");
    REQUIRE(code.spans.size() == 2);
    CHECK(code.spans[0] == ir::Span{14, 16, ir::SpanKind::Subscript, "i"});
    CHECK(code.spans[1] == ir::Span{22, 23, ir::SpanKind::MathVariable, "i"});
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    // A subscript of one character comes back without its group.
    CHECK(rendered.contains(
        "The element is \\tcode{std::forward<T$_i$>(get<$i$>(u))}, for \\tcode{T$_{10}$} and \\tcode{T$_N$}."));
}

TEST_CASE("draft_import - other mathematics in a \\tcode is a span holding its LaTeX") {
    // An expression or a Greek letter has no kind of its own (issue #339). It
    // is a `Math` span holding the LaTeX between the dollars, so the code
    // around it is still code, and the LaTeX backend writes it back as it was.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
The range \tcode{a[$i - 1$]} through \tcode{a[$\rho$]}, and \tcode{b[$j$]}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    const auto& expr = std::get<ir::CodeInline>(para.at(1)).code;
    CHECK(expr.text == "a[i - 1]");
    CHECK(expr.spans == std::vector<ir::Span>{{2, 7, ir::SpanKind::Math, "i - 1"}});
    const auto& greek = std::get<ir::CodeInline>(para.at(3)).code;
    CHECK(greek.spans == std::vector<ir::Span>{{2, 6, ir::SpanKind::Math, "\\rho"}});
    CHECK(std::holds_alternative<ir::CodeInline>(para.at(5)));
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains("The range \\tcode{a[$i - 1$]} through \\tcode{a[$\\rho$]}, and \\tcode{b[$j$]}."));
}

TEST_CASE("draft_import - an \\opt whose argument holds a macro is not a span") {
    // A span cannot hold another span, so the format grammar's
    // `\opt{\fmtgrammarterm{arg-id}}` stays what it was: unread, and reported.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
If \tcode{\{ \opt{\fmtgrammarterm{arg-id}} \}} is used.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(has_diag(r, Severity::Warning, "kept as raw LaTeX: \\opt"));
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    CHECK(std::holds_alternative<ir::RawInline>(para[1]));
}

TEST_CASE("draft_import - a \\tcode holding a macro the IR has no kind for is kept whole as raw LaTeX") {
    // Kept as the text `\grammarterm{id}`, the LaTeX backend would escape the backslash and
    // the braces and the wording would print the macro; kept as LaTeX it writes back as it was.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
For \tcode{R(Args...) \grammarterm{id} noexcept}, and \tcode{plain}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics.front().message.ends_with("kept as raw LaTeX: \\grammarterm"));
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    REQUIRE(std::holds_alternative<ir::RawInline>(para[1]));
    CHECK(std::get<ir::RawInline>(para[1]).latex == "\\tcode{R(Args...) \\grammarterm{id} noexcept}");
    CHECK(std::holds_alternative<ir::CodeInline>(para[3]));
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains("For \\tcode{R(Args...) \\grammarterm{id} noexcept}, and \\tcode{plain}."));
}

TEST_CASE("draft_import - a comment ends its line, and the space before it is still a space") {
    // TeX discards a comment through the line end, so `text%` runs into the
    // next line and `text % note` does not; a line that is only a comment says
    // nothing either way (issue #313).
    constexpr std::string_view tex = R"(\rSec3[x]{X}

\pnum
The value is % Overfull
\tcode{true}, the name is \tcode{a}%
\tcode{b}, one
% a note between two lines
two, three%
% a note after a joined line
four.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.find("The value is \\tcode{true}, the name is \\tcode{a}\\tcode{b}, one two, threefour.") !=
          std::string::npos);
}

TEST_CASE("draft_import - prose after a block that opens an element continues the element's paragraph") {
    // The block is the first thing after the tag, so it opens the numbered
    // paragraph, and what follows it is the rest of that paragraph (issue #315).
    constexpr std::string_view tex = R"(\rSec3[x]{X}

\begin{itemdecl}
void swap(optional& x);
\end{itemdecl}

\begin{itemdescr}
\pnum
\constraints
\begin{codeblock}
is_reference_v<T> || is_swappable_v<T>
\end{codeblock}
is \tcode{true}.

\pnum
\effects
\begin{itemize}
\item
If a, nothing.
\item
Otherwise, b.
\end{itemize}
Then the result is \tcode{x}.

\pnum
Finally, a paragraph with no tag.
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& descr = item_at(only_section(r), 0).descr;
    REQUIRE(descr.elements.size() == 2);

    const auto& constraints = descr.elements[0].body;
    REQUIRE(constraints.size() == 2);
    CHECK(std::holds_alternative<ir::AuthoredCode>(constraints[0]));
    CHECK(std::get<ir::BodyParagraph>(constraints[1]).continuation);

    const auto& effects = descr.elements[1].body;
    REQUIRE(effects.size() == 3);
    CHECK(std::holds_alternative<ir::Itemize>(effects[0]));
    CHECK(std::get<ir::BodyParagraph>(effects[1]).continuation);
    // The untagged paragraph has a \pnum of its own, and keeps it.
    CHECK_FALSE(std::get<ir::BodyParagraph>(effects[2]).continuation);

    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(std::ranges::distance(std::views::split(rendered, std::string_view{"\\pnum"})) == 4);
}

TEST_CASE("draft_import - a line-break hint in running text and in a prose inline's name is kept beside the text") {
    // In running text a hint used to be dropped, and in the argument of a prose
    // inline it stayed in the name, which the other backends printed (issue #314).
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
Meets the \oldconcept{Unary\-Type\-Trait} requirements, is \tcode{true}, \linebreak \tcode{false} otherwise,
models \libconcept{in\-vocable}, for \placeholder{long-\brk{}name}, imple\-men\-ta\-tion,
and \tcode{a}\brk{}\tcode{b}, wanted\linebreak[2] or not.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    using Hints      = std::vector<ir::LayoutHint>;

    const auto& old = std::get<ir::OldConceptRef>(para.at(1));
    CHECK(old.name == "UnaryTypeTrait");
    CHECK(old.hints == Hints{{5, ir::LayoutHintKind::Hyphen}, {9, ir::LayoutHintKind::Hyphen}});
    // The hint between two code inlines sits at the end of the text before it;
    // the spaces after the control word are TeX's to discard.
    const auto& between = std::get<ir::TextInline>(para.at(4));
    CHECK(between.text == ", ");
    CHECK(between.hints == Hints{{2, ir::LayoutHintKind::LineBreak}});
    const auto& concept_ref = std::get<ir::ConceptRef>(para.at(7));
    CHECK(concept_ref.name == "invocable");
    CHECK(concept_ref.hints == Hints{{2, ir::LayoutHintKind::Hyphen}});
    const auto& placeholder = std::get<ir::PlaceholderInline>(para.at(9));
    CHECK(placeholder.text == "long-name");
    CHECK(placeholder.hints == Hints{{5, ir::LayoutHintKind::Break, true}});
    const auto& word = std::get<ir::TextInline>(para.at(10));
    CHECK(word.text == ", implementation, and ");
    CHECK(word.hints ==
          Hints{{7, ir::LayoutHintKind::Hyphen}, {10, ir::LayoutHintKind::Hyphen}, {12, ir::LayoutHintKind::Hyphen}});
    // A hint with no text beside it is a text inline that holds it alone.
    const auto& alone = std::get<ir::TextInline>(para.at(12));
    CHECK(alone.text.empty());
    CHECK(alone.hints == Hints{{0, ir::LayoutHintKind::Break, true}});
    // \linebreak[2] has no kind: it is dropped, with its bracket.
    CHECK(std::get<ir::TextInline>(para.at(14)).text == ", wanted or not.");

    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains(
        "Meets the \\oldconcept{Unary\\-Type\\-Trait} requirements, is \\tcode{true}, \\linebreak \\tcode{false} "
        "otherwise, models \\libconcept{in\\-vocable}, for \\placeholder{long-\\brk{}name}, imple\\-men\\-ta\\-tion, "
        "and \\tcode{a}\\brk{}\\tcode{b}, wanted or not."));
}

TEST_CASE("draft_import - the draft's tie is a space the line may not break at, in prose and in a \\tcode") {
    // `~` is a tie, not a tilde: read as the character it printed a tilde in a
    // \tcode, and in prose in every backend but LaTeX (issue #312). A tilde in
    // a \tcode is `\~`, and in a listing the character is the code's own.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
Within subclause~\ref{x}, \tcode{T}~is \tcode{R(*)(G, A...)~\opt{noexcept}} and \tcode{val.T::\~T()}.
\begin{codeblock}
~T();
\end{codeblock}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    const auto& para    = std::get<ir::BodyParagraph>(leading.at(0)).text;
    using Hints         = std::vector<ir::LayoutHint>;
    CHECK(std::get<ir::TextInline>(para.at(0)) ==
          ir::TextInline{"Within subclause ", {{16, ir::LayoutHintKind::Tie}}});
    CHECK(std::get<ir::TextInline>(para.at(4)) == ir::TextInline{" is ", {{0, ir::LayoutHintKind::Tie}}});
    const auto& code = std::get<ir::CodeInline>(para.at(5)).code;
    CHECK(code.text == "R(*)(G, A...) noexcept");
    CHECK(code.hints == Hints{{13, ir::LayoutHintKind::Tie}});
    const auto& tilde = std::get<ir::CodeInline>(para.at(7)).code;
    CHECK(tilde.text == "val.T::~T()");
    CHECK(tilde.hints.empty());
    const auto& listing = std::get<ir::AuthoredCode>(leading.at(1)).code;
    CHECK(listing.text == "~T();");
    CHECK(listing.hints.empty());

    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains("Within subclause~\\ref{x}, \\tcode{T}~is \\tcode{R(*)(G, A...)~\\opt{noexcept}} and "
                            "\\tcode{val.T::\\textasciitilde{}T()}."));
    CHECK(rendered.contains("\n~T();\n"));
}

TEST_CASE("draft_import - a note, an example, a code block or a list with its own \\pnum keeps the number") {
    // [tuple.elem] numbers the note after *Returns* by itself; so does much of
    // the library (issue #321).
    constexpr std::string_view tex = R"(\rSec3[x]{X}

\begin{itemdecl}
void f();
\end{itemdecl}

\begin{itemdescr}
\pnum
\returns
A reference to the element.
\begin{note}
In the paragraph before it.
\end{note}

\pnum
\begin{note}
Numbered by itself.
\end{note}
And the rest of that paragraph.

\pnum
\begin{example}
\begin{codeblock}
f();
\end{codeblock}
\end{example}

\pnum
\begin{codeblock}
g();
\end{codeblock}

\pnum
\begin{itemize}
\item One.
\item Two.
\end{itemize}

\pnum
\remarks
\begin{note}
First in its body.
\end{note}
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& descr = item_at(only_section(r), 0).descr;
    REQUIRE(descr.elements.size() == 2);

    const auto& returns = descr.elements[0].body;
    REQUIRE(returns.size() == 7);
    CHECK_FALSE(std::get<ir::Note>(returns[1]).opens_paragraph);
    CHECK(std::get<ir::Note>(returns[2]).opens_paragraph);
    // The number is the note's, so the prose after it continues.
    CHECK(std::get<ir::BodyParagraph>(returns[3]).continuation);
    CHECK(std::get<ir::Example>(returns[4]).opens_paragraph);
    CHECK(std::get<ir::AuthoredCode>(returns[5]).opens_paragraph);
    CHECK(std::get<ir::Itemize>(returns[6]).opens_paragraph);

    // The first block of a body opens its paragraph without saying so, as
    // generated wording has it.
    const auto& remarks = descr.elements[1].body;
    REQUIRE(remarks.size() == 1);
    CHECK_FALSE(std::get<ir::Note>(remarks[0]).opens_paragraph);

    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(std::ranges::distance(std::views::split(rendered, std::string_view{"\\pnum"})) == 7);
    CHECK(rendered.contains("\\pnum\n\\begin{note}\nNumbered by itself.\n\\end{note}\nAnd the rest"));
    CHECK(rendered.contains("\\end{note}\n\n\\pnum\n\\begin{note}"));
}

TEST_CASE("draft_import - a subscript on code or on a variable, and an ellipsis, in a \\tcode are spans") {
    // [tuple] is written in terms of `$\tcode{T}_i$`, which says what `T$_i$`
    // says (issue #327). The text is the same; a hint keeps the draft's choice
    // of where the mathematics opens, so it is written back as it was.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
For \tcode{tuple<$\tcode{T}_i$...>} and \tcode{tuple<T$_i$...>}, the types \tcode{T$_0$, $\dotsc$, $\tcode{T}_{N}$}
and the value \tcode{$r_K$}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;

    const auto& inside  = std::get<ir::CodeInline>(para.at(1)).code;
    const auto& outside = std::get<ir::CodeInline>(para.at(3)).code;
    CHECK(inside.text == "tuple<T_i...>");
    CHECK(inside.spans == std::vector{ir::Span{7, 9, ir::SpanKind::Subscript, "i"}});
    CHECK(inside.hints == std::vector{ir::LayoutHint{6, ir::LayoutHintKind::MathOpen, false}});
    // The two spellings are the same wording, and differ in typesetting alone.
    CHECK(outside.hints.empty());
    CHECK(ir::without_typesetting(inside) == ir::without_typesetting(outside));

    const auto& sequence = std::get<ir::CodeInline>(para.at(5)).code;
    CHECK(sequence.text == "T_0, ..., T_N");
    REQUIRE(sequence.spans.size() == 3);
    CHECK(sequence.spans[1] == ir::Span{5, 8, ir::SpanKind::Ellipsis, ""});
    // The group around a subscript of one character is the draft's spelling, and is kept.
    CHECK(sequence.hints == std::vector{ir::LayoutHint{10, ir::LayoutHintKind::MathOpen, true}});

    const auto& variable = std::get<ir::CodeInline>(para.at(7)).code;
    CHECK(variable.text == "r_K");
    CHECK(variable.spans ==
          std::vector{ir::Span{0, 1, ir::SpanKind::MathVariable, "r"}, ir::Span{1, 3, ir::SpanKind::Subscript, "K"}});

    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains("For \\tcode{tuple<$\\tcode{T}_i$...>} and \\tcode{tuple<T$_i$...>}, the types "
                            "\\tcode{T$_0$, $\\dotsc$, $\\tcode{T}_{N}$} and the value \\tcode{$r_K$}."));
}

TEST_CASE("draft_import - mathematics in a \\tcode that is not one of the shapes read is a math span") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
\tcode{a$\tcode{T}$} \tcode{a$\tcode{\exposid{t}}_i$} \tcode{a$x_{i*1}$} \tcode{a$\ldots$} \tcode{a$_$} \tcode{a$1_i$}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    const auto  math =
        para | std::views::filter([](const ir::Inline& i) { return std::holds_alternative<ir::CodeInline>(i); }) |
        std::views::transform([](const ir::Inline& i) {
            const auto& code = std::get<ir::CodeInline>(i).code;
            return code.spans.size() == 1 && code.spans.front().kind == ir::SpanKind::Math ? code.spans.front().payload
                                                                                           : std::string{};
        }) |
        std::ranges::to<std::vector>();
    CHECK(math == std::vector<std::string>{"\\tcode{T}", "\\tcode{\\exposid{t}}_i", "x_{i*1}", "\\ldots", "_", "1_i"});
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains(R"(\tcode{a$\tcode{T}$} \tcode{a$\tcode{\exposid{t}}_i$} \tcode{a$x_{i*1}$} )"
                            R"(\tcode{a$\ldots$} \tcode{a$_$} \tcode{a$1_i$})"));
}

TEST_CASE("draft_import - an unclosed dollar in a \\tcode keeps the \\tcode whole as raw LaTeX") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
The value \tcode{a$b}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics.front().message == "mathematics in \\tcode is kept as raw LaTeX");
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    CHECK(std::holds_alternative<ir::RawInline>(para.at(1)));
}

TEST_CASE("draft_import - a placeholder with a subscript, and code as the subscript of code") {
    // Issue #339: [alg.req.ind.cmp]'s `$\tcode{\placeholder{it}}_i$` and
    // [exec.snd.expos]'s `$\tcode{Ds}_{\tcode{T}}$`.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
\tcode{f($\tcode{\placeholder{it}}_i$)}, \tcode{$\placeholder{C}_i$}, and \tcode{$\tcode{Ds}_{\tcode{T}}$::x}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para  = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    const auto& coded = std::get<ir::CodeInline>(para.at(0)).code;
    CHECK(coded.text == "f(it_i)");
    CHECK(coded.spans ==
          std::vector<ir::Span>{{2, 4, ir::SpanKind::Placeholder, "it"}, {4, 6, ir::SpanKind::Subscript, "i"}});
    CHECK(coded.hints == std::vector<ir::LayoutHint>{{2, ir::LayoutHintKind::MathOpen, false}});
    const auto& bare = std::get<ir::CodeInline>(para.at(2)).code;
    CHECK(bare.hints.empty());
    const auto& code_sub = std::get<ir::CodeInline>(para.at(4)).code;
    CHECK(code_sub.text == "Ds_T::x");
    CHECK(code_sub.spans == std::vector<ir::Span>{{2, 4, ir::SpanKind::CodeSubscript, "T"}});
    CHECK(code_sub.hints == std::vector<ir::LayoutHint>{{0, ir::LayoutHintKind::MathOpen, true}});
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains(R"(\tcode{f($\tcode{\placeholder{it}}_i$)}, \tcode{$\placeholder{C}_i$}, and )"
                            R"(\tcode{$\tcode{Ds}_{\tcode{T}}$::x}.)"));
}

TEST_CASE("draft_import - mathematics in running text that reads as code is a code inline marked as mathematics") {
    // Issue #339: `$\tcode{T}_i$`, a lone variable, a variable and its
    // subscript, and an ordinal, in running text. Anything else is
    // mathematics, where every backend can set it.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
For $\tcode{T}_i$ and each $i$, $r_K$, the $i^\text{th}$ and $\tcode{I}^\text{nd}$ ones in $[0, N)$.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    const auto  math = [&](std::size_t at) {
        const auto& inline_ = std::get<ir::CodeInline>(para.at(at));
        CHECK(inline_.mathematics);
        return inline_.code;
    };
    CHECK(math(1).text == "T_i");
    CHECK(math(1).hints == std::vector<ir::LayoutHint>{{0, ir::LayoutHintKind::MathOpen, false}});
    CHECK(math(3).spans == std::vector<ir::Span>{{0, 1, ir::SpanKind::MathVariable, "i"}});
    CHECK(math(5).text == "r_K");
    CHECK(math(7).text == "ith");
    CHECK(math(7).spans ==
          std::vector<ir::Span>{{0, 1, ir::SpanKind::MathVariable, "i"}, {1, 3, ir::SpanKind::Ordinal, "th"}});
    CHECK(math(9).text == "Ind");
    CHECK(std::get<ir::MathInline>(para.at(11)) == ir::MathInline{"[0, N)"});
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains(R"(For $\tcode{T}_i$ and each $i$, $r_K$, the $i^\text{th}$ and $\tcode{I}^\text{nd}$ )"
                            R"(ones in $[0, N)$.)"));
}

TEST_CASE("draft_import - code and an expression as a subscript in a \\tcode are spans") {
    // Issue #339: [range.zip.transform.iterator]'s `$i_\tcode{x}$`, and
    // [inplace.vector]'s `$p_{i-1}$`. Code as the subscript of code is read too.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
\tcode{$i_\tcode{x}$ + 1}, \tcode{a[$p_{i-1}$]}, \tcode{$elems_{n+1}$}, and \tcode{$\tcode{Ds}_{\tcode{T}}$}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    const auto& sub  = std::get<ir::CodeInline>(para.at(0)).code;
    CHECK(sub.text == "i_x + 1");
    REQUIRE(sub.spans.size() == 2);
    CHECK(sub.spans[1] == ir::Span{1, 3, ir::SpanKind::CodeSubscript, "x"});
    const auto& expr = std::get<ir::CodeInline>(para.at(2)).code;
    CHECK(expr.text == "a[p_i-1]");
    CHECK(expr.spans.at(1) == ir::Span{3, 7, ir::SpanKind::Subscript, "i-1"});
    CHECK(std::get<ir::CodeInline>(para.at(4)).code.spans.at(1).payload == "n+1");
    CHECK(std::get<ir::CodeInline>(para.at(6)).code.spans.at(0).kind == ir::SpanKind::CodeSubscript);

    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains(
        R"(\tcode{$i_\tcode{x}$ + 1}, \tcode{a[$p_{i-1}$]}, \tcode{$elems_{n+1}$}, and \tcode{$\tcode{Ds}_{\tcode{T}}$}.)"));
}

TEST_CASE("draft_import - a listing records where each of its bytes was read from") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}

\begin{codeblock}
class c {
  R f() @\cv{}@;
};
\end{codeblock}

\begin{itemdecl}
template<class T>
  R g(T) @\cv{}@;
\end{itemdecl}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}, "x.tex"});
    CHECK(r.diagnostics.empty());
    const auto& section = only_section(r);
    const auto  check   = [&](const ir::CodeText& code) {
        REQUIRE(code.origin.source != nullptr);
        const ir::CodeSource& source = *code.origin.source;
        CHECK(source.file == "x.tex");
        REQUIRE(source.bytes.size() == code.text.size());
        // substrate generic algorithm: every byte, against the text it came from.
        for (std::size_t i = 0; i < code.text.size(); ++i) {
            const auto [begin, end]     = source.bytes[i];
            const std::string_view from = tex.substr(begin, end - begin);
            const auto             span =
                std::ranges::find_if(code.spans, [&](const ir::Span& s) { return s.begin <= i && i < s.end; });
            if (span == code.spans.end())
                CHECK(from == code.text.substr(i, 1));
            else
                CHECK(from == "@\\cv{}@"); // a span's bytes stand for its whole escape
        }
    };
    check(std::get<ir::Synopsis>(section.children.at(0)).code);
    check(item_at(section, 1).decl.signatures.front());
    // Provenance is not wording: the same code read from elsewhere is equal.
    ir::CodeText bare = item_at(section, 1).decl.signatures.front();
    bare.origin       = {};
    CHECK(bare == item_at(section, 1).decl.signatures.front());
}

TEST_CASE("draft_import - a list item holding a code block is the item's paragraph and the code after it") {
    // Issue #367: [expected.object.assign]'s shape, and prose after the code
    // inside the same item.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
\effects
\begin{itemize}
\item
If \tcode{a}, equivalent to:
\begin{codeblock}
f();
\end{codeblock}
and then done.
\item
Otherwise, no effect.
\end{itemize}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& item = item_at(only_section(r), 0);
    const auto& list = std::get<ir::Itemize>(item.descr.elements.front().body.front());
    REQUIRE(list.items.size() == 2);
    CHECK(prose_of(list.items[0].text) == "If a, equivalent to:");
    REQUIRE(list.items[0].blocks.size() == 2);
    CHECK(std::get<ir::AuthoredCode>(list.items[0].blocks[0]).code.text == "f();");
    CHECK(prose_of(std::get<ir::BodyParagraph>(list.items[0].blocks[1]).text) == "and then done.");
    CHECK(list.items[1].blocks.empty());
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains("\\item If \\tcode{a}, equivalent to:\n\\begin{codeblock}\nf();\n\\end{codeblock}\n"
                            "and then done.\n\\item Otherwise, no effect.\n"));
}

TEST_CASE("draft_import - a list nested in a list item is one of the item's blocks") {
    // Issue #381: [res.on.data.races]'s shape, a nested list after the
    // item's text, and prose after the nested list; the nested items hold
    // their own code block and their own nested list. The nested list's
    // `\item`s do not end the outer item.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
\effects
\begin{itemize}
\item
One of:
\begin{itemize}
\item
\tcode{a}, equivalent to:
\begin{codeblock}
f();
\end{codeblock}
\item
\tcode{b}, and then:
\begin{itemize}
\item \tcode{c}
\end{itemize}
\end{itemize}
whichever comes first.
\item
Otherwise, no effect.
\end{itemize}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& item = item_at(only_section(r), 0);
    const auto& list = std::get<ir::Itemize>(item.descr.elements.front().body.front());
    REQUIRE(list.items.size() == 2);
    CHECK(prose_of(list.items[0].text) == "One of:");
    REQUIRE(list.items[0].blocks.size() == 2);
    const auto& inner = std::get<ir::Itemize>(list.items[0].blocks[0]);
    CHECK_FALSE(inner.opens_paragraph);
    REQUIRE(inner.items.size() == 2);
    CHECK(prose_of(inner.items[0].text) == "a, equivalent to:");
    REQUIRE(inner.items[0].blocks.size() == 1);
    CHECK(std::get<ir::AuthoredCode>(inner.items[0].blocks[0]).code.text == "f();");
    REQUIRE(inner.items[1].blocks.size() == 1);
    const auto& innermost = std::get<ir::Itemize>(inner.items[1].blocks[0]);
    REQUIRE(innermost.items.size() == 1);
    CHECK(prose_of(innermost.items[0].text) == "c");
    CHECK(prose_of(std::get<ir::BodyParagraph>(list.items[0].blocks[1]).text) == "whichever comes first.");
    CHECK(prose_of(list.items[1].text) == "Otherwise, no effect.");
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains("\\item One of:\n\\begin{itemize}\n\\item \\tcode{a}, equivalent to:\n"
                            "\\begin{codeblock}\nf();\n\\end{codeblock}\n\\item \\tcode{b}, and then:\n"
                            "\\begin{itemize}\n\\item \\tcode{c}\n\\end{itemize}\n\\end{itemize}\n"
                            "whichever comes first.\n\\item Otherwise, no effect.\n"));
}

// Issue #389: a note or an example inside an item is one of the item's
// blocks, as a code block and a nested list are (issues #367, #381).
TEST_CASE("draft_import - a note or an example in a list item is one of its blocks") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
\effects
\begin{itemize}
\item
One.
\begin{note}
Two.
\end{note}
\item
Three.
\begin{example}
Four.
\end{example}
and five.
\end{itemize}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& item = item_at(only_section(r), 0);
    const auto& list = std::get<ir::Itemize>(item.descr.elements.front().body.front());
    REQUIRE(list.items.size() == 2);
    REQUIRE(list.items[0].blocks.size() == 1);
    const auto& note = std::get<ir::Note>(list.items[0].blocks[0]);
    CHECK(prose_of(std::get<ir::BodyParagraph>(note.body.front()).text) == "Two.");
    REQUIRE(list.items[1].blocks.size() == 2);
    CHECK(std::holds_alternative<ir::Example>(list.items[1].blocks[0]));
    CHECK(prose_of(std::get<ir::BodyParagraph>(list.items[1].blocks[1]).text) == "and five.");
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains("\\item One.\n\\begin{note}\nTwo.\n\\end{note}\n\\item Three.\n\\begin{example}\nFour.\n"
                            "\\end{example}\nand five.\n\\end{itemize}\n"));
}

TEST_CASE("draft_import - a table in a list item is the item's table") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
\effects
\begin{itemize}
\item
One:
\begin{libtab2}{Constants}{x.tab}
{ll}
{Constant}
{Meaning}
none & Nothing. \\
\end{libtab2}
\end{itemize}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& item = item_at(only_section(r), 0);
    const auto& list = std::get<ir::Itemize>(item.descr.elements.front().body.front());
    REQUIRE(list.items.size() == 1);
    REQUIRE(list.items.front().blocks.size() == 1);
    CHECK(std::get<ir::Table1D>(list.items.front().blocks.front()).rows.size() == 1);
}

TEST_CASE(
    "draft_import - a list item holding a numbered list is kept as raw LaTeX, and one holding a footnote is not") {
    // The IR has no numbered list. A footnote is part of the item's running
    // text (issue #401).
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
\begin{itemize}
\item
One:
\begin{enumerate}
\item two
\end{enumerate}
\end{itemize}

\pnum
\begin{itemize}
\item
One.
\begin{footnote}
Two.
\end{footnote}
\end{itemize}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics[0].message == "a nested numbered list is kept as raw LaTeX");
}

TEST_CASE("draft_import - a floattable in the shape of a lib2dtab2 is a table, and keeps its form") {
    // Issue #367: [expected.object.swap]'s table. One with a cell over several
    // columns is of no shape there is a table for, and stays raw.
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
See \tref{x.t}.

\begin{floattable}{\tcode{f} effects}{x.t}
{lx{0.35\hsize}x{0.35\hsize}}
\topline
& \chdr{\tcode{a}} & \rhdr{\tcode{!a}} \\ \capsep
\lhdr{\tcode{b}} &
  one &
  two \\
\lhdr{\tcode{!b}} &
  three &
  four \\
\end{floattable}

\begin{floattable}{Other}{x.u}
{ll}
\topline
\lhdr{A} & \rhdr{B} \\ \capsep
\multicolumn{2}{|c|}{both} \\ \rowsep
a & b \\
\end{floattable}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics.front().message == "the floattable environment is kept as raw LaTeX");
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    const auto  table   = std::ranges::find_if(
        leading, [](const ir::BodyBlock& block) { return std::holds_alternative<ir::Table2D>(block); });
    REQUIRE(table != leading.end());
    const auto& t = std::get<ir::Table2D>(*table);
    CHECK(t.stable_name == "x.t");
    CHECK(t.floattable_columns == "lx{0.35\\hsize}x{0.35\\hsize}");
    REQUIRE(t.rows.size() == 2);
    CHECK(prose_of(t.rows[1].header) == "!b");
    CHECK(prose_of(t.rows[1].cell2) == "four");
    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(
        rendered.contains("\\begin{floattable}{\\tcode{f} effects}{x.t}\n{lx{0.35\\hsize}x{0.35\\hsize}}\n\\topline\n"
                          "& \\chdr{\\tcode{a}} & \\rhdr{\\tcode{!a}} \\\\ \\capsep\n"
                          "\\lhdr{\\tcode{b}} &\n  one &\n  two \\\\\n"));
}

// Issue #407: the draft sometimes wraps a library concept in \tcode. That is
// the concept name, as it prints, and the LaTeX backend writes the wrapper
// back; the wrapper is typesetting, so it is no change against the bare form.
TEST_CASE("draft_import - a concept name in \\tcode is the concept, and keeps its wrapper") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
\tcode{F} models \tcode{\libconcept{invocable}} and \tcode{\exposconcept{boolean-testable}}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    const auto& lib  = std::get<ir::ConceptRef>(para.at(2));
    CHECK(lib.name == "invocable");
    CHECK_FALSE(lib.exposition);
    CHECK(lib.in_tcode);
    const auto& expos = std::get<ir::ConceptRef>(para.at(4));
    CHECK(expos.name == "boolean-testable");
    CHECK(expos.exposition);
    CHECK(expos.in_tcode);
    CHECK(ir::without_typesetting(ir::PlainInline{lib}) == ir::PlainInline{ir::ConceptRef{.name = "invocable"}});

    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains(
        "\\tcode{F} models \\tcode{\\libconcept{invocable}} and \\tcode{\\exposconcept{boolean-testable}}."));
}

// Issue #401: a tailnote is the draft's note that ends without a paragraph
// break, at the end of a list item or a table cell. It is a note, and the
// LaTeX backend writes it back as the draft spelled it.
TEST_CASE("draft_import - a tailnote is a note, in a list item too, and keeps its form") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
Either
\begin{itemize}
\item
the first,
\begin{tailnote}
Nothing else.
\end{tailnote}
\item
or the second.
\end{itemize}
\begin{tailnote}
After the list.
\end{tailnote}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    const auto& list    = std::get<ir::Itemize>(leading.at(1));
    REQUIRE(list.items.size() == 2);
    REQUIRE(list.items.front().blocks.size() == 1);
    CHECK(std::get<ir::Note>(list.items.front().blocks.front()).tail);
    CHECK(std::get<ir::Note>(leading.at(2)).tail);

    const std::string rendered = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(rendered.contains("\\begin{tailnote}\nNothing else.\n\\end{tailnote}"));
    CHECK(rendered.contains("\\begin{tailnote}\nAfter the list.\n\\end{tailnote}"));
}

// Issue #401: a footnote is running text, so it is an inline of the paragraph
// it interrupts, in a list item too, and every backend writes its own form.
// One holding a macro the IR has no kind for stays raw, as the macro would.
TEST_CASE("draft_import - a footnote is an inline of its paragraph") {
    constexpr std::string_view tex     = R"(\rSec3[x]{X}
\pnum
Throws \tcode{length_error}.%
\begin{footnote}
\tcode{reserve()} uses \tcode{allocate()}\iref{x}.
\end{footnote}
And more.
\begin{itemize}
\item
an item%
\begin{footnote}
A note on it.
\end{footnote}
\end{itemize}

\pnum
Granted in \IsoC{}.%
\begin{footnote}
See \IsoC{}, 7.1.4.
\end{footnote}
)";
    const auto                 r       = import_sections(tex, Options{{"x"}});
    const auto&                leading = item_at(only_section(r), 0).descr.leading;
    const auto&                para    = std::get<ir::BodyParagraph>(leading.at(0)).text;
    REQUIRE(para.size() == 5);
    CHECK(std::get<ir::TextInline>(para.at(2)).text == ".");
    const auto& note = std::get<ir::FootnoteInline>(para.at(3));
    REQUIRE(note.content.size() == 5);
    CHECK(std::get<ir::CodeInline>(note.content.at(0)).code.text == "reserve()");
    CHECK(std::get<ir::RefInline>(note.content.at(3)).stable_name == "x");
    CHECK(std::get<ir::TextInline>(para.at(4)).text == " And more.");
    const auto& list = std::get<ir::Itemize>(leading.at(1));
    CHECK(std::holds_alternative<ir::FootnoteInline>(list.items.front().text.back()));
    CHECK(has_diag(r, Severity::Warning, "a footnote holding what a footnote cannot is kept as raw LaTeX"));
    CHECK_FALSE(has_diag(r, Severity::Warning, "the footnote environment"));

    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(latex.contains("Throws \\tcode{length_error}.\\begin{footnote}\\tcode{reserve()} uses "
                         "\\tcode{allocate()}\\iref{x}.\\end{footnote} And more."));
}

TEST_CASE("draft_import - a footnote in the inline form is the same inline, and a list in one stays raw") {
    constexpr std::string_view tex     = R"(\rSec3[x]{X}
\pnum
Throws.\footnote{Of \tcode{T\{\}}.} More.

\pnum
Fails.
\begin{footnote}
\begin{itemize}
\item one
\end{itemize}
\end{footnote}
)";
    const auto                 r       = import_sections(tex, Options{{"x"}});
    const auto&                leading = item_at(only_section(r), 0).descr.leading;
    const auto&                para    = std::get<ir::BodyParagraph>(leading.at(0)).text;
    REQUIRE(para.size() == 3);
    const auto& note = std::get<ir::FootnoteInline>(para.at(1));
    REQUIRE(note.content.size() == 3);
    CHECK(std::get<ir::CodeInline>(note.content.at(1)).code.text == "T{}");
    const auto& raw = std::get<ir::BodyParagraph>(leading.at(1)).text;
    CHECK(std::get<ir::RawInline>(raw.back()).latex.starts_with("\\begin{footnote}"));
    CHECK(has_diag(r, Severity::Warning, "a footnote holding what a footnote cannot is kept as raw LaTeX"));
}

TEST_CASE("draft_import - an index entry in a footnote does not cut the footnote in two") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
Text.
\begin{footnote}
See
\indexlibraryglobal{endl}%
\tcode{endl}.
\end{footnote}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    CHECK(r.diagnostics.empty());
    CHECK(only_section(r).children.size() == 1);
    const auto& note = std::get<ir::FootnoteInline>(para.back());
    CHECK(ir::inline_text(ir::PlainInline{note}) == "See endl.");
}

TEST_CASE("draft_import - a forced line break is a hint, and spacing after a stop is dropped") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
One.\\Two,\\
three \\ four of UTC\@.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    REQUIRE(para.size() == 1);
    const auto& words = std::get<ir::TextInline>(para.front());
    CHECK(words.text == "One. Two, three four of UTC.");
    REQUIRE(words.hints.size() == 3);
    CHECK(words.hints.front().kind == ir::LayoutHintKind::ForcedBreak);
    CHECK(backend::latex::render_to_string(r.document).contains("One.\\\\ Two,\\\\ three"));
}

TEST_CASE("draft_import - displayed mathematics is mathematics that sets its own") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
Is \[ k = s + \sum_j i_j \] where.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    REQUIRE(para.size() == 3);
    const auto& math = std::get<ir::MathInline>(para.at(1));
    CHECK(math.bare);
    CHECK(math.tex == "\\[ k = s + \\sum_j i_j \\]");
    CHECK(ir::display_math(math) == " k = s + \\sum_j i_j ");
}

TEST_CASE("draft_import - a formula is a block, and \\eqref a reference to one") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
The sum is
\begin{formula}{x.sum}
S = \sum_{i=0}^{k-1} (g_i - \tcode{g.min()})
  \cdot R^i
\end{formula}
as \eqref{x.sum} says.

\pnum
\begin{formula}{x.own}
T = 1
\end{formula}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    REQUIRE(leading.size() == 4);
    const auto& formula = std::get<ir::Formula>(leading.at(1));
    CHECK(formula.label == "x.sum");
    CHECK(formula.tex == "S = \\sum_{i=0}^{k-1} (g_i - \\tcode{g.min()})\n  \\cdot R^i");
    CHECK_FALSE(formula.opens_paragraph);
    const auto& after = std::get<ir::BodyParagraph>(leading.at(2));
    CHECK(after.continuation);
    const auto& ref = std::get<ir::RefInline>(after.text.at(1));
    CHECK(ref.stable_name == "x.sum");
    CHECK(ref.equation);
    CHECK_FALSE(ref.bare);
    CHECK(std::get<ir::Formula>(leading.at(3)).opens_paragraph);

    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(latex.contains("\\begin{formula}{x.sum}\nS = \\sum_{i=0}^{k-1} (g_i - \\tcode{g.min()})\n  \\cdot R^i\n"
                         "\\end{formula}\n"));
    CHECK(latex.contains("as \\eqref{x.sum} says."));
    CHECK(latex.contains("\\pnum\n\\begin{formula}{x.own}\nT = 1\n\\end{formula}\n"));
}

TEST_CASE("draft_import - a floattable of any number of columns is a table, and written back as it was") {
    constexpr std::string_view tex     = R"(\rSec3[x]{X}
\pnum
The constants are those in \tref{x.ops}.
\begin{floattable}
{Enum \tcode{ops}}{x.ops}
{lcp{.5\hsize}}
\topline
\lhdr{Name} & \chdr{Value} & \rhdr{Meaning}   \\
            & \chdr{(octal)} &               \\ \capsep
% a comment
\indexlibraryglobal{add}%
\tcode{add} & \tcode{1} & \tcode{a<}\br\tcode{b>} Adds,\br
  and keeps \verb|{&\\|. \\ \rowsep
            & \tcode{2} & As \tcode{a \& b}.
\begin{tailnote}
Once.
\end{tailnote}
  \\ \capsep
none & & \\ \hline
\end{floattable}

\pnum
\begin{floattable}{Bare}{x.bare}{l|l}
\hline
\hdstyle{Op} & \hdstyle{Is} \\ \hline
a & b \\
c & d \\
\end{floattable}
)";
    const auto                 r       = import_sections(tex, Options{{"x"}});
    const ir::Section&         section = only_section(r);
    // An index entry at a row does not end the prose the table is in.
    REQUIRE(section.children.size() == 1);
    const auto& leading = item_at(section, 0).descr.leading;
    REQUIRE(leading.size() == 3);
    const auto& t = std::get<ir::Table>(leading.at(1));
    CHECK(t.environment == "floattable");
    CHECK(prose_of(t.caption) == "Enum ops");
    CHECK(t.stable_name == "x.ops");
    CHECK(t.layout == "lcp{.5\\hsize}");
    CHECK_FALSE(t.option);
    CHECK_FALSE(t.opens_paragraph);
    CHECK(t.top == ir::TableRule::TopLine);
    CHECK(t.continued == ir::TableRule::None);
    REQUIRE(t.header.size() == 2);
    CHECK(t.header[0].rule == ir::TableRule::None);
    CHECK(t.header[1].rule == ir::TableRule::CapSep);
    CHECK(t.header[1].cells.at(0).text.empty());
    CHECK(prose_of(t.header[1].cells.at(1).text) == "(octal)");
    REQUIRE(t.rows.size() == 3);
    CHECK(t.rows[0].rule == ir::TableRule::RowSep);
    CHECK(t.rows[1].rule == ir::TableRule::CapSep);
    CHECK(t.rows[2].rule == ir::TableRule::HLine);
    CHECK(prose_of(t.rows[0].cells.at(0).text) == "add");
    CHECK(t.rows[1].cells.at(0).text.empty());
    CHECK(t.rows[2].cells.size() == 3);
    const auto headings = ir::table_headings(t);
    REQUIRE(headings.size() == 3);
    CHECK(prose_of(headings[0]) == "Name");
    CHECK(prose_of(headings[1]) == "Value (octal)");

    const auto& bare = std::get<ir::Table>(leading.at(2));
    CHECK(bare.opens_paragraph);
    CHECK(bare.top == ir::TableRule::HLine);
    REQUIRE(bare.header.size() == 1);
    CHECK(bare.header.front().rule == ir::TableRule::HLine);

    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(latex.contains(R"(\begin{floattable}{Enum \tcode{ops}}{x.ops}
{lcp{.5\hsize}}
\topline
\lhdr{Name} & \chdr{Value} & \rhdr{Meaning} \\
& \chdr{(octal)} & \\ \capsep
\tcode{add} &
  \tcode{1} &
  \tcode{a<}\br\tcode{b>} Adds,\br and keeps \verb|{&\\|. \\ \rowsep
&
  \tcode{2} &
  As \tcode{a \& b}.
\begin{tailnote}
Once.
\end{tailnote}
\\ \capsep
none &
  &
  \\ \hline
\end{floattable}
)"));
    CHECK(latex.contains(R"(\begin{floattable}{Bare}{x.bare}
{l|l}
\hline
\hdstyle{Op} & \hdstyle{Is} \\ \hline
a &
  b \\
c &
  d \\
\end{floattable}
)"));
    CHECK(import_sections(latex, Options{{"x"}}).document == r.document);
}

TEST_CASE("draft_import - the draft's own table environments are tables, each with what it takes") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\begin{libsumtab}[x{2.1in}]{Library summary}{x.summary}
\ref{x.a} & Traits & \tcode{<string>} \\
\ref{x.b} & Views  &                  \\ \rowsep
\ref{x.c} & Other  & \tcode{<a>}, \\ & & \tcode{<b>} \\
\end{libsumtab}

\begin{libreqtab4b}
{\oldconcept{It} requirements}
{x.req}
\\ \topline
\lhdr{Expression} & \chdr{Return type} & \chdr{Operational} & \rhdr{Note} \\
                  &                    & \chdr{semantics}   &             \\ \capsep
\endfirsthead
\continuedcaption\\
\hline
\lhdr{Expression} & \chdr{Return type} & \chdr{Operational} & \rhdr{Note} \\
                  &                    & \chdr{semantics}   &             \\ \capsep
\endhead
\tcode{*r} & unspecified & & none \\ \rowsep
\tcode{++r} & \tcode{X\&} & & \\
\end{libreqtab4b}

\begin{libreqtab4b}[floattable]{Float}{x.float}
\topline
\lhdr{A} & \chdr{B} & \chdr{C} & \rhdr{D} \\ \capsep
a & b & c & d \\
\end{libreqtab4b}

\begin{libefftab}{\tcode{f} effects}{x.eff}
\tcode{app} & seek to end \\
\tcode{ate} & open and seek \\
\end{libefftab}

\begin{libtab2}{\tcode{compare()} results}{x.cmp}{cc}{Condition}{Return Value}
less & \tcode{< 0}\\
more & \tcode{> 0}\\
\end{libtab2}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    REQUIRE(leading.size() == 5);
    const auto& summary = std::get<ir::Table>(leading[0]);
    CHECK(summary.environment == "libsumtab");
    CHECK(summary.option == "x{2.1in}");
    CHECK(summary.header.empty());
    CHECK(summary.top == ir::TableRule::None);
    CHECK(summary.rows.size() == 4);
    CHECK(prose_of(ir::table_headings(summary).at(1)) == "Subclause");
    const auto& requirements = std::get<ir::Table>(leading[1]);
    CHECK_FALSE(requirements.option);
    CHECK(requirements.top == ir::TableRule::TopLine);
    CHECK(requirements.continued == ir::TableRule::HLine);
    CHECK(requirements.header.size() == 2);
    CHECK(requirements.rows.size() == 2);
    CHECK(std::get<ir::Table>(leading[2]).option == "floattable");
    const auto& effects = std::get<ir::Table>(leading[3]);
    CHECK(prose_of(ir::table_headings(effects).at(1)) == "Effect(s) if set");
    CHECK(effects.rows.size() == 2);
    const auto& compared = std::get<ir::Table>(leading[4]);
    CHECK(compared.layout == "cc");
    REQUIRE(compared.header.size() == 1);
    CHECK(prose_of(compared.header.front().cells.at(1).text) == "Return Value");

    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(latex.contains("\\begin{libsumtab}[x{2.1in}]{Library summary}{x.summary}\n\\ref{x.a} &\n  Traits &\n"));
    CHECK(latex.contains(R"(\begin{libreqtab4b}{\oldconcept{It} requirements}{x.req}
\\ \topline
\lhdr{Expression} & \chdr{Return type} & \chdr{Operational} & \rhdr{Note} \\
& & \chdr{semantics} & \\ \capsep
\endfirsthead
\continuedcaption\\
\hline
\lhdr{Expression} & \chdr{Return type} & \chdr{Operational} & \rhdr{Note} \\
& & \chdr{semantics} & \\ \capsep
\endhead
\tcode{*r} &
)"));
    CHECK(latex.contains("\\begin{libreqtab4b}[floattable]{Float}{x.float}\n\\topline\n"));
    CHECK(
        latex.contains("\\begin{libtab2}{\\tcode{compare()} results}{x.cmp}\n{cc}{Condition}{Return Value}\nless &"));
    CHECK(import_sections(latex, Options{{"x"}}).document == r.document);
}

TEST_CASE("draft_import - a table is read whole or not at all") {
    const auto kept_raw = [](std::string_view environment, std::string_view rest) {
        const std::string tex = std::format("\\rSec3[x]{{X}}\n\\begin{{{0}}}{1}\\end{{{0}}}\n", environment, rest);
        const auto        r   = import_sections(tex, Options{{"x"}});
        REQUIRE(r.diagnostics.size() == 1);
        const auto& paragraph = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.at(0));
        return std::holds_alternative<ir::RawInline>(paragraph.text.at(0));
    };
    // A row of another length, a code block or a list on a cell's own line, a
    // row that does not end, headings that differ on the next page, and a
    // layout whose columns are not counted.
    CHECK(kept_raw("floattable", "{A}{x.a}{ll}\n\\topline\na & b \\\\\na \\\\\n"));
    CHECK(kept_raw("floattable", "{A}{x.a}{ll}\n\\topline\na & \\begin{codeblock}\nint i;\n\\end{codeblock}\n\\\\\n"));
    CHECK(kept_raw("floattable", "{A}{x.a}{ll}\n\\topline\na & \\begin{itemize}\n\\item b\n\\end{itemize}\n\\\\\n"));
    CHECK(kept_raw("floattable", "{A}{x.a}{ll}\n\\topline\na & b\n"));
    CHECK(kept_raw("floattable", "{A}{x.a}{*{2}{l}}\n\\topline\na & b \\\\\n"));
    CHECK(kept_raw("libreqtab2a",
                   "{A}{x.a}\n\\\\ \\topline\n\\lhdr{A} & \\rhdr{B} \\\\ \\capsep\n\\endfirsthead\n"
                   "\\continuedcaption\\\\\n\\topline\n\\lhdr{A} & \\rhdr{C} \\\\ \\capsep\n\\endhead\na & b \\\\\n"));
}

TEST_CASE("draft_import - the small inline forms are kinds of their own") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
\state{e}{i}, \logop{and}, \unicode{1f921}{clown face}, \ucode{4dc0}, \mname{LINE},
\textbf{bold}, \mbox{\tcode{x_}}, \ldots, \verb|[b-a]|, \tcode{'\textbackslash 0'}, \tcode{"\textbackslash003"},
\IsoFloatUndated{}, Windows\textregistered\ is,
\defnadjx{linear algebra}{value types}{value type}, \exposconceptx{boolean-test\-able}{boolean-testable},
\defnoldconcept{Iterator}, \newoldconcept{Formatter}, \oldconceptname{Erasable},
\defnx{\oldconcept{Erasable} from \tcode{X}}
{erasable}, \regrammarterm{ClassName}, \locgrammarterm{digit}.
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    CAPTURE(r.diagnostics.empty() ? std::string{} : r.diagnostics.front().message);
    const std::string rendered = backend::latex::render_to_string(r.document);
    for (const std::string_view form : {"\\state{e}{i}",
                                        "\\logop{and}",
                                        "\\unicode{1f921}{clown face}",
                                        "\\ucode{4dc0}",
                                        "\\mname{LINE}",
                                        "\\textbf{bold}",
                                        "\\mbox{\\tcode{x_}}",
                                        "\\ldots",
                                        "\\verb|[b-a]|",
                                        "\\tcode{'\\textbackslash{}0'}",
                                        "\\tcode{\"\\textbackslash{}003\"}",
                                        "\\IsoFloatUndated{}",
                                        "\\textregistered{} is",
                                        "\\defnadjx{linear algebra}{value types}{value type}",
                                        "\\exposconceptx{boolean-test\\-able}{boolean-testable}",
                                        "\\defnoldconcept{Iterator}",
                                        "\\newoldconcept{Formatter}",
                                        "\\oldconceptname{Erasable}",
                                        "\\defnx{\\oldconcept{Erasable} from \\tcode{X}}{erasable}",
                                        "\\regrammarterm{ClassName}",
                                        "\\locgrammarterm{digit}"}) {
        CAPTURE(form);
        CHECK(rendered.contains(form));
    }
    const auto& para = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.front()).text;
    CHECK(std::ranges::none_of(para, [](const ir::Inline& v) { return std::holds_alternative<ir::RawInline>(v); }));
}

TEST_CASE("draft_import - index entries and spacing say nothing, and \\par starts a paragraph") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
The
\indexlibraryglobal{numeric_limits}%
\tcode{numeric_limits} template. \indextext{unspecified}

\par % part of the same
Its values:
\begin{itemize}
\item
\indexlibraryglobal{round_indeterminate}%
\tcode{round_indeterminate}
if so;
\item \mbox{}\vspace{-\baselineskip}\vspace{-\parskip}
\begin{codeblock}
int x;
\end{codeblock}
\item \indextext{end-of-file}end-of-file.
\end{itemize}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const std::string rendered = backend::latex::render_to_string(r.document);
    CHECK(rendered.contains("The\n\\indexlibraryglobal{numeric_limits}%\n\\tcode{numeric_limits} template. "
                            "\\indextext{unspecified}\n"));
    CHECK(rendered.contains("Its values:"));
    CHECK(
        rendered.contains("\\item\n\\indexlibraryglobal{round_indeterminate}%\n\\tcode{round_indeterminate} if so;"));
    CHECK(rendered.contains("\\item \\indextext{end-of-file}end-of-file."));
    CHECK_FALSE(rendered.contains("\\vspace"));
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    REQUIRE(leading.size() == 3);
    CHECK(std::get<ir::BodyParagraph>(leading.at(1)).continuation);
}

TEST_CASE("draft_import - inline code reads \\caret, \\reflexpr, \\textit and a nested \\tcode") {
    const auto caret = draft_import::parse_code_argument("x \\caret{} y; operator\\caret= \\caret\\caret E");
    REQUIRE(caret);
    CHECK(caret->text == "x ^ y; operator^= ^^E");
    REQUIRE(caret->spans.size() == 4);
    CHECK(std::ranges::all_of(caret->spans, [](const ir::Span& span) { return span.kind == ir::SpanKind::Caret; }));

    const auto plain = draft_import::parse_code_argument("f(\\reflexpr{std::vector<int>})");
    REQUIRE(plain);
    CHECK(plain->text == "f(^^std::vector<int>)");
    REQUIRE(plain->spans.size() == 1);
    CHECK(plain->spans[0] == ir::Span{2, 20, ir::SpanKind::Reflexpr, ""});

    const auto listed = draft_import::parse_listing("x = @\\caret{}@y; z = @\\reflexpr{int}@;");
    CHECK(listed.text == "x = ^y; z = ^^int;");
    REQUIRE(listed.spans.size() == 2);
    CHECK(listed.spans[0].kind == ir::SpanKind::Caret);
    CHECK(listed.spans[1].kind == ir::SpanKind::Reflexpr);

    const auto reflected = draft_import::parse_code_argument("size_of(\\reflexpr{$T$})");
    REQUIRE(reflected);
    CHECK(reflected->text == "size_of(^^T)");
    REQUIRE(reflected->spans.size() == 1);
    CHECK(reflected->spans[0].kind == ir::SpanKind::MathVariable);

    const auto nested = draft_import::parse_code_argument("f(\\tcode{r.param(\\placeholder{ob})})");
    REQUIRE(nested);
    CHECK(nested->text == "f(r.param(ob))");
    REQUIRE(nested->spans.size() == 1);
    CHECK(nested->spans[0].begin == 10);
    CHECK(nested->spans[0].kind == ir::SpanKind::Placeholder);

    const auto italic = draft_import::parse_code_argument("\\textit{function}(a)");
    REQUIRE(italic);
    CHECK(italic->text == "function(a)");
    REQUIRE(italic->spans.size() == 1);
    CHECK(italic->spans[0].kind == ir::SpanKind::Italic);
    CHECK(italic->spans[0].payload == "function");

    // Italic words holding a macro, and a wrapper holding one with no kind, stay raw.
    CHECK_FALSE(draft_import::parse_code_argument("\\textit{\\impldef{x}}"));
    CHECK_FALSE(draft_import::parse_code_argument("\\reflexpr{\\grammarterm{x}}"));
}

TEST_CASE("draft_import - a \\reflexpr around spans is its characters between two hints") {
    const auto hinted = [](std::string_view argument) {
        const auto code = draft_import::parse_code_argument(argument);
        REQUIRE(code);
        return *code;
    };
    const ir::CodeText variable = hinted("size_of(\\reflexpr{$T$})");
    CHECK(variable.text == "size_of(^^T)");
    CHECK(variable.hints == std::vector{ir::LayoutHint{8, ir::LayoutHintKind::Reflexpr, false},
                                        ir::LayoutHint{11, ir::LayoutHintKind::ReflexprEnd, false}});

    const ir::CodeText holder = hinted("\\reflexpr{Z<\\placeholder{TARG-SPLICE}(Args)...>}");
    CHECK(holder.text == "^^Z<TARG-SPLICE(Args)...>");
    REQUIRE(holder.spans.size() == 1);
    CHECK(holder.spans[0].kind == ir::SpanKind::Placeholder);
    CHECK(holder.spans[0].begin == 4);

    const ir::CodeText inner = hinted("f(\\brk{}\\reflexpr{TCls<$V$>})[0]");
    CHECK(inner.text == "f(^^TCls<V>)[0]");
    REQUIRE(inner.spans.size() == 1);
    CHECK(inner.spans[0].kind == ir::SpanKind::MathVariable);
    REQUIRE(inner.hints.size() == 3);
    CHECK(inner.hints[0].kind == ir::LayoutHintKind::Break);
    CHECK(inner.hints[1].kind == ir::LayoutHintKind::Reflexpr);
    CHECK(inner.hints[2].at == 11);
}

TEST_CASE("draft_import - a grammar and an output block are kept as written") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
The form is
\begin{ncbnf}
\fmtnontermdef{x-spec}\br
    \opt{fill-and-align} \opt{\terminal{L}}
\end{ncbnf}
and the output
\begin{outputblock}
/dir1
  file1
\end{outputblock}

\pnum
\begin{ncrebnf}
\renontermdef{ClassName}\br
  ClassNameCharacter
\end{ncrebnf}
\begin{itemize}
\item
An item:
\begin{ncsimplebnf}
a
\end{ncsimplebnf}
\end{itemize}
)";
    const auto                 r   = import_sections(tex, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    REQUIRE(leading.size() == 6);
    const auto& grammar = std::get<ir::EnvironmentBlock>(leading.at(1));
    CHECK(grammar.environment == "ncbnf");
    CHECK(grammar.text == "\\fmtnontermdef{x-spec}\\br\n    \\opt{fill-and-align} \\opt{\\terminal{L}}");
    CHECK_FALSE(grammar.opens_paragraph);
    const auto& output = std::get<ir::EnvironmentBlock>(leading.at(3));
    CHECK(output.environment == "outputblock");
    CHECK(output.text == "/dir1\n  file1");
    const auto& regular = std::get<ir::EnvironmentBlock>(leading.at(4));
    CHECK(regular.environment == "ncrebnf");
    CHECK(regular.opens_paragraph);
    const auto& in_item = std::get<ir::Itemize>(leading.at(5)).items.at(0).blocks.at(0);
    CHECK(std::get<ir::EnvironmentBlock>(in_item).environment == "ncsimplebnf");

    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(latex.contains("\\begin{ncbnf}\n\\fmtnontermdef{x-spec}\\br\n    \\opt{fill-and-align} "
                         "\\opt{\\terminal{L}}\n\\end{ncbnf}\n"));
    CHECK(latex.contains("\\begin{outputblock}\n/dir1\n  file1\n\\end{outputblock}\n"));
}

TEST_CASE("draft_import - a cell's blocks are its own, and written back as they were") {
    constexpr std::string_view tex = R"(\rSec3[x]{X}
\pnum
See \tref{x.t}.
\begin{floattable}{Types}{x.t}{ll}
\topline
\lhdr{Type} & \rhdr{Meaning} \\ \capsep
\tcode{a} &
Equivalent to
\begin{codeblock}
if (a & b) f("\\");
\end{codeblock}
otherwise.
\\ \rowsep
\tcode{b} &
  \begin{itemize}
  \item one
  \item two
  \end{itemize}
    \\ \rowsep
\tcode{c} & As said.
\begin{tailnote}
Once.
\end{tailnote}
& \tcode{d}
\begin{tailexample}
\begin{codeblock}
int i;
\end{codeblock}
\end{tailexample}
\\
\end{floattable}
)";
    // Three cells to the last row make it a table of no shape.
    CHECK_FALSE(import_sections(tex, Options{{"x"}}).diagnostics.empty());
    std::string                two(tex);
    constexpr std::string_view third = "& \\tcode{d}";
    two.replace(two.find(third), third.size(), "\\tcode{d}");
    const auto r = import_sections(two, Options{{"x"}});
    CHECK(r.diagnostics.empty());
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    REQUIRE(leading.size() == 2);
    const auto& t = std::get<ir::Table>(leading[1]);
    REQUIRE(t.rows.size() == 3);
    const auto& code = t.rows[0].cells.at(1);
    CHECK(prose_of(code.text) == "Equivalent to");
    REQUIRE(code.blocks.size() == 2);
    CHECK(std::get<ir::AuthoredCode>(code.blocks[0]).code.text == "if (a & b) f(\"\\\\\");");
    CHECK(prose_of(std::get<ir::BodyParagraph>(code.blocks[1]).text) == "otherwise.");
    const auto& list = t.rows[1].cells.at(1);
    CHECK(list.text.empty());
    CHECK(std::get<ir::Itemize>(list.blocks.at(0)).items.size() == 2);
    const auto& noted = t.rows[2].cells.at(1);
    REQUIRE(noted.blocks.size() == 3);
    CHECK(std::get<ir::Note>(noted.blocks[0]).tail);
    CHECK(std::get<ir::Example>(noted.blocks[2]).tail);

    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(latex.contains("Equivalent to\n\\begin{codeblock}\n"));
    CHECK(latex.contains("\\begin{tailnote}\nOnce.\n\\end{tailnote}\n"));
    CHECK(import_sections(latex, Options{{"x"}}).document == r.document);
}

TEST_CASE("draft_import - an index line before a description stays with its own item") {
    // The draft indexes some entities between an `\end{itemdecl}` and its
    // `\begin{itemdescr}` ([bit.rotate]).
    constexpr std::string_view tex = R"(\rSec2[demo.rot]{Rotating}

\indexlibraryglobal{rotl}%
\begin{itemdecl}
template<class T> constexpr T rotl(T x, int s) noexcept;
\end{itemdecl}
\indextext{rotate!left}%
% a comment
\indexlibraryglobal{__rotl}%

\begin{itemdescr}
\pnum
\returns
The left.
\end{itemdescr}

\indexlibraryglobal{rotr}%
\begin{itemdecl}
template<class T> constexpr T rotr(T x, int s) noexcept;
\end{itemdecl}

\begin{itemdescr}
\pnum
\returns
The right.
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"demo.rot"}});
    CHECK(r.diagnostics.empty());
    const auto& s = only_section(r);
    REQUIRE(s.children.size() == 2);
    const auto& left = item_at(s, 0);
    REQUIRE(left.decl.index.size() == 2);
    CHECK(left.decl.index[0].name == "rotl");
    CHECK(left.decl.index[1].name == "__rotl");
    CHECK(left.decl.entities == std::vector<std::string>{"rotl", "__rotl"});
    REQUIRE(left.descr.elements.size() == 1);
    const auto& right = item_at(s, 1);
    REQUIRE(right.decl.index.size() == 1);
    CHECK(right.decl.index[0].name == "rotr");
    REQUIRE(right.descr.elements.size() == 1);
}

TEST_CASE("draft_import - an element's macro stands below the index lines after its \\pnum") {
    constexpr std::string_view tex = R"(\rSec2[demo.block]{Blocking}

\begin{itemdecl}
void sleep();
\end{itemdecl}

\begin{itemdescr}
\pnum
\indextext{block (execution)}%
% blocks
\effects
Blocks.

\pnum%
\indexlibraryglobal{sleep}
\remarks
Always.
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"demo.block"}});
    CHECK(r.diagnostics.empty());
    const auto& item = item_at(only_section(r), 0);
    CHECK(item.descr.leading.empty());
    REQUIRE(item.descr.elements.size() == 2);
    CHECK(item.descr.elements[0].kind == ir::ElementKind::Effects);
    CHECK(prose_of(std::get<ir::BodyParagraph>(item.descr.elements[0].body.at(0)).text) == "Blocks.");
    CHECK(item.descr.elements[1].kind == ir::ElementKind::Remarks);
}

TEST_CASE("draft_import - an element's macro that no \\pnum numbers starts an element") {
    constexpr std::string_view tex = R"(\rSec2[demo.nop]{Unnumbered}

\pnum
Components do not change \tcode{errno}.

\recommended
Implementations should not either.

\begin{itemize}
\item
The class has a member:
\begin{itemdecl}
void f();
\end{itemdecl}

\begin{itemdescr}
% about missing pnum
 \mandates
It works.
 \effects
Works.
\end{itemdescr}
\end{itemize}

\pnum
After.
)";
    const auto                 r   = import_sections(tex, Options{{"demo.nop"}});
    CHECK(r.diagnostics.empty());
    const auto& s = only_section(r);
    REQUIRE(s.children.size() == 3);
    const auto& general = item_at(s, 0).descr;
    REQUIRE(general.elements.size() == 1);
    CHECK(general.elements[0].kind == ir::ElementKind::Recommended);
    CHECK(ir::is_continuation(general.elements[0].body.at(0)));
    const auto& lifted = item_at(s, 1).descr;
    REQUIRE(lifted.elements.size() == 2);
    CHECK(lifted.elements[0].kind == ir::ElementKind::Mandates);
    CHECK(lifted.elements[1].kind == ir::ElementKind::Effects);
    CHECK(prose_of(std::get<ir::BodyParagraph>(item_at(s, 2).descr.leading.at(0)).text) == "After.");

    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(latex.contains("\n\n\\recommended\nImplementations"));
    CHECK(latex.contains("\\begin{itemdescr}\n\\mandates\nIt works.\n"));
    CHECK_FALSE(latex.contains("\\pnum\n\\recommended"));
    CHECK(import_sections(latex, Options{{"demo.nop"}}).document == r.document);
}

TEST_CASE("draft_import - a description with no declaration is an item with an empty one") {
    constexpr std::string_view tex = R"(\rSec2[demo.mutex]{Mutexes}

\pnum
The mutex types follow.

\indextext{lock}%
\indexlibraryglobal{lock}%
\begin{itemdescr}
\pnum
The expression \tcode{m.lock()} is well-formed and has the following semantics:

\pnum
\effects
Blocks.
\end{itemdescr}

\begin{itemdescr}
\pnum
\returns
Nothing.
\end{itemdescr}

\begin{codeblock}
void g();
\end{codeblock}

\begin{itemdescr}
\pnum
\effects
None.
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"demo.mutex"}});
    CHECK(r.diagnostics.empty());
    const auto& s = only_section(r);
    REQUIRE(s.children.size() == 5);
    CHECK_FALSE(item_at(s, 0).bare_itemdescr);
    const auto& lock = item_at(s, 1);
    CHECK(lock.bare_itemdescr);
    CHECK(lock.decl.signatures.empty());
    REQUIRE(lock.decl.index.size() == 1);
    CHECK(lock.descr.leading.size() == 1);
    REQUIRE(lock.descr.elements.size() == 1);
    CHECK(item_at(s, 2).bare_itemdescr);
    CHECK(std::holds_alternative<ir::Synopsis>(s.children.at(3)));
    CHECK(item_at(s, 4).bare_itemdescr);

    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 2});
    CHECK_FALSE(latex.contains("itemdecl"));
    CHECK(latex.contains("\\indexlibraryglobal{lock}%\n\n\\begin{itemdescr}\n\\pnum\nThe expression"));
    CHECK(import_sections(latex, Options{{"demo.mutex"}}).document == r.document);
}

TEST_CASE("draft_import - an element's name in a sentence, a list item or a cell is an inline") {
    constexpr std::string_view tex = R"(\rSec2[demo.name]{Names}

\pnum
The argument order in the \returns element is reversed.
\begin{itemize}
\item
The expression is well-formed.

\mandates
It is.
\end{itemize}

\begin{floattable}{Requirements}{demo.req}{ll}
\topline
\lhdr{Expression} & \rhdr{Meaning} \\ \capsep
\tcode{f()} &
\expects \tcode{T} is complete.\br
\ensures Nothing. \\ \rowsep
\end{floattable}
)";
    const auto                 r   = import_sections(tex, Options{{"demo.name"}});
    CHECK(r.diagnostics.empty());
    const auto& leading = item_at(only_section(r), 0).descr.leading;
    REQUIRE(leading.size() == 3);
    const auto& sentence = std::get<ir::BodyParagraph>(leading[0]).text;
    REQUIRE(sentence.size() == 3);
    CHECK(std::get<ir::ElementNameInline>(sentence[1]).element == ir::ElementKind::Returns);
    const auto& item  = std::get<ir::Itemize>(leading[1]).items.at(0);
    const auto  named = [](const ir::Paragraph& p, ir::ElementKind kind) {
        return std::ranges::contains(p, ir::Inline{ir::ElementNameInline{kind}});
    };
    CHECK(named(item.text, ir::ElementKind::Mandates));
    const auto& cell = std::get<ir::Table>(leading[2]).rows.at(0).cells.at(1).text;
    CHECK(named(cell, ir::ElementKind::Expects));
    CHECK(named(cell, ir::ElementKind::Ensures));

    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(latex.contains("in the \\returns element"));
    CHECK(latex.contains("\\expects \\tcode{T} is complete."));
    CHECK(import_sections(latex, Options{{"demo.name"}}).document == r.document);
}

TEST_CASE("draft_import - an index line in running text is kept where it stands") {
    constexpr std::string_view tex = R"(\rSec2[demo.idx]{Index}

\pnum
\indextext{block (execution)}%
\effects
The call blocks on
\indexlibrarymember{wait}{demo}%
the object.

\indextext{a stray}%

\begin{codeblock}
int x;
\end{codeblock}

\indextext{another}%
Then it returns.

\pnum
\indextext{equivalence}%
Equivalent to:
\begin{codeblock}
f();
\end{codeblock}
)";
    const auto                 r   = import_sections(tex, Options{{"demo.idx"}});
    CHECK(r.diagnostics.empty());
    const auto& descr = item_at(only_section(r), 0).descr;
    REQUIRE(descr.elements.size() == 1);
    const auto& body = descr.elements[0].body;
    REQUIRE(body.size() == 4);
    const auto& first = std::get<ir::BodyParagraph>(body[0]).text;
    REQUIRE(first.size() == 5);
    CHECK(std::get<ir::IndexInline>(first[0]).latex == "\\indextext{block (execution)}");
    CHECK(std::get<ir::TextInline>(first[1]).text == "The call blocks on ");
    CHECK(std::get<ir::IndexInline>(first[2]).latex == "\\indexlibrarymember{wait}{demo}");
    // With a block after it, the entry ends the paragraph before.
    CHECK(std::get<ir::IndexInline>(first[4]).latex == "\\indextext{a stray}");
    CHECK(std::holds_alternative<ir::AuthoredCode>(body[1]));
    CHECK(std::holds_alternative<ir::EquivalentTo>(body[3]));

    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(latex.contains("\\pnum\n\\indextext{block (execution)}%\n\\effects\nThe call blocks on\n"
                         "\\indexlibrarymember{wait}{demo}%\nthe object.\n\\indextext{a stray}%\n"));
    CHECK(latex.contains("\\indextext{another}%\nThen it returns.\n\\indextext{equivalence}%\n"));
    CHECK(import_sections(latex, Options{{"demo.idx"}}).document == r.document);
}

TEST_CASE("draft_import - index lines alone between items are no description") {
    constexpr std::string_view tex     = R"(\rSec2[demo.idx]{Index}

\indextext{alone}%

\rSec3[demo.idx.sub]{Sub}

\pnum
Text.
)";
    const auto                 r       = import_sections(tex, Options{{"demo.idx"}});
    const auto&                section = only_section(r);
    REQUIRE(section.children.size() == 1);
    CHECK(std::holds_alternative<ir::Section>(section.children[0]));
}

TEST_CASE("draft_import - an index line before prose no item takes it from heads the prose") {
    constexpr std::string_view tex      = R"(\rSec2[demo.head]{Head}

\pnum
The first.

\indexlibraryglobal{x}%
\indexlibraryglobal{y}%
\pnum
The second.
)";
    const auto                 r        = import_sections(tex, Options{{"demo.head"}});
    const auto&                section  = only_section(r);
    const auto                 rendered = beman::specgen::backend::latex::render_to_string(r.document);

    REQUIRE_FALSE(section.children.empty());
    CHECK(rendered.contains("\\pnum\n\\indexlibraryglobal{x}%\n\\indexlibraryglobal{y}%\nThe second."));
}

TEST_CASE("draft_import - only the list end left after a lifted item is dropped") {
    constexpr std::string_view tex = R"(\rSec2[demo.end]{End}

\begin{itemize}
\item
The class has a member:
\begin{itemdecl}
void f();
\end{itemdecl}
\end{itemize}

\pnum
After.
\end{itemize}
)";
    const auto                 r   = import_sections(tex, Options{{"demo.end"}});
    const auto&                s   = only_section(r);
    REQUIRE(s.children.size() == 3);
    const auto& after = std::get<ir::BodyParagraph>(item_at(s, 2).descr.leading.at(0)).text;
    // The lifted item's list end is gone, and the second one, which ends
    // nothing, is raw.
    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(prose_of(after).starts_with("After."));
    CHECK(std::ranges::any_of(after,
                              [](const ir::Inline& piece) { return std::holds_alternative<ir::RawInline>(piece); }));
    CHECK(latex.find("\\end{itemize}", latex.find("After.")) != std::string::npos);
    CHECK(latex.find("\\end{itemize}", latex.find("\\end{itemdecl}")) > latex.find("After."));
}

TEST_CASE("draft_import - a list end with no list open is kept as raw LaTeX") {
    constexpr std::string_view tex = R"(\rSec2[demo.stray]{Stray}

\pnum
One.
\end{itemize}
)";
    const auto                 r   = import_sections(tex, Options{{"demo.stray"}});
    const auto& text               = std::get<ir::BodyParagraph>(item_at(only_section(r), 0).descr.leading.at(0)).text;
    CHECK(std::ranges::any_of(text,
                              [](const ir::Inline& piece) { return std::holds_alternative<ir::RawInline>(piece); }));
}

TEST_CASE("draft_import - index lines before a paragraph number head its paragraph") {
    constexpr std::string_view tex = R"(\rSec2[demo.idx]{Index}

\pnum
The first.

\indextext{a}%

\pnum
The second.

\indextext{b}%

\pnum
\returns
Nothing.

\indextext{c}%
\expects
It is.

\indextext{d}%

\pnum
\begin{note}
N.
\end{note}
)";
    const auto                 r   = import_sections(tex, Options{{"demo.idx"}});
    CHECK(r.diagnostics.empty());
    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 3});
    CHECK(latex.contains("The first.\n\n\\pnum\n\\indextext{a}%\nThe second.\n"));
    CHECK(latex.contains("\\pnum\n\\indextext{b}%\n\\returns\nNothing."));
    // An element that no `\pnum` numbers has them above its macro too.
    CHECK(latex.contains("\\indextext{c}%\n\\expects\nIt is."));
    // With a note next, the entry ends the paragraph before.
    CHECK(latex.contains("It is.\n\\indextext{d}%\n"));
    CHECK(import_sections(latex, Options{{"demo.idx"}}).document == r.document);
}

TEST_CASE("draft_import - an index line comes back as the draft laid it out") {
    constexpr std::string_view tex = R"(\rSec2[demo.lay]{Layout}

\indexlibraryglobal{f}%
\begin{itemdecl}
void f();
\end{itemdecl}

\begin{itemdescr}
\pnum
\indextext{above}%
\effects
\indextext{below}%
Plain.
\indextext{bare}
Then\indextext{set against}
a word, \indextext{mid} line, \indextext{tight}of one.
\indextext{a}\indextext{b}%
One%
\indextext{joined}%
word.
\begin{footnote}
See
\indextext{noted}%
this.
\end{footnote}

\pnum
\returns
\indextext{head}The value.
\begin{itemize}
\item
\indextext{low}%
Below the item.
\item \indextext{same}Beside it.
\end{itemize}
\end{itemdescr}
)";
    const auto                 r   = import_sections(tex, Options{{"demo.lay"}});
    CHECK(r.diagnostics.empty());
    const std::string latex = backend::latex::render_to_string(r.document, {.base_section_depth = 2});
    CAPTURE(latex);
    CHECK(latex.contains("\\pnum\n\\indextext{above}%\n\\effects\n\\indextext{below}%\nPlain.\n"
                         "\\indextext{bare}\nThen\\indextext{set against}\n"
                         "a word, \\indextext{mid} line, \\indextext{tight}of one.\n"
                         "\\indextext{a}\\indextext{b}%\nOne%\n\\indextext{joined}%\nword."));
    CHECK(latex.contains("\\begin{footnote}See\n\\indextext{noted}%\nthis.\\end{footnote}"));
    CHECK(latex.contains("\\returns\n\\indextext{head}The value.\n"));
    CHECK(latex.contains("\\item\n\\indextext{low}%\nBelow the item.\n"));
    CHECK(latex.contains("\\item \\indextext{same}Beside it.\n"));
}
