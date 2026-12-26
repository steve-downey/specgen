// include/beman/specgen/code_tokens.hpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The tokens of a code listing, for comparing two of them (issue #452). The
// differ and the draft edit each cut a listing into tokens to find what a
// paper changed in it, and each had a lexer and a rule for when two tokens
// are the same: the same rule, written twice, with two ideas of what a space
// is. This is the one lexer and the one rule.

#ifndef BEMAN_SPECGEN_CODE_TOKENS_HPP
#define BEMAN_SPECGEN_CODE_TOKENS_HPP

#include <beman/specgen/ir.hpp>

#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace beman::specgen::code_tokens {

// What separates tokens. The four characters and no others, whatever the
// locale (issue #457).
constexpr bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

// A token of code: a span, whole, or a run of identifier characters, or one
// other character. Its text is [begin, end) and the whitespace after it is
// [end, next), which belongs to no token: a line break, an indentation or a
// space is no change. Whitespace that leads the text is a token of no text,
// so that the tokens' extents, begin to next, cover the text end to end.
struct Token {
    std::size_t     begin = 0;
    std::size_t     end   = 0;
    std::size_t     next  = 0;
    const ir::Span* span  = nullptr; // into the spans given, which must outlive the token

    bool blank() const { return begin == end; }
};

// The tokens of `text`, whose `spans` are in order and do not overlap. A span
// is never split and never joined to what is beside it.
std::vector<Token> tokens(std::string_view text, std::span<const ir::Span> spans);

inline std::vector<Token> tokens(const ir::CodeText& code) { return tokens(code.text, code.spans); }

// Whether two tokens are the same token: the same text, and the same thing
// said of it. An index entry around a name is the name (`ir::is_wording`), and
// which form of its macro a span takes is typesetting.
bool same(std::string_view a, const ir::Span* span_a, std::string_view b, const ir::Span* span_b);

} // namespace beman::specgen::code_tokens

#endif // BEMAN_SPECGEN_CODE_TOKENS_HPP
