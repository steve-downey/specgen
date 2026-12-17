// tests/fixture/tests/walk.test.cpp                                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#include <fixture/walk.hpp>

auto main() -> int {
    const int values[] = {1, 2, 3};
    int       checked  = 0;
    for (int i = 0; i != 3; ++i) {
        checked += values[i] == i + 1 ? 1 : 0;
    }
    return checked == 3 && fixture::total(values, 3) == 6 ? 0 : 1;
}
