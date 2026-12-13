// tests/fixture/src/fixture/dirty.cpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
// Built only with FIXTURE_DIRTY: each function is one finding.

namespace fixture {

enum class colour { red, green };

auto unmarked(int n) -> int {
    int sum = 0;
    for (int i = 0; i != n; ++i) {
        sum += i;
    }
    return sum;
}

// A kind the fixture's .clang-tidy does not allow.
auto disallowed_kind(int n) -> int {
    int sum = 0;
    for (int i = 0; i != n; ++i) { // substrate generic algorithm: tree walk, not one of the fixture's kinds
        sum += i;
    }
    return sum;
}

auto raw_switch(colour c) -> int {
    switch (c) {
    case colour::red:
        return 0;
    case colour::green:
        return 1;
    }
    return -1;
}

} // namespace fixture
