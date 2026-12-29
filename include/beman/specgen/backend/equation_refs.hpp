// include/beman/specgen/backend/equation_refs.hpp                 -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen -- formulas, and the draft's `\eqref{label}`, in the backends that
// do not write draft LaTeX. The formulas of a rendered document are numbered
// in order, and a reference links to its formula and prints that number, which
// only a document that holds the formula can do. A backend knows both when the
// document is rendered. So a formula writes a mark where its number goes and a
// reference is written as a link printing the label, and the rendered text is
// then gone over once.
#ifndef BEMAN_SPECGEN_BACKEND_EQUATION_REFS_HPP
#define BEMAN_SPECGEN_BACKEND_EQUATION_REFS_HPP

#include <algorithm>
#include <cstddef>
#include <format>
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

// Where a formula's number goes. Two characters no wording holds, so that a
// number below a hundred is never wider than its mark in a grid table.
inline constexpr std::string_view kFormulaNumber = "\x1e\x1e";

// The mathematics `tex` and the tag that prints the number beside it. The tag
// goes on a line of its own after a `%`, which would otherwise comment it out.
inline std::string tagged_formula(std::string_view tex) {
    const std::string_view last = tex.substr(tex.rfind('\n') + 1);
    return std::format("{}{}\\tag{{{}}}", tex, last.contains('%') ? '\n' : ' ', kFormulaNumber);
}

// `text` with each mark written as its formula's number, 1, 2, ... in order. A
// number shorter than the mark is padded in a table's row, as in
// `replace_in_lines`.
inline std::string number_marks(std::string_view text) {
    return std::ranges::fold_left(text | std::views::split(kFormulaNumber) | std::views::enumerate,
                                  std::string{},
                                  [](std::string out, auto&& at) {
                                      const auto [before, part] = at;
                                      if (before != 0) {
                                          std::string number = std::format("{}", before);
                                          if (out.substr(out.rfind('\n') + 1).starts_with('|') &&
                                              number.size() < kFormulaNumber.size())
                                              number.resize(kFormulaNumber.size(), ' ');
                                          out += number;
                                      }
                                      out += std::string_view(part.begin(), part.end());
                                      return out;
                                  });
}

// `text`, a rendered document, with its formulas numbered and its references to
// them completed. Every reference was written as `link(label, label)`, in which
// the label follows `opening` and ends at `closing`, and `link(label, shown)`
// prints `shown`; a formula the document holds wrote `anchor(label)` and then
// its mark. A reference to a formula it does not hold is written as `plain`
// says.
template <typename Anchor, typename Link, typename Plain>
std::string
resolve_formulas(std::string text, std::string_view opening, char closing, Anchor anchor, Link link, Plain plain) {
    // Read before the text is moved from.
    const std::set<std::string> labels = referred_labels(text, opening, closing);
    const std::string           linked =
        std::ranges::fold_left(labels, std::move(text), [&](std::string out, const std::string& label) {
            const std::size_t at = out.find(anchor(label));
            if (at == std::string::npos)
                return replace_in_lines(out, link(label, label), plain(label));
            // The formula's mark is the first after its anchor.
            const auto before =
                std::ranges::distance(std::string_view(out).substr(0, at) | std::views::split(kFormulaNumber));
            return replace_in_lines(out, link(label, label), link(label, std::format("{}", before == 0 ? 1 : before)));
        });
    return number_marks(linked);
}

} // namespace beman::specgen::backend

#endif // BEMAN_SPECGEN_BACKEND_EQUATION_REFS_HPP
