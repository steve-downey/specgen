// include/beman/specgen/diff/matching.hpp                         -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen — pairing the elements of two ranges by how alike they are, the most
// alike first. Here an index is a result and not a cursor: it is the only
// identity an element has that both the pairs and the leftovers can name.

#ifndef BEMAN_SPECGEN_DIFF_MATCHING_HPP
#define BEMAN_SPECGEN_DIFF_MATCHING_HPP

#include <beman/specgen/pairing.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

namespace beman::specgen::diff {

// The pairs, as indices into the two ranges and in the first one's order, and
// the indices neither range's pairs mention.
struct Matching {
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
    std::vector<std::size_t>                         only_a;
    std::vector<std::size_t>                         only_b;
};

// `score(x, y)` is a `std::optional<double>`: nothing, when the two cannot be a
// pair. A pair takes both its elements, and the best score pairs first; of
// equals, the earlier in `a`, then in `b`.
template <std::ranges::random_access_range A, std::ranges::random_access_range B, class Score>
Matching best_first_matching(const A& a, const B& b, Score score) {
    // The claims are the ones every reader of a pair makes (pairing.hpp).
    pairing::Claims claims(std::ranges::size(a), std::ranges::size(b));
    claims.best_first([&](std::size_t i, std::size_t j) -> std::optional<double> {
        return score(a[static_cast<std::ranges::range_difference_t<A>>(i)],
                     b[static_cast<std::ranges::range_difference_t<B>>(j)]);
    });
    Matching   out;
    const auto took = [](const std::vector<std::optional<std::size_t>>& of) {
        return of | std::views::transform([](const std::optional<std::size_t>& x) { return x.has_value(); }) |
               std::ranges::to<std::vector<bool>>();
    };
    const std::vector<bool> took_a = took(claims.of_a());
    const std::vector<bool> took_b = took(claims.of_b());
    std::ranges::for_each(std::views::iota(std::size_t{0}, took_a.size()), [&](std::size_t i) {
        if (claims.of_a()[i])
            out.pairs.emplace_back(i, *claims.of_a()[i]);
    });
    const auto unclaimed = [](const std::vector<bool>& took) {
        return std::views::iota(std::size_t{0}, took.size()) |
               std::views::filter([&](std::size_t i) { return !took[i]; }) | std::ranges::to<std::vector>();
    };
    out.only_a = unclaimed(took_a);
    out.only_b = unclaimed(took_b);
    return out;
}

} // namespace beman::specgen::diff

#endif // BEMAN_SPECGEN_DIFF_MATCHING_HPP
