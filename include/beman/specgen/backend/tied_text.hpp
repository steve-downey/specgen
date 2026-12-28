// include/beman/specgen/backend/tied_text.hpp                     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen -- running text with its ties written as a target's own no-break
// space, for the backends that do not write draft LaTeX.
#ifndef BEMAN_SPECGEN_BACKEND_TIED_TEXT_HPP
#define BEMAN_SPECGEN_BACKEND_TIED_TEXT_HPP

#include <beman/specgen/ir.hpp>

#include <cstddef>
#include <ranges>
#include <string>
#include <string_view>

namespace beman::specgen::backend {

// The draft writes a quotation as ``words'', which only LaTeX sets as quotation
// marks. Elsewhere each pair is a double quote: straight, which pandoc curls and
// which org, unlike a typographic one, lets code markup stand against. A target
// that has its own way to say each mark passes it as `opening` and `closing`.
inline std::string
quotation_marks(std::string_view text, std::string_view opening = "\"", std::string_view closing = "\"") {
    const auto replace = [](std::string_view in, std::string_view from, std::string_view to) {
        return in | std::views::split(from) | std::views::join_with(to) | std::ranges::to<std::string>();
    };
    return replace(replace(text, "``", opening), "''", closing);
}

// The draft's line-break hints are LaTeX typesetting, and a backend that does
// not write LaTeX passes over them -- all but the tie. `subclause~\ref{x}`
// says the number stays on the line with the word before it, which is as true
// of a paper in HTML as of the draft, and every target has a way to say it.
// So the text of `v` comes back with each tied space written as `no_break`
// (`&nbsp;` in Markdown, `\nbsp{}` in org), each of the draft's quotation
// marks as `opening` or `closing`, and everything else as it is.
inline std::string tied_text(const ir::TextInline& v,
                             std::string_view      no_break,
                             std::string_view      opening = "\"",
                             std::string_view      closing = "\"") {
    std::string out;
    std::size_t pos = 0;
    // substrate generic algorithm: cursor scan: the position-tracking walk of
    // code_spans.hpp, over a hint table with no spans.
    for (const ir::LayoutHint& hint : v.hints) {
        if (hint.at < pos || !ir::tied_space(hint, v.text))
            continue;
        out += std::string_view(v.text).substr(pos, hint.at - pos);
        out += no_break;
        pos = hint.at + 1;
    }
    out += std::string_view(v.text).substr(pos);
    return quotation_marks(out, opening, closing);
}

} // namespace beman::specgen::backend

#endif // BEMAN_SPECGEN_BACKEND_TIED_TEXT_HPP
