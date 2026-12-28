// include/beman/specgen/backend/equation_refs.hpp                 -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen -- the draft's `\eqref{label}` in the backends that do not write
// draft LaTeX. A reference links to its formula, which only a document that
// holds the formula can do, and a backend knows that when the document is
// rendered. So it writes every such reference as a link, and takes the links
// with nothing to reach back out of the rendered text.
#ifndef BEMAN_SPECGEN_BACKEND_EQUATION_REFS_HPP
#define BEMAN_SPECGEN_BACKEND_EQUATION_REFS_HPP

#include <algorithm>
#include <cstddef>
#include <ranges>
#include <set>
#include <string>
#include <string_view>

namespace beman::specgen::backend {

// The labels `text` refers to: what stands between each `opening` and the next
// `closing`.
inline std::set<std::string> referred_labels(std::string_view text, std::string_view opening, char closing) {
    return text | std::views::split(opening) | std::views::drop(1) | std::views::transform([closing](auto&& part) {
               const std::string_view rest(part.begin(), part.end());
               return std::string(rest.substr(0, rest.find(closing)));
           }) |
           std::ranges::to<std::set>();
}

// `text` with `from` written as `to`. In a table's row, a line opening with
// `|`, a shorter `to` is padded to the width of `from`, so that the columns of
// a grid table stay where they are.
inline std::string replace_in_lines(std::string_view text, std::string_view from, std::string_view to) {
    return text | std::views::split('\n') | std::views::transform([from, to](auto&& part) {
               const std::string_view line(part.begin(), part.end());
               const std::size_t      short_by =
                   line.starts_with('|') && from.size() > to.size() ? from.size() - to.size() : std::size_t{0};
               const std::string padded = std::string(to) + std::string(short_by, ' ');
               return line | std::views::split(from) | std::views::join_with(std::string_view(padded)) |
                      std::ranges::to<std::string>();
           }) |
           std::views::join_with('\n') | std::ranges::to<std::string>();
}

// `text`, a rendered fragment, with each reference to a formula it does not
// hold written as `plain` says. Every reference was written as `link` says, in
// which the label follows `opening` and ends at `closing`; a formula the
// fragment holds wrote `anchor`.
template <typename Anchor, typename Link, typename Plain>
std::string
unlink_unanchored(std::string text, std::string_view opening, char closing, Anchor anchor, Link link, Plain plain) {
    // Read before the text is moved from.
    const std::set<std::string> labels = referred_labels(text, opening, closing);
    return std::ranges::fold_left(labels, std::move(text), [&](std::string out, const std::string& label) {
        return out.contains(anchor(label)) ? std::move(out) : replace_in_lines(out, link(label), plain(label));
    });
}

} // namespace beman::specgen::backend

#endif // BEMAN_SPECGEN_BACKEND_EQUATION_REFS_HPP
