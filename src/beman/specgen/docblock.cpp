// src/beman/specgen/docblock.cpp                                   -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/docblock.hpp>

#include <beman/specgen/draft_import.hpp>
#include <beman/specgen/foundation/enumeration.hpp>

#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/parse/cursor.hpp>
#include <beman/specgen/parse/parser.hpp>
#include <beman/specgen/ir.hpp>
#include <beman/specgen/markers.hpp>

#include <algorithm>
#include <concepts>
#include <array>
#include <cctype>
#include <cstddef>
#include <expected>
#include <format>
#include <iterator>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::grammar {

// The docblock scanners below (strip_comment_decorations, parse_inlines, the
// tag/marker head of parse_docblock) are built on the combinator library
// (decision parser-combinators). The three-severity diagnostic
// accumulation in ParseResult sits above them: combinators do the scanning,
// and a combinator failure is converted into an accumulated Diagnostic at the
// call site rather than propagated out (decision expected-error-taxonomy
// assigns docblock parsing to the accumulating/Validation row, not
// fail-fast expected).
namespace parse      = beman::specgen::parse;
namespace foundation = beman::specgen::foundation;

namespace detail {
// Which part of a table the text being gathered belongs to. Named, outside the
// anonymous namespace, so `foundation::enumerators` can be specialized for it.
enum class TablePart { None, Caption, Column1, Column2, RowHeader, Cell1, Cell2 };
} // namespace detail

} // namespace beman::specgen::grammar

template <>
inline constexpr auto beman::specgen::foundation::enumerators<beman::specgen::grammar::detail::TablePart> = std::array{
    beman::specgen::grammar::detail::TablePart::None,
    beman::specgen::grammar::detail::TablePart::Caption,
    beman::specgen::grammar::detail::TablePart::Column1,
    beman::specgen::grammar::detail::TablePart::Column2,
    beman::specgen::grammar::detail::TablePart::RowHeader,
    beman::specgen::grammar::detail::TablePart::Cell1,
    beman::specgen::grammar::detail::TablePart::Cell2,
};

namespace beman::specgen::grammar {
using beman::specgen::foundation::overloaded;

namespace {

std::string_view trim(std::string_view s) {
    // The whitespace set matches std::isspace under the classic "C" locale
    // (the only locale docblock text is ever scanned in), stated directly
    // rather than through a per-character predicate call.
    constexpr std::string_view whitespace = " \t\n\v\f\r";
    const auto                 first      = s.find_first_not_of(whitespace);
    if (first == std::string_view::npos)
        return {};
    return s.substr(first, s.find_last_not_of(whitespace) - first + 1);
}

bool is_blank(std::string_view s) { return trim(s).empty(); }

std::vector<std::string_view> split_lines(std::string_view text) {
    // views::split on '\n' produces one subrange per line, including a
    // trailing empty one when text ends in '\n' -- exactly the shape the
    // hand-written scan produced before its own trailing-empty drop below.
    // Each subrange aliases text, so it is rebuilt as a string_view (rather
    // than left as a subrange) immediately, before anything else touches it.
    auto lines = text | std::views::split('\n') |
                 std::views::transform([](auto&& chunk) { return std::string_view(chunk.begin(), chunk.end()); }) |
                 std::ranges::to<std::vector<std::string_view>>();
    // Drop a trailing empty line produced by a final '\n'.
    if (!lines.empty() && lines.back().empty())
        lines.pop_back();
    return lines;
}

std::string chars_to_string(std::vector<char> cs) { return std::string(cs.begin(), cs.end()); }

// -------------------------------------------------------------------------
// strip_comment_decorations: `//!`/`///`/`//` and `/*! ... */` scanners.
// -------------------------------------------------------------------------

bool is_line_ws(char c) { return c == ' ' || c == '\t'; }

// Consumes a `/*` opening a block doc-comment, plus an optional `!` or `*`
// decoration character right after it. Only ever run once, on the whole
// text, after `text.starts_with("/*")` has already established that it
// matches.
auto block_open() {
    return parse::sequence_right(parse::keyword("/*"), parse::opt(parse::char_p('!') | parse::char_p('*')));
}

// Consumes the `//`, `///`, or `//!` decoration introducing a line-comment
// docblock line. The two slashes are mandatory; a following `!` or `/` is an
// optional third decoration character (so `//!` and `///` both strip to
// three characters, bare `//` strips to two). The caller first checks for
// both slashes: a failed partial keyword match can consume a single slash.
auto line_comment_decoration() {
    return parse::sequence_right(parse::keyword("//"), parse::opt(parse::char_p('!') | parse::char_p('/')));
}

// Strips one physical line's leading whitespace and, if present, its comment
// decoration (block `*` or line `//`/`///`/`//!`) together with the single
// space conventionally following it. Lines without decoration pass through
// unchanged past the leading-whitespace strip. Once that run is gone there is
// no leading space left for the trailing `opt(char_p(' '))` to remove unless
// a decoration match just exposed one, so it is safe to run unconditionally
// in both the block and line-comment cases.
std::string_view strip_line_decoration(std::string_view line, bool block) {
    parse::cursor cur{line};
    cur = parse::many(parse::satisfy(is_line_ws, "line whitespace"))(cur)->rest;
    if (block)
        cur = parse::opt(parse::char_p('*'))(cur)->rest;
    else if (cur.remaining().starts_with("//"))
        cur = line_comment_decoration()(cur)->rest;
    cur = parse::opt(parse::char_p(' '))(cur)->rest;
    return cur.remaining();
}

// -------------------------------------------------------------------------
// parse_inlines: backtick code-span and prose-reference scanner.
// -------------------------------------------------------------------------

bool not_backtick(char c) { return c != '`'; }
bool not_dollar(char c) { return c != '$'; }

// Two backticks are the draft's opening quotation mark, ``like this'', and
// text; one opens a code span. A backtick that is text by itself is `\``.
constexpr std::string_view kOpeningQuote = "``";

// Whether `rest` begins with displayed mathematics, `\[ ... \]`.
bool opens_display_math(std::string_view rest) { return rest.starts_with("\\[") && rest.contains("\\]"); }

// A run of plain text up to the next backtick or end of input. `some`
// requires at least one character, matching the original scan's refusal to
// ever emit an empty InlineText.
struct RawText {
    std::string text;
};

// A backtick-delimited span. `terminated` is false when input ran out before
// a closing backtick was found; parse_inlines then reports the diagnostic
// and demotes the unterminated span's content back to plain text (matching
// the original hand scanner, which never produced an InlineCode for a span
// it couldn't close).
struct RawCode {
    std::string text;
    bool        terminated;
};

struct RawRef {
    std::string stable_name;
    bool        terminated;
};

// Mathematics, the text between two dollar signs. A dollar sign that is text
// is written `\$`.
struct RawMath {
    std::string text;
    bool        terminated;
};

// One of the draft's prose macros with a braced argument (`macro_prefixes`).
// `macro` is the command name without the backslash; `body` is the argument.
struct RawMacro {
    std::string macro;
    std::string body;
    bool        terminated;
    // The second argument of a macro that takes two, where one follows the first.
    std::optional<std::string> second = std::nullopt;
    // And the third of the one that takes three.
    std::optional<std::string> third = std::nullopt;
};

// `\verb|x|`: characters taken as they are, between the two of one delimiter.
struct RawVerbatim {
    char        delimiter;
    std::string text;
};

// Displayed mathematics, the whole of `\[ ... \]`.
struct RawDisplay {
    std::string tex;
};

// An element's name in a line, `\returns`, which takes no argument.
struct RawElement {
    ir::ElementKind element;
};

// An index macro, the whole of it as written.
struct RawIndex {
    std::string latex;
};

using RawInline =
    std::variant<RawText, RawCode, RawRef, RawMacro, RawMath, RawDisplay, RawVerbatim, RawElement, RawIndex>;

// The draft's prose macros the IR has an inline kind for, less `\iref`, which
// has a parser of its own. They are the ones the draft importer reads, so a
// sentence typed in a docblock and the same sentence inherited from the draft
// are the same IR (issue #316). A macro that is not here stays text.
constexpr std::string_view macro_prefixes[]{"\\placeholder{",
                                            "\\cv{",
                                            "\\cvqual{",
                                            "\\oldconcept{",
                                            "\\libconcept{",
                                            "\\exposconcept{",
                                            "\\ref{",
                                            "\\tref{",
                                            "\\term{",
                                            "\\defn{",
                                            "\\Fundescx{",
                                            "\\impldef{",
                                            "\\ntbs{",
                                            "\\ntmbs{",
                                            "\\keyword{",
                                            "\\range{",
                                            "\\crange{",
                                            "\\brange{",
                                            "\\orange{",
                                            "\\countedrange{",
                                            "\\grammarterm{",
                                            "\\fmtgrammarterm{",
                                            "\\defnx{",
                                            "\\defnadj{",
                                            "\\bigoh{",
                                            "\\libheader{",
                                            "\\libheaderdef{",
                                            "\\libnoheader{",
                                            "\\libheaderref{",
                                            "\\libdeprheaderref{",
                                            "\\libheaderrefx{",
                                            "\\Cpp{",
                                            "\\textit{",
                                            "\\xrefc{",
                                            "\\supercite{",
                                            "\\eqref{",
                                            "\\footnote{",
                                            "\\textbf{",
                                            "\\mbox{",
                                            "\\mname{",
                                            "\\ucode{",
                                            "\\uname{",
                                            "\\unicode{",
                                            "\\logop{",
                                            "\\ldots{",
                                            "\\IsoFloatUndated{",
                                            "\\textregistered{",
                                            "\\defnadjx{",
                                            "\\exposconceptx{",
                                            "\\defnoldconcept{",
                                            "\\oldconceptname{",
                                            "\\newoldconcept{",
                                            "\\regrammarterm{",
                                            "\\locgrammarterm{",
                                            "\\defnnewoldconcept{",
                                            "\\state{",
                                            "\\tcode{"};

// The macros that take a second argument, directly after the first.
bool takes_two_arguments(std::string_view macro) {
    return ir::range_from_macro(macro).has_value() || macro == "defnx" || macro == "defnadj" ||
           macro == "libheaderrefx" || macro == "unicode" || macro == "state" || macro == "defnadjx" ||
           macro == "exposconceptx";
}

// Prose text as a docblock writes it, with `\&`, `\%`, `\#`, `\$` and `` \` `` read as
// the characters they stand for. A bare one is the character already, and the
// LaTeX backend escapes each again, so either spelling is right in all three
// backends (issue #352).
std::string unescape_prose(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    // substrate generic algorithm: cursor scan that drops the backslash of
    // five control symbols.
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size() &&
            (text[i + 1] == '&' || text[i + 1] == '%' || text[i + 1] == '#' || text[i + 1] == '$' ||
             text[i + 1] == '`'))
            ++i;
        out += text[i];
    }
    return out;
}

std::string_view macro_prefix_at(std::string_view rest) {
    const auto it = std::ranges::find_if(macro_prefixes, [&](std::string_view p) { return rest.starts_with(p); });
    return it == std::end(macro_prefixes) ? std::string_view{} : *it;
}

// The `\verb` that begins `rest`: the characters through the second of its
// delimiter, or nothing where `rest` does not begin with one that ends.
std::optional<std::string_view> verbatim_at(std::string_view rest) {
    constexpr std::string_view macro = "\\verb";
    if (!rest.starts_with(macro) || rest.size() == macro.size())
        return std::nullopt;
    const char delimiter = rest[macro.size()];
    if (delimiter == ' ' || std::isalpha(static_cast<unsigned char>(delimiter)) != 0)
        return std::nullopt;
    const std::size_t close = rest.find(delimiter, macro.size() + 1);
    return close == std::string_view::npos ? std::nullopt : std::optional{rest.substr(0, close + 1)};
}

auto verbatim_run() {
    return parse::parser{[](parse::cursor cur) -> parse::parse_result<RawInline> {
        const auto whole = verbatim_at(cur.remaining());
        if (!whole)
            return std::unexpected(parse::parse_error{cur.position(), "\\verb"});
        constexpr std::size_t open = std::string_view("\\verb").size();
        RawVerbatim           out{(*whole)[open], std::string(whole->substr(open + 1, whole->size() - open - 2))};
        cur = std::ranges::fold_left(*whole, cur, [](parse::cursor at, char) { return at.bump(); });
        return parse::parse_state<RawInline>{std::move(out), cur};
    }};
}

auto element_run() {
    return parse::parser{[](parse::cursor cur) -> parse::parse_result<RawInline> {
        const auto found = element_macro_at(cur.remaining());
        if (!found)
            return std::unexpected(parse::parse_error{cur.position(), "element name"});
        cur = std::ranges::fold_left(
            cur.remaining().substr(0, found->size), cur, [](parse::cursor at, char) { return at.bump(); });
        return parse::parse_state<RawInline>{RawElement{found->element}, cur};
    }};
}

auto index_run() {
    return parse::parser{[](parse::cursor cur) -> parse::parse_result<RawInline> {
        const auto size = ir::index_macro_length(cur.remaining());
        if (!size)
            return std::unexpected(parse::parse_error{cur.position(), "index macro"});
        const std::string_view whole = cur.remaining().substr(0, *size);
        cur = std::ranges::fold_left(whole, cur, [](parse::cursor at, char) { return at.bump(); });
        return parse::parse_state<RawInline>{RawIndex{std::string(whole)}, cur};
    }};
}

auto text_run() {
    return parse::parser{[](parse::cursor cur) -> parse::parse_result<RawInline> {
        const parse::cursor start = cur;
        // substrate generic algorithm: cursor scan to the earliest of two
        // variable-length delimiters; the cursor has no bulk-advance operation.
        while (!cur.empty() && (cur.peek() != '`' || cur.remaining().starts_with(kOpeningQuote)) &&
               cur.peek() != '$' && !cur.remaining().starts_with("\\iref{") && !opens_display_math(cur.remaining()) &&
               !verbatim_at(cur.remaining()) && macro_prefix_at(cur.remaining()).empty() &&
               !element_macro_at(cur.remaining()) && !ir::index_macro_length(cur.remaining())) {
            // `\$` is a dollar sign, and opens no mathematics; `\`` is a
            // backtick, and opens no code; a quotation mark is both of its.
            if (cur.remaining().starts_with("\\$") || cur.remaining().starts_with("\\`") ||
                cur.remaining().starts_with(kOpeningQuote))
                cur = cur.bump();
            cur = cur.bump();
        }
        if (cur.position().offset == start.position().offset)
            return std::unexpected(parse::parse_error{cur.position(), "text character"});
        const std::size_t count = cur.position().offset - start.position().offset;
        return parse::parse_state<RawInline>{RawText{std::string(start.remaining().substr(0, count))}, cur};
    }};
}

auto code_run() {
    return parse::parser{[](parse::cursor cur) -> parse::parse_result<RawInline> {
        // Fails without consuming at a quotation mark, which is text.
        if (cur.remaining().starts_with(kOpeningQuote))
            return std::unexpected(parse::parse_error{cur.position(), "code span"});
        return parse::lift2(
            parse::sequence_right(parse::char_p('`'), parse::many(parse::satisfy(not_backtick, "code content"))),
            parse::opt(parse::char_p('`')),
            [](std::vector<char> body, std::optional<char> closing) -> RawInline {
                return RawCode{chars_to_string(std::move(body)), closing.has_value()};
            })(cur);
    }};
}

auto display_run() {
    return parse::parser{[](parse::cursor cur) -> parse::parse_result<RawInline> {
        if (!opens_display_math(cur.remaining()))
            return std::unexpected(parse::parse_error{cur.position(), "displayed mathematics"});
        const std::string_view whole = cur.remaining().substr(0, cur.remaining().find("\\]") + 2);
        cur = std::ranges::fold_left(whole, cur, [](parse::cursor at, char) { return at.bump(); });
        return parse::parse_state<RawInline>{RawDisplay{std::string(whole)}, cur};
    }};
}

auto ref_run() {
    return parse::parser{[](parse::cursor cur) -> parse::parse_result<RawInline> {
        constexpr std::string_view prefix = "\\iref{";
        if (!cur.remaining().starts_with(prefix))
            return std::unexpected(parse::parse_error{cur.position(), "\\iref reference"});
        // substrate generic algorithm: cursor scan: consume the fixed prefix while
        // preserving the cursor's source-position accounting.
        for ([[maybe_unused]] char c : prefix)
            cur = cur.bump();
        std::string stable_name;
        // substrate generic algorithm: cursor scan: delimiter scan that simultaneously
        // advances the parse cursor and collects the reference payload.
        while (!cur.empty() && cur.peek() != '}') {
            stable_name.push_back(cur.peek());
            cur = cur.bump();
        }
        const bool terminated = !cur.empty();
        if (terminated)
            cur = cur.bump();
        return parse::parse_state<RawInline>{RawRef{std::move(stable_name), terminated}, cur};
    }};
}

auto macro_run() {
    return parse::parser{[](parse::cursor cur) -> parse::parse_result<RawInline> {
        const std::string_view prefix = macro_prefix_at(cur.remaining());
        if (prefix.empty())
            return std::unexpected(parse::parse_error{cur.position(), "inline macro"});
        // substrate generic algorithm: cursor scan: consume the fixed prefix while
        // preserving the cursor's source-position accounting.
        for ([[maybe_unused]] char c : prefix)
            cur = cur.bump();
        // One argument, from after its opening brace through its closing one;
        // nothing when the text ends first, and `body` is then what there was.
        std::string body;
        // Code's own braces are escaped, `\{`, and do not count.
        const bool code     = prefix == "\\tcode{";
        const auto argument = [&]() -> bool {
            body.clear();
            int  depth   = 1;
            bool escaped = false;
            // substrate generic algorithm: cursor scan: brace-balanced scan that advances the
            // cursor and collects the argument together.
            while (!cur.empty()) {
                if (!escaped && cur.peek() == '{')
                    ++depth;
                else if (!escaped && cur.peek() == '}' && --depth == 0)
                    break;
                escaped = code && !escaped && cur.peek() == '\\';
                body.push_back(cur.peek());
                cur = cur.bump();
            }
            if (cur.empty())
                return false;
            cur = cur.bump();
            return true;
        };
        // A footnote's argument is a run of prose, whose code and mathematics
        // may hold a brace of their own.
        const auto footnote_argument = [&]() -> bool {
            const auto        close = footnote_close(cur.remaining());
            const std::size_t taken = close.value_or(cur.remaining().size());
            body                    = cur.remaining().substr(0, taken);
            // The argument and its closing brace, a character at a time, which
            // keeps the cursor's source position.
            cur = std::ranges::fold_left(cur.remaining().substr(0, taken + (close ? 1 : 0)),
                                         cur,
                                         [](parse::cursor at, char) { return at.bump(); });
            return close.has_value();
        };
        const std::string name{prefix.substr(1, prefix.size() - 2)};
        RawMacro          macro{name, {}, name == "footnote" ? footnote_argument() : argument()};
        macro.body = body;
        if (macro.terminated && takes_two_arguments(macro.macro) && !cur.empty() && cur.peek() == '{') {
            cur              = cur.bump();
            macro.terminated = argument();
            macro.second     = body;
        }
        if (macro.terminated && macro.macro == "defnadjx" && !cur.empty() && cur.peek() == '{') {
            cur              = cur.bump();
            macro.terminated = argument();
            macro.third      = body;
        }
        return parse::parse_state<RawInline>{std::move(macro), cur};
    }};
}

auto math_run() {
    return parse::lift2(
        parse::sequence_right(parse::char_p('$'), parse::many(parse::satisfy(not_dollar, "mathematics"))),
        parse::opt(parse::char_p('$')),
        [](std::vector<char> body, std::optional<char> closing) -> RawInline {
            return RawMath{chars_to_string(std::move(body)), closing.has_value()};
        });
}

// The branches have disjoint starts: one backtick, a dollar sign, `\[`, the full `\iref{`
// prefix, or text ending immediately before either delimiter. Each fails
// without consuming when its start does not match, so this ordered choice
// never hits the commit-on-consumed-input hazard that rules out alternating
// over shared-prefix spellings (foundation DIVERGENCES
// OBS-4). Once a branch matches its delimiter it always succeeds.
auto inline_segment() {
    return code_run() | math_run() | display_run() | ref_run() | verbatim_run() | macro_run() | element_run() |
           index_run() | text_run();
}

} // namespace

std::optional<ElementMacro> element_macro_at(std::string_view text) {
    if (!text.starts_with('\\'))
        return std::nullopt;
    const std::string_view after = text.substr(1);
    const auto             end =
        std::ranges::find_if_not(after, [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; });
    const auto size = static_cast<std::size_t>(end - after.begin());
    const auto kind = ir::element_from_name(after.substr(0, size));
    // `\returns-expr` is a marker, not the element's name.
    if (!kind || after.substr(size).starts_with('-'))
        return std::nullopt;
    return ElementMacro{*kind, size + 1};
}

std::optional<std::size_t> footnote_close(std::string_view words) {
    struct Scan {
        int                        depth   = 1;
        char                       span    = 0; // the delimiter of the code or mathematics being stepped over
        bool                       escaped = false;
        std::optional<std::size_t> close   = std::nullopt;
    };
    const auto step = [words](Scan scan, const auto& placed) {
        const auto [at, c] = placed;
        const auto index   = static_cast<std::size_t>(at);
        if (scan.close)
            return scan;
        if (scan.escaped)
            scan.escaped = false;
        else if (scan.span != 0)
            scan.span = c == scan.span ? 0 : scan.span;
        else if (c == '\\')
            scan.escaped = true;
        else if ((c == '`' || c == '$') && words.find(c, index + 1) != std::string_view::npos)
            scan.span = c;
        else if (c == '{')
            ++scan.depth;
        else if (c == '}' && --scan.depth == 0)
            scan.close = index;
        return scan;
    };
    return std::ranges::fold_left(std::views::enumerate(words), Scan{}, step).close;
}

namespace {

// Parse backticked code spans in an assembled paragraph string.
ProseParagraph parse_inlines(std::string_view text, int line, std::vector<Diagnostic>& diags) {
    ProseParagraph para;
    // many() never fails, so the scan below always has a value.
    auto segments = parse::many(inline_segment())(parse::cursor{text});
    // substrate generic algorithm: effect walk: folds into two accumulators at once (para
    // and diags), and which one -- or both, or neither -- a given segment
    // feeds is decided inside the visited alternative, not by a uniform
    // per-element rule. A ranges::fold_left over a {para, diags} pair
    // accumulator would carry the exact same branching one level down,
    // inside the combining function, which is not an improvement.
    for (RawInline& seg : segments->value) {
        std::visit(
            overloaded{
                [&](RawText& t) {
                    if (!t.text.empty())
                        para.push_back(InlineText{unescape_prose(t.text)});
                },
                [&](RawCode& c) {
                    if (c.terminated) {
                        para.push_back(InlineCode{std::move(c.text)});
                    } else {
                        diags.push_back({Severity::Error, line, "unterminated ` code span"});
                        if (!c.text.empty())
                            para.push_back(InlineText{std::move(c.text)});
                    }
                },
                [&](RawMath& m) {
                    if (!m.terminated) {
                        diags.push_back({Severity::Error, line, "unterminated $ mathematics; a dollar sign is \\$"});
                        para.push_back(InlineText{"$" + std::move(m.text)});
                    } else if (auto read = draft_import::parse_mathematics(m.text)) {
                        para.push_back(InlineMath{std::move(*read)});
                    } else {
                        diags.push_back({Severity::Error,
                                         line,
                                         "mathematics holds " + ir::unportable_math_macro(m.text).value_or("nothing") +
                                             ", which only the draft's LaTeX can set"});
                    }
                },
                [&](RawDisplay& m) {
                    const std::string_view inner = std::string_view(m.tex).substr(2, m.tex.size() - 4);
                    if (const auto macro = ir::unportable_math_macro(inner))
                        diags.push_back({Severity::Error,
                                         line,
                                         "mathematics holds " + *macro + ", which only the draft's LaTeX can set"});
                    else
                        para.push_back(InlineMath{ir::MathInline{.tex = std::move(m.tex), .bare = true}});
                },
                [&](RawVerbatim& v) { para.push_back(InlineVerbatim{v.delimiter, std::move(v.text)}); },
                [&](RawElement& e) { para.push_back(InlineElementName{e.element}); },
                [&](RawIndex& index) { para.push_back(InlineIndex{std::move(index.latex)}); },
                [&](RawRef& ref) {
                    if (!ref.terminated) {
                        diags.push_back({Severity::Error, line, "unterminated \\iref reference"});
                        if (!ref.stable_name.empty())
                            para.push_back(InlineText{"\\iref{" + std::move(ref.stable_name)});
                    } else if (ref.stable_name.empty()) {
                        diags.push_back({Severity::Error, line, "\\iref requires a stable name"});
                    } else {
                        para.push_back(InlineRef{std::move(ref.stable_name)});
                    }
                },
                [&](RawMacro& m) {
                    if (!m.terminated) {
                        diags.push_back({Severity::Error, line, "unterminated \\" + m.macro + " macro"});
                        para.push_back(InlineText{"\\" + m.macro + "{" + std::move(m.body)});
                    } else if (m.macro == "tcode") {
                        // Code holding a macro the reader has no span for is
                        // text, as any command it does not know is (design §4).
                        if (auto code = draft_import::parse_code_argument(m.body))
                            para.push_back(InlineTcode{std::move(*code)});
                        else
                            para.push_back(InlineText{"\\tcode{" + m.body + "}"});
                    } else if (m.macro == "cv") {
                        if (!m.body.empty())
                            diags.push_back({Severity::Error, line, "\\cv takes no argument"});
                        para.push_back(InlinePlaceholder{"cv"});
                    } else if (m.macro == "ntbs" || m.macro == "ntmbs" || m.macro == "Cpp" || m.macro == "ldots" ||
                               m.macro == "IsoFloatUndated" || m.macro == "textregistered") {
                        if (!m.body.empty())
                            diags.push_back({Severity::Error, line, "\\" + m.macro + " takes no argument"});
                        para.push_back(InlinePhrase{*ir::phrase_from_macro(m.macro)});
                    } else if (m.body.empty() && m.macro != "bigoh") {
                        diags.push_back({Severity::Error, line, "\\" + m.macro + " requires an argument"});
                    } else if (m.macro == "footnote") {
                        InlineFootnote note;
                        // substrate generic algorithm: effect walk: each inline of the footnote into it, or a
                        // diagnostic.
                        for (const ProseInline& piece : parse_inlines(trim(m.body), line, diags))
                            std::visit(
                                [&](const auto& v) {
                                    // type dispatch: a trait sorts every alternative into a footnote's inline or
                                    // not, and the else branch takes the rest, so no alternative can be missed.
                                    if constexpr (std::is_constructible_v<FootnoteProse, decltype(v)>)
                                        note.content.emplace_back(v);
                                    else
                                        diags.push_back({Severity::Error,
                                                         line,
                                                         "\\footnote cannot hold a \\tref or another footnote"});
                                },
                                piece);
                        para.push_back(std::move(note));
                    } else if (m.macro == "bigoh") {
                        if (const auto macro = ir::unportable_math_macro(m.body))
                            diags.push_back({Severity::Error,
                                             line,
                                             "\\bigoh holds " + *macro + ", which only the draft's LaTeX can set"});
                        else
                            para.push_back(
                                InlineMath{ir::MathInline{.tex = "\\bigoh{" + std::move(m.body) + "}", .bare = true}});
                    } else if (ir::is_header_macro(m.macro)) {
                        const std::string_view target = m.second ? std::string_view(*m.second) : std::string_view{};
                        if (const auto header = ir::header_from_macro(m.macro, m.body, m.second ? &target : nullptr))
                            para.push_back(InlineHeader{*header});
                        else
                            diags.push_back({Severity::Error, line, "\\" + m.macro + " takes two arguments"});
                    } else if (const auto range = ir::range_from_macro(m.macro)) {
                        auto first = draft_import::parse_code_argument(m.body);
                        auto last  = m.second ? draft_import::parse_code_argument(*m.second) : std::nullopt;
                        if (!m.second) {
                            diags.push_back({Severity::Error, line, "\\" + m.macro + " takes two arguments"});
                        } else if (!first || !last) {
                            diags.push_back(
                                {Severity::Error, line, "\\" + m.macro + " has a bound specgen cannot read as code"});
                        } else {
                            para.push_back(InlineRange{*range, std::move(*first), std::move(*last)});
                        }
                    } else if (m.macro == "mname") {
                        para.push_back(InlineMacroName{std::move(m.body)});
                    } else if (m.macro == "ucode" || m.macro == "uname" || m.macro == "logop") {
                        para.push_back(InlinePhrase{*ir::phrase_from_macro(m.macro), std::move(m.body)});
                    } else if (m.macro == "unicode" || m.macro == "state") {
                        if (!m.second)
                            diags.push_back({Severity::Error, line, "\\" + m.macro + " takes two arguments"});
                        else
                            para.push_back(InlinePhrase{
                                *ir::phrase_from_macro(m.macro), std::move(m.body), std::move(*m.second)});
                    } else if (m.macro == "keyword") {
                        para.push_back(InlineKeyword{std::move(m.body)});
                    } else if (m.macro == "placeholder") {
                        para.push_back(InlinePlaceholder{std::move(m.body)});
                    } else if (m.macro == "cvqual") {
                        para.push_back(InlinePlaceholder{std::move(m.body), true});
                    } else if (const auto form = ir::old_concept_from_macro(m.macro)) {
                        para.push_back(InlineOldConcept{std::move(m.body), *form});
                    } else if (m.macro == "exposconceptx") {
                        if (!m.second)
                            diags.push_back({Severity::Error, line, "\\exposconceptx takes two arguments"});
                        else
                            para.push_back(InlineConcept{std::move(m.body), true, std::move(*m.second)});
                    } else if (m.macro == "libconcept" || m.macro == "exposconcept") {
                        para.push_back(InlineConcept{std::move(m.body), m.macro == "exposconcept"});
                    } else if (m.macro == "ref") {
                        para.push_back(InlineRef{std::move(m.body), true});
                    } else if (m.macro == "eqref") {
                        para.push_back(InlineRef{.stable_name = std::move(m.body), .equation = true});
                    } else if (const auto role = ir::term_from_macro(m.macro)) {
                        if (takes_two_arguments(m.macro) && !m.second)
                            diags.push_back({Severity::Error, line, "\\" + m.macro + " takes two arguments"});
                        else if (m.macro == "defnadjx" && !m.third)
                            diags.push_back({Severity::Error, line, "\\defnadjx takes three arguments"});
                        else if ((m.macro == "defnadj" || m.macro == "defnadjx") && m.body.contains('`'))
                            diags.push_back({Severity::Error, line, "\\defnadj's adjective is plain words"});
                        else
                            para.push_back(
                                InlineTerm{std::move(m.body), *role, m.second.value_or({}), m.third.value_or({})});
                    } else if (m.macro == "impldef" || m.macro == "xrefc" || m.macro == "supercite") {
                        para.push_back(InlinePhrase{*ir::phrase_from_macro(m.macro), std::move(m.body)});
                    } else {
                        para.push_back(InlineTableRef{std::move(m.body)});
                    }
                }},
            seg);
    }
    return para;
}

// -------------------------------------------------------------------------
// parse_docblock: the `\name` tag head and the `(arg)` marker-argument
// scanner.
// -------------------------------------------------------------------------

// The tags that open a note or an example, which are the draft's environment
// names: the tail forms have no paragraph break after them. Each is closed by
// its name after `end`.
struct InformativeTag {
    std::string_view name;
    bool             example;
    bool             tail;
};
constexpr InformativeTag kInformativeTags[]{
    {"note", false, false}, {"example", true, false}, {"tailnote", false, true}, {"tailexample", true, true}};

const InformativeTag* informative_tag(std::string_view name) {
    const auto* found = std::ranges::find(kInformativeTags, name, &InformativeTag::name);
    return found == std::ranges::end(kInformativeTags) ? nullptr : found;
}

bool ends_informative(std::string_view name) {
    return name.starts_with("end") && informative_tag(name.substr(3)) != nullptr;
}

bool is_tag_char(char c) { return static_cast<bool>(std::isalnum(static_cast<unsigned char>(c))) || c == '-'; }

// Only the specgen vocabulary drives block state. Other LaTeX commands must
// follow the same prose path wherever an author wraps the line (issue #253).
bool is_docblock_tag(std::string_view name) {
    constexpr std::string_view block_tags[]{
        "item",    "lib2dtab2",  "libtab2", "endlib2dtab2",  "endlibtab2", "column", "row",         "cell",
        "table",   "endtable",   "topline", "rowsep",        "capsep",     "hline",  "codeblock",   "endcodeblock",
        "formula", "endformula", "par",     "returns-equiv", "bnf",        "endbnf", "outputblock", "endoutputblock"};
    return ir::element_from_name(name).has_value() || find_marker(name) != nullptr ||
           informative_tag(name) != nullptr || ends_informative(name) || std::ranges::contains(block_tags, name);
}

// Scans a `\name` tag head: the backslash, then a run of letters, digits and
// hyphens. Every element tag and marker spelling shares the leading `\`
// (and several share letters beyond it), so — per the shared-prefix hazard
// noted above — the name is scanned generically with `many`/`satisfy`
// rather than matched by alternating `keyword()` over the individual
// spellings; the scanned name is dispatched through find_marker /
// element_from_name below, unchanged. Fails without consuming when the line
// does not start with `\`, so `opt()` at the call site distinguishes a tag
// line from a prose line.
auto tag_head() {
    return parse::sequence_right(
        parse::char_p('\\'),
        parse::map(parse::many(parse::satisfy(is_tag_char, "tag name character")), chars_to_string));
}

// Scans a parenthesized marker argument: `(`, a run of non-`)` characters,
// `)`. Used for `\expos(name)`; wrapped in `opt()` at the call site so a
// missing `(` (fails without consuming) is "no argument" while a `(` with no
// closing `)` (fails after consuming) is a genuine, reported error — the
// same commit-on-consumed-input signal that drives `operator|`.
auto paren_arg() {
    return parse::sequence_right(
        parse::char_p('('),
        parse::map(parse::sequence_left(parse::many(parse::satisfy([](char c) { return c != ')'; }, "paren content")),
                                        parse::char_p(')')),
                   chars_to_string));
}

// Whether a block stands under the `\item` line `at`: the next line that says
// anything is indented past it and opens one. Such an item may have no text of
// its own, as the draft's `\item` followed directly by a code block has none.
bool block_under(const auto& lines, std::size_t at) {
    constexpr std::string_view blocks[]{
        "codeblock", "formula", "bnf", "outputblock", "table", "lib2dtab2", "libtab2", "item"};
    const auto indent = [](std::string_view line) { return line.find_first_not_of(' '); };
    auto       after  = lines | std::views::drop(at + 1) |
                        std::views::drop_while([](std::string_view line) { return trim(line).empty(); });
    if (after.begin() == after.end())
        return false;
    const std::string_view next = *after.begin();
    const std::string_view text = trim(next);
    const auto             tag  = tag_head()(parse::cursor{text});
    return indent(next) > indent(lines[at]) && tag &&
           (informative_tag(tag->value) != nullptr || std::ranges::contains(blocks, tag->value));
}

struct TableHead {
    std::string stable_name;
    std::string caption;
};

// Two table kinds share this grammar shell: \lib2dtab2 (a row-heading column
// plus two data columns) and \libtab2 (a flat two-column table, one row per
// entry -- issue #74). `tag` names whichever one is open, purely for
// diagnostic text.
enum class TableKind { None, TwoD, Flat };

constexpr std::string_view table_open_name(TableKind kind) {
    return kind == TableKind::TwoD ? "lib2dtab2" : "libtab2";
}
constexpr std::string_view table_end_name(TableKind kind) {
    return kind == TableKind::TwoD ? "endlib2dtab2" : "endlibtab2";
}
// \cell entries a completed \row requires: two for \lib2dtab2's data
// columns, one for \libtab2's single data column.
constexpr std::size_t      table_cell_arity(TableKind kind) { return kind == TableKind::TwoD ? 2 : 1; }
constexpr std::string_view cell_noun(std::size_t arity) { return arity == 1 ? "entry" : "entries"; }
constexpr std::string_view cell_arity_word(std::size_t arity) { return arity == 1 ? "one" : "two"; }

TableHead parse_table_head(std::string_view after, int line, std::vector<Diagnostic>& diags, std::string_view tag) {
    TableHead        out;
    std::string_view rest = trim(after);
    if (!rest.starts_with('[')) {
        diags.push_back({Severity::Error, line, std::format("\\{} requires [stable.name]{{caption}}", tag)});
        return out;
    }
    const std::size_t close = rest.find(']');
    if (close == std::string_view::npos) {
        diags.push_back({Severity::Error, line, std::format("unterminated '[' in \\{}", tag)});
        return out;
    }
    out.stable_name = std::string(trim(rest.substr(1, close - 1)));
    if (out.stable_name.empty())
        diags.push_back({Severity::Error, line, std::format("\\{} requires a stable name", tag)});

    rest = trim(rest.substr(close + 1));
    if (!rest.starts_with('{')) {
        diags.push_back({Severity::Error, line, std::format("\\{} requires a {{caption}}", tag)});
        return out;
    }
    const std::size_t caption_end = rest.rfind('}');
    if (caption_end == std::string_view::npos) {
        diags.push_back({Severity::Error, line, std::format("unterminated '{{' in \\{}", tag)});
        out.caption = std::string(trim(rest.substr(1)));
        return out;
    }
    out.caption = std::string(trim(rest.substr(1, caption_end - 1)));
    if (out.caption.empty())
        diags.push_back({Severity::Error, line, std::format("\\{} requires a caption", tag)});
    if (!trim(rest.substr(caption_end + 1)).empty())
        diags.push_back({Severity::Warning, line, std::format("trailing text after \\{} ignored", tag)});
    return out;
}

// A `{...}` or `[...]` group at the start of `text`, taken off it. An escaped
// bracket and one in a code span are text.
std::optional<std::string> take_group(std::string_view& text, char open, char close) {
    text = trim(text);
    if (!text.starts_with(open))
        return std::nullopt;
    int         depth = 0;
    bool        code  = false;
    std::size_t i     = 0;
    // substrate generic algorithm: cursor scan: a balanced-delimiter scan that steps over an escape whole and reads
    // no bracket in a code span.
    while (i < text.size()) {
        const char c = text[i];
        if (c == '\\' && !code) {
            i += 2;
            continue;
        }
        code = c == '`' ? !code : code;
        depth += code ? 0 : c == open ? 1 : c == close ? -1 : 0;
        ++i;
        if (depth == 0) {
            std::string inner(text.substr(1, i - 2));
            text = trim(text.substr(i));
            return inner;
        }
    }
    return std::nullopt;
}

// A docblock's lines, their comment decorations taken off.
ParseResult parse_lines(const std::vector<std::string_view>& lines);

// The tag that ends a block whose lines are read as they are, which `name`
// opens; empty where it opens no such block.
constexpr std::string_view verbatim_end(std::string_view name) {
    return name == "codeblock"     ? "\\endcodeblock"
           : name == "formula"     ? "\\endformula"
           : name == "bnf"         ? "\\endbnf"
           : name == "outputblock" ? "\\endoutputblock"
                                   : "";
}

// `\table{environment}[option]{caption}{label}{layout}` to `\endtable`: a
// table of any number of columns, read a tag at a time. Its tags are
// `\column`, `\row` and `\cell`, and the draft's own rules between them. A
// block written under a `\cell`, its tag indented past it, is the cell's, by
// the rule that puts one under an `\item`.
class TableReader {
  public:
    TableReader(std::string_view head, int line, bool opens_paragraph, std::vector<Diagnostic>& diags);

    // Takes `line_text`, a whole line, if it is part of the blocks under the
    // cell being read.
    bool block_line(std::string_view line_text, int line);
    // A tag of the table's, with the text after it, `indent` spaces in.
    void tag(std::string_view name, std::string_view after, int line, std::size_t indent);
    // A line with no tag, which goes on with the heading or cell before it.
    void text(std::string_view line_text, int line);
    // The table, at `\endtable` or where that is missing.
    Table finish(int line);

  private:
    void error(int line, std::string message) { diags_->push_back({Severity::Error, line, std::move(message)}); }
    std::string tag_name() const { return std::format("\\table{{{}}}", table_.environment); }
    void        open_cell(std::vector<TableRow>& rows, std::string_view after, int line);
    void        close_cell();
    ListItem    read_cell();
    void        check_row(const std::vector<TableRow>& rows, std::string_view cell_tag, int line);
    void        rule(ir::TableRule rule, int line);

    std::vector<Diagnostic>* diags_;
    Table                    table_;
    ir::TableHeadings        headings_  = ir::TableHeadings::Own;
    std::size_t              columns_   = 0;       // none where the head does not say
    std::vector<TableRow>*   open_      = nullptr; // where the cell being read goes
    std::vector<std::string> lines_     = {};
    int                      cell_line_ = 0;
    // The indentation of the cell's tag, and the lines of the blocks under it
    // with the number of the first.
    std::size_t                   cell_indent_ = 0;
    std::vector<std::string_view> blocks_      = {};
    int                           block_line_  = 0;
    // The tag ending the code block or other verbatim block being collected.
    std::string_view block_end_ = {};
};

bool TableReader::block_line(std::string_view line_text, int line) {
    if (open_ != &table_.rows)
        return false;
    if (!block_end_.empty()) {
        blocks_.push_back(line_text);
        if (trim(line_text) == block_end_)
            block_end_ = {};
        return true;
    }
    const std::string_view text = trim(line_text);
    if (text.empty()) {
        if (blocks_.empty())
            return false;
        blocks_.push_back(line_text);
        return true;
    }
    if (line_text.find_first_not_of(' ') <= cell_indent_)
        return false;
    const auto                                tag  = tag_head()(parse::cursor{text});
    const std::string_view                    name = tag ? std::string_view{tag->value} : std::string_view{};
    constexpr std::array<std::string_view, 6> opening{"codeblock", "formula", "bnf", "outputblock", "item", "par"};
    if (blocks_.empty()) {
        if (informative_tag(name) == nullptr && !std::ranges::contains(opening, name))
            return false;
        block_line_ = line;
    }
    blocks_.push_back(line_text);
    block_end_ = verbatim_end(name);
    return true;
}

// The cell's prose, and the blocks collected under it read as a docblock of
// their own.
ListItem TableReader::read_cell() {
    const std::string joined = lines_ | std::views::join_with(' ') | std::ranges::to<std::string>();
    // A cell may be empty, as the draft leaves one.
    const std::string_view content = trim(joined);
    ListItem               cell{content.empty() ? ProseParagraph{} : parse_inlines(content, cell_line_, *diags_)};
    if (blocks_.empty())
        return cell;
    ParseResult under = parse_lines(std::exchange(blocks_, {}));
    block_end_        = {};
    std::ranges::transform(under.diags, std::back_inserter(*diags_), [this](Diagnostic diagnostic) {
        diagnostic.line += block_line_ - 1;
        return diagnostic;
    });
    cell.blocks = std::move(under.block.leading);
    // A paragraph under a cell is in no numbered paragraph to continue.
    // substrate generic algorithm: effect walk: each paragraph among the cell's blocks.
    for (BodyBlock& block : cell.blocks)
        if (auto* paragraph = std::get_if<BodyParagraph>(&block))
            paragraph->continuation = false;
    return cell;
}

TableReader::TableReader(std::string_view head, int line, bool opens_paragraph, std::vector<Diagnostic>& diags)
    : diags_(&diags) {
    table_.opens_paragraph = opens_paragraph;
    auto environment       = take_group(head, '{', '}');
    table_.option          = take_group(head, '[', ']');
    auto caption           = take_group(head, '{', '}');
    auto label             = take_group(head, '{', '}');
    table_.layout          = take_group(head, '{', '}');
    if (!environment || !caption || !label) {
        error(line, "\\table requires {environment}{caption}{label}");
        return;
    }
    table_.environment = std::string(trim(*environment));
    table_.stable_name = std::string(trim(*label));
    table_.caption     = parse_inlines(trim(*caption), line, diags);
    if (trim(*caption).empty())
        error(line, tag_name() + " requires a caption");
    if (table_.stable_name.empty())
        error(line, tag_name() + " requires a label");
    if (!head.empty())
        diags.push_back({Severity::Warning, line, std::format("trailing text after {} ignored", tag_name())});

    const ir::TableEnvironment* known = ir::table_environment(table_.environment);
    if (known == nullptr) {
        error(line, std::format("\\table does not know the environment '{}'", table_.environment));
        return;
    }
    headings_ = known->headings;
    columns_  = ir::table_columns(table_.environment, table_.layout);
    if (table_.option && !known->option)
        error(line, tag_name() + " takes no [option]");
    if (table_.layout && !known->layout)
        error(line, tag_name() + " takes no {column layout}");
    if (!table_.layout && known->layout)
        error(line, std::format("{0} requires a column layout: {0}{{caption}}{{label}}{{layout}}", tag_name()));
    else if (columns_ == 0)
        error(line, std::format("cannot count the columns of the layout '{}'", table_.layout.value_or("")));
}

void TableReader::open_cell(std::vector<TableRow>& rows, std::string_view after, int line) {
    open_      = &rows;
    cell_line_ = line;
    lines_     = {std::string(trim(after))};
}

void TableReader::close_cell() {
    if (open_ == nullptr)
        return;
    open_->back().cells.push_back(read_cell());
    open_ = nullptr;
}

void TableReader::check_row(const std::vector<TableRow>& rows, std::string_view cell_tag, int line) {
    if (columns_ != 0 && !rows.empty() && rows.back().cells.size() != columns_)
        error(line,
              std::format("a row of {} takes {} \\{} entries; found {}",
                          tag_name(),
                          columns_,
                          cell_tag,
                          rows.back().cells.size()));
}

void TableReader::rule(ir::TableRule rule, int line) {
    // Each has one place: over the headings, after a row or the headings, and
    // after the headings' own, the one that opens the headings a page break
    // repeats.
    const bool     repeats = ir::table_breaks_pages(table_.environment, table_.option);
    ir::TableRule* place   = !table_.rows.empty()                               ? &table_.rows.back().rule
                             : table_.header.empty()                            ? &table_.top
                             : table_.header.back().rule == ir::TableRule::None ? &table_.header.back().rule
                             : repeats                                          ? &table_.continued
                                                                                : nullptr;
    if (place == nullptr || *place != ir::TableRule::None ||
        (headings_ != ir::TableHeadings::Own && table_.rows.empty()))
        error(line, std::format("\\{} has no row before it to end", ir::table_rule_name(rule)));
    else
        *place = rule;
}

void TableReader::tag(std::string_view name, std::string_view after, int line, std::size_t indent) {
    close_cell();
    cell_indent_ = indent;
    if (const auto named = ir::table_rule_from_name(name)) {
        if (!after.empty())
            diags_->push_back({Severity::Warning, line, std::format("trailing text after \\{} ignored", name)});
        rule(*named, line);
    } else if (name == "column") {
        if (!table_.rows.empty()) {
            error(line, "\\column must precede every \\row");
            return;
        }
        if (headings_ == ir::TableHeadings::BuiltIn) {
            error(line, tag_name() + " has headings of its own, and takes no \\column");
            return;
        }
        // As many as there are columns make a row of headings, and more of
        // them another under it.
        auto& header = table_.header;
        if (header.empty() || header.back().rule != ir::TableRule::None ||
            (columns_ != 0 && header.back().cells.size() == columns_)) {
            check_row(header, "column", line);
            header.emplace_back();
        }
        open_cell(header, after, line);
    } else if (name == "row") {
        check_row(table_.rows, "cell", line);
        if (!after.empty())
            error(line, "\\row takes no text in a \\table; write its first cell as a \\cell");
        table_.rows.emplace_back();
    } else if (name == "cell") {
        if (table_.rows.empty())
            error(line, "\\cell requires a preceding \\row");
        else if (table_.rows.back().rule != ir::TableRule::None)
            error(line, "\\cell follows the rule that ends its row");
        else
            open_cell(table_.rows, after, line);
    } else if (name == "table" || name == "libtab2" || name == "lib2dtab2") {
        error(line, std::format("nested \\{} is not allowed", name));
    } else {
        error(line, std::format("unexpected \\{} inside \\table", name));
    }
}

void TableReader::text(std::string_view line_text, int line) {
    if (open_ == nullptr)
        error(line, "table continuation has no active caption, header, or cell");
    else
        lines_.emplace_back(line_text);
}

Table TableReader::finish(int line) {
    close_cell();
    check_row(table_.header, "column", line);
    check_row(table_.rows, "cell", line);
    if (table_.rows.empty())
        error(line, "\\table requires at least one \\row");
    if (headings_ == ir::TableHeadings::Arguments && table_.header.size() != 1)
        error(line, std::format("{} requires {} \\column entries", tag_name(), columns_));
    // The rules nearly every table of the draft has, for the ones not said.
    const auto usual = [](ir::TableRule& rule, ir::TableRule value) {
        if (rule == ir::TableRule::None)
            rule = value;
    };
    if (headings_ == ir::TableHeadings::Own) {
        usual(table_.top, ir::TableRule::TopLine);
        if (!table_.header.empty())
            usual(table_.header.back().rule, ir::TableRule::CapSep);
        if (ir::table_breaks_pages(table_.environment, table_.option))
            usual(table_.continued, ir::TableRule::TopLine);
    }
    return std::move(table_);
}

} // namespace

std::string strip_comment_decorations(std::string_view raw) {
    std::string_view text  = trim(raw);
    bool             block = false;
    if (text.starts_with("/*")) {
        block = true;
        // block_open() is guaranteed to succeed: the starts_with check above
        // already established the "/*" it requires.
        text = block_open()(parse::cursor{text})->rest.remaining();
        if (text.ends_with("*/"))
            text.remove_suffix(2);
    }
    // Separation is a property of the join, not loop-carried state -- the
    // same `bool first` flag latex.cpp's prolog argues against.
    return split_lines(text) |
           std::views::transform([block](std::string_view line) { return strip_line_decoration(line, block); }) |
           std::views::join_with('\n') | std::ranges::to<std::string>();
}

ParseResult parse_docblock(std::string_view raw) {
    const std::string text = strip_comment_decorations(raw);
    return parse_lines(split_lines(text));
}

namespace {

ParseResult parse_lines(const std::vector<std::string_view>& lines) {
    ParseResult result;

    Docblock& block = result.block;
    auto&     diags = result.diags;

    std::vector<std::string> para_lines; // pending paragraph, joined on flush
    std::vector<std::string> item_lines; // pending authored item, joined on flush
    int                      para_line   = 0;
    int                      item_line   = 0;
    bool                     in_itemize  = false;
    bool                     item_open   = false;
    int                      blank_lines = 0;
    using detail::TablePart;
    bool                     in_table          = false;
    bool                     continuation_next = false;
    TableKind                table_kind        = TableKind::None;
    TablePart                table_part        = TablePart::None;
    std::vector<std::string> table_lines;
    int                      table_part_line = 0;
    std::size_t              table_columns   = 0;
    std::size_t              table_rows      = 0;
    std::size_t              table_cells     = 0;
    int                      last_rank       = -1;
    // The element that set `last_rank`, carried alongside it so the
    // ordering note can name what the offending tag came after: "\effects
    // appears after \remarks" says which of the two lines to move, where "out
    // of canonical order" left the reader to work it out. Only meaningful
    // once last_rank > -1, which is the same condition the note fires under.
    ir::ElementKind last_kind = ir::ElementKind::Effects;

    auto current_element = [&]() -> Element* { return block.elements.empty() ? nullptr : &block.elements.back(); };
    InformativeBody* informative = nullptr;
    std::string_view informative_name;
    int              informative_line = 0;
    // The note or example around the one being read, where that one is under
    // an item of a list in it.
    struct Informative {
        InformativeBody*                        body = nullptr;
        std::string_view                        name;
        int                                     line = 0;
        std::optional<std::vector<std::size_t>> lists_around;
    };
    std::vector<Informative> enclosing;
    bool                     in_code   = false;
    int                      code_line = 0;
    // Whether the code block or list being read opens a numbered paragraph of
    // its own (issue #340); read when the block is made.
    bool code_opens = false;
    bool item_opens = false;
    // The indentation of each open list's `\item` lines, the outermost first:
    // an `\item` indented past the last opens a list inside the item before it
    // (issue #390). The depth of the `\item` being read.
    std::vector<std::size_t> item_indents;
    std::size_t              item_depth = 0;
    // The depth of the item that the code block, the table or the paragraph
    // being read is under, if it is under one (issue #367).
    std::optional<std::size_t> code_owner;
    std::optional<std::size_t> table_owner;
    std::optional<std::size_t> paragraph_owner;
    // The lists around the note or the example being read, where it is under an
    // item of one: the list goes on after it.
    std::optional<std::vector<std::size_t>> lists_around;
    // The table being read, in whichever body holds it.
    Table2D* open_table = nullptr;
    Table1D* open_flat  = nullptr;
    // The indentation of the `\codeblock` line, which its lines share and
    // which is the docblock's layout, not the code's.
    std::size_t              code_indent = 0;
    std::vector<std::string> code_lines;
    // The label of the `\formula` being read, which is read as a code block
    // is: its lines, to its closing tag, less the tag's indentation.
    std::optional<std::string> formula_label;
    // The environment of the `\bnf` or `\outputblock` being read, read so
    // too, and the tag that ends the block being read.
    std::optional<std::string> environment;
    std::string_view           end_tag = "\\endcodeblock";
    // The `\table` being read.
    std::optional<TableReader> general_table;

    auto current_body = [&]() -> DescriptionBody& {
        return current_element() == nullptr ? block.leading : current_element()->body;
    };
    // The list the items being read go into, if there is one.
    auto current_list = [&]() -> Itemize* {
        if (informative != nullptr)
            return informative->empty() ? nullptr : std::get_if<Itemize>(&informative->back());
        auto& body = current_body();
        return body.empty() ? nullptr : std::get_if<Itemize>(&body.back());
    };
    // The open list at `depth`: the outermost, or one inside the last item of
    // the list around it.
    auto list_at = [&](std::size_t depth) -> Itemize* {
        Itemize* list = current_list();
        // substrate generic algorithm: tree walk: a descent through the last item of each level.
        for (std::size_t d = 0; d < depth && list != nullptr; ++d)
            list = list->items.empty() || list->items.back().blocks.empty()
                       ? nullptr
                       : std::get_if<Itemize>(&list->items.back().blocks.back());
        return list;
    };
    // Puts a block where it belongs: under the last item of the list at
    // `owner`'s depth, or in the note, element or leading body being read.
    auto place = [&]<class T>(std::optional<std::size_t> owner, T value) -> T* {
        if (owner)
            return &std::get<T>(list_at(*owner)->items.back().blocks.emplace_back(std::move(value)));
        if constexpr (std::constructible_from<InformativeBlock, T>) {
            if (informative != nullptr)
                return &std::get<T>(informative->emplace_back(std::move(value)));
        }
        return &std::get<T>(current_body().emplace_back(std::move(value)));
    };
    // The depth of the item that a block's tag is under: the deepest open one it
    // is indented past (issue #367). The list is then still open, and otherwise
    // it has ended.
    auto owner_of = [&](std::string_view line) -> std::optional<std::size_t> {
        if (!std::exchange(in_itemize, false))
            return std::nullopt;
        const auto indent =
            static_cast<std::size_t>(std::ranges::find_if_not(line, [](char c) { return c == ' '; }) - line.begin());
        const auto under =
            std::ranges::find_last_if(std::views::iota(std::size_t{0}, item_indents.size()), [&](std::size_t d) {
                return item_indents[d] < indent && list_at(d) != nullptr && !list_at(d)->items.empty();
            });
        if (under.empty())
            return std::nullopt;
        const std::size_t depth = *under.begin();
        item_indents.resize(depth + 1);
        in_itemize = true;
        return depth;
    };
    auto finish_code = [&] {
        const auto dedent = [&](const std::string& code_line) {
            const std::size_t blanks =
                std::min(code_indent,
                         code_line.find_first_not_of(' ') == std::string::npos ? code_line.size()
                                                                               : code_line.find_first_not_of(' '));
            return code_line.substr(blanks);
        };
        std::string text =
            code_lines | std::views::transform(dedent) | std::views::join_with('\n') | std::ranges::to<std::string>();
        code_lines.clear();
        in_code          = false;
        const auto owner = std::exchange(code_owner, std::nullopt);
        const bool opens = std::exchange(code_opens, false) && !owner;
        // The list goes on after a block that is under one of its items: a
        // following `\item` is the next of them.
        if (!owner)
            continuation_next = true;
        if (const auto label = std::exchange(formula_label, std::nullopt)) {
            place(owner, Formula{*label, std::move(text), opens});
            return;
        }
        if (const auto name = std::exchange(environment, std::nullopt)) {
            place(owner, EnvironmentBlock{*name, std::move(text), opens});
            return;
        }
        // An escape the draft's listings use, `@\exposid{val}@`, is read as the
        // span it stands for, as `specgen import` reads the draft's own, so
        // every backend writes the name in its form (issue #406). An escape
        // the importer has no kind for stays as written.
        ir::CodeText code = draft_import::parse_listing(text);
        code.origin       = {};
        place(owner, AuthoredCode{std::move(code), opens});
    };

    auto flush_paragraph = [&] {
        if (para_lines.empty())
            return;
        std::string joined = para_lines | std::views::join_with(' ') | std::ranges::to<std::string>();
        para_lines.clear();
        std::string_view content = trim(joined);
        if (content.empty())
            return;
        // A further paragraph under an item is in no numbered paragraph of its
        // own to continue.
        const auto owner = std::exchange(paragraph_owner, std::nullopt);
        place(owner,
              BodyParagraph{parse_inlines(content, para_line, diags),
                            !owner && std::exchange(continuation_next, false)});
    };

    auto flush_item = [&] {
        if (!item_open)
            return;
        item_open          = false;
        std::string joined = item_lines | std::views::join_with(' ') | std::ranges::to<std::string>();
        item_lines.clear();
        const std::string_view content = trim(joined);
        if (content.empty() && !block_under(lines, static_cast<std::size_t>(item_line) - 1)) {
            diags.push_back({Severity::Error, item_line, "\\item requires content"});
            return;
        }
        ListItem parsed{parse_inlines(content, item_line, diags)};
        if (item_depth > 0) {
            if (Itemize* nested = list_at(item_depth)) {
                nested->items.push_back(std::move(parsed));
                return;
            }
        }
        if (informative != nullptr) {
            if (informative->empty() || !std::holds_alternative<Itemize>(informative->back()))
                informative->push_back(Itemize{});
            std::get<Itemize>(informative->back()).items.push_back(std::move(parsed));
        } else {
            auto& body = current_body();
            if (body.empty() || !std::holds_alternative<Itemize>(body.back()) || item_opens)
                body.push_back(Itemize{.items = {}, .opens_paragraph = std::exchange(item_opens, false)});
            std::get<Itemize>(body.back()).items.push_back(std::move(parsed));
        }
    };

    auto flush_table_part = [&] {
        if (table_part == TablePart::None)
            return;
        const std::string joined = table_lines | std::views::join_with(' ') | std::ranges::to<std::string>();
        table_lines.clear();
        const std::string_view content = trim(joined);
        if (content.empty()) {
            diags.push_back(
                {Severity::Error, table_part_line, "table caption, header, and cell text cannot be empty"});
            table_part = TablePart::None;
            return;
        }
        if (table_kind == TableKind::TwoD && open_table != nullptr) {
            ProseParagraph paragraph = parse_inlines(content, table_part_line, diags);
            auto&          table     = *open_table;
            foundation::match(
                table_part,
                foundation::when<TablePart::Caption>([&] { table.caption = std::move(paragraph); }),
                foundation::when<TablePart::Column1>([&] { table.column1 = std::move(paragraph); }),
                foundation::when<TablePart::Column2>([&] { table.column2 = std::move(paragraph); }),
                foundation::when<TablePart::RowHeader>([&] { table.rows.back().header = std::move(paragraph); }),
                foundation::when<TablePart::Cell1>([&] { table.rows.back().cell1 = std::move(paragraph); }),
                foundation::when<TablePart::Cell2>([&] { table.rows.back().cell2 = std::move(paragraph); }),
                foundation::when<TablePart::None>([] { std::unreachable(); }));
        } else if (table_kind == TableKind::Flat && open_flat != nullptr) {
            ProseParagraph paragraph = parse_inlines(content, table_part_line, diags);
            auto&          table     = *open_flat;
            foundation::match(
                table_part,
                foundation::when<TablePart::Caption>([&] { table.caption = std::move(paragraph); }),
                foundation::when<TablePart::Column1>([&] { table.column1 = std::move(paragraph); }),
                foundation::when<TablePart::Column2>([&] { table.column2 = std::move(paragraph); }),
                // \row's own text: the flat table's first column
                foundation::when<TablePart::RowHeader>([&] { table.rows.back().cell1 = std::move(paragraph); }),
                // \libtab2's one \cell: the second column
                foundation::when<TablePart::Cell1>([&] { table.rows.back().cell2 = std::move(paragraph); }),
                // arity 1: \cell never reaches a second slot (see table_cell_arity)
                foundation::when<TablePart::Cell2>([] { std::unreachable(); }),
                foundation::when<TablePart::None>([] { std::unreachable(); }));
        }
        table_part = TablePart::None;
    };

    auto finish_table = [&](int lineno, bool missing_end) {
        flush_table_part();
        const std::string_view open_tag = table_open_name(table_kind);
        const std::size_t      arity    = table_cell_arity(table_kind);
        if (missing_end)
            diags.push_back({Severity::Error, lineno, std::format("missing \\{}", table_end_name(table_kind))});
        if (table_columns != 2)
            diags.push_back(
                {Severity::Error,
                 lineno,
                 std::format("\\{} requires exactly two \\column entries; found {}", open_tag, table_columns)});
        if (table_rows == 0)
            diags.push_back({Severity::Error, lineno, std::format("\\{} requires at least one \\row", open_tag)});
        else if (table_cells != arity)
            diags.push_back({Severity::Error,
                             lineno,
                             std::format("the final \\row requires exactly {} \\cell {}; found {}",
                                         cell_arity_word(arity),
                                         cell_noun(arity),
                                         table_cells)});
        in_table = false;
        if (!std::exchange(table_owner, std::nullopt))
            continuation_next = true;
        open_table = nullptr;
        open_flat  = nullptr;
        table_part = TablePart::None;
    };

    auto handle_marker = [&](const MarkerInfo& info, std::string_view after, int lineno) {
        const std::string name{info.spelling};
        bool              arg_replaced_value = false;
        bool              targeted           = false;

        // Each case answers whether the marker is well formed enough to go on
        // to the checks below; false is a marker already reported.
        const bool well_formed = foundation::match(
            info.arity,
            foundation::when<MarkerArity::Flag>([] { return true; }),
            foundation::when<MarkerArity::ParenOptional>([&] { // \expos(name)
                auto arg = parse::opt(paren_arg())(parse::cursor{after});
                if (!arg.has_value()) {
                    diags.push_back({Severity::Error, lineno, "unterminated '(' in \\" + name});
                    return false;
                }
                if (arg->value) {
                    std::string parsed{trim(*arg->value)};
                    after              = trim(arg->rest.remaining());
                    arg_replaced_value = info.set_arg(block.markers, std::move(parsed));
                }
                return true;
            }),
            foundation::when<MarkerArity::RestRequired>([&] { // \at anchor, \group id
                std::string_view arg = trim(after);
                if (arg.empty()) {
                    diags.push_back({Severity::Error, lineno, std::string(info.missing_arg_error)});
                    return false;
                }
                arg_replaced_value = info.set_arg(block.markers, std::string(arg));
                after              = {};
                return true;
            }),
            foundation::when<MarkerArity::RestOptional>([&] { // \seebelow [target], \also [id]
                std::string_view arg = trim(after);
                if (!arg.empty()) {
                    info.set_arg(block.markers, std::string(arg));
                    if (name == "seebelow" && arg != "noexcept" && arg != "explicit")
                        diags.push_back(
                            {Severity::Error,
                             lineno,
                             std::format("unknown \\seebelow target '{}'; expected 'noexcept' or 'explicit'", arg)});
                    if (name == "omit" && arg != "noexcept" && arg != "default")
                        diags.push_back(
                            {Severity::Error,
                             lineno,
                             std::format("unknown \\omit target '{}'; expected 'noexcept' or 'default'", arg)});
                    // A targeted `\omit` leaves a part of the declaration out and
                    // keeps the declaration (issue #385), so it is not the flag.
                    targeted = name == "omit";
                }
                after = {};
                return true;
            }));
        if (!well_formed)
            return;

        // Markers with no dedicated flag (arity RestRequired, e.g. \at and
        // \group) have nothing else to signal a repeat occurrence, so the
        // setter's report of an already-present value stands in for it.
        // Flagged markers get the same diagnostic below, keyed off the flag.
        if (info.flag == nullptr && arg_replaced_value)
            diags.push_back({Severity::Warning, lineno, "duplicate \\" + name + " marker"});

        if (!trim(after).empty())
            diags.push_back({Severity::Warning, lineno, "trailing text after \\" + name + " ignored"});
        if (info.flag != nullptr && !targeted) {
            if (block.markers.*(info.flag))
                diags.push_back({Severity::Warning, lineno, "duplicate \\" + name + " marker"});
            block.markers.*(info.flag) = true;
        }
    };

    // Where the docblock's first line that says something is, which is where
    // `\itemdescr` goes.
    const auto first_said = std::ranges::find_if_not(lines, is_blank) - lines.begin();

    // substrate generic algorithm: cursor scan: multi-way stateful sequencing across
    // lines, not a fold. It threads five pieces of state (para_lines,
    // para_line, last_rank, block.leading, block.elements) and
    // calls flush_paragraph() from several different branches depending on
    // what kind of line was just read; a fold whose accumulator bundles all
    // five and whose combining function contains the same branching is the
    // same state machine wearing a different hat, not a simplification.
    // `i` itself is read-only here -- used only to derive lineno and to read
    // lines[i] at the current position, never to write elsewhere -- so per
    // CODING_RULES's index tell it still drops in favor of enumerate.
    for (auto [i, line] : lines | std::views::enumerate) {
        const int lineno = static_cast<int>(i) + 1;

        // A block under a table's cell is read with the cell.
        if (general_table && general_table->block_line(line, lineno))
            continue;

        if (in_code) {
            if (trim(line) == end_tag)
                finish_code();
            else
                code_lines.emplace_back(line);
            continue;
        }

        if (is_blank(line)) {
            if (in_table || general_table)
                continue;
            flush_item();
            flush_paragraph();
            // One blank ends an item while preserving the enclosing
            // paragraph. Two end that paragraph, including after a table
            // terminator, so following prose starts a new one (issue #249).
            if (++blank_lines >= 2) {
                in_itemize        = false;
                continuation_next = false;
                paragraph_owner.reset();
            }
            continue;
        }
        // Two blank decorated lines before a note, an example, a code block, a
        // list or a table say it opens a numbered paragraph of its own, as
        // they say it of prose after one (issue #340). Inside a note or an
        // example nothing is numbered, and the first block of a body opens
        // its paragraph regardless.
        const bool opens_here =
            std::exchange(blank_lines, 0) >= 2 && informative == nullptr && !current_body().empty();

        std::string_view stripped = trim(line);
        auto             tag      = parse::opt(tag_head())(parse::cursor{stripped});

        if (tag->value && *tag->value != "iref" && !is_docblock_tag(*tag->value)) {
            const auto after = trim(tag->rest.remaining());
            // Argument syntax distinguishes raw macros from likely misspelled
            // tags. Both recover as prose, without flushing the active block.
            if (!tag->value->empty() && !after.starts_with('{') && !after.starts_with('[') && !after.starts_with('*'))
                diags.push_back(
                    {Severity::Error, lineno, std::format("unknown tag \\{}; line kept as prose", *tag->value)});
            tag->value.reset();
        }

        if (general_table) {
            const bool is_tag = tag->value && *tag->value != "iref";
            if (!is_tag) {
                general_table->text(stripped, lineno);
                continue;
            }
            const std::string_view name    = *tag->value;
            const std::string_view after   = trim(tag->rest.remaining());
            const bool             ended   = name == "endtable";
            const bool             missing = ir::element_from_name(name) || ends_informative(name);
            if (!ended && !missing) {
                general_table->tag(name, after, lineno, line.find_first_not_of(' '));
                continue;
            }
            if (missing)
                diags.push_back({Severity::Error, lineno, "missing \\endtable"});
            else if (!after.empty())
                diags.push_back({Severity::Warning, lineno, "trailing text after \\endtable ignored"});
            const auto owner = std::exchange(table_owner, std::nullopt);
            place(owner, general_table->finish(lineno));
            general_table.reset();
            if (!owner)
                continuation_next = true;
            if (ended)
                continue;
            // The tag that found the table open is read below.
        }

        if (tag->value && in_table && *tag->value != "iref") {
            const std::string_view name  = *tag->value;
            const std::string_view after = trim(tag->rest.remaining());
            if (name == "lib2dtab2" || name == "libtab2") {
                diags.push_back({Severity::Error, lineno, std::format("nested \\{} is not allowed", name)});
                continue;
            }
            if (name == "column") {
                flush_table_part();
                if (table_rows != 0)
                    diags.push_back({Severity::Error, lineno, "\\column must precede every \\row"});
                ++table_columns;
                if (table_columns > 2) {
                    diags.push_back(
                        {Severity::Error,
                         lineno,
                         std::format("\\{} accepts exactly two \\column entries", table_open_name(table_kind))});
                    table_part = TablePart::None;
                } else {
                    table_part = table_columns == 1 ? TablePart::Column1 : TablePart::Column2;
                }
                table_part_line = lineno;
                if (table_part != TablePart::None)
                    table_lines.emplace_back(after);
                continue;
            }
            if (name == "row") {
                flush_table_part();
                if (table_columns != 2)
                    diags.push_back({Severity::Error, lineno, "\\row requires two preceding \\column entries"});
                const std::size_t arity = table_cell_arity(table_kind);
                if (table_rows != 0 && table_cells != arity)
                    diags.push_back({Severity::Error,
                                     lineno,
                                     std::format("the preceding \\row requires exactly {} \\cell {}; found {}",
                                                 cell_arity_word(arity),
                                                 cell_noun(arity),
                                                 table_cells)});
                ++table_rows;
                table_cells = 0;
                if (open_table != nullptr || open_flat != nullptr) {
                    if (table_kind == TableKind::TwoD && open_table != nullptr)
                        open_table->rows.emplace_back();
                    else if (table_kind == TableKind::Flat && open_flat != nullptr)
                        open_flat->rows.emplace_back();
                }
                table_part      = TablePart::RowHeader;
                table_part_line = lineno;
                table_lines.emplace_back(after);
                continue;
            }
            if (name == "cell") {
                flush_table_part();
                if (table_rows == 0) {
                    diags.push_back({Severity::Error, lineno, "\\cell requires a preceding \\row"});
                    continue;
                }
                ++table_cells;
                const std::size_t arity = table_cell_arity(table_kind);
                if (table_cells > arity) {
                    diags.push_back({Severity::Error,
                                     lineno,
                                     std::format("each \\row accepts exactly {} \\cell {}",
                                                 cell_arity_word(arity),
                                                 cell_noun(arity))});
                    table_part = TablePart::None;
                } else {
                    table_part = table_cells == 1 ? TablePart::Cell1 : TablePart::Cell2;
                }
                table_part_line = lineno;
                if (table_part != TablePart::None)
                    table_lines.emplace_back(after);
                continue;
            }
            if (name == table_end_name(table_kind)) {
                if (!after.empty())
                    diags.push_back(
                        {Severity::Warning, lineno, std::format("trailing text after \\{} ignored", name)});
                finish_table(lineno, false);
                continue;
            }
            if (ir::element_from_name(name) || ends_informative(name)) {
                finish_table(lineno, true);
                // Process the new element below after closing the malformed table.
            } else {
                diags.push_back({Severity::Error,
                                 lineno,
                                 std::format("unexpected \\{} inside \\{}", name, table_open_name(table_kind))});
                continue;
            }
        }

        if (tag->value && *tag->value != "iref") {
            std::string_view name  = *tag->value;
            std::string_view after = tag->rest.remaining();

            // A `\par` with no paragraph before the next tag says nothing.
            if (para_lines.empty())
                paragraph_owner.reset();

            if (informative != nullptr && find_marker(name) != nullptr) {
                diags.push_back({Severity::Error,
                                 lineno,
                                 "structural and extraction markers are not allowed inside informative blocks"});
                continue;
            }

            if (name == "covers") {
                // Validator metadata. `\covers constraints P` names the element
                // it is about, for one this docblock does not author -- the
                // description is inherited (`\asdraft`) -- and is held on the
                // block; `\covers P` leaves the current authored paragraph or
                // list intact and attaches to its element.
                auto                           predicate = trim(after);
                std::optional<ir::ElementKind> scoped;
                if (const std::size_t space = predicate.find_first_of(" \t");
                    space != std::string_view::npos && informative == nullptr) {
                    const auto word = predicate.substr(0, space);
                    if (const auto kind = ir::element_from_name(word);
                        kind && (*kind == ir::ElementKind::Constraints || *kind == ir::ElementKind::Mandates)) {
                        scoped    = kind;
                        predicate = trim(predicate.substr(space));
                    }
                }
                Element* element = scoped ? nullptr : current_element();
                if (!scoped &&
                    (element == nullptr || informative != nullptr ||
                     (element->kind != ir::ElementKind::Constraints && element->kind != ir::ElementKind::Mandates))) {
                    diags.push_back(
                        {Severity::Error, lineno, "\\covers requires a normative Constraints or Mandates element"});
                    continue;
                }
                const bool negative = predicate.starts_with('!');
                if (negative)
                    predicate = trim(predicate.substr(1));
                if (predicate.empty() || predicate.starts_with('!') || predicate.find('`') != std::string_view::npos) {
                    diags.push_back(
                        {Severity::Error, lineno, "\\covers requires a predicate, optionally prefixed by !"});
                    continue;
                }
                ProseParagraph claim{
                    InlineCode{std::string(predicate)}, InlineText{" is "}, InlineCode{negative ? "false" : "true"}};
                if (scoped)
                    block.kind_covers.push_back({*scoped, std::move(claim), lineno});
                else
                    element->coverage.push_back(std::move(claim));
                continue;
            }

            if (const InformativeTag* opened = informative_tag(name)) {
                flush_item();
                flush_paragraph();
                const auto owner = owner_of(line);
                if (informative != nullptr && !owner) {
                    diags.push_back({Severity::Error, lineno, "notes and examples cannot nest"});
                    continue;
                }
                const bool opens = opens_here && !owner;
                if (informative != nullptr)
                    enclosing.push_back(
                        {informative, informative_name, informative_line, std::exchange(lists_around, std::nullopt)});
                if (opened->example)
                    informative =
                        &place(owner, Example{.body = {}, .opens_paragraph = opens, .tail = opened->tail})->body;
                else
                    informative =
                        &place(owner, Note{.body = {}, .opens_paragraph = opens, .tail = opened->tail})->body;
                // Its own lists are read apart from the ones around it.
                if (owner) {
                    lists_around      = std::exchange(item_indents, {});
                    in_itemize        = false;
                    continuation_next = false;
                }
                informative_name = opened->name;
                informative_line = lineno;
                const auto lead  = trim(after);
                if (!lead.empty()) {
                    para_line = lineno;
                    para_lines.emplace_back(lead);
                }
                continue;
            }
            if (ends_informative(name)) {
                flush_item();
                flush_paragraph();
                if (informative == nullptr)
                    diags.push_back({Severity::Error, lineno, std::format("\\{} appears outside its block", name)});
                else if (name != std::format("end{}", informative_name))
                    diags.push_back({Severity::Error,
                                     lineno,
                                     std::format("expected \\end{}, found \\{}", informative_name, name)});
                if (!trim(after).empty())
                    diags.push_back(
                        {Severity::Warning, lineno, std::format("trailing text after \\{} ignored", name)});
                // Under an item, the list goes on; otherwise the paragraph does.
                in_itemize        = lists_around.has_value();
                continuation_next = !in_itemize;
                if (lists_around)
                    item_indents = *std::exchange(lists_around, std::nullopt);
                if (enclosing.empty()) {
                    informative      = nullptr;
                    informative_name = {};
                } else {
                    const Informative outer = std::move(enclosing.back());
                    enclosing.pop_back();
                    informative      = outer.body;
                    informative_name = outer.name;
                    informative_line = outer.line;
                    lists_around     = outer.lists_around;
                }
                continue;
            }
            // The paragraph after `\par` is the draft's: a further paragraph
            // of the numbered paragraph that the one before it is in, or,
            // indented past an `\item`, a further paragraph of that item.
            if (name == "par") {
                flush_item();
                flush_paragraph();
                paragraph_owner = owner_of(line);
                if (!paragraph_owner)
                    continuation_next = true;
                const auto lead = trim(after);
                if (!lead.empty()) {
                    para_line = lineno;
                    para_lines.emplace_back(lead);
                }
                continue;
            }
            if (name == "codeblock" || name == "formula" || name == "bnf" || name == "outputblock") {
                flush_item();
                flush_paragraph();
                code_owner        = owner_of(line);
                const auto indent = static_cast<std::size_t>(
                    std::ranges::find_if_not(line, [](char c) { return c == ' '; }) - line.begin());
                in_code     = true;
                code_line   = lineno;
                code_opens  = opens_here;
                code_indent = indent;
                end_tag     = name == "formula"       ? "\\endformula"
                              : name == "bnf"         ? "\\endbnf"
                              : name == "outputblock" ? "\\endoutputblock"
                                                      : "\\endcodeblock";
                if (name == "formula") {
                    // `{label}`, and nothing after it.
                    const std::string_view head  = trim(after);
                    const std::size_t      close = head.find('}');
                    const bool good = head.starts_with('{') && close != std::string_view::npos && close > 1;
                    if (!good)
                        diags.push_back({Severity::Error, lineno, "\\formula requires a label: \\formula{label}"});
                    else if (!trim(head.substr(close + 1)).empty())
                        diags.push_back({Severity::Warning, lineno, "trailing text after \\formula{label} ignored"});
                    formula_label = good ? std::string{head.substr(1, close - 1)} : std::string{};
                } else if (name == "bnf") {
                    // `{environment}`, and nothing after it.
                    const std::string_view head  = trim(after);
                    const std::size_t      close = head.find('}');
                    const bool             good  = head.starts_with('{') && close != std::string_view::npos &&
                                                   ir::is_grammar_environment(head.substr(1, close - 1));
                    if (!good)
                        diags.push_back(
                            {Severity::Error, lineno, "\\bnf requires a grammar environment: \\bnf{ncbnf}"});
                    else if (!trim(head.substr(close + 1)).empty())
                        diags.push_back({Severity::Warning, lineno, "trailing text after \\bnf{name} ignored"});
                    environment = good ? std::string{head.substr(1, close - 1)} : std::string{"ncbnf"};
                } else {
                    if (name == "outputblock")
                        environment = "outputblock";
                    if (!trim(after).empty())
                        diags.push_back({Severity::Warning,
                                         lineno,
                                         std::format("trailing text after \\{} ignored", std::string_view{name})});
                }
                continue;
            }
            if (name == "endcodeblock" || name == "endformula" || name == "endbnf" || name == "endoutputblock") {
                diags.push_back(
                    {Severity::Error, lineno, std::format("\\{} appears outside its block", std::string_view{name})});
                continue;
            }
            if (auto kind = ir::element_from_name(name)) {
                flush_item();
                flush_paragraph();
                if (informative != nullptr) {
                    diags.push_back({Severity::Error,
                                     lineno,
                                     std::format("missing \\end{} before element tag", informative_name)});
                    informative      = nullptr;
                    informative_name = {};
                    lists_around.reset();
                    enclosing.clear();
                }
                if (std::ranges::any_of(block.elements, [kind](const Element& e) { return e.kind == *kind; }))
                    diags.push_back(
                        {Severity::Warning, lineno, "duplicate \\" + std::string(name) + " element; both kept"});
                if (ir::canonical_rank(*kind) < last_rank)
                    diags.push_back({Severity::Note,
                                     lineno,
                                     "\\" + std::string(name) + " appears after \\" +
                                         std::string(ir::element_name(last_kind)) + "; output is canonicalized"});
                if (ir::canonical_rank(*kind) > last_rank) {
                    last_rank = ir::canonical_rank(*kind);
                    last_kind = *kind;
                }
                block.elements.push_back(Element{.kind = *kind, .body = {}, .line = lineno});
                in_itemize = false;
                // A `\par` line before the tag says the element has no
                // paragraph number of its own.
                const auto before     = lines | std::views::take(i) | std::views::reverse;
                const auto previous   = std::ranges::find_if_not(before, is_blank);
                continuation_next     = previous != before.end() && trim(*previous) == "\\par";
                table_kind            = TableKind::None;
                std::string_view lead = trim(after);
                if (!lead.empty()) {
                    para_lines.emplace_back(lead);
                    para_line = lineno;
                }
            } else if (name == "lib2dtab2" || name == "libtab2") {
                flush_item();
                flush_paragraph();
                const TableKind        kind     = name == "lib2dtab2" ? TableKind::TwoD : TableKind::Flat;
                const std::string_view open_tag = table_open_name(kind);
                const TableHead        head     = parse_table_head(after, lineno, diags, open_tag);
                table_owner                     = owner_of(line);
                const bool opens                = opens_here && !table_owner;
                if (current_element() == nullptr && informative == nullptr && !table_owner)
                    diags.push_back(
                        {Severity::Error, lineno, std::format("\\{} requires a preceding element tag", open_tag)});
                else {
                    if (kind == TableKind::TwoD)
                        open_table =
                            place(table_owner, Table2D{.stable_name = head.stable_name, .opens_paragraph = opens});
                    else
                        open_flat =
                            place(table_owner, Table1D{.stable_name = head.stable_name, .opens_paragraph = opens});
                }
                in_table        = true;
                table_kind      = kind;
                table_columns   = 0;
                table_rows      = 0;
                table_cells     = 0;
                table_part      = TablePart::Caption;
                table_part_line = lineno;
                table_lines.emplace_back(head.caption);
            } else if (name == "table") {
                flush_item();
                flush_paragraph();
                table_owner = owner_of(line);
                general_table.emplace(after, lineno, opens_here && !table_owner, diags);
            } else if (name == "endtable") {
                diags.push_back({Severity::Error, lineno, "\\endtable appears outside its block"});
            } else if (name == "endlib2dtab2" || name == "endlibtab2" || name == "column" || name == "row" ||
                       name == "cell" || ir::table_rule_from_name(name)) {
                diags.push_back({Severity::Error, lineno, std::format("\\{} appears outside a table", name)});
            } else if (name == "item") {
                flush_paragraph();
                flush_item();
                const auto indent = static_cast<std::size_t>(
                    std::ranges::find_if_not(line, [](char c) { return c == ' '; }) - line.begin());
                if (!in_itemize) {
                    item_opens   = opens_here;
                    item_indents = {indent};
                } else if (Itemize* list = list_at(item_indents.size() - 1);
                           indent > item_indents.back() && list != nullptr && !list->items.empty()) {
                    // Indented past the items of the list it is in, it opens a
                    // list inside the last of them (issue #390).
                    list->items.back().blocks.emplace_back(Itemize{});
                    item_indents.push_back(indent);
                } else {
                    // substrate generic algorithm: effect walk: closes the lists it is not indented as deep as.
                    while (item_indents.size() > 1 && indent < item_indents.back())
                        item_indents.pop_back();
                }
                item_depth                  = item_indents.size() - 1;
                in_itemize                  = true;
                item_open                   = true;
                item_line                   = lineno;
                const std::string_view lead = trim(after);
                if (!lead.empty())
                    item_lines.emplace_back(lead);
            } else if (name == "verbatim-synopsis") {
                flush_item();
                flush_paragraph();
                handle_marker(*find_marker(name), after, lineno);
                block.verbatim_synopsis =
                    lines | std::views::drop(i + 1) | std::views::join_with('\n') | std::ranges::to<std::string>();
                break;
            } else if (name == "verbatim-itemdecl") {
                flush_item();
                flush_paragraph();
                handle_marker(*find_marker(name), after, lineno);
                block.verbatim_itemdecl =
                    lines | std::views::drop(i + 1) | std::views::join_with('\n') | std::ranges::to<std::string>();
                break;
            } else if (name == "synopsis-here") {
                // Where the synopsis stands among a class's leading
                // paragraphs (issue #292): the blocks so far precede it. It
                // ends the paragraph in progress, as a blank line would, and
                // has nothing to divide once a labelled element has begun.
                flush_item();
                flush_paragraph();
                if (current_element() != nullptr || informative != nullptr)
                    diags.push_back({Severity::Error,
                                     lineno,
                                     "\\synopsis-here divides the leading paragraphs, so it comes before the "
                                     "first labelled element"});
                else if (block.markers.synopsis_here)
                    diags.push_back({Severity::Warning, lineno, "duplicate \\synopsis-here marker"});
                else
                    block.markers.synopsis_here = block.leading.size();
                if (!trim(after).empty())
                    diags.push_back({Severity::Warning, lineno, "trailing text after \\synopsis-here ignored"});
            } else if (name == "itemdescr" && i != first_said) {
                diags.push_back({Severity::Error, lineno, "\\itemdescr is the first line of its docblock"});
            } else if (const MarkerInfo* info = find_marker(name)) {
                flush_item();
                flush_paragraph();
                handle_marker(*info, after, lineno);
            } else if (name == "returns-equiv") {
                // The marker's old name, which said "equivalent to" about an
                // element that is not one: *Returns* names a value and no
                // effects, so its form is a bare expression (issue #143).
                // Renamed before 1.0 rather than kept as an alias.
                diags.push_back({Severity::Error,
                                 lineno,
                                 "\\returns-equiv is renamed \\returns-expr, which renders the expression of a "
                                 "body that is one `return E;` as *Returns*: `E`; for an Equivalent to: block, "
                                 "use \\effects-equiv"});
            }
            continue;
        }

        if (in_table) {
            if (table_part == TablePart::None)
                diags.push_back(
                    {Severity::Error, lineno, "table continuation has no active caption, header, or cell"});
            else
                table_lines.emplace_back(stripped);
            continue;
        }

        if (in_itemize && item_open) {
            item_lines.emplace_back(stripped);
            continue;
        }
        // The lines of an item's further paragraph leave its list open.
        if (!paragraph_owner && std::exchange(in_itemize, false))
            continuation_next = true;

        // Prose line: accumulate into the pending paragraph.
        if (para_lines.empty())
            para_line = lineno;
        para_lines.emplace_back(stripped);
    }
    if (in_code) {
        diags.push_back({Severity::Error, code_line, std::format("missing {}", end_tag)});
        finish_code();
    }
    if (informative != nullptr)
        diags.push_back({Severity::Error, informative_line, std::format("missing \\end{}", informative_name)});
    if (general_table) {
        const int last = static_cast<int>(lines.size());
        diags.push_back({Severity::Error, last, "missing \\endtable"});
        place(table_owner, general_table->finish(last));
    }
    if (in_table)
        finish_table(lines.empty() ? 0 : static_cast<int>(lines.size()), true);
    flush_item();
    flush_paragraph();

    // Cross checks.
    auto has_element = [&](ir::ElementKind k) {
        return std::any_of(
            block.elements.begin(), block.elements.end(), [k](const Element& e) { return e.kind == k; });
    };
    if (block.markers.effects_equiv && has_element(ir::ElementKind::Effects))
        diags.push_back({Severity::Error, 0, "\\effects and \\effects-equiv are mutually exclusive"});
    if (block.markers.returns_expr && has_element(ir::ElementKind::Returns))
        diags.push_back({Severity::Error, 0, "\\returns and \\returns-expr are mutually exclusive"});
    if (block.markers.also && (!block.leading.empty() || !block.elements.empty()))
        diags.push_back(
            {Severity::Warning, 0, "\\also block should carry no description; they are ignored by grouping"});
    if (block.markers.group_id && block.markers.also)
        diags.push_back({Severity::Error, 0, "\\group and \\also are mutually exclusive"});
    if (block.markers.impdef && block.markers.seebelow)
        diags.push_back({Severity::Error, 0, "\\impdef and \\seebelow are mutually exclusive"});
    if (Markers alone; block.markers.itemdescr) {
        alone.itemdescr = true;
        alone.asdraft   = block.markers.asdraft;
        if (block.markers != alone || block.verbatim_itemdecl)
            diags.push_back({Severity::Error,
                             0,
                             "\\itemdescr is a description with no declaration, so the only marker beside it "
                             "is \\asdraft"});
        else if (!alone.asdraft && block.leading.empty() && block.elements.empty() && block.kind_covers.empty() &&
                 std::ranges::none_of(diags, [](const Diagnostic& d) { return d.severity == Severity::Error; }))
            diags.push_back({Severity::Error,
                             0,
                             "\\itemdescr with nothing after it describes nothing; follow it with \\asdraft or the "
                             "description"});
    }
    if (block.markers.asdraft && (block.markers.omit || block.markers.merge || block.markers.elsewhere))
        diags.push_back({Severity::Error,
                         0,
                         "\\asdraft takes the item's description, so it cannot be \\omit, \\merge or \\elsewhere"});
    if (block.markers.asdraft_synopsis && block.markers.verbatim_synopsis)
        diags.push_back({Severity::Error,
                         0,
                         "\\asdraft-synopsis takes the baseline's synopsis, so it cannot be \\verbatim-synopsis"});
    if (block.markers.elsewhere && block.markers.omit)
        diags.push_back({Severity::Error, 0, "\\elsewhere and \\omit are mutually exclusive"});
    if (block.markers.elsewhere && block.markers.merge)
        diags.push_back({Severity::Error, 0, "\\elsewhere and \\merge are mutually exclusive"});
    if (block.markers.elsewhere && block.markers.expos)
        diags.push_back({Severity::Error, 0, "\\elsewhere and \\expos are mutually exclusive"});
    if (block.markers.expos_name)
        block.markers.expos = true;

    return result;
}

} // namespace

} // namespace beman::specgen::grammar
