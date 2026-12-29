// tests/beman/specgen/split_inline/definition_order.test.cpp -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/definition_order.hpp> // Re-inclusion verification

#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace split_inline = beman::specgen::split_inline;

namespace {

// The definition of `source` that starts with `head` and ends at the first
// `}` after it, declared at `declared`.
split_inline::MemberDefinition at(std::string_view source, std::string_view head, unsigned declared) {
    const auto begin = static_cast<unsigned>(source.find(head));
    return {begin, static_cast<unsigned>(source.find('}', begin) + 1), declared};
}

std::string ordered(std::string_view source, const std::vector<split_inline::MemberDefinition>& definitions) {
    return split_inline::apply_edits(source, split_inline::order_definitions(source, definitions).edits);
}

} // namespace

TEST_CASE("order_definitions - a run into the order of the declarations, comments travelling") {
    constexpr std::string_view                        source = R"(struct c { c(); int get() const; void set(int); };

//! \returns The value.
int c::get() const { return 0; }

void c::set(int) {}


// Makes one.
c::c() {}

int after();
)";
    const std::vector<split_inline::MemberDefinition> definitions{
        at(source, "int c::get", 20), at(source, "void c::set", 30), at(source, "c::c()", 10)};
    const split_inline::Rewrite plan = split_inline::order_definitions(source, definitions);
    CHECK(plan.moved == 3);
    CHECK(split_inline::apply_edits(source, plan.edits) == R"(struct c { c(); int get() const; void set(int); };

// Makes one.
c::c() {}

//! \returns The value.
int c::get() const { return 0; }

void c::set(int) {}

int after();
)");
    const std::string once = split_inline::apply_edits(source, plan.edits);
    CHECK(split_inline::order_definitions(
              once, {at(once, "int c::get", 20), at(once, "void c::set", 30), at(once, "c::c()", 10)})
              .edits.empty());
}

TEST_CASE("order_definitions - a section header, or anything else between two, ends the run") {
    constexpr std::string_view                        source = R"(// \rSec3[c.obs]{Observers}

int c::get() const { return 0; }

// \rSec3[c.cons]{Constructors}

c::c() {}

int helper() { return 1; }

void c::set(int) {}
c::~c() {}
)";
    const std::vector<split_inline::MemberDefinition> definitions{at(source, "int c::get", 30),
                                                                  at(source, "c::c()", 10),
                                                                  at(source, "void c::set", 40),
                                                                  at(source, "c::~c", 20)};
    // Only the last two are neighbours, and the destructor is declared first.
    CHECK(ordered(source, definitions) == R"(// \rSec3[c.obs]{Observers}

int c::get() const { return 0; }

// \rSec3[c.cons]{Constructors}

c::c() {}

int helper() { return 1; }

c::~c() {}

void c::set(int) {}
)");
}

TEST_CASE("order_definitions - a section header directly above a definition stays put") {
    constexpr std::string_view source = R"(// \rSec3[c.all]{Members}
int c::get() const { return 0; }
c::c() {}
)";
    CHECK(ordered(source, {at(source, "int c::get", 20), at(source, "c::c()", 10)}) == R"(// \rSec3[c.all]{Members}
c::c() {}

int c::get() const { return 0; }
)");
}

TEST_CASE("order_definitions - in order already, nothing to do") {
    constexpr std::string_view  source = "c::c() {}\nint c::get() const { return 0; }\n";
    const split_inline::Rewrite plan =
        split_inline::order_definitions(source, {at(source, "c::c()", 10), at(source, "int c::get", 20)});
    CHECK(plan.edits.empty());
    CHECK(plan.moved == 0);
}

TEST_CASE("order_definitions - a definition with no docblock moves with the documented one above it") {
    // `get() const` is declared last and is of the item of `get()`: it stays
    // under it, and the item goes by where `get()` is declared.
    constexpr std::string_view source = R"(struct c { int* get(); void set(); const int* get() const; };

//! \effects Sets it.
void c::set() {}

//! \returns The value.
int* c::get() { return 0; }

const int* c::get() const { return 0; }
)";
    const std::vector<split_inline::MemberDefinition> definitions{
        at(source, "void c::set", 20), at(source, "int* c::get", 10), at(source, "const int* c::get", 30)};
    CHECK(ordered(source, definitions) == R"(struct c { int* get(); void set(); const int* get() const; };

//! \returns The value.
int* c::get() { return 0; }

const int* c::get() const { return 0; }

//! \effects Sets it.
void c::set() {}
)");
}

TEST_CASE("order_definitions - with no docblock above them, definitions go each by its own declaration") {
    constexpr std::string_view                        source = R"(struct c { c(); int get() const; };

int c::get() const { return 0; }

// Makes one.
c::c() {}
)";
    const std::vector<split_inline::MemberDefinition> definitions{at(source, "int c::get", 20),
                                                                  at(source, "c::c()", 10)};
    CHECK(ordered(source, definitions) == R"(struct c { c(); int get() const; };

// Makes one.
c::c() {}

int c::get() const { return 0; }
)");
}
