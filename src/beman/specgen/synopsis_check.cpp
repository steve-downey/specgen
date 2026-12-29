// src/beman/specgen/synopsis_check.cpp                            -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/synopsis_check.hpp>

#include <beman/specgen/foundation/identifier.hpp>
#include <beman/specgen/diagnostic.hpp>
#include <beman/specgen/diff.hpp>
#include <beman/specgen/diff/matching.hpp>
#include <beman/specgen/ir.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace beman::specgen::synopsis_check {

namespace {

using foundation::is_identifier_char;

// One member function declaration of a synopsis, with where its parts are.
struct Decl {
    std::string name;
    std::size_t begin      = 0; // the statement's first character
    std::size_t end        = 0; // its `;`
    std::size_t head_end   = 0; // after a leading `template<...>`
    std::size_t name_begin = 0;
    std::size_t params_end = 0; // just past the parameter list's `)`
    std::string text;           // begin..end, whitespace folded, escapes blanked: what pairing reads
    std::string shown;          // the same as written, escapes and all: what a finding names

    // The words of the decl-specifier region, with where each starts and how far it reaches.
    struct Word {
        std::string word;
        std::size_t begin = 0;
        std::size_t end   = 0;
    };
    std::vector<Word> prefix;
    bool              is_constexpr = false;
    bool              is_explicit  = false;
    bool              is_static    = false;
    bool              is_friend    = false;
    bool              is_noexcept  = false;
    // A placeholder in the `noexcept` operand (the draft's `noexcept(noex)`):
    // the declaration stands for both, so it agrees with either and is not patched.
    bool noexcept_any = false;
    bool is_default   = false;
    bool is_delete    = false;
    // A deduction guide: `optional(T) -> optional<T>`. It has the class's
    // name as a constructor has, and is no member, so it is a guide's pair
    // and never a constructor's.
    bool        is_guide       = false;
    std::size_t noexcept_begin = 0; // `noexcept` and its parenthesised operand, when there is one
    std::size_t noexcept_end   = 0;
    std::size_t tail_insert    = 0; // where a `noexcept` would go
    // The two specifiers that have operands, as the declaration's own text has
    // them, which is what a patch writes.
    std::string explicit_text;
    std::string noexcept_text;
};

// The text with comments, access labels and authored `@...@` escapes blanked,
// every offset unchanged. An escape is a run of underscores, so it reads as one
// word and its braces (`@\cv{}@`) cannot end a statement; the ones that name a
// placeholder are reported by where they are, since an authored synopsis spells
// its placeholders that way where an imported one has a span.
struct Blanked {
    std::string                                      text;
    std::vector<std::pair<std::size_t, std::size_t>> placeholders;
};

Blanked blank_text(std::string_view text) {
    Blanked      out{std::string(text), {}};
    std::string& w = out.text;
    // substrate generic algorithm: cursor scan: a scan over the characters that rewrites the
    // copy in place; the position is the loop's state.
    for (std::size_t i = 0; i < w.size(); ++i) {
        if (w[i] == '/' && i + 1 < w.size() && w[i + 1] == '/') {
            // substrate generic algorithm: cursor scan to the end of the line.
            while (i < w.size() && w[i] != '\n')
                w[i++] = ' ';
        } else if (w[i] == '@') {
            const std::size_t close = w.find('@', i + 1);
            if (close == std::string::npos)
                continue;
            if (w.compare(i, 14, "@\\placeholder{") == 0)
                out.placeholders.emplace_back(i, close + 1);
            std::ranges::fill(std::span(w).subspan(i, close + 1 - i), '_');
            i = close;
        }
    }
    // substrate generic algorithm: effect walk: blanks each access label, which mutates the copy.
    for (const std::string_view label : {"public:", "private:", "protected:"}) {
        std::size_t at = 0;
        // substrate generic algorithm: cursor scan: a search resumed after each hit.
        while ((at = w.find(label, at)) != std::string::npos) {
            std::ranges::fill_n(w.begin() + static_cast<std::ptrdiff_t>(at), label.size(), ' ');
            at += label.size();
        }
    }
    return out;
}

// The whitespace `std::isspace` names in the C locale.
constexpr std::string_view kSpace = " \t\n\v\f\r";

std::size_t skip_space(std::string_view s, std::size_t i) {
    const std::size_t at = s.find_first_not_of(kSpace, i);
    return at == std::string_view::npos ? std::max(i, s.size()) : at;
}

// The offset just past the bracket that closes the one at `open`, or npos.
std::size_t past_close(std::string_view s, std::size_t open, char left, char right) {
    int depth = 0;
    // substrate generic algorithm: cursor scan: a balanced-bracket scan; the depth is the loop's state.
    for (std::size_t i = open; i < s.size(); ++i) {
        if (s[i] == left)
            ++depth;
        else if (s[i] == right && --depth == 0)
            return i + 1;
    }
    return std::string_view::npos;
}

bool starts_with_word(std::string_view s, std::size_t at, std::string_view word) {
    return s.substr(at, word.size()) == word &&
           (at + word.size() >= s.size() || !is_identifier_char(s[at + word.size()]));
}

// The words of `s`, one space apart.
std::string folded(std::string_view s) {
    const auto is_space = [](char c) { return kSpace.contains(c); };
    return s | std::views::chunk_by([&](char a, char b) { return is_space(a) == is_space(b); }) |
           std::views::filter([&](auto run) { return !is_space(run.front()); }) | std::views::join_with(' ') |
           std::ranges::to<std::string>();
}

std::optional<Decl> read_decl(std::string_view                                        w,
                              std::size_t                                             begin,
                              std::size_t                                             end,
                              const std::vector<ir::Span>&                            spans,
                              const std::vector<std::pair<std::size_t, std::size_t>>& escapes) {
    Decl d;
    d.begin = begin;
    d.end   = end;
    d.text  = folded(w.substr(begin, end - begin));

    std::size_t at = begin;
    if (starts_with_word(w, at, "template")) {
        const std::size_t open = w.find('<', at);
        const std::size_t shut = open == std::string_view::npos ? open : past_close(w, open, '<', '>');
        if (shut == std::string_view::npos)
            return std::nullopt;
        at = skip_space(w, shut);
    }
    // A leading requires-clause is constraint, not declarator: primary
    // expressions joined by `&&` and `||`, each a parenthesised expression or
    // an id-expression, and the declaration begins where the chain ends.
    if (starts_with_word(w, at, "requires")) {
        std::size_t k = skip_space(w, at + 8);
        // substrate generic algorithm: cursor scan over a chain of primary expressions.
        while (k < end) {
            if (w[k] == '(') {
                const std::size_t closed = past_close(w, k, '(', ')');
                if (closed == std::string_view::npos)
                    return std::nullopt;
                k = closed;
            } else {
                // substrate generic algorithm: cursor scan over an id-expression.
                while (k < end && (is_identifier_char(w[k]) || w[k] == ':'))
                    ++k;
                if (k < end && w[k] == '<') {
                    const std::size_t closed = past_close(w, k, '<', '>');
                    if (closed == std::string_view::npos)
                        return std::nullopt;
                    k = closed;
                }
            }
            const std::size_t next = skip_space(w, k);
            if (w.substr(next, 2) == "&&" || w.substr(next, 2) == "||")
                k = skip_space(w, next + 2);
            else {
                k = next;
                break;
            }
        }
        at = k;
    }
    d.head_end = at;
    // Not a function: an alias, an assertion, a class head, or a friend class.
    // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
    for (const std::string_view skipped :
         {"using", "typedef", "static_assert", "namespace", "enum", "struct", "class", "union"})
        if (starts_with_word(w, at, skipped))
            return std::nullopt;
    if (starts_with_word(w, at, "friend")) {
        const std::size_t next = skip_space(w, at + 6);
        // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
        for (const std::string_view kind : {"class", "struct", "union"})
            if (starts_with_word(w, next, kind))
                return std::nullopt;
    }

    // The name: `operator` and what follows it up to the parameter list, or the
    // identifier before the first parenthesis.
    std::size_t open = std::string_view::npos;
    std::size_t name_begin;
    if (const std::size_t op =
            [&] {
                std::size_t pos = at;
                // substrate generic algorithm: cursor scan: finds the first whole-word `operator` before any `(`.
                while (pos < end) {
                    if (w[pos] == '(')
                        return std::string_view::npos;
                    if (starts_with_word(w, pos, "operator") && (pos == at || !is_identifier_char(w[pos - 1])))
                        return pos;
                    ++pos;
                }
                return std::string_view::npos;
            }();
        op != std::string_view::npos) {
        name_begin             = op;
        std::size_t after_word = skip_space(w, op + 8);
        if (w.substr(after_word, 2) == "()") {
            open   = after_word + 2;
            open   = w.find('(', open);
            d.name = "operator()";
        } else {
            open = w.find('(', after_word);
            if (open == std::string_view::npos || open >= end)
                return std::nullopt;
            d.name = folded(w.substr(op, open - op));
        }
    } else {
        // The identifier that ends just before `from`, as [begin, end).
        const auto word_before = [&](std::size_t from) {
            std::size_t k = from;
            // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
            while (k > at && std::isspace(static_cast<unsigned char>(w[k - 1])) != 0)
                --k;
            const std::size_t e = k;
            // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
            while (k > at && (is_identifier_char(w[k - 1]) || w[k - 1] == '~'))
                --k;
            return std::pair{k, e};
        };
        open = w.find('(', at);
        if (open == std::string_view::npos || open >= end)
            return std::nullopt;
        std::pair<std::size_t, std::size_t> word = word_before(open);
        // A conditional `explicit(...)` is a specifier, and its parenthesis is
        // not the parameter list's: the name is before the one after it.
        if (w.substr(word.first, word.second - word.first) == "explicit") {
            const std::size_t past = past_close(w, open, '(', ')');
            open                   = past == std::string_view::npos ? past : w.find('(', past);
            if (open == std::string_view::npos || open >= end)
                return std::nullopt;
            word = word_before(open);
        }
        const auto [k, e] = word;
        if (k == e)
            return std::nullopt;
        name_begin = k;
        d.name     = std::string(w.substr(k, e - k));
    }
    if (open == std::string_view::npos || open >= end)
        return std::nullopt;
    d.name_begin = name_begin;
    d.params_end = past_close(w, open, '(', ')');
    if (d.params_end == std::string_view::npos || d.params_end > end)
        return std::nullopt;

    // The decl-specifier words before the name.
    // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
    for (std::size_t i = at; i < name_begin;) {
        if (!is_identifier_char(w[i])) {
            ++i;
            continue;
        }
        std::size_t j = i;
        // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
        while (j < name_begin && is_identifier_char(w[j]))
            ++j;
        Decl::Word word{std::string(w.substr(i, j - i)), i, j};
        if (word.word == "explicit" && skip_space(w, j) < name_begin && w[skip_space(w, j)] == '(') {
            const std::size_t closed = past_close(w, skip_space(w, j), '(', ')');
            if (closed != std::string_view::npos)
                j = closed;
            word.end = j;
        }
        d.prefix.push_back(word);
        i = j;
    }
    // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
    for (const Decl::Word& word : d.prefix) {
        d.is_constexpr = d.is_constexpr || word.word == "constexpr";
        d.is_explicit  = d.is_explicit || word.word == "explicit";
        d.is_static    = d.is_static || word.word == "static";
        d.is_friend    = d.is_friend || word.word == "friend";
    }

    // An arrow after the parameters with no `auto` before the name.
    d.is_guide = w.substr(skip_space(w, d.params_end)).starts_with("->") &&
                 std::ranges::none_of(d.prefix, [](const Decl::Word& word) { return word.word != "explicit"; });

    // The tail after the parameter list.
    d.tail_insert = end;
    // substrate generic algorithm: cursor scan: a word scan of the tail.
    for (std::size_t i = d.params_end; i < end;) {
        if (starts_with_word(w, i, "noexcept") && (i == 0 || !is_identifier_char(w[i - 1]))) {
            d.is_noexcept    = true;
            d.noexcept_begin = i;
            d.noexcept_end   = i + 8;
            if (const std::size_t paren = skip_space(w, i + 8); paren < end && w[paren] == '(')
                if (const std::size_t closed = past_close(w, paren, '(', ')'); closed != std::string_view::npos)
                    d.noexcept_end = closed;
            d.noexcept_any = std::ranges::any_of(spans,
                                                 [&](const ir::Span& span) {
                                                     return span.kind == ir::SpanKind::Placeholder &&
                                                            span.begin >= d.noexcept_begin &&
                                                            span.end <= d.noexcept_end;
                                                 }) ||
                             std::ranges::any_of(escapes, [&](const auto& escape) {
                                 return escape.first >= d.noexcept_begin && escape.second <= d.noexcept_end;
                             });
            i              = d.noexcept_end;
            continue;
        }
        if (w[i] == '-' && i + 1 < end && w[i + 1] == '>')
            d.tail_insert = std::min(d.tail_insert, i);
        if (starts_with_word(w, i, "requires"))
            d.tail_insert = std::min(d.tail_insert, i);
        if (w[i] == '=') {
            const std::size_t k = skip_space(w, i + 1);
            if (starts_with_word(w, k, "default"))
                d.is_default = true;
            if (starts_with_word(w, k, "delete"))
                d.is_delete = true;
            d.tail_insert = std::min(d.tail_insert, i);
        }
        ++i;
    }
    // Insert before the whitespace that precedes the marker, not after it.
    // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
    while (d.tail_insert > d.params_end && std::isspace(static_cast<unsigned char>(w[d.tail_insert - 1])) != 0)
        --d.tail_insert;
    return d;
}

std::vector<Decl> declarations(const ir::CodeText& code) {
    const std::string& text    = code.text;
    const Blanked      blanked = blank_text(text);
    const std::string& w       = blanked.text;
    std::vector<Decl>  out;
    std::size_t        begin  = 0;
    int                parens = 0;
    // substrate generic algorithm: cursor scan: a statement scan; the start and the depth are the loop's state.
    for (std::size_t i = 0; i < w.size(); ++i) {
        const char c = w[i];
        if (c == '(')
            ++parens;
        else if (c == ')')
            --parens;
        if (parens > 0 || (c != ';' && c != '{' && c != '}'))
            continue;
        if (c == ';') {
            const std::size_t first = skip_space(w, begin);
            if (first < i)
                if (auto d = read_decl(w, first, i, code.spans, blanked.placeholders)) {
                    d->shown = folded(std::string_view(text).substr(first, i - first));
                    if (const auto word =
                            std::ranges::find(d->prefix, std::string_view("explicit"), &Decl::Word::word);
                        word != d->prefix.end())
                        d->explicit_text = text.substr(word->begin, word->end - word->begin);
                    if (d->is_noexcept)
                        d->noexcept_text = text.substr(d->noexcept_begin, d->noexcept_end - d->noexcept_begin);
                    out.push_back(std::move(*d));
                }
        }
        begin  = i + 1;
        parens = 0;
    }
    return out;
}

std::vector<Decl::Word>::const_iterator named(const std::vector<Decl::Word>& words, std::string_view word) {
    return std::ranges::find_if(words, [&](const Decl::Word& w) { return w.word == word; });
}

// By name; among declarations of one name, the pairs that read most alike first.
// The first of a pair is the synopsis's, and the second the declared one.
diff::Matching pair_up(const std::vector<Decl>& synopsis, const std::vector<Decl>& declared) {
    return diff::best_first_matching(synopsis, declared, [](const Decl& s, const Decl& d) {
        return s.name == d.name && s.is_guide == d.is_guide
                   ? std::optional(diff::declaration_similarity({s.text, {}}, {d.text, {}}))
                   : std::nullopt;
    });
}

struct Specifier {
    std::string_view name;
    bool Decl::* flag;
    bool         patchable;
};

constexpr Specifier kSpecifiers[] = {
    {"constexpr", &Decl::is_constexpr, true},
    {"explicit", &Decl::is_explicit, true},
    {"noexcept", &Decl::is_noexcept, true},
    {"static", &Decl::is_static, false},
    {"friend", &Decl::is_friend, false},
    {"= default", &Decl::is_default, false},
    {"= delete", &Decl::is_delete, false},
};

// Which specifiers a comparison is about, and what the other side is called.
enum class Compared {
    All,         // a class's own declaration, every specifier
    Unpatchable, // the same, after a patch has written the ones it can
    Item,        // an item that declares what the class does not: the ones a patch writes
    Base,        // a base class's declaration of what the class does not declare: every specifier
};

std::vector<Finding> disagreements(const Decl& s, const Decl& d, Compared compared) {
    std::vector<Finding> out;
    // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
    for (const Specifier& spec : kSpecifiers) {
        if ((compared == Compared::Unpatchable && spec.patchable) || (compared == Compared::Item && !spec.patchable))
            continue;
        const bool in_synopsis = s.*spec.flag;
        const bool in_code     = d.*spec.flag;
        if (spec.flag == &Decl::is_noexcept && (s.noexcept_any || d.noexcept_any))
            continue;
        if (in_synopsis != in_code)
            out.push_back({s.shown,
                           std::format("the synopsis {} `{}` and the {} {}",
                                       in_synopsis ? "has" : "does not have",
                                       spec.name,
                                       compared == Compared::Item   ? "item that declares this"
                                       : compared == Compared::Base ? "base class's declaration"
                                                                    : "declaration",
                                       in_code ? "does" : "does not")});
    }
    return out;
}

void collect_signatures(const std::vector<ir::Node>& nodes, std::vector<ir::CodeText>& out) {
    // substrate generic algorithm: tree walk: collects the signatures of every item in every section.
    std::ranges::for_each(nodes, [&](const ir::Node& node) {
        if (const auto* section = std::get_if<ir::Section>(&node))
            collect_signatures(section->children, out);
        else if (const auto* item = std::get_if<ir::SpecItem>(&node))
            out.append_range(item->decl.signatures);
    });
}

// A synopsis declaration the class does not make, with the item declaration it
// pairs with.
struct ElsewherePair {
    std::size_t synopsis;
    Decl        item;
};

// The nearest level decides: a declaration pairs among the items of the first
// level that has one of its name, as `pair_up` pairs, and only what is still
// unpaired looks further out.
std::vector<ElsewherePair>
pair_elsewhere(const std::vector<Decl>& synopsis, std::vector<std::size_t> unpaired, const Elsewhere& elsewhere) {
    // The pairs found so far, and the declarations still unpaired.
    struct Pairing {
        std::vector<ElsewherePair> pairs;
        std::vector<std::size_t>   unpaired;
    };
    const auto pair_level = [&](Pairing state, const std::vector<ir::CodeText>& level) {
        if (state.unpaired.empty())
            return state;
        const std::vector<Decl> items =
            level | std::views::transform(declarations) | std::views::join | std::ranges::to<std::vector>();
        const std::vector<Decl> waiting = state.unpaired |
                                          std::views::transform([&](std::size_t i) { return synopsis[i]; }) |
                                          std::ranges::to<std::vector>();
        const diff::Matching    pairing = pair_up(waiting, items);
        state.pairs.append_range(pairing.pairs | std::views::transform([&](const auto& pair) {
                                     return ElsewherePair{state.unpaired[pair.first], items[pair.second]};
                                 }));
        state.unpaired = pairing.only_a | std::views::transform([&](std::size_t i) { return state.unpaired[i]; }) |
                         std::ranges::to<std::vector>();
        return state;
    };
    return std::ranges::fold_left(elsewhere, Pairing{{}, std::move(unpaired)}, pair_level).pairs;
}

} // namespace

namespace {

// Whether the head `text`, what stands before a `{`, is a `class`'s: nothing,
// when it is no class's head. The last class key is the class's own, those of
// the template parameters before it.
std::optional<bool> heads_a_class(std::string_view text) {
    const std::array found{text.rfind("class "), text.rfind("struct "), text.rfind("union ")};
    const auto       past = [](std::size_t at) { return at == std::string_view::npos ? std::size_t{0} : at + 1; };
    const auto       last = std::ranges::max_element(found, {}, past);
    return past(*last) == 0 ? std::nullopt : std::optional(last == found.begin());
}

// Whether the synopsis `text` has the declaration that begins at `at` in a
// private part of its class: under a `private:` label, or above every label of
// a `class`. A label begins its line.
bool in_private_part(std::string_view text, std::size_t at) {
    const std::string_view before  = text.substr(0, at);
    auto                   opening = before | std::views::split('{') | std::views::transform([](auto&& part) {
                       return heads_a_class(std::string_view(part.begin(), part.end()));
                                     });
    const auto head    = std::ranges::find_if(opening, [](std::optional<bool> key) { return key.has_value(); });
    const bool initial = head != opening.end() && **head;
    return std::ranges::fold_left(before | std::views::split('\n'), initial, [](bool hidden, auto&& part) {
        std::string_view line(part.begin(), part.end());
        line.remove_prefix(std::min(line.find_first_not_of(' '), line.size()));
        if (line.starts_with("private:"))
            return true;
        return line.starts_with("public:") || line.starts_with("protected:") ? false : hidden;
    });
}

} // namespace

std::vector<Finding> compare(const ir::CodeText&              synopsis,
                             const ir::CodeText&              declared,
                             const std::vector<ir::CodeText>& bases,
                             const ir::CodeText*              with_private) {
    const std::vector<Decl> s       = declarations(synopsis);
    std::vector<Decl>       d       = declarations(declared);
    diff::Matching          pairing = pair_up(s, d);
    // A declaration in a private part of the synopsis takes its pair from all
    // the class declares, which stand after the rest in `d`.
    if (with_private != nullptr) {
        const std::vector<Decl> all        = declarations(*with_private);
        const diff::Matching    hidden     = pair_up(s, all);
        const std::size_t       past       = d.size();
        const auto              is_private = [&](std::size_t i) { return in_private_part(synopsis.text, s[i].begin); };
        std::erase_if(pairing.pairs, [&](const auto& pair) { return is_private(pair.first); });
        std::erase_if(pairing.only_a, is_private);
        d.append_range(all);
        pairing.pairs.append_range(
            hidden.pairs | std::views::filter([&](const auto& pair) { return is_private(pair.first); }) |
            std::views::transform([&](const auto& pair) { return std::pair{pair.first, past + pair.second}; }));
        pairing.only_a.append_range(hidden.only_a | std::views::filter(is_private));
        std::ranges::sort(pairing.only_a);
    }
    const std::vector<std::vector<Decl>> b =
        bases | std::views::transform(declarations) | std::ranges::to<std::vector>();

    std::vector<Finding> out;
    // substrate generic algorithm: effect walk: collects each pair's findings, in synopsis order.
    for (const auto& [si, di] : pairing.pairs)
        out.append_range(disagreements(s[si], d[di], Compared::All));
    // A declaration the class does not make is one it may have from a base
    // class (issue #342). It is compared with the base's declaration that
    // reads most like it, in every class the base may be: a dependent base
    // is each of its specializations, and the line has to agree with all
    // that declare the name. The same finding from several of them is one.
    // Only one that no base declares is the note.
    // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
    for (const std::size_t i : pairing.only_a) {
        const std::vector<Decl> one{s[i]};
        bool                    found = false;
        std::vector<Finding>    findings;
        // substrate generic algorithm: effect walk: each class the member may come from, compared in turn.
        for (const std::vector<Decl>& base : b) {
            const diff::Matching in_base = pair_up(one, base);
            if (in_base.pairs.empty())
                continue;
            found = true;
            // substrate generic algorithm: effect walk: keeps each distinct finding once.
            for (Finding& f : disagreements(s[i], base[in_base.pairs.front().second], Compared::Base))
                if (std::ranges::none_of(findings, [&](const Finding& g) { return g.message == f.message; }))
                    findings.push_back(std::move(f));
        }
        if (found)
            out.append_range(std::move(findings));
        else
            out.push_back({s[i].shown, "the synopsis declares this, and the code does not", Severity::Note});
    }
    // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
    for (const std::size_t i : pairing.only_b)
        out.push_back({d[i].shown, "the code declares this, and the synopsis does not"});
    return out;
}

MemberPairs pair_members(const ir::CodeText& synopsis, const ir::CodeText& declared) {
    const std::vector<Decl> s       = declarations(synopsis);
    const std::vector<Decl> d       = declarations(declared);
    const auto              members = [](const std::vector<Decl>& decls) {
        return decls | std::views::transform([](const Decl& decl) {
                   return Member{decl.name, decl.shown, decl.begin, decl.end};
               }) |
               std::ranges::to<std::vector>();
    };
    return MemberPairs{members(s), members(d), pair_up(s, d).pairs};
}

Elsewhere declared_elsewhere(std::span<const std::vector<ir::Node>* const> enclosing) {
    const auto signatures = [](const std::vector<ir::Node>* nodes) {
        std::vector<ir::CodeText> out;
        collect_signatures(*nodes, out);
        return out;
    };
    // The document's own list is a level only for a synopsis that sits in it:
    // a synopsis in a section looks no further than its top-level section.
    const auto levels = enclosing.size() > 1 ? enclosing.subspan(1) : enclosing;
    return levels | std::views::reverse | std::views::transform(signatures) | std::ranges::to<std::vector>();
}

std::vector<Finding>
compare_elsewhere(const ir::CodeText& synopsis, const ir::CodeText& declared, const Elsewhere& elsewhere) {
    const std::vector<Decl> s = declarations(synopsis);
    return pair_elsewhere(s, pair_up(s, declarations(declared)).only_a, elsewhere) |
           std::views::transform(
               [&](const ElsewherePair& pair) { return disagreements(s[pair.synopsis], pair.item, Compared::Item); }) |
           std::views::join | std::ranges::to<std::vector>();
}

Patched patch(const ir::CodeText& synopsis, const ir::CodeText& declared, const Elsewhere& elsewhere) {
    const std::string       w       = blank_text(synopsis.text).text;
    const std::vector<Decl> s       = declarations(synopsis);
    const std::vector<Decl> d       = declarations(declared);
    const diff::Matching    pairing = pair_up(s, d);

    struct Edit {
        std::size_t pos;
        std::size_t remove;
        std::string insert;
    };
    std::vector<Edit>    edits;
    std::vector<Finding> unpatched;

    // The decl-specifier word a new `constexpr` or `explicit` goes before: the
    // first that is not itself one of the words the draft puts ahead of them.
    const auto specifier_point = [&](const Decl& decl, std::vector<std::string_view> ahead_of) {
        const auto found = std::ranges::find_if(decl.prefix, [&](const Decl::Word& word) {
            return std::ranges::find(ahead_of, word.word) == ahead_of.end();
        });
        return found == decl.prefix.end() ? decl.name_begin : found->begin;
    };
    const auto remove_word = [&](const Decl::Word& word) {
        std::size_t end = word.end;
        // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
        while (end < w.size() && w[end] == ' ')
            ++end;
        edits.push_back({word.begin, end - word.begin, {}});
    };

    // The specifiers a patch writes, as `dd` has them, onto `sd`. One whose
    // text is an authored `@...@` escape is left: the synopsis may be spans,
    // where an escape is not markup.
    const auto write_specifiers = [&](const Decl& sd, const Decl& dd) {
        if (sd.is_constexpr != dd.is_constexpr) {
            if (dd.is_constexpr)
                edits.push_back({specifier_point(sd, {"friend", "static", "virtual", "inline"}), 0, "constexpr "});
            else
                remove_word(*named(sd.prefix, "constexpr"));
        }
        if (sd.is_explicit != dd.is_explicit) {
            if (!dd.is_explicit)
                remove_word(*named(sd.prefix, "explicit"));
            else if (!dd.explicit_text.contains('@'))
                edits.push_back({specifier_point(sd, {"friend", "static", "virtual", "inline", "constexpr"}),
                                 0,
                                 dd.explicit_text + " "});
        }
        if (sd.is_noexcept != dd.is_noexcept && !sd.noexcept_any && !dd.noexcept_any) {
            if (dd.is_noexcept) {
                if (!dd.noexcept_text.contains('@'))
                    edits.push_back({sd.tail_insert, 0, " " + dd.noexcept_text});
            } else {
                std::size_t begin = sd.noexcept_begin;
                // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
                while (begin > sd.params_end && w[begin - 1] == ' ')
                    --begin;
                edits.push_back({begin, sd.noexcept_end - begin, {}});
            }
        }
    };

    // substrate generic algorithm: effect walk: each paired declaration contributes its edits.
    for (const auto& [si, di] : pairing.pairs) {
        write_specifiers(s[si], d[di]);
        unpatched.append_range(disagreements(s[si], d[di], Compared::Unpatchable));
    }
    // A declaration the class does not make -- a member it has from a base
    // class -- takes them from the item that declares it (issue #329).
    // substrate generic algorithm: effect walk: writes each pair's specifiers to the synopsis.
    std::ranges::for_each(pair_elsewhere(s, pairing.only_a, elsewhere),
                          [&](const ElsewherePair& pair) { write_specifiers(s[pair.synopsis], pair.item); });
    // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
    for (const std::size_t i : pairing.only_a)
        unpatched.push_back({s[i].shown, "the synopsis declares this, and the code does not", Severity::Note});
    // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
    for (const std::size_t i : pairing.only_b)
        unpatched.push_back({d[i].shown, "the code declares this, and the synopsis does not"});

    std::ranges::stable_sort(edits, {}, &Edit::pos);

    Patched out;
    out.unpatched = std::move(unpatched);
    out.code      = synopsis;
    // Apply back to front so each offset is still the original's; then move the
    // spans by what was inserted or removed before them.
    // substrate generic algorithm: scatter of edits into the text, which mutates it.
    for (const Edit& edit : edits | std::views::reverse)
        out.code.text.replace(edit.pos, edit.remove, edit.insert);
    const auto moved = [&](std::size_t old) {
        std::ptrdiff_t shift = 0;
        // substrate generic algorithm: effect walk: a sum over the edits that end at or before `old`.
        for (const Edit& edit : edits)
            if (edit.pos + edit.remove <= old)
                shift += static_cast<std::ptrdiff_t>(edit.insert.size()) - static_cast<std::ptrdiff_t>(edit.remove);
        return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(old) + shift);
    };
    // substrate generic algorithm: cursor scan over the text; the position is the loop's state.
    for (ir::Span& span : out.code.spans) {
        span.begin = moved(span.begin);
        span.end   = moved(span.end);
    }
    // substrate generic algorithm: cursor scan: the same move for the line-break hints, which are offsets into the
    // text too.
    for (ir::LayoutHint& hint : out.code.hints)
        hint.at = moved(hint.at);
    return out;
}

} // namespace beman::specgen::synopsis_check
