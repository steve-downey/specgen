// tests/header_conform/cases/access_reorder/input.hpp    -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#ifndef BEMAN_SPECGEN_TESTS_HEADER_CONFORM_ACCESS_REORDER_INPUT_HPP
#define BEMAN_SPECGEN_TESTS_HEADER_CONFORM_ACCESS_REORDER_INPUT_HPP

namespace std {

class box {
  public:
    // Checks the invariant.
    void check() const;
    void clear();
    box();

  private:
    int  count_ = 0;
    int  size() const;
    void grow();
};

} // namespace std

#endif
