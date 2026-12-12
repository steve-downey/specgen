// tests/beman/specgen/foundation/traverse.test.cpp                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/foundation/traverse.hpp>
#include <beman/specgen/foundation/traverse.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

#include <expected>
#include <memory>
#include <ranges>
#include <string>
#include <vector>

using beman::specgen::foundation::traverse;

TEST_CASE("traverse - keeps every result in order") {
    const std::vector<int>         xs{1, 2};
    const std::vector<std::string> names{"a", "b"};
    const auto r = traverse(std::views::zip(xs, names), [](const auto& entry) -> std::expected<std::string, int> {
        const auto& [x, name] = entry;
        return name + std::to_string(x);
    });
    REQUIRE(r.has_value());
    CHECK(*r == std::vector<std::string>{"a1", "b2"});
}

TEST_CASE("traverse - the first failure is the result, and no later step runs") {
    int                    visited = 0;
    const std::vector<int> xs{1, -2, -3};
    const auto             r = traverse(xs, [&](int x) -> std::expected<int, int> {
        ++visited;
        return x < 0 ? std::expected<int, int>(std::unexpected(x)) : x;
    });
    REQUIRE_FALSE(r.has_value());
    CHECK(r.error() == -2);
    CHECK(visited == 2);
}

TEST_CASE("traverse - moves its results") {
    const std::vector<int> xs{7};
    const auto             r =
        traverse(xs, [](int x) -> std::expected<std::unique_ptr<int>, int> { return std::make_unique<int>(x); });
    REQUIRE(r.has_value());
    CHECK(*r->front() == 7);
}

TEST_CASE("traverse - of nothing is nothing") {
    const std::vector<int> none;
    const auto             r = traverse(none, [](int x) -> std::expected<int, int> { return x; });
    REQUIRE(r.has_value());
    CHECK(r->empty());
}
