// tests/beman/specgen/foundation/after_last.test.cpp              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/foundation/after_last.hpp>
#include <beman/specgen/foundation/after_last.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <vector>

using beman::specgen::foundation::after_last;

namespace {
constexpr auto negative = [](int x) { return x < 0; };
} // namespace

TEST_CASE("after_last - starts past the last match") {
    const std::vector<int> xs{1, -2, 3, -4, 5, 6};
    CHECK(std::ranges::equal(after_last(xs, negative), std::vector{5, 6}));
}

TEST_CASE("after_last - is the whole range when nothing matches") {
    const std::vector<int> xs{1, 2};
    CHECK(std::ranges::equal(after_last(xs, negative), xs));
}

TEST_CASE("after_last - is empty when the last element matches, or there is none") {
    const std::vector<int> xs{1, -2};
    CHECK(after_last(xs, negative).empty());
    const std::vector<int> none;
    CHECK(after_last(none, negative).empty());
}
