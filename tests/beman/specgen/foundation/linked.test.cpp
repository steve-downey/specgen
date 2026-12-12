// tests/beman/specgen/foundation/linked.test.cpp                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/foundation/linked.hpp>
#include <beman/specgen/foundation/linked.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

#include <ranges>
#include <vector>

using beman::specgen::foundation::linked;

namespace {
struct Node {
    int         value;
    const Node* next;
};
} // namespace

TEST_CASE("linked - each node from the first, to the end of the links") {
    const Node c{3, nullptr};
    const Node b{2, &c};
    const Node a{1, &b};
    const auto values = linked(&a, [](const Node* n) { return n->next; }) |
                        std::views::transform([](const Node* n) { return n->value; }) | std::ranges::to<std::vector>();
    CHECK(values == std::vector{1, 2, 3});
}

TEST_CASE("linked - from a null pointer is nothing") {
    const Node* none = nullptr;
    auto        walk = linked(none, [](const Node* n) { return n->next; });
    CHECK(walk.begin() == walk.end());
}
