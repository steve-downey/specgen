// tests/split_inline/cases/tidy_groups/input.hpp                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header tidy`: the groups of a class body into the Standard's order.
#ifndef TESTS_SPLIT_INLINE_CASES_TIDY_GROUPS_INPUT_HPP
#define TESTS_SPLIT_INLINE_CASES_TIDY_GROUPS_INPUT_HPP

namespace tidy {

// The draft's own order for `optional`: observers ahead of modifiers, and a
// group the table has no rank for between them.
template <class T>
class box {
  public:
    using value_type = T;

    // \ref{box.observe}, observers
    bool     has_value() const noexcept { return engaged_; }
    const T& value() const { return value_; }

    // \ref{box.monadic}, monadic operations
    template <class F>
    auto transform(F&& f) const {
        return f(value_);
    }

    // \ref{box.ctor}, constructors
    box() = default;
    explicit box(const T& v) : value_(v), engaged_(true) {}

    // \ref{box.mod}, modifiers
    void reset() noexcept { engaged_ = false; }

    // \ref{box.swap}, swap
    void swap(box& other) noexcept;

    // An iterator with groups of its own, which are ordered on their own.
    class cursor {
      public:
        // \ref{box.cursor.cmp}, comparisons
        bool operator==(const cursor&) const = default;

        // \ref{box.cursor.ctor}, constructors
        cursor() = default;
    };

  private:
    // \ref{box.expos.mod}, modifiers
    void set(const T& v);
    // \ref{box.expos.assign}, assignment
    void assign(const box& other);

    T    value_{};
    bool engaged_ = false;
};

// A class whose groups are already in order is not touched.
class ordered {
  public:
    // \ref{ordered.ctor}, constructors
    ordered() = default;

    // \ref{ordered.obs}, observers
    int get() const;
};

} // namespace tidy

#endif
