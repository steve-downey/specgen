// tests/fixture/src/fixture/walk.cpp                               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include <fixture/walk.hpp>

#include <cstddef>
#include <string_view>

auto fixture::skip_digits(std::string_view text) -> std::size_t {
    std::size_t at = 0;
    // substrate generic algorithm: cursor scan, the position is the result
    while (at != text.size() && text[at] >= '0' && text[at] <= '9') {
        ++at;
    }
    return at;
}

auto fixture::total(const int* values, std::size_t size) -> int {
    int sum = 0;
    for (std::size_t i = 0; i != size; ++i) { // substrate generic algorithm: effect walk over a raw array
        sum += values[i];
    }
    return sum;
}
