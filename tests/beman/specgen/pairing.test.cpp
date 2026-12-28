// tests/beman/specgen/pairing.test.cpp                               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/pairing.hpp>
#include <beman/specgen/pairing.hpp> // Re-inclusion verification

#include <beman/specgen/ir.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace ir      = beman::specgen::ir;
namespace pairing = beman::specgen::pairing;

namespace {

ir::SpecItem item(std::vector<std::string> entities, std::vector<std::string> signatures) {
    ir::SpecItem out;
    out.decl.entities = std::move(entities);
    for (std::string& s : signatures) // test fixture
        out.decl.signatures.push_back(ir::CodeText{std::move(s), {}});
    return out;
}

using Pairs = std::vector<std::optional<std::size_t>>;

} // namespace

TEST_CASE("pairing - the names an item declares, sorted and once each") {
    CHECK(pairing::entity_names(item({"swap", "emplace", "swap"}, {})) == std::vector<std::string>{"emplace", "swap"});
}

TEST_CASE("pairing - how alike declarations read") {
    CHECK(pairing::declarations_alike({"void f(int);", {}}, {"void f(int);", {}}) == 1.0);
    const double near = pairing::declarations_alike({"void f(int);", {}}, {"void f(long);", {}});
    const double far  = pairing::declarations_alike({"void f(int);", {}}, {"template<class T> T g(T, T);", {}});
    CHECK(near < 1.0);
    CHECK(near > far);
    // The best over the signatures; nothing for an item that declares nothing.
    CHECK(pairing::signatures_alike(item({}, {"void f(int);", "void g();"}), item({}, {"void g();"})) == 1.0);
    CHECK(pairing::signatures_alike(item({}, {}), item({}, {"void g();"})) == 0.0);
}

TEST_CASE("pairing - best first: an overload set pairs by reading, whatever its order") {
    // Two overloads, and the other side lists them the other way round.
    const std::vector<std::string> ours{"void f(int);", "void f(const std::string&);"};
    const std::vector<std::string> theirs{"void f(const std::string& s);", "void f(int i);"};
    pairing::Claims                claims(2, 2);
    claims.best_first([&](std::size_t i, std::size_t j) {
        return std::optional(pairing::declarations_alike({ours[i], {}}, {theirs[j], {}}));
    });
    CHECK(claims.of_a() == Pairs{1, 0});
    CHECK(claims.of_b() == Pairs{1, 0});
}

TEST_CASE("pairing - best first: of equals the first, and nothing is no candidate") {
    pairing::Claims equal(2, 2);
    equal.best_first([](std::size_t, std::size_t) { return std::optional(1.0); });
    CHECK(equal.of_a() == Pairs{0, 1});
    pairing::Claims none(2, 2);
    none.best_first([](std::size_t i, std::size_t j) { return i == 1 && j == 0 ? std::optional(0.0) : std::nullopt; });
    CHECK(none.of_a() == Pairs{std::nullopt, 0});
    CHECK(none.of_b() == Pairs{1, std::nullopt});
}
