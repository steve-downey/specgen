// tests/beman/specgen/foundation/identifier.test.cpp             -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <beman/specgen/foundation/identifier.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string_view>

namespace foundation = beman::specgen::foundation;

TEST_CASE("identifier - letters, digits and the underscore are identifier characters") {
    constexpr std::string_view inside = "abcxyzABCXYZ0189_";
    STATIC_REQUIRE(std::ranges::all_of(inside, foundation::is_identifier_char));
}

TEST_CASE("identifier - punctuation, space and bytes past ASCII are not") {
    constexpr std::string_view outside = " \t\n:<>()[]{}-+*/&|~!=,.;'\"`@$\\";
    STATIC_REQUIRE(std::ranges::none_of(outside, foundation::is_identifier_char));
    // A UTF-8 lead byte is a negative char on this platform; it is not a letter
    // whatever the locale says.
    STATIC_REQUIRE_FALSE(foundation::is_identifier_char(static_cast<char>(0xC3)));
    STATIC_REQUIRE_FALSE(foundation::is_identifier_char('\0'));
}
