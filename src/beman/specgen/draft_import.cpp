// src/beman/specgen/draft_import.cpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/draft_import.hpp>

#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/foundation/overloaded.hpp>
#include <beman/specgen/ir.hpp>

#include <algorithm>
#include <array>
#include <concepts>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <format>
#include <fstream>
#include <ios>
#include <iterator>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::draft_import {

namespace {

using beman::specgen::foundation::overloaded;
using Lines = std::span<const std::string>;

// --- text helpers ------------------------------------------------------------

std::string_view trim(std::string_view s) {
    const auto not_space = [](unsigned char c) { return std::isspace(c) == 0; };
    const auto first     = std::ranges::find_if(s, not_space);
    if (first == s.end())
        return {};
    const auto last = std::ranges::find_if(s | std::views::reverse, not_space);
    return std::string_view(first, last.base());
}

bool is_letter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }

std::vector<std::string> split_lines(std::string_view text) {
    std::vector<std::string> lines;
    // substrate generic algorithm: a split that keeps the empty lines, which
    // std::views::split on a string_view does, but yields subranges that must
    // be rebuilt as strings one at a time anyway.
    std::size_t begin = 0;
    // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
    while (begin <= text.size()) {
        const std::size_t end = text.find('\n', begin);
        if (end == std::string_view::npos) {
            if (begin < text.size())
                lines.emplace_back(text.substr(begin));
            break;
        }
        lines.emplace_back(text.substr(begin, end - begin));
        begin = end + 1;
    }
    return lines;
}

// A prose line with its LaTeX comment removed. A `%` that is not escaped ends
// the line, and TeX discards everything from it through the line end, so that
// line break is not a space. A space written before the `%` is one all the
// same (`is % Overfull`): only `text%` joins the next line to this one.
struct ProseLine {
    std::string_view text;
    bool             space_after = true; // what follows on a later line is a word apart
    bool             comment     = false;
};

// Where one source line stands in the prose joined from it, and how it ended.
struct SourceLine {
    std::size_t begin   = 0;
    std::size_t end     = 0;
    bool        comment = false; // a `%` ended it
    bool        spaced  = false; // ... with a space written before it
    bool        below   = false; // stood below the element's macro the prose follows
};

ProseLine strip_comment(std::string_view line) {
    // substrate generic algorithm: cursor scan: the first unescaped `%` is a scan with
    // look-behind, which no ranges algorithm expresses without an index.
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (line[i] == '\\') {
            ++i;
            continue;
        }
        if (line[i] == '%') {
            const bool spaced = i > 0 && std::isspace(static_cast<unsigned char>(line[i - 1])) != 0;
            return {trim(line.substr(0, i)), spaced, true};
        }
    }
    return {trim(line), true, false};
}

// Prose lines joined into one string: a line break is a space unless the
// line ended in `%` with no space before it. A line that is empty, or is a
// comment and nothing else, says nothing and changes nothing: TeX skips the
// spaces that open a line, so `a`, `% note`, `b` reads `a b` and `a%`,
// `% note`, `b` reads `ab`.
std::string join_prose(Lines lines, std::vector<SourceLine>* sources = nullptr) {
    std::string out;
    bool        space = false;
    // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
    for (const std::string& raw : lines) {
        const ProseLine line = strip_comment(raw);
        if (line.text.empty())
            continue;
        if (space && !out.empty())
            out += ' ';
        const std::size_t begin = out.size();
        out += line.text;
        space = line.space_after;
        if (sources != nullptr)
            sources->push_back({begin, out.size(), line.comment, line.comment && line.space_after});
    }
    return out;
}

bool starts_with_command(std::string_view line, std::string_view command) {
    const std::string_view t = trim(line);
    if (!t.starts_with(command))
        return false;
    return t.size() == command.size() || !is_letter(t[command.size()]);
}

// The `{...}` group at `pos`, balanced; an escaped brace does not count.
struct Braced {
    std::string inner;
    std::size_t next = 0;
};

std::optional<Braced> read_braced(std::string_view s, std::size_t pos, char open = '{', char close = '}') {
    if (pos >= s.size() || s[pos] != open)
        return std::nullopt;
    int         depth = 0;
    std::size_t i     = pos;
    // substrate generic algorithm: cursor scan: a balanced-delimiter scan with an escape
    // look-behind.
    for (; i < s.size(); ++i) {
        if (s[i] == '\\') {
            ++i;
            continue;
        }
        if (s[i] == open)
            ++depth;
        else if (s[i] == close && --depth == 0)
            return Braced{std::string(s.substr(pos + 1, i - pos - 1)), i + 1};
    }
    return std::nullopt;
}

// Where the braced groups that begin at `pos` end; `pos` where there is none.
std::size_t past_groups(std::string_view s, std::size_t pos) {
    const auto group = read_braced(s, pos);
    return group ? past_groups(s, group->next) : pos;
}

// --- the importer -------------------------------------------------------------

struct RSecHeader {
    int         level = 0;
    std::string stable;
    std::string title;
};

struct Importer {
    std::vector<Diagnostic> diagnostics;
    std::set<std::string>   reported;
    std::string             section;
    // The `itemize` lists an item was lifted out of whose `\end` is still to
    // come.
    std::size_t lists_ended_early = 0;

    void report(Severity severity, std::string message) {
        if (reported.insert(std::format("{}|{}|{}", static_cast<int>(severity), section, message)).second)
            diagnostics.push_back({severity, section, std::move(message)});
    }

    Result run(std::string_view tex, const Options& options);

    // `source_at`, when given, is where `raw` begins in the source file named
    // by `source_name`, and the code records where each of its bytes came from
    // (`ir::CodeText::origin`).
    ir::CodeText parse_code(std::string_view raw, bool listing, std::optional<std::size_t> source_at = std::nullopt);
    // A list item, its prose and the code blocks and prose after it.
    ir::ListItem  parse_item(const struct EvItem& item);
    ir::TableCell parse_cell(const std::string& cell);
    // The file being read, as `Options::source_name` gives it, the lines it
    // was split into, and where each begins, for `source_at`.
    std::string                     source_name;
    const std::vector<std::string>* all_lines = nullptr;
    std::vector<std::size_t>        line_starts;
    // Where `line`, a line of `all_lines` (a subspan of it reaches here as
    // `Lines`), begins in the file; nothing for a line that is a copy.
    std::optional<std::size_t> source_offset(const std::string& line) const {
        if (all_lines == nullptr || all_lines->empty() || &line < all_lines->data() ||
            &line >= all_lines->data() + all_lines->size())
            return std::nullopt;
        return line_starts[static_cast<std::size_t>(&line - all_lines->data())];
    }
    // Where lines [first, last) of `lines` are in the file, whole, newlines
    // and all; nothing for lines that are copies, or none (issue #346).
    ir::NodeOrigin node_origin(Lines lines, std::size_t first, std::size_t last) const {
        if (first >= last || last > lines.size())
            return {};
        const std::optional<std::size_t> begin = source_offset(lines[first]);
        const std::optional<std::size_t> end   = source_offset(lines[last - 1]);
        if (!begin || !end)
            return {};
        return {std::make_shared<const ir::SourceRange>(
            ir::SourceRange{source_name, *begin, *end + lines[last - 1].size() + 1})};
    }
    // Set by parse_code when it met a macro the span vocabulary lacks: the text
    // it returned has that macro as written, which the LaTeX backend would
    // escape, so a caller that can keep the whole run as raw LaTeX should.
    bool met_unknown_macro = false;
    // `lines`, where the text was joined from source lines, says how an index
    // entry in it was laid out.
    ir::Paragraph       parse_prose(std::string_view text, const std::vector<SourceLine>& lines = {});
    ir::InformativeBody parse_informative(Lines lines);
    // An informative body, or a list item's blocks, which hold a note or an
    // example too (issue #389).
    template <class Body>
    Body                      parse_body(Lines lines);
    ir::ItemDescr             parse_description(Lines lines);
    std::vector<ir::Node>     parse_region(Lines lines);
    ir::Section               parse_section(Lines lines, std::size_t header, std::size_t end);
    std::vector<ir::CodeText> split_signatures(Lines lines);
    ir::Table2D               make_table2d(const struct EvTable& table);
    ir::Table1D               make_table1d(const struct EvTable& table);
    ir::Table                 make_table(const struct EvGeneralTable& table);
};

// The names an item declares, which the differ pairs items by. The generator
// takes them from the declarations; the draft says them in its `\indexlibrary`
// entries, which name the same thing -- a constructor by its class, a
// destructor with the tilde the declaration has. The draft indexes a
// specialization's by the specialization (`\indexlibraryctor{expected<void>}`),
// and the declaration is of the class's name, so the arguments are left out.
// A zombie name and a miscellaneous entry are not declarations.
std::vector<std::string> declared_entities(const std::vector<ir::IndexEntry>& index) {
    std::vector<std::string> names;
    // substrate generic algorithm: effect walk: collects the distinct names in order of first appearance.
    for (const ir::IndexEntry& entry : index) {
        if (entry.kind == ir::IndexKind::Zombie || entry.kind == ir::IndexKind::Misc)
            continue;
        const bool  of_class = entry.kind == ir::IndexKind::Constructor || entry.kind == ir::IndexKind::Destructor;
        std::string name     = of_class ? entry.name.substr(0, entry.name.find('<')) : entry.name;
        if (entry.kind == ir::IndexKind::Destructor)
            name.insert(0, "~");
        if (std::ranges::find(names, name) == names.end())
            names.push_back(std::move(name));
    }
    return names;
}

// --- code ---------------------------------------------------------------------

// One of the draft's line-break hints at `pos` (a backslash): `\-`, or `\brk`,
// `\linebreak` or `\newline` with or without the empty group the draft mostly
// writes after it. TeX discards the spaces after a control word, so `next` is
// past them: they are not part of the code. `\br` breaks a line of a table's
// cell between two words, so the space after it is kept, for a writer that
// does not break there.
struct HintAt {
    ir::LayoutHintKind kind;
    bool               braced = false;
    std::size_t        next   = 0;
};

std::optional<HintAt> layout_hint_at(std::string_view s, std::size_t pos) {
    if (s.substr(pos).starts_with("\\-"))
        return HintAt{ir::LayoutHintKind::Hyphen, false, pos + 2};
    constexpr std::pair<std::string_view, ir::LayoutHintKind> words[]{{"\\brk", ir::LayoutHintKind::Break},
                                                                      {"\\linebreak", ir::LayoutHintKind::LineBreak},
                                                                      {"\\newline", ir::LayoutHintKind::NewLine},
                                                                      {"\\br", ir::LayoutHintKind::CellBreak}};
    const auto                                                it = std::ranges::find_if(words, [&](const auto& w) {
        const std::string_view rest = s.substr(pos);
        return rest.starts_with(w.first) && (rest.size() == w.first.size() || !is_letter(rest[w.first.size()]));
    });
    if (it == std::end(words))
        return std::nullopt;
    std::size_t next = pos + it->first.size();
    if (s.substr(next).starts_with("{}"))
        return HintAt{it->second, true, next + 2};
    // `\linebreak[2]` asks for a break with a given urgency; there is no kind for that.
    if (s.substr(next).starts_with("["))
        return std::nullopt;
    // substrate generic algorithm: cursor scan over the spaces a control word swallows.
    while (it->second != ir::LayoutHintKind::CellBreak && next < s.size() && s[next] == ' ')
        ++next;
    return HintAt{it->second, false, next};
}

// A name as the draft writes it in a macro's argument, with its line-break
// hints taken out: `bound-en\-tity` is the name `bound-entity` and one hint.
// The hints' offsets are into the name.
struct HintedName {
    std::string                 name;
    std::vector<ir::LayoutHint> hints;
};

HintedName read_hinted_name(std::string_view raw) {
    HintedName  out;
    std::size_t i = 0;
    // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
    while (i < raw.size()) {
        if (raw[i] == '\\') {
            if (const auto hint = layout_hint_at(raw, i)) {
                out.hints.push_back({out.name.size(), hint->kind, hint->braced});
                i = hint->next;
                continue;
            }
        }
        out.name += raw[i++];
    }
    return out;
}

struct CodeBuilder {
    ir::CodeText code;

    void text(std::string_view s) { code.text += s; }
    void hint(ir::LayoutHintKind kind, bool braced) { code.hints.push_back({code.text.size(), kind, braced}); }
    // A span whose text is a name the draft may have hinted: the name goes in
    // clean, as the payload and as the text, and its hints beside it.
    void named_span(ir::SpanKind kind, std::string_view raw, std::optional<bool> no_correction = std::nullopt) {
        HintedName        name  = read_hinted_name(raw);
        const std::size_t begin = code.text.size();
        // substrate generic algorithm: effect walk: rebases each hint from the name onto the text.
        for (ir::LayoutHint& h : name.hints) {
            h.at += begin;
            code.hints.push_back(h);
        }
        code.text += name.name;
        code.spans.push_back({begin, code.text.size(), kind, std::move(name.name), no_correction});
    }
    // Another builder's code appended whole, its spans and hints moved along.
    void append(const ir::CodeText& other) {
        const std::size_t shift = code.text.size();
        code.text += other.text;
        // substrate generic algorithm: effect walk: rebases each span onto the joined text.
        for (ir::Span span : other.spans) {
            span.begin += shift;
            span.end += shift;
            code.spans.push_back(std::move(span));
        }
        // substrate generic algorithm: effect walk: rebases each hint onto the joined text.
        for (ir::LayoutHint h : other.hints) {
            h.at += shift;
            code.hints.push_back(h);
        }
    }
    void span(ir::SpanKind        kind,
              std::string         payload,
              std::string_view    spelling,
              std::optional<bool> no_correction = std::nullopt) {
        const std::size_t begin = code.text.size();
        code.text += spelling;
        code.spans.push_back({begin, code.text.size(), kind, std::move(payload), no_correction});
    }
};

std::optional<std::string_view> text_escape(std::string_view s, std::size_t pos, std::size_t& next);

// The code a macro's argument holds, when it holds nothing but code: text with
// the text-mode escapes resolved (`\&` is `&`). An argument with a macro of
// its own in it is not one, because a span cannot hold another span.
std::optional<std::string> plain_code_argument(std::string_view arg) {
    std::string out;
    std::size_t i = 0;
    // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
    while (i < arg.size()) {
        if (arg[i] != '\\') {
            out += arg[i++];
            continue;
        }
        std::size_t next    = 0;
        const auto  escaped = text_escape(arg, i, next);
        if (!escaped)
            return std::nullopt;
        out += *escaped;
        i = next;
    }
    return out;
}

// One draft macro with a code meaning, at `pos` (a backslash). Appends its
// span to `out` and returns where it ended, or nullopt when it is not one.
// An italic macro's no-correction twin is recorded on the span; its plain form
// is what a span that says nothing takes, in a listing's `@...@` and in a
// `\tcode` alike.
std::optional<std::size_t> code_macro(std::string_view s, std::size_t pos, CodeBuilder& out) {
    std::size_t end = pos + 1;
    // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
    while (end < s.size() && is_letter(s[end]))
        ++end;
    const std::string_view name = s.substr(pos + 1, end - pos - 1);

    // Only the no-correction form is said: the plain one is what a span that
    // says nothing takes (`ir::Span::no_correction`).
    const auto written = [](bool no_correction) -> std::optional<bool> {
        return no_correction ? std::optional<bool>{true} : std::nullopt;
    };
    // A macro whose argument is a name, which is the span's text and payload.
    const auto named = [&](ir::SpanKind        kind,
                           std::optional<bool> no_correction = std::nullopt) -> std::optional<std::size_t> {
        const auto arg = read_braced(s, end);
        if (!arg)
            return std::nullopt;
        out.named_span(kind, arg->inner, no_correction);
        return arg->next;
    };

    if (name == "exposid" || name == "exposidnc")
        return named(ir::SpanKind::ExposId, written(name == "exposidnc"));
    if (name == "libconcept")
        return named(ir::SpanKind::ConceptName);
    if (name == "exposconcept" || name == "exposconceptnc")
        return named(ir::SpanKind::ExposConcept, written(name == "exposconceptnc"));
    if (name == "exposconceptx") {
        // As it is set, with the draft's line-break hints, and then its name.
        const auto set = read_braced(s, end);
        if (!set)
            return std::nullopt;
        end = set->next;
        return named(ir::SpanKind::ExposConcept);
    }
    if (name == "deflibconcept")
        return named(ir::SpanKind::ConceptDefinition);
    if (name == "libmacro")
        return named(ir::SpanKind::Macro);
    if (name == "keyword")
        return named(ir::SpanKind::Keyword);
    if (name == "mname") {
        const auto arg = read_braced(s, end);
        if (!arg || arg->inner.contains('\\'))
            return std::nullopt;
        out.span(ir::SpanKind::Mname, arg->inner, "__" + arg->inner + "__");
        return arg->next;
    }
    if (name == "placeholder" || name == "placeholdernc")
        return named(ir::SpanKind::Placeholder, written(name == "placeholdernc"));
    if (name == "cvqual")
        return named(ir::SpanKind::CvQualifier);
    if (name == "caret") {
        out.span(ir::SpanKind::Caret, "", "^");
        // The empty group, or the space TeX discards after a control word.
        if (s.substr(end).starts_with("{}"))
            return end + 2;
        const std::size_t next = std::min(s.find_first_not_of(' ', end), s.size());
        return next;
    }
    if (name == "reflexpr") {
        // A span holds no other, so an argument with a macro or mathematics
        // in it is not one. In a `\tcode` that is a pair of hints around the
        // argument instead (`parse_code`).
        const auto arg  = read_braced(s, end);
        const auto code = arg && !arg->inner.contains('$') && !arg->inner.contains('~')
                              ? plain_code_argument(arg->inner)
                              : std::nullopt;
        if (!code || code->empty())
            return std::nullopt;
        out.span(ir::SpanKind::Reflexpr, "", "^^" + *code);
        return arg->next;
    }
    if (name == "textit") {
        // Words in italic among code, `\textit{function}(a, b)`.
        const auto arg  = read_braced(s, end);
        const auto code = arg ? plain_code_argument(arg->inner) : std::nullopt;
        if (!code || code->empty())
            return std::nullopt;
        out.span(ir::SpanKind::Italic, *code, *code);
        return arg->next;
    }
    if (name == "opt") {
        const auto arg  = read_braced(s, end);
        const auto code = arg ? plain_code_argument(arg->inner) : std::nullopt;
        if (!code || code->empty())
            return std::nullopt;
        out.span(ir::SpanKind::Optional, "", *code);
        return arg->next;
    }
    if (name == "ref") {
        const auto arg = read_braced(s, end);
        if (!arg)
            return std::nullopt;
        out.span(ir::SpanKind::Ref, arg->inner, "[" + arg->inner + "]");
        return arg->next;
    }
    if (name == "cv") {
        out.span(ir::SpanKind::Placeholder, "cv", "cv");
        const auto empty = read_braced(s, end);
        return empty ? empty->next : end;
    }
    if (name == "seebelow" || name == "seebelownc") {
        out.span(ir::SpanKind::SeeBelow, "", "SEEBELOW", written(name == "seebelownc"));
        return end;
    }
    if (name == "impdef" || name == "impdefnc") {
        out.span(ir::SpanKind::ImplDefined, "", "implementation-defined", written(name == "impdefnc"));
        return end;
    }
    if (name == "libglobal") {
        const auto arg = read_braced(s, end);
        if (!arg)
            return std::nullopt;
        out.span(ir::SpanKind::LibraryIndex, "", arg->inner);
        return arg->next;
    }
    if (name == "libmember") {
        const auto name_arg = read_braced(s, end);
        const auto cls_arg  = name_arg ? read_braced(s, name_arg->next) : std::nullopt;
        if (!cls_arg)
            return std::nullopt;
        out.span(ir::SpanKind::LibraryIndex, cls_arg->inner, name_arg->inner);
        return cls_arg->next;
    }
    return std::nullopt;
}

// The text-mode escapes `\tcode{}` takes for characters LaTeX reserves.
std::optional<std::string_view> text_escape(std::string_view s, std::size_t pos, std::size_t& next) {
    constexpr std::pair<std::string_view, std::string_view> table[]{{"\\&", "&"},
                                                                    {"\\#", "#"},
                                                                    {"\\~", "~"},
                                                                    {"\\%", "%"},
                                                                    {"\\{", "{"},
                                                                    {"\\}", "}"},
                                                                    {"\\$", "$"},
                                                                    {"\\_", "_"},
                                                                    {"\\textasciitilde{}", "~"},
                                                                    {"\\textasciicircum{}", "^"},
                                                                    {"\\textbackslash{}", "\\"},
                                                                    // TeX eats the space after a control word.
                                                                    {"\\textbackslash ", "\\"},
                                                                    {"\\caret{}", "^"},
                                                                    {"\\caret ", "^"}};
    const auto it = std::ranges::find_if(table, [&](const auto& e) { return s.substr(pos).starts_with(e.first); });
    if (it == std::end(table)) {
        // The control word ends at what is not a letter: `\textbackslash003`,
        // `operator\caret=`.
        constexpr std::pair<std::string_view, std::string_view> words[]{{"\\textbackslash", "\\"}, {"\\caret", "^"}};
        const auto                                              word = std::ranges::find_if(words, [&](const auto& e) {
            const std::size_t after = pos + e.first.size();
            return s.substr(pos).starts_with(e.first) && (after >= s.size() || !is_letter(s[after]));
        });
        if (word == std::end(words))
            return std::nullopt;
        next = pos + word->first.size();
        return word->second;
    }
    next = pos + it->first.size();
    return it->second;
}

// The mathematics the draft writes inside code that the IR can say, read as
// the code it stands for. `inner` is what stands between the dollar signs.
//
//   $i$             a variable: letters and nothing else
//   $_i$, $_{10}$   a subscript on the code before it
//   $r_K$           a variable and its subscript
//   $\tcode{T}_i$   code and its subscript, which says what `T$_i$` says; the
//                   hint keeps the draft's choice of where the mathematics opens
//   $i_\tcode{x}$   code as the subscript of a variable, or of code
//                   (`$\tcode{Ds}_{\tcode{T}}$`)
//   $\placeholder{C}_i$, $\tcode{\placeholder{it}}_i$
//                   a placeholder and its subscript
//   $i^\text{th}$   any of the above but a lone subscript, and an ordinal
//                   suffix: th, st, nd or rd
//   $\dotsc$        the elements left out of a sequence
//
// Anything else has no kind here (`$i - 1$`, `$\rho$`); inside a `\tcode` it
// is a `Math` span, and in running text it stays raw LaTeX (issue #339).
std::optional<ir::CodeText> code_mathematics(std::string_view inner) {
    const auto  alnum = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; };
    CodeBuilder out;
    if (inner == "\\dotsc") {
        out.span(ir::SpanKind::Ellipsis, {}, "...");
        return out.code;
    }
    // An ordinal suffix closes the mathematics, and is read last.
    constexpr std::array<std::string_view, 4> suffixes{"th", "st", "nd", "rd"};
    const auto                 spelled = [](std::string_view suffix) { return std::format("^\\text{{{}}}", suffix); };
    std::optional<std::string> ordinal;
    if (const auto* it =
            std::ranges::find_if(suffixes, [&](std::string_view suffix) { return inner.ends_with(spelled(suffix)); });
        it != suffixes.end()) {
        ordinal = std::string(*it);
        inner.remove_suffix(spelled(*it).size());
    }
    const auto with_ordinal = [&](ir::CodeText code) -> std::optional<ir::CodeText> {
        if (!ordinal)
            return code;
        CodeBuilder whole;
        whole.code = std::move(code);
        whole.span(ir::SpanKind::Ordinal, *ordinal, *ordinal);
        return std::move(whole.code);
    };
    // What the subscript, if there is one, is on: nothing here, a variable, a
    // placeholder, or code.
    std::size_t at        = 0;
    bool        code_base = false;
    if (constexpr std::string_view placeholder = "\\placeholder{"; inner.starts_with(placeholder)) {
        const std::size_t close = inner.find('}');
        const std::string name(inner.substr(placeholder.size(), close - placeholder.size()));
        if (close == std::string_view::npos || name.empty() || !std::ranges::all_of(name, is_letter))
            return std::nullopt;
        out.span(ir::SpanKind::Placeholder, name, name);
        at = close + 1;
    } else if (constexpr std::string_view coded = "\\tcode{\\placeholder{"; inner.starts_with(coded)) {
        const std::size_t close = inner.find("}}");
        const std::string name(inner.substr(coded.size(), close - coded.size()));
        if (close == std::string_view::npos || name.empty() || !std::ranges::all_of(name, is_letter))
            return std::nullopt;
        out.hint(ir::LayoutHintKind::MathOpen, false);
        out.span(ir::SpanKind::Placeholder, name, name);
        at = close + 2;
    } else if (inner.starts_with("\\tcode{")) {
        const std::size_t      close = inner.find('}');
        const std::string_view arg = close == std::string_view::npos ? std::string_view{} : inner.substr(7, close - 7);
        const std::optional<std::string> code = plain_code_argument(arg);
        if (close == std::string_view::npos || !code || code->empty())
            return std::nullopt;
        out.hint(ir::LayoutHintKind::MathOpen, false);
        out.text(*code);
        at        = close + 1;
        code_base = true;
    } else {
        const std::size_t end = std::min(inner.find('_'), inner.size());
        if (!std::ranges::all_of(inner.substr(0, end), is_letter))
            return std::nullopt;
        if (end > 0)
            out.span(ir::SpanKind::MathVariable, std::string(inner.substr(0, end)), inner.substr(0, end));
        at = end;
    }
    if (at == inner.size()) {
        // Code or a placeholder alone in mathematics is not a shape the draft
        // writes, but either before an ordinal is (`$\tcode{I}^\text{th}$`).
        if (at == 0 || ((code_base || out.code.spans.front().kind == ir::SpanKind::Placeholder) && !ordinal))
            return std::nullopt;
        return with_ordinal(std::move(out.code));
    }
    if (inner[at] != '_')
        return std::nullopt;
    std::string_view sub = inner.substr(at + 1);
    // Code as the subscript of a variable or of code, `$i_\tcode{x}$` and
    // `$\tcode{Ds}_{\tcode{T}}$` (issue #339).
    const bool code_grouped = sub.starts_with("{\\tcode{") && sub.ends_with("}}");
    if ((sub.starts_with("\\tcode{") && sub.ends_with('}')) || code_grouped) {
        const std::string_view arg = code_grouped ? sub.substr(8, sub.size() - 10) : sub.substr(7, sub.size() - 8);
        // With nothing before it, `$_\tcode{fd}$`, it is the subscript of the
        // code around it, as a listing's `T@$_\tcode{fd}$@` says it.
        const bool                       base = code_base || out.code.hints.empty();
        const std::optional<std::string> code = plain_code_argument(arg);
        if (!base || !code || code->empty() || (code_grouped && !code_base))
            return std::nullopt;
        if (code_grouped)
            out.code.hints.back().braced = true;
        out.span(ir::SpanKind::CodeSubscript, *code, '_' + *code);
        return with_ordinal(std::move(out.code));
    }
    const bool grouped = sub.size() > 2 && sub.front() == '{' && sub.back() == '}';
    if (grouped)
        sub = sub.substr(1, sub.size() - 2);
    else if (sub.size() != 1)
        return std::nullopt;
    // A grouped subscript may be an expression, `$p_{i-1}$` (issue #339).
    const auto in_subscript = [&](char c) { return alnum(c) || (grouped && (c == '+' || c == '-')); };
    if (sub.empty() || !std::ranges::all_of(sub, in_subscript))
        return std::nullopt;
    // A group around one character is spelling too, and the draft writes it
    // only after code (`$\tcode{B}_{1}$`), so the hint that is there carries it.
    if (grouped && sub.size() == 1 && !out.code.hints.empty())
        out.code.hints.back().braced = true;
    out.span(ir::SpanKind::Subscript, std::string(sub), '_' + std::string(sub));
    // An ordinal on a lone subscript has nothing to be the ordinal of.
    if (ordinal && at == 0)
        return std::nullopt;
    return with_ordinal(std::move(out.code));
}

ir::CodeText Importer::parse_code(std::string_view raw, bool listing, std::optional<std::size_t> source_at) {
    CodeBuilder out;
    std::size_t i = 0;
    // Where each byte of the text came from. Each step of the scan below
    // consumes some of `raw` and appends some text: bytes it copied stand for
    // themselves, and anything else it made, a span from an escape, stands
    // for all it consumed.
    std::vector<ir::CodeSource::Range> origin;
    std::size_t                        step_at   = 0;
    std::size_t                        step_text = 0;
    const auto                         settle    = [&](std::size_t now) {
        const std::size_t added = out.code.text.size() - step_text;
        const bool copied = added == now - step_at &&
                            std::string_view(out.code.text).substr(step_text) == raw.substr(step_at, now - step_at);
        // substrate generic algorithm: effect walk: one origin per byte the step appended.
        for (std::size_t k = 0; k < added; ++k)
            origin.push_back(copied ? ir::CodeSource::Range{step_at + k, step_at + k + 1}
                                    : ir::CodeSource::Range{step_at, now});
        step_at   = now;
        step_text = out.code.text.size();
    };
    // substrate generic algorithm: cursor scan: a single left-to-right scan that consumes
    // a variable-length macro or escape at each step; the position is the
    // loop's state.
    while (i < raw.size()) {
        settle(i);
        const char c = raw[i];
        if (listing && c == '@') {
            const std::size_t close = raw.find('@', i + 1);
            if (close == std::string_view::npos) {
                out.text(raw.substr(i));
                break;
            }
            const std::string_view inner = raw.substr(i + 1, close - i - 1);
            // The escape is spans when every macro in it is one; otherwise it
            // stays the author's own escape, as in a \verbatim-itemdecl.
            CodeBuilder trial;
            std::size_t j  = 0;
            bool        ok = !inner.empty();
            // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
            while (ok && j < inner.size()) {
                // Mathematics in an escape, `@$i$@` and `T@$_i$@`, as the
                // draft's listings write it: the spans it is in a `\tcode`.
                if (inner[j] == '$') {
                    const std::size_t shut = inner.find('$', j + 1);
                    if (shut == std::string_view::npos || shut == j + 1) {
                        ok = false;
                        break;
                    }
                    const std::string_view latex = inner.substr(j + 1, shut - j - 1);
                    if (const auto math = code_mathematics(latex))
                        trial.append(*math);
                    else
                        trial.span(ir::SpanKind::Math, std::string(latex), latex);
                    j = shut + 1;
                    continue;
                }
                if (inner[j] != '\\') {
                    ok = false;
                    break;
                }
                const auto next = code_macro(inner, j, trial);
                if (!next) {
                    ok = false;
                    break;
                }
                j = *next;
            }
            if (ok) {
                out.append(trial.code);
            } else {
                out.text(raw.substr(i, close - i + 1));
            }
            i = close + 1;
            continue;
        }
        if (!listing && c == '~') {
            // A tie inside a \tcode is a space too; a tilde there is `\~`. In
            // a listing the character is the code's own.
            out.hint(ir::LayoutHintKind::Tie, false);
            out.text(" ");
            ++i;
            continue;
        }
        if (!listing && c == '$') {
            // Mathematics is not code (issues #311, #327). What
            // `code_mathematics` can read is spans; anything else has no kind,
            // and the caller keeps the whole run as the LaTeX it was.
            const std::size_t close = raw.find('$', i + 1);
            const std::size_t end   = close == std::string_view::npos ? raw.size() : close + 1;
            const auto        math =
                close == std::string_view::npos ? std::nullopt : code_mathematics(raw.substr(i + 1, close - i - 1));
            if (math) {
                out.append(*math);
            } else if (close != std::string_view::npos && close > i + 1) {
                // Mathematics with no other kind is kept as the draft's own
                // LaTeX, in a span of its own, so the code around it is
                // still code (issue #339).
                const std::string latex(raw.substr(i + 1, close - i - 1));
                out.span(ir::SpanKind::Math, latex, latex);
            } else {
                met_unknown_macro = true;
                report(Severity::Warning, "mathematics in \\tcode is kept as raw LaTeX");
                out.text(raw.substr(i, end - i));
            }
            i = end;
            continue;
        }
        if (c == '\\') {
            if (listing) {
                // Inside a listing only the comment macros are TeX (texcl).
                if (raw.substr(i).starts_with("\\ref{")) {
                    if (const auto next = code_macro(raw, i, out)) {
                        i = *next;
                        continue;
                    }
                }
                // `// \expos` is the words "exposition only", which is how a
                // generated synopsis has them, so the two read alike; the LaTeX
                // backend writes the macro back (issue #353).
                if (constexpr std::string_view expos = "\\expos";
                    raw.substr(i).starts_with(expos) &&
                    (i + expos.size() == raw.size() || !is_letter(raw[i + expos.size()]))) {
                    out.text("exposition only");
                    i += expos.size();
                    continue;
                }
                out.text(raw.substr(i, 1));
                ++i;
                continue;
            }
            // The draft's macros for a caret and a reflection are spans over
            // their characters.
            if (raw.substr(i).starts_with("\\caret") || raw.substr(i).starts_with("\\reflexpr{")) {
                if (const auto after = code_macro(raw, i, out)) {
                    i = *after;
                    continue;
                }
            }
            // A `\tcode` inside code sets nothing the code around it does not,
            // and a `\reflexpr{x}` that is no span is the characters `^^x`.
            // Either is its argument, read as code, and a reflection keeps a
            // hint at each end of it for the draft's macro.
            constexpr std::pair<std::string_view, std::string_view> wrappers[]{{"\\tcode", ""}, {"\\reflexpr", "^^"}};
            const auto wrapper = std::ranges::find_if(wrappers, [&](const auto& w) {
                return raw.substr(i).starts_with(w.first) && raw.substr(i + w.first.size()).starts_with('{');
            });
            if (wrapper != std::end(wrappers)) {
                if (const auto arg = read_braced(raw, i + wrapper->first.size())) {
                    const bool reflection = !wrapper->second.empty();
                    if (reflection)
                        out.hint(ir::LayoutHintKind::Reflexpr, false);
                    out.text(wrapper->second);
                    out.append(parse_code(arg->inner, false));
                    if (reflection)
                        out.hint(ir::LayoutHintKind::ReflexprEnd, false);
                    i = arg->next;
                    continue;
                }
            }
            std::size_t next = 0;
            if (const auto escaped = text_escape(raw, i, next)) {
                out.text(*escaped);
                i = next;
                continue;
            }
            if (const auto after = code_macro(raw, i, out)) {
                i = *after;
                continue;
            }
            // A line-break hint is not code, and not dropped either: it is kept
            // beside the text, at the place it sits (issue #306).
            if (const auto hint = layout_hint_at(raw, i)) {
                out.hint(hint->kind, hint->braced);
                i = hint->next;
                continue;
            }
            if (raw.substr(i).starts_with("\\ ") || raw.substr(i).starts_with("\\,")) {
                out.text(raw.substr(i, 2) == "\\ " ? " " : "");
                i += 2;
                continue;
            }
            met_unknown_macro = true;
            // Named as the prose warning names one: the control word, or the one
            // character of a control symbol, and not a cut of the text after it.
            const auto word_end = std::ranges::find_if_not(raw.substr(i + 1), is_letter);
            const auto name_len = std::max<std::size_t>(1, static_cast<std::size_t>(word_end - (raw.begin() + i + 1)));
            report(Severity::Warning,
                   "a macro in \\tcode is kept as raw LaTeX: " + std::string(raw.substr(i, 1 + name_len)));
        }
        out.text(raw.substr(i, 1));
        ++i;
    }
    settle(i);
    if (source_at) {
        auto source            = std::make_shared<ir::CodeSource>();
        source->file           = source_name;
        source->bytes          = origin | std::views::transform([&](ir::CodeSource::Range r) {
                            return ir::CodeSource::Range{*source_at + r.begin, *source_at + r.end};
                                 }) |
                                 std::ranges::to<std::vector>();
        out.code.origin.source = std::move(source);
    }
    return std::move(out.code);
}

// --- prose --------------------------------------------------------------------

// A code inline that is one span whole, as `\exposid{x}` in prose is. A
// no-correction twin says so; the plain form is what prose takes anyway.
ir::CodeText whole_span(ir::SpanKind kind, std::string payload, std::string spelling, bool no_correction = false) {
    ir::CodeText code{std::move(spelling), {}};
    code.spans.push_back(
        {0, code.text.size(), kind, std::move(payload), no_correction ? std::optional<bool>{true} : std::nullopt});
    return code;
}

// The same for a span whose text is a name, with the name's line-break hints
// kept beside it.
ir::CodeText whole_named_span(ir::SpanKind kind, std::string_view raw, bool no_correction) {
    CodeBuilder out;
    out.named_span(kind, raw, no_correction ? std::optional<bool>{true} : std::nullopt);
    return std::move(out.code);
}

// The end of the `\verb` at `pos`, past the character that closes it as the
// one after the macro opened it, or nothing where there is not one at `pos`.
std::optional<std::size_t> verb_end(std::string_view s, std::size_t pos) {
    constexpr std::string_view macro = "\\verb";
    const std::size_t          open  = pos + macro.size();
    if (!s.substr(pos).starts_with(macro) || open >= s.size() || is_letter(s[open]) || s[open] == ' ')
        return std::nullopt;
    const std::size_t close = s.find(s[open], open + 1);
    return close == std::string_view::npos ? std::nullopt : std::optional{close + 1};
}

ir::Inline code_inline_of(ir::CodeText code) { return ir::CodeInline{std::move(code)}; }

// The lines of `lines` that stand in the `size` bytes of their text from
// `from`, counted from there. One that began before it has no beginning.
std::vector<SourceLine> lines_within(const std::vector<SourceLine>& lines, std::size_t from, std::size_t size) {
    return lines | std::views::filter([&](const SourceLine& l) { return l.end > from && l.begin < from + size; }) |
           std::views::transform([&](SourceLine l) {
               l.begin = l.begin < from ? std::string::npos : l.begin - from;
               l.end -= from;
               return l;
           }) |
           std::ranges::to<std::vector>();
}

// The index macro at [begin, end) of `text`, with its layout among the source
// `lines` the text was joined from; with none to go by, the common layout.
ir::IndexInline
index_layout(std::string_view text, std::size_t begin, std::size_t end, const std::vector<SourceLine>& lines) {
    ir::IndexInline entry{std::string(text.substr(begin, end - begin))};
    if (lines.empty())
        return entry;
    const bool starts = std::ranges::contains(lines, begin, &SourceLine::begin);
    entry.after_text  = !starts;
    // A line that follows a `%` with no space before it joins the text, and
    // the common layout sets an entry there against its word.
    entry.own_line = starts && begin > 0 && text[begin - 1] != ' ';
    entry.below_label =
        std::ranges::any_of(lines, [&](const SourceLine& l) { return l.below && l.begin <= begin && begin < l.end; });
    const auto line = std::ranges::find(lines, end, &SourceLine::end);
    if (line == lines.end()) {
        entry.before_text = true;
    } else {
        entry.no_percent  = !line->comment;
        entry.space_after = line->spaced;
    }
    return entry;
}

ir::Paragraph Importer::parse_prose(std::string_view text, const std::vector<SourceLine>& lines) {
    ir::Paragraph  out;
    ir::TextInline pending;
    // A hint with no text beside it -- between two macros, say -- is still kept,
    // as a text inline that holds the hint alone.
    const auto flush = [&] {
        if (!pending.text.empty() || !pending.hints.empty())
            out.push_back(std::exchange(pending, {}));
    };
    const auto raw = [&](std::string_view latex, std::string why) {
        flush();
        report(Severity::Warning, std::move(why));
        out.push_back(ir::RawInline{std::string(latex)});
    };
    // A footnote, whose words are prose of the kinds a footnote holds; one
    // holding anything else, or one that does not end, is kept as written.
    const auto footnote = [&](std::optional<std::string_view> words, std::string_view written) {
        std::vector<std::optional<ir::FootnotePiece>> pieces;
        if (words) {
            const std::string_view inner = trim(*words);
            ir::Paragraph          read  = parse_prose(
                inner, lines_within(lines, static_cast<std::size_t>(inner.data() - text.data()), inner.size()));
            // A footnote's words run on as written, so an entry that had a
            // line of its own says so.
            // substrate generic algorithm: effect walk: marks each entry of the footnote's words.
            for (ir::Inline& piece : read)
                if (auto* entry = std::get_if<ir::IndexInline>(&piece); entry != nullptr && !lines.empty())
                    entry->own_line = entry->own_line || !entry->after_text;
            pieces = read | std::views::transform(ir::footnote_piece) | std::ranges::to<std::vector>();
        }
        if (!words || !std::ranges::all_of(pieces, &std::optional<ir::FootnotePiece>::has_value)) {
            raw(written, "a footnote holding what a footnote cannot is kept as raw LaTeX");
            return;
        }
        // The draft's footnote sets its mark against the word before it.
        const auto at_end = [&](const ir::LayoutHint& hint) { return hint.at >= pending.text.size(); };
        // substrate generic algorithm: cursor scan: trims the spaces at the end of the pending text.
        while (pending.text.ends_with(' ') && std::ranges::none_of(pending.hints, at_end))
            pending.text.pop_back();
        flush();
        out.push_back(ir::FootnoteInline{pieces | std::views::transform([](const auto& piece) { return *piece; }) |
                                         std::ranges::to<std::vector>()});
    };

    std::size_t i = 0;
    // substrate generic algorithm: cursor scan: a left-to-right scan that consumes a
    // variable-length macro at each step.
    while (i < text.size()) {
        const char c = text[i];
        if (c == '$') {
            const std::size_t close = text.find('$', i + 1);
            const std::size_t end   = close == std::string_view::npos ? text.size() : close + 1;
            // Mathematics that reads as code and its subscripts is a code
            // inline that says so (issue #339); any other that every backend
            // can set is mathematics; and the rest is raw LaTeX.
            const std::string_view inner =
                close == std::string_view::npos ? std::string_view{} : text.substr(i + 1, close - i - 1);
            if (auto math = close == std::string_view::npos ? std::nullopt : parse_mathematics(inner)) {
                flush();
                out.push_back(std::move(*math));
            } else if (const auto macro = ir::unportable_math_macro(inner)) {
                raw(text.substr(i, end - i), "mathematics holding " + *macro + " is kept as raw LaTeX");
            } else {
                raw(text.substr(i, end - i), "mathematics is kept as raw LaTeX");
            }
            i = end;
            continue;
        }
        if (c == '~') {
            // The draft's tie: a space the line may not break at (issue #312).
            // The text has the space, and the hint says which kind it is.
            pending.hints.push_back({pending.text.size(), ir::LayoutHintKind::Tie, false});
            pending.text += ' ';
            ++i;
            continue;
        }
        if (c != '\\') {
            pending.text += c;
            ++i;
            continue;
        }
        if (i + 1 >= text.size()) {
            pending.text += c;
            break;
        }
        // A line-break hint is not text, and not dropped either: it is kept
        // beside the text, at the place it sits (issue #314).
        if (const auto hint = layout_hint_at(text, i)) {
            pending.hints.push_back({pending.text.size(), hint->kind, hint->braced});
            i = hint->next;
            continue;
        }
        if (!is_letter(text[i + 1])) {
            const char next = text[i + 1];
            // A forced line break, kept beside the text as the other break
            // hints are. It is not the space between two words, so the text
            // has one, and only one, where it stood.
            const std::string_view after = text.substr(i + 2);
            if (next == '\\' && !after.starts_with('[') && !after.starts_with('*')) {
                const bool before = pending.text.ends_with(' ') || (pending.text.empty() && out.empty());
                pending.hints.push_back({pending.text.size(), ir::LayoutHintKind::ForcedBreak, false});
                i += 2;
                if (before)
                    i = std::min(text.find_first_not_of(' ', i), text.size());
                else if (!after.empty() && !after.starts_with(' '))
                    pending.text += ' ';
                continue;
            }
            // Displayed mathematics, `\[ ... \]`: mathematics that sets its
            // own, as `\bigoh` does.
            if (next == '[') {
                if (const std::size_t close = text.find("\\]", i + 2); close != std::string_view::npos) {
                    const std::string_view inner = text.substr(i + 2, close - i - 2);
                    const std::string_view whole = text.substr(i, close + 2 - i);
                    if (const auto macro = ir::unportable_math_macro(inner)) {
                        raw(whole, "mathematics holding " + *macro + " is kept as raw LaTeX");
                    } else {
                        flush();
                        out.push_back(ir::MathInline{.tex = std::string(whole), .bare = true});
                    }
                    i = close + 2;
                    continue;
                }
            }
            if (next == '@') {
                // `\@` says how much space follows a full stop: typesetting.
            } else if (next == ' ') {
                pending.text += ' ';
            } else if (next == '&' || next == '%' || next == '#') {
                // The character itself, as a docblock writes it; the LaTeX
                // backend escapes it again (issue #352).
                pending.text += next;
            } else if (next != ',') {
                pending.text += text.substr(i, 2); // \& \% \{ ... stay as the draft writes them
            }
            i += 2;
            continue;
        }
        std::size_t end = i + 1;
        // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
        while (end < text.size() && is_letter(text[end]))
            ++end;
        const std::string name(text.substr(i + 1, end - i - 1));
        const auto        arg = read_braced(text, end);

        // An index entry in running text is kept as written. It has no place
        // among an item's entries, which name what its declaration declares.
        if (const auto length = ir::index_macro_length(text.substr(i))) {
            flush();
            // With a space before it, the one after it would be a second.
            const auto last = std::ranges::find_last_if_not(
                out, [](const ir::Inline& piece) { return std::holds_alternative<ir::IndexInline>(piece); });
            const auto*     words  = last.empty() ? nullptr : std::get_if<ir::TextInline>(&last.front());
            const bool      spaced = last.empty() || (words != nullptr && words->text.ends_with(' '));
            ir::IndexInline entry  = index_layout(text, i, i + *length, lines);
            // An entry right after another starts its line as that one left it.
            entry.own_line = entry.own_line && (out.empty() || !std::holds_alternative<ir::IndexInline>(out.back()));
            // Below the macro is said only of the entries that head the words.
            entry.below_label = entry.below_label && std::ranges::all_of(out, [](const ir::Inline& piece) {
                                    return std::holds_alternative<ir::IndexInline>(piece);
                                });
            i += *length;
            const std::size_t at = i;
            if (spaced)
                i = std::min(text.find_first_not_of(' ', i), text.size());
            // A space dropped from the middle of a line is written back.
            entry.space_after = entry.space_after || (entry.before_text && i > at);
            out.push_back(std::move(entry));
            continue;
        }

        // A space on the page says nothing, and is dropped, as is an index
        // macro with no argument.
        if (name.starts_with("index") || name == "vspace") {
            std::size_t stop =
                past_groups(text, name == "vspace" && text.substr(end).starts_with('*') ? end + 1 : end);
            const bool spaced = pending.text.ends_with(' ') || (pending.text.empty() && out.empty());
            if (spaced || stop == text.size())
                stop = std::min(text.find_first_not_of(' ', stop), text.size());
            if (stop == text.size() && pending.hints.empty())
                pending.text.erase(pending.text.find_last_not_of(' ') + 1);
            i = stop;
            continue;
        }

        // A range macro takes its two bounds, each code as a \tcode's argument is.
        const auto range_kind = ir::range_from_macro(name);
        const auto range_last = range_kind && arg ? read_braced(text, arg->next) : std::nullopt;

        if (range_kind && range_last) {
            flush();
            met_unknown_macro  = false;
            ir::CodeText first = parse_code(arg->inner, false);
            ir::CodeText last  = parse_code(range_last->inner, false);
            // A bound holding a macro the IR has no kind for keeps the whole
            // range as the LaTeX it was, as a \tcode holding one is kept.
            if (met_unknown_macro)
                out.push_back(ir::RawInline{std::string(text.substr(i, range_last->next - i))});
            else
                out.push_back(ir::RangeInline{*range_kind, std::move(first), std::move(last)});
            i = range_last->next;
        } else if (name == "tcode" && arg) {
            flush();
            // A concept name the draft wrapped in \tcode (issue #407) is the
            // concept name, as it prints: the wrapper is typesetting, recorded so
            // the LaTeX backend writes it back.
            if (arg->inner.starts_with("\\libconcept{") || arg->inner.starts_with("\\exposconcept{") ||
                arg->inner.starts_with("\\exposconceptnc{")) {
                ir::Paragraph wrapped = parse_prose(arg->inner);
                if (wrapped.size() == 1 && std::holds_alternative<ir::ConceptRef>(wrapped.front())) {
                    std::get<ir::ConceptRef>(wrapped.front()).in_tcode = true;
                    out.push_back(std::move(wrapped.front()));
                    i = arg->next;
                    continue;
                }
            }
            met_unknown_macro = false;
            ir::CodeText code = parse_code(arg->inner, false);
            // A macro in the code the IR has no kind for is not text: the whole run
            // is kept as the LaTeX it was, which the backend writes back as it was.
            if (met_unknown_macro)
                out.push_back(ir::RawInline{std::string(text.substr(i, arg->next - i))});
            else
                out.push_back(code_inline_of(std::move(code)));
            i = arg->next;
        } else if ((name == "exposid" || name == "exposidnc") && arg) {
            flush();
            out.push_back(code_inline_of(whole_named_span(ir::SpanKind::ExposId, arg->inner, name == "exposidnc")));
            i = arg->next;
        } else if (name == "keyword" && arg) {
            // A keyword named in prose: code that is one span, which the LaTeX
            // backend writes back as the macro it was.
            flush();
            out.push_back(code_inline_of(whole_named_span(ir::SpanKind::Keyword, arg->inner, false)));
            i = arg->next;
        } else if (name == "mname" && arg && !arg->inner.contains('\\')) {
            flush();
            out.push_back(code_inline_of(whole_span(ir::SpanKind::Mname, arg->inner, "__" + arg->inner + "__")));
            i = arg->next;
        } else if (name == "seebelow" || name == "seebelownc") {
            flush();
            out.push_back(code_inline_of(whole_span(ir::SpanKind::SeeBelow, "", "SEEBELOW", name == "seebelownc")));
            i = end;
        } else if (name == "impdef" || name == "impdefnc") {
            flush();
            out.push_back(code_inline_of(
                whole_span(ir::SpanKind::ImplDefined, "", "implementation-defined", name == "impdefnc")));
            i = end;
        } else if ((name == "placeholder" || name == "placeholdernc") && arg) {
            flush();
            HintedName hinted = read_hinted_name(arg->inner);
            out.push_back(ir::PlaceholderInline{.text          = std::move(hinted.name),
                                                .no_correction = name == "placeholdernc",
                                                .hints         = std::move(hinted.hints)});
            i = arg->next;
        } else if (name == "cvqual" && arg) {
            flush();
            HintedName hinted = read_hinted_name(arg->inner);
            out.push_back(ir::PlaceholderInline{
                .text = std::move(hinted.name), .cv_qualifier = true, .hints = std::move(hinted.hints)});
            i = arg->next;
        } else if (name == "cv") {
            flush();
            out.push_back(ir::PlaceholderInline{"cv"});
            i = arg ? arg->next : end;
        } else if (const auto form = ir::old_concept_from_macro(name); form && arg) {
            flush();
            HintedName hinted = read_hinted_name(arg->inner);
            out.push_back(ir::OldConceptRef{std::move(hinted.name), std::move(hinted.hints), *form});
            i = arg->next;
        } else if (const auto filed = name == "exposconceptx" && arg ? read_braced(text, arg->next) : std::nullopt;
                   filed) {
            flush();
            HintedName hinted = read_hinted_name(arg->inner);
            out.push_back(ir::ConceptRef{.name       = std::move(hinted.name),
                                         .exposition = true,
                                         .hints      = std::move(hinted.hints),
                                         .index      = filed->inner});
            i = filed->next;
        } else if ((name == "libconcept" || name == "exposconcept" || name == "exposconceptnc") && arg) {
            flush();
            HintedName hinted = read_hinted_name(arg->inner);
            out.push_back(ir::ConceptRef{.name          = std::move(hinted.name),
                                         .exposition    = name != "libconcept",
                                         .no_correction = name == "exposconceptnc",
                                         .hints         = std::move(hinted.hints)});
            i = arg->next;
        } else if (name == "tref" && arg) {
            flush();
            out.push_back(ir::TableRef{arg->inner});
            i = arg->next;
        } else if (const auto role = ir::term_from_macro(name); role && arg) {
            // A term's words, which may hold code (issue #355). Anything else
            // in them has no place in a term, and the whole stays raw.
            flush();
            const auto pieces = [&](std::string_view latex) -> std::optional<std::vector<ir::TermPiece>> {
                std::vector<ir::TermPiece> content;
                const ir::Paragraph        words = parse_prose(latex);
                const bool                 plain = std::ranges::all_of(words, [&](const ir::Inline& piece) {
                    if (const auto* t = std::get_if<ir::TextInline>(&piece))
                        content.emplace_back(*t);
                    else if (const auto* c = std::get_if<ir::CodeInline>(&piece))
                        content.emplace_back(*c);
                    else if (const auto* concept_ref = std::get_if<ir::OldConceptRef>(&piece))
                        content.emplace_back(*concept_ref);
                    else
                        return false;
                    return true;
                });
                return plain ? std::optional{std::move(content)} : std::nullopt;
            };
            // \defnx{words}{index} and \defnadj{adjective}{noun} take a second
            // argument, the index entry, kept as the LaTeX it is, and the noun;
            // \defnadjx{adjective}{noun}{index} takes both. The draft breaks a
            // line between them now and then.
            const bool adjectival = name == "defnadj" || name == "defnadjx";
            const auto next_group = [&](std::size_t from) {
                return read_braced(text, std::min(text.find_first_not_of(' ', from), text.size()));
            };
            const auto        second = name == "defnx" || adjectival ? next_group(arg->next) : std::nullopt;
            const auto        third  = name == "defnadjx" && second ? next_group(second->next) : std::nullopt;
            const bool        lacks  = ((name == "defnx" || adjectival) && !second) || (name == "defnadjx" && !third);
            const std::size_t next   = third ? third->next : second ? second->next : arg->next;
            auto              words  = pieces(arg->inner);
            auto              noun   = adjectival && second ? pieces(second->inner) : std::nullopt;
            // An adjective is plain words: one piece of text.
            const bool adjective =
                words && words->size() == 1 && std::holds_alternative<ir::TextInline>(words->front());
            // \locgrammarterm{x}{s} prints a plural, which a term has no
            // place for.
            const bool suffixed = *role == ir::TermRole::LocaleGrammar && text.substr(next).starts_with('{');
            if (name == "mbox" && arg->inner.empty()) {
                // An empty box holds a place on the page and says nothing.
            } else if (lacks) {
                raw(text.substr(i, next - i), "\\" + name + " lacks an argument, and is kept as raw LaTeX");
            } else if (!words || suffixed || (adjectival && (!noun || !adjective))) {
                raw(text.substr(i, next - i), "\\" + name + " holds what a term cannot, and is kept as raw LaTeX");
            } else if (adjectival) {
                ir::TermInline term =
                    ir::adjective_definition(std::get<ir::TextInline>(std::move(words->front())), std::move(*noun));
                term.index = third ? third->inner : std::string{};
                out.push_back(std::move(term));
            } else {
                out.push_back(ir::TermInline{.content   = std::move(*words),
                                             .role      = *role,
                                             .index     = name == "defnx" ? second->inner : std::string{},
                                             .adjective = 0});
            }
            i = next;
        } else if (ir::is_header_macro(name) && arg) {
            // A header named in prose. `\libheaderrefx` takes the subclause
            // it refers to as well.
            const auto             second = name == "libheaderrefx" ? read_braced(text, arg->next) : std::nullopt;
            const std::string_view target = second ? second->inner : std::string_view{};
            if (const auto header = ir::header_from_macro(name, arg->inner, second ? &target : nullptr)) {
                flush();
                out.push_back(*header);
                i = second ? second->next : arg->next;
            } else {
                raw(text.substr(i, arg->next - i),
                    "\\" + std::string(name) + " without its subclause is kept as raw LaTeX");
                i = arg->next;
            }
        } else if (name == "bigoh" && arg) {
            // The draft's order-of macro sets its own mathematics.
            if (const auto macro = ir::unportable_math_macro(arg->inner)) {
                raw(text.substr(i, arg->next - i), "\\bigoh holding " + *macro + " is kept as raw LaTeX");
            } else {
                flush();
                out.push_back(ir::MathInline{.tex = std::string(text.substr(i, arg->next - i)), .bare = true});
            }
            i = arg->next;
        } else if (name == "impldef" && arg) {
            flush();
            out.push_back(ir::PhraseInline{ir::Phrase::ImplementationDefined, arg->inner});
            i = arg->next;
        } else if (name == "eqref" && arg) {
            flush();
            out.push_back(ir::RefInline{.stable_name = arg->inner, .equation = true});
            i = arg->next;
        } else if ((name == "xrefc" || name == "supercite") && arg) {
            // A reference to ISO C and a citation of the bibliography, each
            // printing its argument.
            flush();
            out.push_back(ir::PhraseInline{*ir::phrase_from_macro(name), arg->inner});
            i = arg->next;
        } else if ((name == "ucode" || name == "uname" || name == "logop") && arg) {
            flush();
            out.push_back(ir::PhraseInline{*ir::phrase_from_macro(name), arg->inner});
            i = arg->next;
        } else if (const auto second =
                       (name == "unicode" || name == "state") && arg ? read_braced(text, arg->next) : std::nullopt;
                   second && !second->inner.contains('\\') && !arg->inner.contains('\\')) {
            flush();
            out.push_back(ir::PhraseInline{
                .phrase = *ir::phrase_from_macro(name), .index = arg->inner, .bare = false, .name = second->inner});
            i = second->next;
        } else if (const auto element = ir::element_from_name(name)) {
            // An element's name where no element starts: the macro that starts
            // one is read by `scan_events`.
            flush();
            out.push_back(ir::ElementNameInline{*element});
            i = end;
        } else if (name == "ntbs" || name == "ntmbs" || name == "Cpp" || name == "ldots" ||
                   name == "IsoFloatUndated" || name == "textregistered") {
            flush();
            // `\ntbs{}`: the empty group is the draft's spelling before a
            // space, and a bare `\ntbs` its spelling before punctuation.
            // `\ntbs\ ` keeps the space TeX would otherwise eat, as the
            // empty group does.
            const bool braced = arg && arg->inner.empty();
            const bool spaced = !braced && text.substr(end).starts_with("\\ ");
            out.push_back(
                ir::PhraseInline{.phrase = *ir::phrase_from_macro(name), .index = {}, .bare = !braced && !spaced});
            i = braced ? arg->next : spaced ? end + 1 : end;
        } else if ((name == "iref" || name == "ref") && arg) {
            flush();
            out.push_back(ir::RefInline{.stable_name = arg->inner, .bare = name == "ref"});
            i = arg->next;
        } else if (name == "begin" && arg && arg->inner == "footnote") {
            // A footnote (issue #401), in the draft's environment form.
            constexpr std::string_view closing = "\\end{footnote}";
            const std::size_t          close   = text.find(closing, arg->next);
            const std::size_t          stop = close == std::string_view::npos ? text.size() : close + closing.size();
            footnote(close == std::string_view::npos ? std::nullopt
                                                     : std::optional{text.substr(arg->next, close - arg->next)},
                     text.substr(i, stop - i));
            i = stop;
        } else if (name == "footnote" && arg) {
            // The same footnote in the draft's inline form.
            footnote(text.substr(end + 1, arg->inner.size()), text.substr(i, arg->next - i));
            i = arg->next;
        } else if (name == "linebreak" || name == "nolinebreak") {
            // What is left of the layout macros once the hints are read: the
            // two that say how much a break is wanted (`\linebreak[2]`,
            // `\nolinebreak[3]`), for which a hint has no field. Dropped, with
            // the bracket.
            const auto urgency = read_braced(text, end, '[', ']');
            i                  = urgency ? urgency->next : arg ? arg->next : end;
        } else if (const auto verbatim = verb_end(text, i)) {
            // `\verb|^|` takes its characters as they are: code, whose one
            // span keeps the character that delimits it.
            const std::size_t open = i + std::string_view("\\verb").size();
            flush();
            out.push_back(code_inline_of(whole_span(ir::SpanKind::Verbatim,
                                                    std::string(1, text[open]),
                                                    std::string(text.substr(open + 1, *verbatim - open - 2)))));
            i = *verbatim;
        } else {
            // Any other macro, with the groups that follow it, as written.
            std::size_t stop = end;
            // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
            while (const auto group = read_braced(text, stop))
                stop = group->next;
            raw(text.substr(i, stop - i), "\\" + name + " has no IR kind and is kept as raw LaTeX");
            i = stop;
        }
    }
    flush();
    return out;
}

// --- blocks -------------------------------------------------------------------

// A `\pnum` and the element's macro after it, or, `numbered` unset, an
// element's macro that no `\pnum` numbers.
struct EvPnum {
    std::optional<ir::ElementKind> tag;
    bool                           numbered = true;
};
struct EvProse {
    std::string             text;
    std::vector<SourceLine> lines;
};
// One `\item`: its lines, the text after `\item` first. A nested
// environment's lines are all there, so a nested list's own items stay with
// the item that holds it (issues #367, #381).
struct EvItem {
    std::vector<std::string> lines;
};
struct EvItemize {
    std::vector<EvItem> items;
};
struct EvCode {
    std::string code;
};
struct EvNote {
    bool                     example;
    std::vector<std::string> inner;
    bool                     tail = false; // `tailnote`, `tailexample`
};
struct EvTable {
    bool                                  flat               = false;        // libtab2; else lib2dtab2
    std::optional<std::string>            floattable_columns = std::nullopt; // a floattable's column spec
    std::string                           caption;
    std::string                           stable;
    std::string                           column1;
    std::string                           column2;
    std::vector<std::vector<std::string>> rows; // [header,] cell1, cell2
};
// A row of any other table, its cells as written, and the rule after it.
struct RawRow {
    std::vector<std::string> cells;
    ir::TableRule            rule = ir::TableRule::None;

    friend bool operator==(const RawRow&, const RawRow&) = default;
};
// Any other table: `frame` is the table less what is prose in it, which is
// here as written.
struct EvGeneralTable {
    ir::Table           frame;
    std::string         caption = {};
    std::vector<RawRow> header  = {};
    std::vector<RawRow> rows    = {};
};
struct EvRaw {
    std::string latex;
    std::string environment;
};
// `\begin{formula}{label}`: the label, and the lines to `\end{formula}`.
struct EvFormula {
    std::string label;
    std::string tex;
};
// A grammar environment or `outputblock`: its name, and the lines to its end.
struct EvEnvironment {
    std::string environment;
    std::string text;
};
using Event =
    std::variant<EvPnum, EvProse, EvItemize, EvCode, EvNote, EvTable, EvGeneralTable, EvRaw, EvFormula, EvEnvironment>;

std::optional<std::string> begin_name(std::string_view line) {
    const std::string_view t = trim(line);
    if (!t.starts_with("\\begin{"))
        return std::nullopt;
    const auto name = read_braced(t, 6);
    if (!name)
        return std::nullopt;
    return name->inner;
}

ir::ListItem Importer::parse_item(const EvItem& item) {
    // The item's own text runs to its first environment; what follows, a code
    // block, a nested list, a note, an example or more prose, is read as the
    // item's blocks. A footnote is running text, and does not end it (issue
    // #401).
    const Lines             lines(item.lines);
    const auto              first = std::ranges::find_if(lines, [](const std::string& line) {
        const std::optional<std::string> name = begin_name(line);
        return name.has_value() && *name != "footnote";
    });
    const auto              split = static_cast<std::size_t>(first - lines.begin());
    std::vector<SourceLine> sources;
    const std::string       joined = join_prose(lines.first(split), &sources);
    ir::Paragraph           words  = parse_prose(joined, sources);
    // The first line is what stood after `\item`: with nothing there, an entry
    // that begins the item had a line of its own below it.
    auto* entry = words.empty() ? nullptr : std::get_if<ir::IndexInline>(&words.front());
    if (entry != nullptr && !item.lines.empty() && strip_comment(item.lines.front()).text.empty())
        entry->own_line = true;
    return ir::ListItem{std::move(words), parse_body<ir::DescriptionBody>(lines.subspan(split))};
}

// The index of the line closing the environment `name` opened at `open`.
std::size_t environment_end(Lines lines, std::size_t open, const std::string& name) {
    int depth = 0;
    // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
    for (std::size_t i = open; i < lines.size(); ++i) {
        const std::string_view t = trim(lines[i]);
        if (t.starts_with("\\begin{" + name + "}"))
            ++depth;
        else if (t.starts_with("\\end{" + name + "}") && --depth == 0)
            return i;
    }
    return lines.size();
}

// What follows `\begin{name}` on its own line (an optional argument group
// and then text), or nothing.
std::string after_begin(std::string_view line, const std::string& name) {
    return std::string(trim(trim(line).substr(std::string("\\begin{").size() + name.size() + 1)));
}

std::optional<ir::ElementKind> element_tag(std::string_view line, std::string& rest) {
    const std::string_view t = trim(line);
    if (t.size() < 2 || t.front() != '\\')
        return std::nullopt;
    std::size_t end = 1;
    // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
    while (end < t.size() && is_letter(t[end]))
        ++end;
    const auto kind = ir::element_from_name(t.substr(1, end - 1));
    if (!kind)
        return std::nullopt;
    rest = std::string(trim(t.substr(end)));
    return kind;
}

std::optional<RSecHeader> parse_rsec(std::string_view line) {
    const std::string_view t = trim(line);
    if (!t.starts_with("\\rSec") || t.size() < 8 || std::isdigit(static_cast<unsigned char>(t[5])) == 0)
        return std::nullopt;
    const auto stable = read_braced(t, 6, '[', ']');
    const auto title  = stable ? read_braced(t, stable->next) : std::nullopt;
    if (!title)
        return std::nullopt;
    return RSecHeader{t[5] - '0', stable->inner, title->inner};
}

std::optional<ir::IndexEntry> parse_index(std::string_view line) {
    constexpr std::pair<std::string_view, std::pair<ir::IndexKind, int>> table[]{
        {"\\indexlibraryglobal", {ir::IndexKind::Global, 1}},
        {"\\indexlibraryctor", {ir::IndexKind::Constructor, 1}},
        {"\\indexlibrarydtor", {ir::IndexKind::Destructor, 1}},
        {"\\indexlibrarymemberexpos", {ir::IndexKind::MemberExpos, 2}},
        {"\\indexlibrarymemberx", {ir::IndexKind::MemberX, 2}},
        {"\\indexlibrarymember", {ir::IndexKind::Member, 2}},
        {"\\indexlibraryzombie", {ir::IndexKind::Zombie, 1}},
        {"\\indexlibrarymisc", {ir::IndexKind::Misc, 2}}};
    const std::string_view t = trim(line);
    // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
    for (const auto& [prefix, shape] : table) {
        if (!t.starts_with(prefix) || (t.size() > prefix.size() && is_letter(t[prefix.size()])))
            continue;
        const auto first  = read_braced(t, prefix.size());
        const auto second = shape.second == 2 && first ? read_braced(t, first->next) : std::nullopt;
        if (!first || (shape.second == 2 && !second))
            return std::nullopt;
        return ir::IndexEntry{shape.first, first->inner, second ? second->inner : std::string{}};
    }
    return std::nullopt;
}

// What stands after the index entries that begin `line`, `\indextext{x}` and
// its kin and the `%` that may follow each: empty for a line that is nothing
// but them.
std::string_view past_index_entries(std::string_view line) {
    const std::string_view rest = trim(line);
    if (rest.starts_with('%'))
        return {};
    if (!rest.starts_with("\\index"))
        return rest;
    const auto word_end = std::ranges::find_if_not(rest.substr(1), is_letter);
    return past_index_entries(rest.substr(past_groups(rest, static_cast<std::size_t>(word_end - rest.begin()))));
}

// Whether `line` holds index entries and nothing else.
bool only_index_entries(std::string_view line) {
    return trim(line).starts_with("\\index") && past_index_entries(line).empty();
}

// Whether running text is what follows an index line, past the index lines, the
// blank ones and a `\pnum` with nothing on it, and no item follows to take the
// entry as its own: such an entry is that paragraph's.
bool heads_prose(Lines after) {
    const auto text = std::ranges::find_if_not(after, [](const std::string& line) {
        const std::string_view t = trim(line);
        return past_index_entries(t).empty() || t == "\\pnum";
    });
    if (text == after.end())
        return false;
    const std::string_view t = trim(*text);
    return !t.starts_with("\\begin{") && !t.starts_with("\\end{") && !t.starts_with("\\rSec") &&
           std::ranges::none_of(after, [](const std::string& line) {
               const std::string_view rest = trim(line);
               return rest.starts_with("\\begin{itemdecl}") || rest.starts_with("\\begin{itemdescr}");
           });
}

// How many `itemize` lists begin among `lines` and do not end there.
std::size_t open_lists(const std::vector<std::string>& lines) {
    return std::ranges::fold_left(lines, std::size_t{0}, [](std::size_t open, const std::string& line) {
        const std::string_view t = trim(line);
        if (t.starts_with("\\begin{itemize}"))
            return open + 1;
        return open != 0 && t.starts_with("\\end{itemize}") ? open - 1 : open;
    });
}

// Whether an index line among the `before` lines of running text, followed by
// the `after` lines, stands inside it: in an environment that is still open, or
// between two lines of one sentence. Such a line is not where an item begins.
bool inside_prose(const std::vector<std::string>& before, Lines after) {
    const auto opened = [&](std::string_view command) {
        return std::ranges::fold_left(before, std::size_t{0}, [&](std::size_t n, const std::string& line) {
            return line.empty()
                       ? n
                       : n + static_cast<std::size_t>(std::ranges::distance(line | std::views::split(command)) - 1);
        });
    };
    if (opened("\\begin{") > opened("\\end{"))
        return true;
    const auto next =
        std::ranges::find_if_not(after, [](const std::string& line) { return only_index_entries(line); });
    if (before.empty() || next == after.end())
        return false;
    const auto runs_on = [](std::string_view line) {
        const std::string_view t = trim(line);
        return !t.empty() && !t.starts_with("\\begin{") && !t.starts_with("\\end{") && !t.starts_with("\\pnum") &&
               !t.starts_with("\\rSec");
    };
    return runs_on(before.back()) && runs_on(*next);
}

// Where the last of `depth` open environments ends, looking from `at`: `open`
// is another of them beginning, and `close` one ending.
std::optional<std::size_t>
past_ends(std::string_view text, std::size_t at, int depth, std::string_view open, std::string_view close) {
    if (depth == 0)
        return at;
    const std::size_t end = text.find(close, at);
    if (end == std::string_view::npos)
        return std::nullopt;
    const std::size_t inner = text.find(open, at);
    return inner < end ? past_ends(text, inner + open.size(), depth + 1, open, close)
                       : past_ends(text, end + close.size(), depth - 1, open, close);
}

// Where the environment that `text` opens at `pos` ends, past its `\end`: its
// code and lists hold `&` and `\\` that end no cell or row.
std::optional<std::size_t> environment_span(std::string_view text, std::size_t pos) {
    constexpr std::string_view macro = "\\begin";
    if (!text.substr(pos).starts_with(macro))
        return std::nullopt;
    const auto name = read_braced(text, pos + macro.size());
    if (!name)
        return std::nullopt;
    return past_ends(
        text, name->next, 1, std::format("\\begin{{{}}}", name->inner), std::format("\\end{{{}}}", name->inner));
}

// The cells of one table row, split at the `&` that is not escaped, not inside
// braces and not in an environment.
std::vector<std::string> split_cells(std::string_view row) {
    std::vector<std::string> cells;
    std::string              current;
    int                      depth = 0;
    // substrate generic algorithm: cursor scan: a split on a delimiter that is only a
    // delimiter outside braces and when not escaped, so it carries state.
    for (std::size_t i = 0; i < row.size(); ++i) {
        auto whole = verb_end(row, i);
        if (!whole)
            whole = environment_span(row, i);
        if (whole) {
            current += row.substr(i, *whole - i);
            i = *whole - 1;
            continue;
        }
        const char c = row[i];
        if (c == '\\' && i + 1 < row.size()) {
            current += row.substr(i, 2);
            ++i;
            continue;
        }
        depth += c == '{' ? 1 : c == '}' ? -1 : 0;
        if (c == '&' && depth == 0) {
            cells.push_back(std::string(trim(current)));
            current.clear();
        } else {
            current += c;
        }
    }
    cells.push_back(std::string(trim(current)));
    return cells;
}

// `\begin{lib2dtab2}{caption}{stable}{col1}{col2}` and
// `\begin{libtab2}{caption}{stable}{colspec}{col1}{col2}`, each followed by
// rows of `&`-separated cells ending `\\`, between `\rowsep`s. A lib2dtab2 row
// starts with `\rowhdr{...}`. Nothing else is read as a table.
std::optional<EvTable> parse_table(bool flat, std::string_view text) {
    EvTable table;
    table.flat                   = flat;
    std::size_t              pos = 0;
    std::vector<std::string> groups;
    const std::size_t        wanted = flat ? 5 : 4;
    // substrate generic algorithm: cursor scan: the header groups are read one after the
    // other, each from where the last ended.
    while (groups.size() < wanted) {
        // substrate generic algorithm: cursor scan: skipping the whitespace between groups.
        while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])) != 0)
            ++pos;
        const auto group = read_braced(text, pos);
        if (!group)
            return std::nullopt;
        groups.push_back(group->inner);
        pos = group->next;
    }
    table.caption = groups[0];
    table.stable  = groups[1];
    table.column1 = groups[flat ? 3 : 2];
    table.column2 = groups[flat ? 4 : 3];

    std::string_view rest = text.substr(pos);
    // substrate generic algorithm: cursor scan: rows are separated by a literal `\rowsep`,
    // found one after another.
    while (!trim(rest).empty()) {
        const std::size_t sep   = rest.find("\\rowsep");
        std::string_view  piece = trim(rest.substr(0, sep));
        rest                    = sep == std::string_view::npos ? std::string_view{} : rest.substr(sep + 7);
        if (piece.empty())
            continue;
        if (piece.ends_with("\\\\"))
            piece = trim(piece.substr(0, piece.size() - 2));
        std::vector<std::string> cells = split_cells(piece);
        if (!flat) {
            const std::string_view first = trim(cells.front());
            const auto             hdr   = first.starts_with("\\rowhdr") ? read_braced(first, 7) : std::nullopt;
            if (!hdr || cells.size() != 3)
                return std::nullopt;
            cells.front() = hdr->inner;
        } else if (cells.size() != 2) {
            return std::nullopt;
        }
        table.rows.push_back(std::move(cells));
    }
    return table;
}

// A `floattable` in the shape a `lib2dtab2` has (issue #367): a column
// specification of a row-heading column and two data columns
// (`lx{0.35\hsize}x{0.35\hsize}`), a heading row of `\chdr` and `\rhdr`
// over the two, and rows each headed by `\lhdr`. Rows end at `\\`, and the
// draft's rules (`\topline`, `\capsep`, `\rowsep`) are typesetting. Any
// other shape is not read.
std::optional<EvTable> parse_floattable(std::string_view text) {
    EvTable                  table;
    std::size_t              pos = 0;
    std::vector<std::string> groups;
    // substrate generic algorithm: cursor scan: the header groups are read one after the
    // other, each from where the last ended.
    while (groups.size() < 3) {
        // substrate generic algorithm: cursor scan: skipping the whitespace between groups.
        while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])) != 0)
            ++pos;
        const auto group = read_braced(text, pos);
        if (!group)
            return std::nullopt;
        groups.push_back(group->inner);
        pos = group->next;
    }
    // A column of `l` and then two columns, each a letter with an optional
    // braced width.
    const std::string_view spec = groups[2];
    std::size_t            at   = 1;
    std::size_t            data = 0;
    if (!spec.starts_with('l'))
        return std::nullopt;
    // substrate generic algorithm: cursor scan over the column letters.
    while (at < spec.size()) {
        if (!is_letter(spec[at]))
            return std::nullopt;
        ++at;
        if (at < spec.size() && spec[at] == '{') {
            const auto width = read_braced(spec, at);
            if (!width)
                return std::nullopt;
            at = width->next;
        }
        ++data;
    }
    if (data != 2)
        return std::nullopt;
    table.caption            = groups[0];
    table.stable             = groups[1];
    table.floattable_columns = std::string(spec);

    // Each rule removed wherever it stands.
    constexpr std::array<std::string_view, 3> rules{"\\topline", "\\capsep", "\\rowsep"};
    const std::string                         body =
        std::ranges::fold_left(rules, std::string(text.substr(pos)), [](std::string acc, std::string_view rule) {
            return acc | std::views::split(rule) | std::views::join | std::ranges::to<std::string>();
        });
    const auto heading = [](std::string_view cell, std::string_view macro) -> std::optional<std::string> {
        const std::string_view first = trim(cell);
        if (!first.starts_with(macro))
            return std::nullopt;
        const auto arg = read_braced(first, macro.size());
        if (!arg || !trim(first.substr(arg->next)).empty())
            return std::nullopt;
        return arg->inner;
    };
    bool             header = true;
    std::string_view rest   = body;
    // substrate generic algorithm: cursor scan: rows end at `\\`, found one after another.
    while (!trim(rest).empty()) {
        const std::size_t      end   = rest.find("\\\\");
        const std::string_view piece = trim(rest.substr(0, end));
        rest                         = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 2);
        if (piece.empty())
            continue;
        std::vector<std::string> cells = split_cells(piece);
        if (cells.size() != 3)
            return std::nullopt;
        if (header) {
            const auto column1 = heading(cells[1], "\\chdr");
            const auto column2 = heading(cells[2], "\\rhdr");
            if (!trim(cells[0]).empty() || !column1 || !column2)
                return std::nullopt;
            table.column1 = *column1;
            table.column2 = *column2;
            header        = false;
            continue;
        }
        const auto row_heading = heading(cells[0], "\\lhdr");
        if (!row_heading)
            return std::nullopt;
        cells[0] = *row_heading;
        table.rows.push_back(std::move(cells));
    }
    if (header)
        return std::nullopt;
    return table;
}

// Whether `text` goes on with the control word `command`, after any space;
// if so, what is after it.
std::optional<std::string_view> after_command(std::string_view text, std::string_view command) {
    const std::string_view t = trim(text);
    if (!starts_with_command(t, command))
        return std::nullopt;
    return trim(t.substr(command.size()));
}

// The rule that `text` begins with, taken off it.
ir::TableRule take_rule(std::string_view& text) {
    const auto rule = std::ranges::find_if(foundation::enumerators<ir::TableRule>, [&](ir::TableRule r) {
        return r != ir::TableRule::None && after_command(text, std::format("\\{}", ir::table_rule_name(r)));
    });
    if (rule == foundation::enumerators<ir::TableRule>.end())
        return ir::TableRule::None;
    text = *after_command(text, std::format("\\{}", ir::table_rule_name(*rule)));
    return *rule;
}

// Where the first `\\` outside braces is, which ends a row.
std::size_t row_end(std::string_view text) {
    int         depth = 0;
    std::size_t i     = 0;
    // substrate generic algorithm: cursor scan: a row ends at a macro of two characters that is only one outside
    // braces and `\verb`, so the scan carries the depth and steps over an escape whole.
    while (i < text.size()) {
        auto whole = verb_end(text, i);
        if (!whole)
            whole = environment_span(text, i);
        if (whole) {
            i = *whole;
            continue;
        }
        if (text[i] == '\\') {
            if (depth == 0 && text.substr(i).starts_with("\\\\"))
                return i;
            i += 2;
            continue;
        }
        depth += text[i] == '{' ? 1 : text[i] == '}' ? -1 : 0;
        ++i;
    }
    return std::string_view::npos;
}

// A run of rows, each ending in `\\` and at most one rule. Nothing, if
// anything else is there: a row that ends in no `\\`, or two rules together.
std::optional<std::vector<RawRow>> read_rows(std::string_view text) {
    std::vector<RawRow> rows;
    text = trim(text);
    // substrate generic algorithm: cursor scan: each row is read from where the last one's rule ended.
    while (!text.empty()) {
        const std::size_t end = row_end(text);
        if (end == std::string_view::npos)
            return std::nullopt;
        RawRow row{split_cells(text.substr(0, end))};
        text     = trim(text.substr(end + 2));
        row.rule = take_rule(text);
        if (std::string_view rest = text; take_rule(rest) != ir::TableRule::None || text.starts_with('['))
            return std::nullopt;
        rows.push_back(std::move(row));
    }
    return rows;
}

// The words of a heading row, out of the macros its cells are in, which are
// the ones `ir::table_plain_headings` says the draft uses there. Nothing for a
// row that is not one.
std::optional<RawRow> heading_row(const RawRow& row, bool plain) {
    RawRow     out{.cells = {}, .rule = row.rule};
    const auto last  = static_cast<std::ptrdiff_t>(row.cells.size()) - 1;
    const auto words = [&](std::string_view cell, std::ptrdiff_t column) -> std::optional<std::string> {
        if (cell.empty())
            return std::string{};
        const std::string_view macro = plain            ? "\\hdstyle"
                                       : column == 0    ? "\\lhdr"
                                       : column == last ? "\\rhdr"
                                                        : "\\chdr";
        const auto             rest  = after_command(cell, macro);
        const auto             arg   = rest ? read_braced(*rest, 0) : std::nullopt;
        if (!arg || arg->next != rest->size())
            return std::nullopt;
        return arg->inner;
    };
    if (std::ranges::all_of(row.cells, &std::string::empty))
        return std::nullopt;
    const auto cells =
        row.cells | std::views::enumerate |
        std::views::transform([&](const auto& entry) { return words(std::get<1>(entry), std::get<0>(entry)); }) |
        std::ranges::to<std::vector>();
    if (!std::ranges::all_of(cells, &std::optional<std::string>::has_value))
        return std::nullopt;
    out.cells = cells | std::views::transform([](const auto& cell) { return *cell; }) | std::ranges::to<std::vector>();
    return out;
}

// Whether a cell holds what only a table's own structure can say: a heading or
// a cell across several columns outside the headings, a rule across a few of
// them, or an environment that a cell does not hold after its text: one that
// is not a block of a list item's kind, or does not begin a line.
bool beyond_a_cell(std::string_view cell) {
    constexpr std::array<std::string_view, 14> structure{"\\lhdr",
                                                         "\\chdr",
                                                         "\\rhdr",
                                                         "\\ohdr",
                                                         "\\lhdrx",
                                                         "\\chdrx",
                                                         "\\rhdrx",
                                                         "\\ohdrx",
                                                         "\\hdstyle",
                                                         "\\Head",
                                                         "\\multicolumn",
                                                         "\\cline",
                                                         "\\columnbreak",
                                                         "\\rowhdr"};
    constexpr std::array<std::string_view, 7>  blocks{
        "codeblock", "itemize", "formula", "note", "example", "tailnote", "tailexample"};
    // A footnote is running text; a block is read from the line it begins.
    const auto held = [&](std::string_view name, std::size_t at) {
        const std::string_view before = cell.substr(0, at);
        const std::size_t      last   = before.find_last_not_of(' ');
        // Its own lines follow: one that ran into a line of prose has none.
        const std::size_t eol    = cell.find('\n', at);
        const bool        begins = (last == std::string_view::npos || before[last] == '\n') &&
                                   eol != std::string_view::npos && !cell.substr(at, eol - at).contains("\\end{");
        return name == "footnote" ||
               (begins && (std::ranges::contains(blocks, name) || ir::is_environment_block(name)));
    };
    std::size_t at = 0;
    // substrate generic algorithm: cursor scan over the cell's macros, each from the one before.
    while ((at = cell.find('\\', at)) != std::string_view::npos) {
        const std::string_view rest = cell.substr(at);
        const auto             env  = rest.starts_with("\\begin") ? read_braced(rest, 6) : std::nullopt;
        if (std::ranges::any_of(structure, [&](std::string_view macro) { return starts_with_command(rest, macro); }) ||
            (env && !held(env->inner, at)))
            return true;
        at += 2;
    }
    return false;
}

// Any table environment of tables.tex that `ir::table_environment` knows,
// `text` being what follows `\begin{name}`. A table is read only if all of it
// is: nothing, for one with a row of another length, a cell of a shape above,
// or rules and headings the LaTeX backend would not write back where they
// were.
std::optional<EvGeneralTable> parse_general_table(const std::string& name, std::string_view text) {
    const ir::TableEnvironment* environment = ir::table_environment(name);
    if (environment == nullptr)
        return std::nullopt;
    EvGeneralTable table{.frame = {.environment = name}};
    text = trim(text);
    if (const auto option = environment->option ? read_braced(text, 0, '[', ']') : std::nullopt) {
        table.frame.option = option->inner;
        text               = text.substr(option->next);
    }
    const bool               in_arguments = environment->headings == ir::TableHeadings::Arguments;
    const std::size_t        wanted = 2 + (environment->layout ? 1 : 0) + (in_arguments ? environment->columns : 0);
    std::vector<std::string> groups;
    // substrate generic algorithm: cursor scan: the argument groups are read one after the other, each from where
    // the last ended.
    while (groups.size() < wanted) {
        text             = trim(text);
        const auto group = read_braced(text, 0);
        if (!group)
            return std::nullopt;
        groups.push_back(group->inner);
        text = text.substr(group->next);
    }
    table.caption           = groups[0];
    table.frame.stable_name = groups[1];
    if (environment->layout)
        table.frame.layout = groups[2];
    if (in_arguments)
        table.header.push_back(RawRow{groups | std::views::drop(3) | std::ranges::to<std::vector>()});

    const std::size_t columns = ir::table_columns(name, table.frame.layout);
    const bool        plain   = ir::table_plain_headings(name, table.frame.layout);
    const auto        fits    = [&](const RawRow& row) {
        return row.cells.size() == columns && std::ranges::none_of(row.cells, beyond_a_cell);
    };
    if (columns == 0)
        return std::nullopt;
    text = trim(text);
    if (ir::table_breaks_pages(name, table.frame.option)) {
        // The headings for the first page, and again for the others, which are
        // the same.
        constexpr std::string_view first_end = "\\endfirsthead";
        constexpr std::string_view head_end  = "\\endhead";
        const std::size_t          first     = text.find(first_end);
        const std::size_t          second    = text.find(head_end);
        if (first == std::string_view::npos || second == std::string_view::npos || second < first ||
            !text.starts_with("\\\\"))
            return std::nullopt;
        std::string_view once  = text.substr(2, first - 2);
        std::string_view again = text.substr(first + first_end.size(), second - first - first_end.size());
        const auto       under = after_command(again, "\\continuedcaption");
        table.frame.top        = take_rule(once);
        if (!under || !under->starts_with("\\\\"))
            return std::nullopt;
        again                 = under->substr(2);
        table.frame.continued = take_rule(again);
        const auto rows       = read_rows(once);
        if (!rows || rows->empty() || read_rows(again) != rows)
            return std::nullopt;
        const auto headings = *rows |
                              std::views::transform([&](const RawRow& row) { return heading_row(row, plain); }) |
                              std::ranges::to<std::vector>();
        if (!std::ranges::all_of(headings, &std::optional<RawRow>::has_value))
            return std::nullopt;
        table.header =
            headings | std::views::transform([](const auto& row) { return *row; }) | std::ranges::to<std::vector>();
        text = trim(text.substr(second + head_end.size()));
    } else {
        table.frame.top = take_rule(text);
    }
    auto rows = read_rows(text);
    if (!rows)
        return std::nullopt;
    if (environment->headings == ir::TableHeadings::Own && table.header.empty()) {
        // The headings are the rows of heading cells down to the first rule.
        const auto ruled =
            std::ranges::find_if(*rows, [](ir::TableRule r) { return r != ir::TableRule::None; }, &RawRow::rule);
        const auto above = std::ranges::subrange(rows->begin(), ruled == rows->end() ? ruled : std::next(ruled));
        table.header = above | std::views::transform([&](const RawRow& row) { return heading_row(row, plain); }) |
                       std::views::take_while([](const auto& row) { return row.has_value(); }) |
                       std::views::transform([](const auto& row) { return *row; }) | std::ranges::to<std::vector>();
        rows->erase(rows->begin(), rows->begin() + std::ranges::ssize(table.header));
    }
    // A docblock's headings end in a rule and its table has one on top unless
    // the environment draws them, so a table without is not read.
    const bool own   = environment->headings == ir::TableHeadings::Own;
    const bool ruled = own ? table.frame.top != ir::TableRule::None &&
                                 (table.header.empty() || table.header.back().rule != ir::TableRule::None)
                           : table.frame.top == ir::TableRule::None;
    if (!ruled || rows->empty() || !std::ranges::all_of(table.header, fits) || !std::ranges::all_of(*rows, fits))
        return std::nullopt;
    table.rows = std::move(*rows);
    return table;
}

// A table's lines joined as prose, but for its environments, whose lines stay
// lines: a cell's code block and list are read from theirs.
std::string join_table(Lines lines) {
    const auto opens = std::ranges::find_if(lines, [](const std::string& line) {
        const std::optional<std::string> name = begin_name(line);
        return name.has_value() && *name != "footnote";
    });
    if (opens == lines.end())
        return join_prose(lines);
    const auto        at   = static_cast<std::size_t>(opens - lines.begin());
    const std::string name = *begin_name(*opens);
    const std::size_t end  = environment_end(lines, at, name);
    if (end == lines.size())
        return join_prose(lines);
    std::string out = join_prose(lines.first(at));
    out += out.empty() ? "" : "\n";
    out += lines.subspan(at, end - at) | std::views::join_with('\n') | std::ranges::to<std::string>();
    // What follows the `\end` on its line goes on with the cell.
    const std::string_view   last  = trim(lines[end]);
    const std::size_t        close = std::format("\\end{{{}}}", name).size();
    std::vector<std::string> rest{std::string(last.substr(close))};
    rest.append_range(lines.subspan(end + 1));
    return out + std::format("\n{}\n", last.substr(0, close)) + join_table(rest);
}

// --- scanning a body into events -------------------------------------------------

// `elements` says that an element's macro at the start of a line starts that
// element, as it does in a description and not in a list item or a note.
void scan_events(Importer& imp, Lines lines, std::vector<Event>& events, bool elements) {
    std::vector<std::string> prose;
    // Where an element's macro has been read and its prose not yet, how many of
    // the lines held stood above the macro.
    std::optional<std::size_t> above_macro;
    const auto                 flush = [&] {
        std::vector<SourceLine> sources;
        const std::string       text = join_prose(prose, &sources);
        if (const auto above = std::exchange(above_macro, std::nullopt)) {
            const std::size_t from = join_prose(Lines(prose).first(*above)).size();
            // substrate generic algorithm: effect walk: marks each line that stood below the macro.
            std::ranges::for_each(sources, [&](SourceLine& l) { l.below = l.begin >= from; });
        }
        prose.clear();
        if (!text.empty())
            events.push_back(EvProse{text, std::move(sources)});
    };

    std::size_t i = 0;
    // substrate generic algorithm: cursor scan: the scan consumes a variable number of
    // lines per step (an environment, a tag line), so the index is its state.
    while (i < lines.size()) {
        const std::string_view line = lines[i];
        const std::string_view t    = trim(line);
        if (t.empty()) {
            flush();
            ++i;
            continue;
        }
        if (starts_with_command(t, "\\pnum")) {
            flush();
            EvPnum      pnum;
            std::string rest(trim(t.substr(5)));
            if (past_index_entries(rest).empty()) {
                // The element's macro may stand below index lines and
                // comments (`\pnum`, `\indextext{...}%`, `\effects`).
                std::size_t j = i + 1;
                // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's
                // state.
                while (j < lines.size() && past_index_entries(lines[j]).empty())
                    ++j;
                std::string tag_rest;
                if (j < lines.size()) {
                    if (const auto tag = element_tag(lines[j], tag_rest)) {
                        pnum.tag = tag;
                        // The index lines stepped over head the element's text.
                        prose.push_back(rest);
                        prose.append_range(lines.subspan(i + 1, j - i - 1));
                        rest = tag_rest;
                        i    = j;
                    }
                }
            } else if (const auto tag = element_tag(rest, rest)) {
                pnum.tag = tag;
            }
            events.push_back(pnum);
            if (pnum.tag)
                above_macro = prose.size();
            if (!rest.empty())
                prose.push_back(rest);
            ++i;
            continue;
        }
        if (only_index_entries(t)) {
            prose.push_back(std::string(line)); // kept, but it starts and ends no block
            ++i;
            continue;
        }
        // A list that an item was lifted out of ended before the item, so its
        // `\end`, left over after it, says nothing. Any other unmatched one is
        // kept, as raw LaTeX.
        if (imp.lists_ended_early != 0 && t.starts_with("\\end{itemize}")) {
            --imp.lists_ended_early;
            if (const std::string_view rest = trim(t.substr(std::string_view("\\end{itemize}").size())); !rest.empty())
                prose.push_back(std::string(rest));
            ++i;
            continue;
        }
        if (std::string rest; elements) {
            if (const auto tag = element_tag(t, rest)) {
                flush();
                events.push_back(EvPnum{tag, false});
                above_macro = 0;
                if (!rest.empty())
                    prose.push_back(rest);
                ++i;
                continue;
            }
        }
        // `\par` ends a paragraph and begins the next, which no `\pnum` numbers.
        if (starts_with_command(t, "\\par")) {
            flush();
            if (const std::string_view rest = trim(t.substr(4)); !rest.empty())
                prose.push_back(std::string(rest));
            ++i;
            continue;
        }
        // A footnote is running text: the draft writes it inside a paragraph,
        // and its words belong there (issue #401). So the environment joins
        // the prose around it, and the prose reader takes it apart.
        if (begin_name(t) == "footnote") {
            const std::size_t end = std::min(environment_end(lines, i, "footnote"), lines.size() - 1);
            prose.append_range(lines.subspan(i, end + 1 - i));
            i = end + 1;
            continue;
        }
        if (const auto name = begin_name(t)) {
            flush();
            const std::size_t        end   = environment_end(lines, i, *name);
            const std::size_t        inner = std::min(end, lines.size());
            std::vector<std::string> body;
            if (const std::string rest = after_begin(t, *name); !rest.empty() && rest.front() != '{')
                body.push_back(rest);
            body.append_range(lines.subspan(i + 1, inner - i - 1));

            // Any table as a `Table`: its text without the index entries in it,
            // which are no more content there than in a paragraph.
            const auto general_table = [&] {
                std::vector<std::string> table_lines{after_begin(t, *name)};
                table_lines.append_range(
                    lines.subspan(i + 1, inner - i - 1) |
                    std::views::filter([](const std::string& l) { return !only_index_entries(l); }));
                return parse_general_table(*name, join_table(table_lines));
            };

            if (*name == "lib2dtab2" || *name == "libtab2") {
                std::vector<std::string> table_lines;
                table_lines.push_back(
                    std::string(trim(trim(t).substr(std::string("\\begin{").size() + name->size() + 1))));
                table_lines.append_range(lines.subspan(i + 1, inner - i - 1));
                if (auto table = parse_table(*name == "libtab2", join_prose(table_lines))) {
                    events.push_back(std::move(*table));
                } else if (auto general = general_table()) {
                    events.push_back(std::move(*general));
                } else {
                    imp.report(Severity::Warning, "a " + *name + " this importer cannot read is kept as raw LaTeX");
                    events.push_back(EvRaw{lines.subspan(i, std::min(end + 1, lines.size()) - i) |
                                               std::views::join_with('\n') | std::ranges::to<std::string>(),
                                           *name});
                }
            } else if (*name == "floattable") {
                std::vector<std::string> table_lines;
                table_lines.push_back(
                    std::string(trim(trim(t).substr(std::string("\\begin{").size() + name->size() + 1))));
                table_lines.append_range(lines.subspan(i + 1, inner - i - 1));
                if (auto table =
                        parse_floattable(table_lines | std::views::join_with('\n') | std::ranges::to<std::string>())) {
                    events.push_back(std::move(*table));
                } else if (auto general = general_table()) {
                    events.push_back(std::move(*general));
                } else {
                    imp.report(Severity::Warning, "the floattable environment is kept as raw LaTeX");
                    events.push_back(EvRaw{lines.subspan(i, std::min(end + 1, lines.size()) - i) |
                                               std::views::join_with('\n') | std::ranges::to<std::string>(),
                                           *name});
                }
            } else if (auto general = general_table()) {
                events.push_back(std::move(*general));
            } else if (*name == "codeblock") {
                events.push_back(EvCode{body | std::views::join_with('\n') | std::ranges::to<std::string>()});
            } else if (const std::string head = after_begin(t, *name);
                       *name == "formula" && head.starts_with('{') && head.ends_with('}')) {
                events.push_back(EvFormula{head.substr(1, head.size() - 2),
                                           lines.subspan(i + 1, inner - i - 1) | std::views::join_with('\n') |
                                               std::ranges::to<std::string>()});
            } else if (ir::is_environment_block(*name) && after_begin(t, *name).empty() && end < lines.size() &&
                       trim(lines[end]) == "\\end{" + *name + "}") {
                events.push_back(EvEnvironment{*name,
                                               lines.subspan(i + 1, inner - i - 1) | std::views::join_with('\n') |
                                                   std::ranges::to<std::string>()});
            } else if (*name == "note" || *name == "example" || *name == "tailnote" || *name == "tailexample") {
                events.push_back(EvNote{name->ends_with("example"), std::move(body), name->starts_with("tail")});
            } else if (*name == "itemize") {
                std::vector<EvItem> items;
                // The first environment that a list item cannot hold: one
                // before any `\item`, or anything but a code block, a nested
                // list, a formula, a note, an example or a table (issues
                // #367, #381, #389).
                std::optional<std::string> nested;
                const Lines                item_lines(body);
                std::size_t                k = 0;
                // substrate generic algorithm: cursor scan over variable-width input; a nested environment is
                // taken whole, so the position is the loop's state.
                while (k < item_lines.size()) {
                    const std::string& item_line = item_lines[k];
                    if (starts_with_command(item_line, "\\item")) {
                        items.push_back({{std::string(trim(trim(item_line).substr(5)))}});
                        ++k;
                    } else if (const auto env = begin_name(item_line)) {
                        const std::size_t close =
                            std::min(environment_end(item_lines, k, *env), item_lines.size() - 1);
                        constexpr std::array kHeld{std::string_view{"codeblock"},
                                                   std::string_view{"itemize"},
                                                   std::string_view{"formula"},
                                                   std::string_view{"note"},
                                                   std::string_view{"example"},
                                                   std::string_view{"tailnote"},
                                                   std::string_view{"tailexample"},
                                                   std::string_view{"footnote"},
                                                   std::string_view{"lib2dtab2"},
                                                   std::string_view{"libtab2"},
                                                   std::string_view{"floattable"}};
                        const bool held = std::ranges::contains(kHeld, *env) || ir::is_environment_block(*env) ||
                                          ir::table_environment(*env) != nullptr;
                        if (!nested && (items.empty() || !held))
                            nested = env;
                        if (!items.empty())
                            items.back().lines.append_range(item_lines.subspan(k, close + 1 - k));
                        k = close + 1;
                    } else {
                        if (!items.empty())
                            items.back().lines.push_back(item_line);
                        ++k;
                    }
                }
                if (nested) {
                    // Named for what the item holds (issue #355).
                    imp.report(Severity::Warning,
                               *nested == "enumerate"
                                   ? std::string("a nested numbered list is kept as raw LaTeX")
                                   : std::format("a list item holding {} {} is kept as raw LaTeX",
                                                 std::string_view("aeiou").contains(nested->front()) ? "an" : "a",
                                                 *nested));
                    events.push_back(EvRaw{lines.subspan(i, std::min(end + 1, lines.size()) - i) |
                                               std::views::join_with('\n') | std::ranges::to<std::string>(),
                                           *name});
                } else {
                    events.push_back(EvItemize{std::move(items)});
                }
            } else {
                imp.report(Severity::Warning, "the " + *name + " environment is kept as raw LaTeX");
                events.push_back(EvRaw{lines.subspan(i, std::min(end + 1, lines.size()) - i) |
                                           std::views::join_with('\n') | std::ranges::to<std::string>(),
                                       *name});
            }
            i = end + 1;
            continue;
        }
        prose.push_back(std::string(line));
        ++i;
    }
    flush();
}

// --- index entries between blocks ---------------------------------------------

// Index entries that stand alone between two blocks of a body, which are no
// paragraph of their own: held until a paragraph can take them.
struct HeldIndex {
    ir::Paragraph held;

    // Takes `words` where they are index entries only.
    bool hold(ir::Paragraph& words) {
        if (!ir::is_index_only(words))
            return false;
        held.append_range(std::exchange(words, {}));
        return true;
    }
    // Onto the end of the paragraph the body ends in, where it ends in one.
    template <class Block>
    void settle(std::vector<Block>& body) {
        if (held.empty() || body.empty())
            return;
        auto* paragraph = std::get_if<ir::BodyParagraph>(&body.back());
        if (paragraph == nullptr)
            return;
        // A space before the entries, as where their line follows the
        // paragraph's last with no blank line between.
        ir::Paragraph& words = paragraph->text;
        if (auto* text = words.empty() ? nullptr : std::get_if<ir::TextInline>(&words.back())) {
            if (!text->text.ends_with(' '))
                text->text += ' ';
        } else if (!words.empty() && !std::holds_alternative<ir::IndexInline>(words.back())) {
            words.push_back(ir::TextInline{" "});
        }
        words.append_range(std::exchange(held, {}));
    }
    // At the head of `words`, where no paragraph before took them.
    ir::Paragraph lead(ir::Paragraph words) {
        ir::Paragraph out = std::exchange(held, {});
        out.append_range(std::move(words));
        return out;
    }
    // The body's end: with no paragraph at either side they are one of their
    // own, which prints nothing.
    template <class Block>
    void finish(std::vector<Block>& body) {
        settle(body);
        if (!held.empty())
            body.push_back(ir::BodyParagraph{std::exchange(held, {}), true});
    }
};

// Whether a paragraph of text is the next thing after the paragraph numbers at
// `at`: index entries held there head it. A block, or "Equivalent to:" and its
// code, is none, and neither is the description's end.
bool heads_a_paragraph(const std::vector<Event>& events, std::size_t at) {
    const auto next = std::ranges::find_if_not(events | std::views::drop(at), [](const Event& event) {
        const auto* prose = std::get_if<EvProse>(&event);
        return std::holds_alternative<EvPnum>(event) || (prose != nullptr && past_index_entries(prose->text).empty());
    });
    if (next == events.end())
        return false;
    const auto* prose = std::get_if<EvProse>(&*next);
    return prose != nullptr && !(past_index_entries(prose->text) == "Equivalent to:" &&
                                 std::next(next) != events.end() && std::holds_alternative<EvCode>(*std::next(next)));
}

// Whether a description read from loose text says anything a reader sees.
bool says_something(const ir::ItemDescr& descr) {
    const auto printed = [](const ir::BodyBlock& block) {
        const auto* paragraph = std::get_if<ir::BodyParagraph>(&block);
        return paragraph == nullptr || !ir::is_index_only(paragraph->text);
    };
    return !descr.elements.empty() || std::ranges::any_of(descr.leading, printed);
}

// --- Importer ---------------------------------------------------------------------

ir::Table2D Importer::make_table2d(const EvTable& table) {
    ir::Table2D out{.stable_name = table.stable,
                    .caption     = parse_prose(table.caption),
                    .column1     = parse_prose(table.column1),
                    .column2     = parse_prose(table.column2),
                    .rows        = {}};
    out.floattable_columns = table.floattable_columns;
    out.rows               = table.rows | std::views::transform([&](const std::vector<std::string>& row) {
                   return ir::Table2DRow{parse_prose(row[0]), parse_prose(row[1]), parse_prose(row[2])};
                             }) |
                             std::ranges::to<std::vector>();
    return out;
}

ir::Table1D Importer::make_table1d(const EvTable& table) {
    ir::Table1D out{.stable_name = table.stable,
                    .caption     = parse_prose(table.caption),
                    .column1     = parse_prose(table.column1),
                    .column2     = parse_prose(table.column2),
                    .rows        = {}};
    out.rows = table.rows | std::views::transform([&](const std::vector<std::string>& row) {
                   return ir::Table1DRow{parse_prose(row[0]), parse_prose(row[1])};
               }) |
               std::ranges::to<std::vector>();
    return out;
}

// A cell is read as a list item is: its own text, then its blocks.
ir::TableCell Importer::parse_cell(const std::string& cell) {
    return parse_item(EvItem{cell | std::views::split('\n') |
                             std::views::transform([](auto&& line) { return std::string(line.begin(), line.end()); }) |
                             std::ranges::to<std::vector>()});
}

ir::Table Importer::make_table(const EvGeneralTable& table) {
    const auto rows = [this](const std::vector<RawRow>& raw) {
        return raw | std::views::transform([this](const RawRow& row) {
                   return ir::TableRow{row.cells | std::views::transform([this](const std::string& cell) {
                                           return parse_cell(cell);
                                       }) | std::ranges::to<std::vector>(),
                                       row.rule};
               }) |
               std::ranges::to<std::vector>();
    };
    ir::Table out = table.frame;
    out.caption   = parse_prose(table.caption);
    out.header    = rows(table.header);
    out.rows      = rows(table.rows);
    return out;
}

ir::InformativeBody Importer::parse_informative(Lines lines) { return parse_body<ir::InformativeBody>(lines); }

template <class Body>
Body Importer::parse_body(Lines lines) {
    std::vector<Event> events;
    scan_events(*this, lines, events, false);
    Body      body;
    HeldIndex index;
    // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
    for (const Event& event : events) {
        if (!std::holds_alternative<EvProse>(event))
            index.settle(body);
        std::visit(
            overloaded{[&](const EvPnum&) {},
                       [&](const EvProse& e) {
                           if (ir::Paragraph words = parse_prose(e.text, e.lines);
                               !words.empty() && !index.hold(words))
                               body.push_back(ir::BodyParagraph{index.lead(std::move(words)), false});
                       },
                       [&](const EvItemize& e) {
                           ir::Itemize list;
                           // substrate generic algorithm: cursor scan over variable-width input; the position is the
                           // loop's state.
                           for (const EvItem& item : e.items)
                               list.items.push_back(parse_item(item));
                           body.push_back(std::move(list));
                       },
                       [&](const EvCode& e) { body.push_back(ir::AuthoredCode{parse_code(e.code, true)}); },
                       [&](const EvNote& e) {
                           if constexpr (std::same_as<Body, ir::DescriptionBody>) {
                               if (e.example)
                                   body.push_back(ir::Example{.body = parse_informative(e.inner), .tail = e.tail});
                               else
                                   body.push_back(ir::Note{.body = parse_informative(e.inner), .tail = e.tail});
                           } else {
                               report(Severity::Warning, "a note inside a note is dropped");
                           }
                       },
                       [&](const EvTable& e) {
                           if (e.flat)
                               body.push_back(make_table1d(e));
                           else
                               body.push_back(make_table2d(e));
                       },
                       [&](const EvGeneralTable& e) { body.push_back(make_table(e)); },
                       [&](const EvRaw& e) { body.push_back(ir::BodyParagraph{{ir::RawInline{e.latex}}, false}); },
                       [&](const EvFormula& e) { body.push_back(ir::Formula{e.label, e.tex}); },
                       [&](const EvEnvironment& e) { body.push_back(ir::EnvironmentBlock{e.environment, e.text}); }},
            event);
    }
    index.finish(body);
    return body;
}

ir::ItemDescr Importer::parse_description(Lines lines) {
    std::vector<Event> events;
    scan_events(*this, lines, events, true);
    ir::ItemDescr        descr;
    ir::DescriptionBody* target   = &descr.leading;
    bool                 new_para = false;
    bool                 fresh    = false; // a \pnum, and its tag if any, was the last thing read

    // Whether a list, a code block, a table, a note or an example takes the
    // pending paragraph number, which it then says (`ir::opens_paragraph`).
    // One that is the first thing in its body opens that body's paragraph
    // without saying so, as a backend writes it and as generated wording has
    // it. Either way the number is spent, so the prose after the block
    // continues the paragraph and does not take one of its own (issues #315,
    // #321).
    const auto opens_paragraph = [&] { return std::exchange(new_para, false) && !target->empty(); };

    HeldIndex   index;
    std::size_t k = 0;
    // substrate generic algorithm: cursor scan: "Equivalent to:" looks one event ahead and
    // consumes it, so the index is the loop's state.
    while (k < events.size()) {
        const Event& event     = events[k++];
        const bool   was_fresh = std::exchange(fresh, false);
        // Index entries before a paragraph number head the paragraph it
        // numbers. Before a block, or with no paragraph to head, they end the
        // paragraph before them.
        if (!std::holds_alternative<EvProse>(event) &&
            !(std::holds_alternative<EvPnum>(event) && heads_a_paragraph(events, k)))
            index.settle(*target);
        std::visit(
            overloaded{
                [&](const EvPnum& e) {
                    new_para = e.numbered;
                    fresh    = true;
                    if (e.tag) {
                        descr.elements.push_back(ir::DescriptionElement{.kind = *e.tag, .body = {}});
                        target = &descr.elements.back().body;
                    }
                },
                [&](const EvProse& e) {
                    ir::Paragraph words = parse_prose(e.text, e.lines);
                    // Index entries alone leave what a `\pnum` or a tag said
                    // to what comes after them.
                    if (index.hold(words)) {
                        fresh = was_fresh;
                        return;
                    }
                    if (was_fresh && ir::without_index(words) == ir::Paragraph{ir::TextInline{"Equivalent to:"}} &&
                        k < events.size() && std::holds_alternative<EvCode>(events[k])) {
                        std::erase_if(words, [](const ir::Inline& piece) {
                            return !std::holds_alternative<ir::IndexInline>(piece);
                        });
                        index.hold(words);
                        index.settle(*target);
                        target->push_back(ir::EquivalentTo{parse_code(std::get<EvCode>(events[k]).code, true)});
                        ++k;
                        new_para = false;
                        return;
                    }
                    // Text that is only spacing says nothing.
                    if (!words.empty()) {
                        target->push_back(ir::BodyParagraph{index.lead(std::move(words)), !new_para});
                        new_para = false;
                    }
                },
                [&](const EvItemize& e) {
                    ir::Itemize list;
                    // substrate generic algorithm: cursor scan over variable-width input; the position
                    // is the loop's state.
                    for (const EvItem& item : e.items)
                        list.items.push_back(parse_item(item));
                    list.opens_paragraph = opens_paragraph();
                    target->push_back(std::move(list));
                },
                [&](const EvCode& e) {
                    const bool opens = opens_paragraph();
                    target->push_back(ir::AuthoredCode{parse_code(e.code, true), ir::Change::Same, opens});
                },
                [&](const EvNote& e) {
                    const bool opens = opens_paragraph();
                    if (e.example)
                        target->push_back(ir::Example{parse_informative(e.inner), ir::Change::Same, opens, e.tail});
                    else
                        target->push_back(ir::Note{parse_informative(e.inner), ir::Change::Same, opens, e.tail});
                },
                [&](const EvTable& e) {
                    const bool opens = opens_paragraph();
                    if (e.flat) {
                        ir::Table1D table     = make_table1d(e);
                        table.opens_paragraph = opens;
                        target->push_back(std::move(table));
                    } else {
                        ir::Table2D table     = make_table2d(e);
                        table.opens_paragraph = opens;
                        target->push_back(std::move(table));
                    }
                },
                [&](const EvGeneralTable& e) {
                    const bool opens      = opens_paragraph();
                    ir::Table  table      = make_table(e);
                    table.opens_paragraph = opens;
                    target->push_back(std::move(table));
                },
                [&](const EvRaw& e) {
                    // Kept as raw LaTeX in a paragraph, which says where it
                    // starts the way prose does.
                    const bool first = target->empty();
                    const bool opens = opens_paragraph();
                    target->push_back(ir::BodyParagraph{{ir::RawInline{e.latex}}, first || !opens});
                },
                [&](const EvFormula& e) {
                    const bool opens = opens_paragraph();
                    target->push_back(ir::Formula{e.label, e.tex, ir::Change::Same, opens});
                },
                [&](const EvEnvironment& e) {
                    const bool opens = opens_paragraph();
                    target->push_back(ir::EnvironmentBlock{e.environment, e.text, ir::Change::Same, opens});
                }},
            event);
    }
    index.finish(*target);
    return descr;
}

std::vector<ir::CodeText> Importer::split_signatures(Lines lines) {
    const std::string text = lines | std::views::join_with('\n') | std::ranges::to<std::string>();
    // The lines are the file's own, so their join is the file's text from the first.
    const std::optional<std::size_t> at = lines.empty() ? std::nullopt : source_offset(lines.front());
    std::vector<ir::CodeText>        out;
    int                              depth = 0;
    std::size_t                      start = 0;
    const auto                       emit  = [&](std::size_t end) {
        const std::string_view sig = trim(std::string_view(text).substr(start, end - start));
        if (!sig.empty())
            out.push_back(
                parse_code(sig,
                           true,
                           at ? std::optional<std::size_t>{*at + static_cast<std::size_t>(sig.data() - text.data())}
                              : std::nullopt));
        start = end;
    };
    // substrate generic algorithm: cursor scan: a declaration ends at the first `;` outside
    // any bracket, so the scan carries the bracket depth; it cannot be split
    // by a delimiter alone.
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '{' || c == '(')
            ++depth;
        else if (c == '}' || c == ')')
            --depth;
        else if (c == ';' && depth <= 0) {
            std::size_t end = i + 1;
            // A trailing comment on the declaration's last line belongs to it.
            const std::size_t      eol  = std::min(text.find('\n', end), text.size());
            const std::string_view tail = trim(std::string_view(text).substr(end, eol - end));
            if (tail.starts_with("//"))
                end = eol;
            emit(end);
            i = end - 1;
        }
    }
    emit(text.size());
    return out;
}

// The class a synopsis declares, when it declares exactly one. `template<...>`
// parameter lists and `enum class` are skipped.
std::string declared_class(std::string_view code) {
    std::vector<std::string> names;
    std::size_t              i = 0;
    // substrate generic algorithm: cursor scan: a token scan that skips a bracketed
    // parameter list wholesale.
    while (i < code.size()) {
        if (!is_letter(code[i])) {
            ++i;
            continue;
        }
        std::size_t end = i;
        // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
        while (end < code.size() &&
               (is_letter(code[end]) || std::isdigit(static_cast<unsigned char>(code[end])) != 0 || code[end] == '_'))
            ++end;
        const std::string_view word = code.substr(i, end - i);
        if (word == "template") {
            const std::size_t open  = code.find('<', end);
            std::size_t       j     = open;
            int               depth = 0;
            // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
            while (open != std::string_view::npos && j < code.size()) {
                depth += code[j] == '<' ? 1 : code[j] == '>' ? -1 : 0;
                ++j;
                if (depth == 0)
                    break;
            }
            i = open == std::string_view::npos ? end : j;
            continue;
        }
        if ((word == "class" || word == "struct") && !trim(code.substr(0, i)).ends_with("enum")) {
            std::size_t name_begin = end;
            // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
            while (name_begin < code.size() && std::isspace(static_cast<unsigned char>(code[name_begin])) != 0)
                ++name_begin;
            std::size_t name_end = name_begin;
            // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
            while (name_end < code.size() &&
                   (is_letter(code[name_end]) || std::isdigit(static_cast<unsigned char>(code[name_end])) != 0 ||
                    code[name_end] == '_'))
                ++name_end;
            if (name_end > name_begin)
                names.emplace_back(code.substr(name_begin, name_end - name_begin));
            end = name_end;
        }
        i = end;
    }
    return names.size() == 1 ? names.front() : std::string{};
}

std::vector<ir::Node> Importer::parse_region(Lines lines) {
    lists_ended_early = 0;
    std::vector<ir::Node>       nodes;
    std::vector<std::string>    loose;
    std::vector<ir::IndexEntry> pending;
    // Where `loose` and `pending` began among `lines`, for the origin of the
    // node they become.
    std::size_t loose_begin   = 0;
    std::size_t pending_begin = 0;
    const auto  has_content   = [&] {
        return std::ranges::any_of(loose, [](const std::string& l) { return !trim(l).empty(); });
    };
    const auto flush_loose = [&] {
        // Text that says nothing once read -- an `\indextext` line, say -- is not a
        // description, and an item with no declaration and no wording is noise
        // the differ would show as a removed item.
        if (has_content()) {
            ir::ItemDescr descr = parse_description(loose);
            if (says_something(descr)) {
                // The prose's own lines, without the blank ones around it.
                const auto  blank = [](const std::string& l) { return trim(l).empty(); };
                std::size_t first = loose_begin;
                std::size_t last  = loose_begin + loose.size();
                // substrate generic algorithm: cursor scan: trims a run of blank lines from each end.
                while (first < last && blank(lines[first]))
                    ++first;
                // substrate generic algorithm: cursor scan: the same trim, from the other end.
                while (last > first && blank(lines[last - 1]))
                    --last;
                ir::SpecItem prose{.decl = {}, .descr = std::move(descr)};
                prose.origin       = node_origin(lines, first, last);
                prose.descr_origin = prose.origin;
                nodes.push_back(std::move(prose));
            }
        }
        loose.clear();
    };

    std::size_t i = 0;
    // substrate generic algorithm: cursor scan: an item spans a variable number of lines
    // (its itemdecl, then its itemdescr), so the index is the loop's state.
    while (i < lines.size()) {
        const std::string_view t = trim(lines[i]);
        if (t.starts_with("\\indexlibrary") && !inside_prose(loose, lines.subspan(i + 1))) {
            // Before running text that no item takes it from, the entry heads
            // the prose that begins here.
            if (only_index_entries(t) && heads_prose(lines.subspan(i + 1))) {
                const bool begun =
                    !std::ranges::all_of(loose, [](const std::string& l) { return past_index_entries(l).empty(); });
                if (begun)
                    flush_loose();
                if (loose.empty())
                    loose_begin = i;
                loose.push_back(lines[i]);
                ++i;
                continue;
            }
            flush_loose();
            if (const auto entry = parse_index(t)) {
                if (pending.empty())
                    pending_begin = i;
                pending.push_back(*entry);
            }
            ++i;
            continue;
        }
        if (const auto name = begin_name(t)) {
            if (*name == "itemdecl") {
                lists_ended_early += open_lists(loose);
                flush_loose();
                const std::size_t end = environment_end(lines, i, *name);
                ir::SpecItem      item;
                const std::size_t first = pending.empty() ? i : pending_begin;
                item.decl.signatures    = split_signatures(lines.subspan(i + 1, std::min(end, lines.size()) - i - 1));
                item.decl.index         = std::exchange(pending, {});
                std::size_t next        = end + 1;
                // The description is the next thing that says anything: the
                // draft indexes some entities between the two ([bit.rotate]),
                // and those entries are this item's.
                const Lines after = lines.subspan(std::min(next, lines.size()));
                const auto  said  = std::ranges::find_if_not(
                    after, [](const std::string& l) { return past_index_entries(l).empty(); });
                const std::size_t probe = lines.size() - static_cast<std::size_t>(after.end() - said);
                if (probe < lines.size() && begin_name(lines[probe]) == std::optional<std::string>{"itemdescr"}) {
                    item.decl.index.append_range(
                        lines.subspan(next, probe - next) |
                        std::views::transform([](const std::string& l) { return parse_index(l); }) |
                        std::views::filter([](const auto& entry) { return entry.has_value(); }) |
                        std::views::transform([](const auto& entry) { return *entry; }));
                    const std::size_t dend = environment_end(lines, probe, "itemdescr");
                    item.descr = parse_description(lines.subspan(probe + 1, std::min(dend, lines.size()) - probe - 1));
                    item.descr_origin = node_origin(lines, probe + 1, std::min(dend, lines.size()));
                    next              = dend + 1;
                }
                item.decl.entities = declared_entities(item.decl.index);
                item.origin        = node_origin(lines, first, std::min(next, lines.size()));
                nodes.push_back(std::move(item));
                i = next;
                continue;
            }
            // A description that no declaration stands before is an item with
            // an empty declaration.
            if (*name == "itemdescr") {
                flush_loose();
                const std::size_t end   = std::min(environment_end(lines, i, *name), lines.size());
                const std::size_t first = pending.empty() ? i : pending_begin;
                ir::SpecItem      item{.decl = {}, .descr = parse_description(lines.subspan(i + 1, end - i - 1))};
                item.bare_itemdescr = true;
                item.decl.index     = std::exchange(pending, {});
                item.decl.entities  = declared_entities(item.decl.index);
                item.descr_origin   = node_origin(lines, i + 1, end);
                item.origin         = node_origin(lines, first, std::min(end + 1, lines.size()));
                nodes.push_back(std::move(item));
                i = end + 1;
                continue;
            }
            if (*name == "codeblock" && !has_content()) {
                const std::size_t end  = environment_end(lines, i, *name);
                const Lines       body = lines.subspan(i + 1, std::min(end, lines.size()) - i - 1);
                const std::string code = body | std::views::join_with('\n') | std::ranges::to<std::string>();
                ir::Synopsis      synopsis;
                synopsis.code   = parse_code(code, true, body.empty() ? std::nullopt : source_offset(body.front()));
                synopsis.name   = declared_class(synopsis.code.text);
                synopsis.origin = node_origin(lines, i, std::min(end + 1, lines.size()));
                nodes.push_back(std::move(synopsis));
                pending.clear();
                // The blank lines read ahead of the synopsis are no prose's:
                // left, the prose after it would count its lines from before
                // the code block, and its origin would cover the synopsis
                // (issue #378).
                loose.clear();
                i = end + 1;
                continue;
            }
            if (*name == "footnote" || ir::table_environment(*name) != nullptr) {
                // A table or a footnote is taken whole: the draft indexes an
                // entity at a row, or inside a footnote, and the entry does not
                // end the prose it is in.
                const std::size_t end = std::min(environment_end(lines, i, *name), lines.size() - 1);
                if (loose.empty())
                    loose_begin = i;
                loose.append_range(lines.subspan(i, end + 1 - i));
                i = end + 1;
                continue;
            }
        }
        if (loose.empty())
            loose_begin = i;
        loose.push_back(lines[i]);
        ++i;
    }
    flush_loose();
    return nodes;
}

ir::Section Importer::parse_section(Lines lines, std::size_t header, std::size_t end) {
    const RSecHeader  head  = *parse_rsec(lines[header]);
    const std::string saved = std::exchange(section, head.stable);
    ir::Section       out{.stable_name = head.stable, .title = head.title, .children = {}};
    out.origin = node_origin(lines, header, end);

    // The section's own lines between its subsections: always a run of the
    // given lines, which stay the file's own, so what is read from them can
    // say where in the file it was.
    std::size_t own_begin = header + 1;
    std::size_t own_end   = header + 1;
    const auto  flush_own = [&] {
        out.children.append_range(parse_region(lines.subspan(own_begin, own_end - own_begin)));
    };
    std::size_t i = header + 1;
    // substrate generic algorithm: cursor scan: a subsection consumes a variable number of
    // lines, so the index is the loop's state.
    while (i < end) {
        if (const auto sub = parse_rsec(lines[i]); sub && sub->level > head.level) {
            flush_own();
            std::size_t sub_end = i + 1;
            // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
            while (sub_end < end) {
                const auto next = parse_rsec(lines[sub_end]);
                if (next && next->level <= sub->level)
                    break;
                ++sub_end;
            }
            out.children.push_back(parse_section(lines, i, sub_end));
            section   = head.stable;
            i         = sub_end;
            own_begin = own_end = i;
            continue;
        }
        ++i;
        own_end = i;
    }
    flush_own();
    section = saved;
    return out;
}

Result Importer::run(std::string_view tex, const Options& options) {
    const std::vector<std::string> lines = split_lines(tex);
    Result                         result;
    source_name = options.source_name;
    all_lines   = &lines;
    line_starts = lines | std::views::transform([](const std::string& line) { return line.size() + 1; }) |
                  std::ranges::to<std::vector<std::size_t>>();
    std::exclusive_scan(line_starts.begin(), line_starts.end(), line_starts.begin(), std::size_t{0});
    // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
    for (const std::string& name : options.sections) {
        const auto header = std::ranges::find_if(lines, [&](const std::string& l) {
            const auto h = parse_rsec(l);
            return h && h->stable == name;
        });
        if (header == lines.end()) {
            diagnostics.push_back({Severity::Error, name, "the source has no subclause with this stable name"});
            continue;
        }
        const std::size_t begin = static_cast<std::size_t>(header - lines.begin());
        const int         level = parse_rsec(*header)->level;
        std::size_t       end   = begin + 1;
        // substrate generic algorithm: cursor scan over variable-width input; the position is the loop's state.
        while (end < lines.size()) {
            const auto next = parse_rsec(lines[end]);
            if (next && next->level <= level)
                break;
            ++end;
        }
        result.document.nodes.push_back(parse_section(lines, begin, end));
    }
    result.diagnostics = std::move(diagnostics);
    return result;
}

} // namespace

Result import_sections(std::string_view tex, const Options& options) { return Importer{}.run(tex, options); }

ir::CodeText parse_listing(std::string_view raw) { return Importer{}.parse_code(raw, true); }

std::optional<ir::Inline> parse_mathematics(std::string_view inner) {
    if (auto code = code_mathematics(inner))
        return ir::CodeInline{std::move(*code), true};
    if (inner.empty() || ir::unportable_math_macro(inner))
        return std::nullopt;
    return ir::MathInline{.tex = std::string(inner), .bare = false};
}

std::optional<ir::CodeText> parse_code_argument(std::string_view raw) {
    Importer     importer{};
    ir::CodeText code = importer.parse_code(raw, false);
    return importer.met_unknown_macro ? std::nullopt : std::optional{std::move(code)};
}

ir::CodeText read_typed_listing(const ir::CodeText& code) {
    if (code.spans.empty() && (code.text.contains('@') || code.text.contains('\\')))
        return parse_listing(code.text);
    return code;
}

std::string declared_class_name(std::string_view code) { return declared_class(code); }

namespace {

// Whether `tex` has a heading `\rSecN[name]` -- the bracket, the name, the
// bracket, on a line that holds `\rSec`. A name in running text does not count.
bool declares_section(std::string_view tex, std::string_view name) {
    const std::string needle = std::format("[{}]", name);
    std::size_t       at     = 0;
    // substrate generic algorithm: cursor scan: a search that resumes after each miss; the position is the loop's
    // state.
    while ((at = tex.find(needle, at)) != std::string_view::npos) {
        const std::size_t line_begin = tex.rfind('\n', at) == std::string_view::npos ? 0 : tex.rfind('\n', at) + 1;
        if (tex.substr(line_begin, at - line_begin).find("\\rSec") != std::string_view::npos)
            return true;
        at += needle.size();
    }
    return false;
}

std::optional<std::string> read_text(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::nullopt;
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

TreeResult import_from_directory(const std::filesystem::path& directory, std::span<const std::string> names) {
    TreeResult                         result;
    std::error_code                    ec;
    std::vector<std::filesystem::path> files;
    // substrate generic algorithm: effect walk: directory iteration is an input range with an error channel, not a
    // fold.
    for (std::filesystem::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".tex")
            files.push_back(it->path());
    if (ec) {
        result.diagnostics.push_back(
            {Severity::Error, {}, std::format("cannot read the draft source directory '{}'", directory.string())});
        return result;
    }
    std::ranges::sort(files);

    std::map<std::string, ir::Node> found;
    // substrate generic algorithm: scatter: each file claims, by name, the sections it declares
    // that no earlier file has.
    for (const auto& file : files) {
        const std::optional<std::string> tex = read_text(file);
        if (!tex)
            continue;
        const std::vector<std::string> here = names | std::views::filter([&](const std::string& name) {
                                                  return !found.contains(name) && declares_section(*tex, name);
                                              }) |
                                              std::ranges::to<std::vector<std::string>>();
        if (here.empty())
            continue;
        Result imported = import_sections(*tex, {.sections = here, .source_name = file.string()});
        result.sources.push_back(file.string());
        result.diagnostics.append_range(std::move(imported.diagnostics));
        found.insert_range(std::views::zip(here, imported.document.nodes | std::views::as_rvalue));
    }
    // substrate generic algorithm: effect walk: assembles the result in the order the names came.
    for (const std::string& name : names) {
        if (auto it = found.find(name); it != found.end())
            result.document.nodes.push_back(std::move(it->second));
        else
            result.missing.push_back(name);
    }
    return result;
}

} // namespace beman::specgen::draft_import
