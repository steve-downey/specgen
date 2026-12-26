// tests/beman/specgen/split_inline/section_order.test.cpp -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/section_order.hpp>
#include <beman/specgen/split_inline/section_order.hpp> // Re-inclusion verification

#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace split_inline = beman::specgen::split_inline;

namespace {

// The class of `source`: from its first `{` to the `};` that closes it.
split_inline::ClassBody the_class(std::string_view source) {
    split_inline::ClassBody body;
    body.name  = "c";
    body.line  = 1;
    body.begin = static_cast<unsigned>(source.find('{') + 1);
    body.end   = static_cast<unsigned>(source.find("};"));
    return body;
}

// The definition that starts with `head`, of the member declared as `decl`.
split_inline::MemberDefinition def(std::string_view source, std::string_view head, std::string_view decl) {
    const auto begin = static_cast<unsigned>(source.find(head));
    return {begin, static_cast<unsigned>(source.find('}', begin) + 1), static_cast<unsigned>(source.find(decl))};
}

constexpr std::string_view kSource = R"(class c {
  public:
    // \ref{c.obs}, observers
    int get() const;
    int size() const;

    // \ref{c.cons}, constructors
    c();
};

// \rSec3[c.obs]{Observers}

//! \returns The value.
int c::get() const { return 0; }

c::c() {}

// \rSec3[c.cons]{Constructors}

int c::size() const { return 0; }

// \rSec3[c.extra]{More}

int free_function() { return 1; }
)";

std::vector<split_inline::MemberDefinition> definitions(std::string_view source) {
    return {
        def(source, "int c::get", "int get"), def(source, "c::c()", "c();"), def(source, "int c::size", "int size")};
}

} // namespace

TEST_CASE("place_definitions - a definition goes to the end of the section its group names") {
    const split_inline::Rewrite plan =
        split_inline::place_definitions(kSource, {the_class(kSource)}, definitions(kSource));
    CHECK(plan.moved == 2);
    const std::string placed = split_inline::apply_edits(kSource, plan.edits);
    CHECK(placed.substr(placed.find("// \\rSec3[c.obs]")) == R"(// \rSec3[c.obs]{Observers}

//! \returns The value.
int c::get() const { return 0; }

int c::size() const { return 0; }

// \rSec3[c.cons]{Constructors}

c::c() {}

// \rSec3[c.extra]{More}

int free_function() { return 1; }
)");
    CHECK(split_inline::place_definitions(placed, {the_class(placed)}, definitions(placed)).edits.empty());
}

TEST_CASE("order_sections - the sections in the order of the class's groups") {
    constexpr std::string_view                        source = R"(class c {
    // \ref{c.cons}, constructors
    c();
    // \ref{c.obs}, observers
    int get() const;
};

int before();

// \rSec3[c.obs]{Observers}

int c::get() const { return 0; }

// \rSec3[c.notes]{Notes}

// \rSec3[c.cons]{Constructors}

c::c() {}

int after();
)";
    const std::vector<split_inline::MemberDefinition> defs{def(source, "int c::get", "int get"),
                                                           def(source, "c::c()", "c();")};
    const split_inline::Rewrite plan = split_inline::order_sections(source, {the_class(source)}, defs);
    CHECK(plan.refusals.empty());
    CHECK(plan.moved == 2);
    const std::string ordered = split_inline::apply_edits(source, plan.edits);
    CHECK(ordered.substr(ordered.find("int before")) == R"(int before();

// \rSec3[c.cons]{Constructors}

c::c() {}

// \rSec3[c.obs]{Observers}

int c::get() const { return 0; }

// \rSec3[c.notes]{Notes}

int after();
)");
    const std::vector<split_inline::MemberDefinition> again{def(ordered, "int c::get", "int get"),
                                                            def(ordered, "c::c()", "c();")};
    CHECK(split_inline::order_sections(ordered, {the_class(ordered)}, again).edits.empty());
}

TEST_CASE("order_sections - a directive among the sections refuses the class") {
    constexpr std::string_view                        source = R"(class c {
    // \ref{c.cons}, constructors
    c();
    // \ref{c.obs}, observers
    int get() const;
};

// \rSec3[c.obs]{Observers}

#if X
int c::get() const { return 0; }
#endif

// \rSec3[c.cons]{Constructors}

c::c() {}
)";
    const std::vector<split_inline::MemberDefinition> defs{def(source, "int c::get", "int get"),
                                                           def(source, "c::c()", "c();")};
    const split_inline::Rewrite plan = split_inline::order_sections(source, {the_class(source)}, defs);
    CHECK(plan.edits.empty());
    REQUIRE(plan.refusals.size() == 1);
    CHECK(plan.refusals.front().reason ==
          "the sections of `c` are left as written: a preprocessor directive stands among its sections");
    CHECK(split_inline::place_definitions(source, {the_class(source)}, defs).edits.empty());
}

TEST_CASE("order_sections - no section a group names, nothing to do") {
    constexpr std::string_view                        source = R"(class c {
    // \ref{c.cons}, constructors
    c();
};

// \rSec3[other.thing]{Other}

c::c() {}
)";
    const std::vector<split_inline::MemberDefinition> defs{def(source, "c::c()", "c();")};
    CHECK(split_inline::order_sections(source, {the_class(source)}, defs).edits.empty());
    CHECK(split_inline::place_definitions(source, {the_class(source)}, defs).edits.empty());
}

TEST_CASE("place_definitions - a group with a definition and no section gets one, after the last") {
    constexpr std::string_view                        source = R"(class c {
    // \ref{c.cons}, constructors
    c();
    // \ref{c.obs}, observers
    int get() const;
    // \ref{c.mod}, modifiers
    void set();
};

// \rSec4[c.cons]{Constructors}

c::c() {}

int c::get() const { return 0; }

void c::set() {}

int after();
)";
    const std::vector<split_inline::MemberDefinition> defs{
        def(source, "c::c()", "c();"), def(source, "int c::get", "int get"), def(source, "void c::set", "void set")};
    const split_inline::Rewrite plan = split_inline::place_definitions(source, {the_class(source)}, defs);
    CHECK(plan.moved == 2);
    const std::string placed = split_inline::apply_edits(source, plan.edits);
    CHECK(placed.substr(placed.find("// \\rSec4[c.cons]")) == R"(// \rSec4[c.cons]{Constructors}

c::c() {}

// \rSec4[c.obs]{Observers}

int c::get() const { return 0; }

// \rSec4[c.mod]{Modifiers}

void c::set() {}

int after();
)");
    const std::vector<split_inline::MemberDefinition> again{
        def(placed, "c::c()", "c();"), def(placed, "int c::get", "int get"), def(placed, "void c::set", "void set")};
    CHECK(split_inline::place_definitions(placed, {the_class(placed)}, again).edits.empty());
}
