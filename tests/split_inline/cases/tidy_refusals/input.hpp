// tests/split_inline/cases/tidy_refusals/input.hpp                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header tidy`: the classes whose groups it leaves as written.
#ifndef TESTS_SPLIT_INLINE_CASES_TIDY_REFUSALS_INPUT_HPP
#define TESTS_SPLIT_INLINE_CASES_TIDY_REFUSALS_INPUT_HPP

namespace tidy {

// Ordering the groups would put `count` ahead of `first`: a different
// initialization order and a different layout.
struct layout {
    // \ref{layout.obs}, observers
    int* first = nullptr;
    int  get() const;

    // \ref{layout.ctor}, constructors
    int count = 0;
    layout();
};

// A directive among the groups.
struct guarded {
    // \ref{guarded.obs}, observers
    int get() const;
#ifdef TIDY_EXTRA
    int extra() const;
#endif

    // \ref{guarded.ctor}, constructors
    guarded();
};

// Data members in one group only: nothing changes order, so this one is
// ordered.
struct plain {
    // \ref{plain.obs}, observers
    int value = 0;
    int get() const;

    // \ref{plain.ctor}, constructors
    plain();
};

} // namespace tidy

#endif
