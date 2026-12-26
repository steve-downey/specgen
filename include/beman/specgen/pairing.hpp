// include/beman/specgen/pairing.hpp                                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// Which node of one list is the same thing as which node of another
// (issue #452). The differ's marks, the description an `\asdraft` item
// inherits and the edit a paper makes to the draft's source each need the
// answer, and each used to work it out for itself: the threshold written
// three times, the names an item declares sorted three times, and the pairs
// claimed best first in one place and first come in the other two, so that an
// overload set could pair one way for the marks and another for the
// description. This is the one place.
//
// A caller owns the rules of who may pair -- they differ, and for reasons --
// and brings them as a predicate. What is here is the part that must not
// differ: the claim table, the order claims are made in, how alike two
// declarations read, and how alike they must read to pair by reading alone.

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

    bool free(std::size_t i, std::size_t j) const { return !of_a_[i] && !of_b_[j]; }
    bool paired(std::size_t i, std::size_t j) const { return of_a_[i] == j; }
    // No pair for it: a member that something else has taken.
    void withdraw_b(std::size_t j) { taken_b_.push_back(j); }
    bool taken_b(std::size_t j) const { return of_b_[j].has_value() || std::ranges::contains(taken_b_, j); }

    void claim(std::size_t i, std::size_t j) {
        of_a_[i] = j;
        of_b_[j] = i;
    }

    // Each unpaired member of the first sequence, in order, claims the first
    // unpaired member of the second that `matches(i, j)`.
    template <class Matches>
    void first_come(Matches matches) {
        std::ranges::for_each(std::views::iota(std::size_t{0}, of_a_.size()), [&](std::size_t i) {
            if (of_a_[i])
                return;
            const auto js    = std::views::iota(std::size_t{0}, of_b_.size());
            const auto found = std::ranges::find_if(js, [&](std::size_t j) { return !taken_b(j) && matches(i, j); });
            if (found != js.end())
                claim(i, *found);
        });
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
                                  if (of_a_[i] || taken_b(j))
                                      return;
                                  if (const std::optional<double> s = score(i, j))
                                      candidates.push_back({i, j, *s});
                              });
        std::ranges::stable_sort(candidates, std::greater<>{}, &Candidate::score);
        std::ranges::for_each(candidates, [&](const Candidate& c) {
            if (!of_a_[c.i] && !taken_b(c.j))
                claim(c.i, c.j);
        });
    }

    // The same, of the pairs that are `eligible(i, j)` and score at least
    // `minimum` (more than it, when `above`).
    template <class Eligible, class Score>
    void best_first(Eligible eligible, Score score, double minimum, bool above = false) {
        best_first([&](std::size_t i, std::size_t j) -> std::optional<double> {
            if (!eligible(i, j))
                return std::nullopt;
            const double s = score(i, j);
            return (above ? s > minimum : s >= minimum) ? std::optional(s) : std::nullopt;
        });
    }

  private:
    std::vector<std::optional<std::size_t>> of_a_;
    std::vector<std::optional<std::size_t>> of_b_;
    std::vector<std::size_t>                taken_b_;
};

} // namespace beman::specgen::pairing

#endif // BEMAN_SPECGEN_PAIRING_HPP
