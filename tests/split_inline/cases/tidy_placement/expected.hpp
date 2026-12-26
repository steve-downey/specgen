// tests/split_inline/cases/tidy_placement/input.hpp               -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header tidy`: a definition under the section its group names, and
// a section written for a group that has none, and the sections in the order
// of the class's groups.
#ifndef TESTS_SPLIT_INLINE_CASES_TIDY_PLACEMENT_INPUT_HPP
#define TESTS_SPLIT_INLINE_CASES_TIDY_PLACEMENT_INPUT_HPP

namespace tidy {

class counter {
  public:
    // \ref{counter.cons}, constructors
    counter();
    explicit counter(int start);

    // \ref{counter.swap}, swap
    void swap(counter& other) noexcept;

    // \ref{counter.mod}, modifiers
    void reset();

    // \ref{counter.obs}, observers
    int  get() const;
    bool empty() const;

  private:
    int count_ = 0;
};

// \rSec3[counter.cons]{Constructors}

counter::counter() = default;

// Written before any section: it goes to the one its group names.
counter::counter(int start) : count_(start) {}

// \rSec3[counter.swap]{Swap}

// Its group has no section yet: one is written for it.
void counter::swap(counter& other) noexcept {
    const int t  = count_;
    count_       = other.count_;
    other.count_ = t;
}

// \rSec3[counter.mod]{Modifiers}

// Under the wrong section.
void counter::reset() { count_ = 0; }

// \rSec3[counter.obs]{Observers}

//! \returns The count.
int counter::get() const { return count_; }

//! \returns `true` if the count is zero.
bool counter::empty() const { return count_ == 0; }

// \rSec3[counter.notes]{Notes on observers}

// Not a member: it stays after the last section.
int twice(const counter& c) { return c.get() * 2; }

} // namespace tidy

#endif
