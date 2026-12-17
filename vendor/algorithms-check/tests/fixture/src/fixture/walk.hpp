// tests/fixture/src/fixture/walk.hpp                               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef INCLUDED_FIXTURE_WALK
#define INCLUDED_FIXTURE_WALK

#include <cstddef>
#include <string_view>

namespace fixture {

// A marked loop in a header, checked through the header's own
// verification TU.
inline auto count_spaces(std::string_view text) -> std::size_t {
    std::size_t count = 0;
    for (const char c : text) { // substrate generic algorithm: effect walk, the fixture's header loop
        count += c == ' ' ? 1 : 0;
    }
    return count;
}

auto skip_digits(std::string_view text) -> std::size_t;
auto total(const int* values, std::size_t size) -> int;

} // namespace fixture

#endif
