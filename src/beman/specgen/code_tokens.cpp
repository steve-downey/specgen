// src/beman/specgen/code_tokens.cpp                                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/code_tokens.hpp>

#include <beman/specgen/foundation/identifier.hpp>
#include <beman/specgen/ir.hpp>

#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace beman::specgen::code_tokens {

std::vector<Token> tokens(std::string_view text, std::span<const ir::Span> spans) {
    using foundation::is_identifier_char;
    std::vector<Token> out;
    auto               span       = spans.begin();
    std::size_t        pos        = 0;
    const auto         take_space = [&](std::size_t end) {
        // substrate generic algorithm: cursor scan: the lexer's inner step, over the
        // whitespace after a token.
        while (end < text.size() && is_space(text[end]))
            ++end;
        return end;
    };
    // substrate generic algorithm: cursor scan: a position-tracking scan over the text,
    // the lexer itself; the position and the next span are its state.
    while (pos < text.size()) {
        // substrate generic algorithm: cursor scan: skips the spans the scan has passed.
        while (span != spans.end() && span->begin < pos)
            ++span;
        std::size_t     end   = pos;
        const ir::Span* whole = nullptr;
        if (span != spans.end() && span->begin == pos && span->end > pos) {
            whole = &*span;
            end   = span->end;
        } else if (is_space(text[pos])) {
            // Leading whitespace: a token of no text.
        } else if (is_identifier_char(text[pos])) {
            // substrate generic algorithm: cursor scan: the lexer's inner step, to the end
            // of an identifier or number, stopping short of a span.
            while (end < text.size() && is_identifier_char(text[end]) && (span == spans.end() || end < span->begin))
                ++end;
        } else {
            end = pos + 1;
        }
        const std::size_t next = take_space(end);
        out.push_back({pos, end, next, whole});
        pos = next;
    }
    return out;
}

bool same(std::string_view a, const ir::Span* span_a, std::string_view b, const ir::Span* span_b) {
    const ir::Span* sa = span_a != nullptr && ir::is_wording(*span_a) ? span_a : nullptr;
    const ir::Span* sb = span_b != nullptr && ir::is_wording(*span_b) ? span_b : nullptr;
    if ((sa == nullptr) != (sb == nullptr))
        return false;
    if (sa != nullptr && (sa->kind != sb->kind || sa->payload != sb->payload))
        return false;
    return a == b;
}

} // namespace beman::specgen::code_tokens
