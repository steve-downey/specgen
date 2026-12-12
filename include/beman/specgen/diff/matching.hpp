// include/beman/specgen/diff/matching.hpp                         -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen — pairing the elements of two ranges by how alike they are, the most
// alike first. Here an index is a result and not a cursor: it is the only
// identity an element has that both the pairs and the leftovers can name.

#ifndef BEMAN_SPECGEN_DIFF_MATCHING_HPP
#define BEMAN_SPECGEN_DIFF_MATCHING_HPP

#include <algorithm>
#include <cstddef>
#include <functional>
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
    struct Candidate {
        std::size_t a;
        std::size_t b;
        double      score;
    };
    std::vector<Candidate> candidates;
    // substrate generic algorithm: implements best_first_matching: every pair that can be one, scored.
    for (const auto& [x, y] : std::views::cartesian_product(std::views::enumerate(a), std::views::enumerate(b))) {
        const auto& [i, from_a] = x;
        const auto& [j, from_b] = y;
        if (const auto s = score(from_a, from_b))
            candidates.push_back({static_cast<std::size_t>(i), static_cast<std::size_t>(j), *s});
    }
    std::ranges::stable_sort(candidates, std::ranges::greater{}, &Candidate::score);

    std::vector<bool> took_a(std::ranges::size(a), false);
    std::vector<bool> took_b(std::ranges::size(b), false);
    Matching          out;
    // substrate generic algorithm: implements best_first_matching: a scatter into both claim tables.
    for (const Candidate& c : candidates) {
        if (took_a[c.a] || took_b[c.b])
            continue;
        took_a[c.a] = took_b[c.b] = true;
        out.pairs.emplace_back(c.a, c.b);
    }
    std::ranges::sort(out.pairs);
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
