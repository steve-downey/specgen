// tests/beman/specgen/synopsis_order.test.cpp                       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/synopsis_order.hpp>
#include <beman/specgen/synopsis_order.hpp> // Re-inclusion verification

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <vector>

namespace order = beman::specgen::synopsis_order;

TEST_CASE("synopsis_order - a title's rank, by any of the draft's spellings of it") {
    CHECK(order::group_rank("constructors") == order::group_rank("construct/copy/destroy"));
    CHECK(order::group_rank("constructors") < order::group_rank("destructor"));
    CHECK(order::group_rank("destructor") < order::group_rank("assignment"));
    CHECK(order::group_rank("assignment and swap") < order::group_rank("swap"));
    CHECK(order::group_rank("swap") < order::group_rank("iterators"));
    CHECK(order::group_rank("capacity") < order::group_rank("element access"));
    CHECK(order::group_rank(" Modifiers ") < order::group_rank("observers"));
    CHECK(order::group_rank("observers") < order::group_rank("equality operators"));
    CHECK(order::group_rank("monadic operations") == std::nullopt);
    CHECK(order::group_rank("") == std::nullopt);
}

TEST_CASE("synopsis_order - a group's heading is a \\ref comment with a title") {
    CHECK(order::group_heading("    // \\ref{optional.ctor}, constructors") ==
          order::Group{"optional.ctor", "constructors"});
    CHECK(order::group_heading("// \\ref{a.b},  swap  ") == order::Group{"a.b", "swap"});
    CHECK(order::group_heading("    // [optional.ctor], constructors") ==
          order::Group{"optional.ctor", "constructors"});
    CHECK(order::group_heading("    // [optional.ctor]") == std::nullopt);
    CHECK(order::group_heading("    // \\ref{optional.ctor}") == std::nullopt);
    CHECK(order::group_heading("    // constructors") == std::nullopt);
    CHECK(order::group_heading("    void f(); // \\ref{x}, swap") == std::nullopt);
}

TEST_CASE("synopsis_order - optional's own synopsis has observers ahead of modifiers") {
    const auto found = order::misplaced_groups(R"(namespace std {
  template<class T>
  class optional {
  public:
    // \ref{optional.ctor}, constructors
    constexpr optional() noexcept;

    // \ref{optional.dtor}, destructor
    constexpr ~optional();

    // \ref{optional.assign}, assignment
    constexpr optional& operator=(nullopt_t) noexcept;

    // \ref{optional.swap}, swap
    constexpr void swap(optional&) noexcept;

    // \ref{optional.observe}, observers
    constexpr bool has_value() const noexcept;

    // \ref{optional.monadic}, monadic operations
    template<class F> constexpr auto and_then(F&& f) &;

    // \ref{optional.mod}, modifiers
    constexpr void reset() noexcept;
  };
})");
    CHECK(found == std::vector<order::Misplaced>{
                       {{"optional.mod", "modifiers"}, {"optional.observe", "observers"}},
                   });
}

TEST_CASE("synopsis_order - in order, and titles the table does not know, are passed over") {
    CHECK(order::misplaced_groups(R"(class c {
    // \ref{c.cons}, construct/copy/destroy
    // \ref{c.members}, members
    // \ref{c.iter}, iterators
    // \ref{c.cap}, capacity
    // \ref{c.inv}, invocation
    // \ref{c.mod}, modifiers
    // \ref{c.cmp}, comparisons
};)")
              .empty());
}

TEST_CASE("synopsis_order - each class of a synopsis is read on its own") {
    // The second class's constructors do not follow the first's observers,
    // and a nested class's groups are not the enclosing class's.
    CHECK(order::misplaced_groups(R"(namespace std {
  class a {
    // \ref{a.obs}, observers
    int get() const;
  };
  class b {
    // \ref{b.cons}, constructors
    b();
    // \ref{b.obs}, observers
    class inner {
      // \ref{b.inner.cons}, constructors
      inner();
    };
    // \ref{b.mod}, modifiers
  };
})") == std::vector<order::Misplaced>{{{"b.mod", "modifiers"}, {"b.obs", "observers"}}});
}

TEST_CASE("synopsis_order - every group behind a later one is found, against the latest") {
    const auto found = order::misplaced_groups(R"(class c {
    // \ref{c.obs}, observers
    // \ref{c.cons}, constructors
    // \ref{c.swap}, swap
};)");
    CHECK(found == std::vector<order::Misplaced>{
                       {{"c.cons", "constructors"}, {"c.obs", "observers"}},
                       {{"c.swap", "swap"}, {"c.obs", "observers"}},
                   });
}
