// tests/beman/specgen/split_inline/group_order.test.cpp  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/group_order.hpp> // Re-inclusion verification

#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace split_inline = beman::specgen::split_inline;

namespace {

// The one class of `source`, as the text between its first `{` and last `}`.
split_inline::ClassBody whole(std::string_view source, std::vector<unsigned> fields = {}) {
    split_inline::ClassBody body;
    body.name   = "c";
    body.line   = 1;
    body.begin  = static_cast<unsigned>(source.find('{') + 1);
    body.end    = static_cast<unsigned>(source.rfind('}'));
    body.fields = std::move(fields);
    return body;
}

std::string ordered(std::string_view source, const split_inline::ClassBody& body) {
    return split_inline::apply_edits(source, split_inline::order_groups(source, {body}).edits);
}

constexpr std::string_view kOptional = R"(class c {
  public:
    using value_type = int;

    // \ref{c.observe}, observers
    bool has_value() const;

    // \ref{c.monadic}, monadic operations
    void and_then();

    // \ref{c.ctor}, constructors
    c();

    // \ref{c.mod}, modifiers
    void reset();
};
)";

} // namespace

TEST_CASE("order_groups - groups into the table's order, an unknown title with the group above it") {
    const split_inline::Rewrite plan = split_inline::order_groups(kOptional, {whole(kOptional)});
    CHECK(plan.refusals.empty());
    CHECK(plan.moved == 3);
    CHECK(split_inline::apply_edits(kOptional, plan.edits) == R"(class c {
  public:
    using value_type = int;

    // \ref{c.ctor}, constructors
    c();

    // \ref{c.mod}, modifiers
    void reset();

    // \ref{c.observe}, observers
    bool has_value() const;

    // \ref{c.monadic}, monadic operations
    void and_then();
};
)");
}

TEST_CASE("order_groups - a fixed point, and a class in order has no edits") {
    const std::string           once  = ordered(kOptional, whole(kOptional));
    const split_inline::Rewrite again = split_inline::order_groups(once, {whole(once)});
    CHECK(again.edits.empty());
    CHECK(again.moved == 0);
}

TEST_CASE("order_groups - a group stays between its access specifiers") {
    constexpr std::string_view source = R"(class c {
  public:
    // \ref{c.obs}, observers
    int get() const;
  private:
    // \ref{c.ctor}, constructors
    c();
};
)";
    CHECK(split_inline::order_groups(source, {whole(source)}).edits.empty());
}

TEST_CASE("order_groups - groups above the first of a known title stay where they are") {
    constexpr std::string_view source = R"(struct c {
    // \ref{c.types}, member types
    using type = int;
    // \ref{c.obs}, observers
    int get() const;
    // \ref{c.ctor}, constructors
    c();
};
)";
    CHECK(ordered(source, whole(source)) == R"(struct c {
    // \ref{c.types}, member types
    using type = int;
    // \ref{c.ctor}, constructors
    c();

    // \ref{c.obs}, observers
    int get() const;
};
)");
}

TEST_CASE("order_groups - a class whose data members would change order is refused") {
    constexpr std::string_view  source = R"(struct c {
    // \ref{c.obs}, observers
    int a;
    // \ref{c.ctor}, constructors
    int b;
};
)";
    const auto                  a      = static_cast<unsigned>(source.find("int a"));
    const auto                  b      = static_cast<unsigned>(source.find("int b"));
    const split_inline::Rewrite plan   = split_inline::order_groups(source, {whole(source, {a, b})});
    CHECK(plan.edits.empty());
    REQUIRE(plan.refusals.size() == 1);
    CHECK(plan.refusals.front().line == 1);
    CHECK(plan.refusals.front().reason.starts_with("the groups of `c` are left as written: ordering its groups"));
    // Data in one group only moves with it.
    CHECK(split_inline::order_groups(source, {whole(source, {a})}).refusals.empty());
}

TEST_CASE("order_groups - a directive among the groups refuses the class") {
    constexpr std::string_view  source = R"(struct c {
    // \ref{c.obs}, observers
#if X
    int get() const;
#endif
    // \ref{c.ctor}, constructors
    c();
};
)";
    const split_inline::Rewrite plan   = split_inline::order_groups(source, {whole(source)});
    CHECK(plan.edits.empty());
    REQUIRE(plan.refusals.size() == 1);
    CHECK(plan.refusals.front().reason ==
          "the groups of `c` are left as written: a preprocessor directive stands among its groups");
}

TEST_CASE("order_groups - a nested class is ordered on its own, inside a group that moves") {
    constexpr std::string_view source = R"(struct c {
    // \ref{c.obs}, observers
    struct inner {
        // \ref{c.inner.obs}, observers
        int get() const;
        // \ref{c.inner.ctor}, constructors
        inner();
    };
    // \ref{c.ctor}, constructors
    c();
};
)";
    split_inline::ClassBody    outer  = whole(source);
    split_inline::ClassBody    inner;
    inner.name  = "inner";
    inner.begin = static_cast<unsigned>(source.find("inner {") + 7);
    inner.end   = static_cast<unsigned>(source.find("    };"));
    inner.end   = static_cast<unsigned>(source.find('}', inner.end));
    outer.nested.push_back(inner);
    CHECK(ordered(source, outer) == R"(struct c {
    // \ref{c.ctor}, constructors
    c();

    // \ref{c.obs}, observers
    struct inner {
        // \ref{c.inner.ctor}, constructors
        inner();

        // \ref{c.inner.obs}, observers
        int get() const;
    };
};
)");
}
