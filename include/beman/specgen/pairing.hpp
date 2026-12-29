// include/beman/specgen/pairing.hpp                                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// What every reader of a pair shares (issue #452): the claim table and the
// order claims are made in, the names an item declares, how alike two
// declarations read, and how alike they must read to pair by reading alone.
// Which node pairs with which is diff::pair_nodes (diff.hpp), the one pairing
// behind the differ's marks, the description an `\asdraft` item inherits and
// the edit a paper makes to the draft's source; it is built from these.

#ifndef BEMAN_SPECGEN_PAIRING_HPP
#define BEMAN_SPECGEN_PAIRING_HPP

#include <beman/specgen/ir.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <tuple>
#include <vector>

namespace beman::specgen::pairing {

// How alike two declarations must read to pair when one side gives no names
// to pair by.
inline constexpr double kReadingThreshold = 0.5;

// The names an item declares, sorted and distinct: an `\also` group names its
// entity once a signature, and the draft's index names it once.
std::vector<std::string> entity_names(const ir::SpecItem& item);

// How alike two declarations read, from 0 to 1. A typed listing is read the
// way the importer reads one, and two that differ only in typesetting are the
// same declaration.
double declarations_alike(const ir::CodeText& a, const ir::CodeText& b);

// How alike two items' declarations read: the best over their signatures, so
// an overload set pairs with the one that reads most like it. Nothing for an
// item with no declaration.
double signatures_alike(const ir::SpecItem& a, const ir::SpecItem& b);

// Which member of each of two sequences is paired with which of the other.
class Claims {
  public:
    Claims(std::size_t a, std::size_t b) : of_a_(a), of_b_(b) {}

    const std::vector<std::optional<std::size_t>>& of_a() const { return of_a_; }
    const std::vector<std::optional<std::size_t>>& of_b() const { return of_b_; }

    void claim(std::size_t i, std::size_t j) {
        of_a_[i] = j;
        of_b_[j] = i;
    }

    // Every pair of unpaired members that `score(i, j)` gives a score, which
    // is a `std::optional<double>` and nothing for two that cannot be a pair,
    // claimed best first; of equals, the first in the first sequence's order,
    // then the second's. With one candidate each, which is every case that
    // is not ambiguous, this is first come.
    template <class Score>
    void best_first(Score score) {
        struct Candidate {
            std::size_t i     = 0;
            std::size_t j     = 0;
            double      score = 0.0;
        };
        std::vector<Candidate> candidates;
        std::ranges::for_each(std::views::cartesian_product(std::views::iota(std::size_t{0}, of_a_.size()),
                                                            std::views::iota(std::size_t{0}, of_b_.size())),
                              [&](const auto& pair) {
                                  const auto [i, j] = pair;
                                  if (of_a_[i] || of_b_[j])
                                      return;
                                  if (const std::optional<double> s = score(i, j))
                                      candidates.push_back({i, j, *s});
                              });
        std::ranges::stable_sort(candidates, std::greater<>{}, &Candidate::score);
        std::ranges::for_each(candidates, [&](const Candidate& c) {
            if (!of_a_[c.i] && !of_b_[c.j])
                claim(c.i, c.j);
        });
    }

  private:
    std::vector<std::optional<std::size_t>> of_a_;
    std::vector<std::optional<std::size_t>> of_b_;
};

} // namespace beman::specgen::pairing

#endif // BEMAN_SPECGEN_PAIRING_HPP
