// tests/beman/specgen/diff/matching.test.cpp                      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/diff/matching.hpp>
#include <beman/specgen/diff/matching.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

using beman::specgen::diff::best_first_matching;
using beman::specgen::diff::Matching;

namespace {
using Pairs   = std::vector<std::pair<std::size_t, std::size_t>>;
using Indices = std::vector<std::size_t>;

// Nearer is more alike; more than 10 apart is no pair.
std::optional<double> nearness(int x, int y) {
    const int apart = x < y ? y - x : x - y;
    return apart > 10 ? std::nullopt : std::optional(1.0 / (1 + apart));
}
} // namespace

TEST_CASE("best_first_matching - the most alike pair first, whatever its place") {
    // 3 comes first and could take 5, which 5 reads more like.
    const Matching m = best_first_matching(std::vector{3, 5}, std::vector{5, 0}, nearness);
    CHECK(m.pairs == Pairs{{0, 1}, {1, 0}});
    CHECK(m.only_a.empty());
    CHECK(m.only_b.empty());
}

TEST_CASE("best_first_matching - of equals, the first") {
    const Matching m = best_first_matching(std::vector{1, 1}, std::vector{1, 1, 1}, nearness);
    CHECK(m.pairs == Pairs{{0, 0}, {1, 1}});
    CHECK(m.only_b == Indices{2});
}

TEST_CASE("best_first_matching - what cannot pair is left over") {
    const Matching m = best_first_matching(std::vector{1, 100}, std::vector{50, 2}, nearness);
    CHECK(m.pairs == Pairs{{0, 1}});
    CHECK(m.only_a == Indices{1});
    CHECK(m.only_b == Indices{0});
}

TEST_CASE("best_first_matching - of nothing") {
    const Matching m = best_first_matching(std::vector<int>{}, std::vector{1}, nearness);
    CHECK(m.pairs.empty());
    CHECK(m.only_b == Indices{0});
}
