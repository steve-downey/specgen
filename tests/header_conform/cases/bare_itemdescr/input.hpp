// tests/header_conform/cases/bare_itemdescr/input.hpp            -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// A header with the second constructor of the made-up [gad] and its
// definition: `--insert` writes the first, and the two descriptions that no
// declaration stands before, one under the section's header and one above the
// definition it is ahead of.

namespace std {

class gadget {
  public:
    explicit gadget(int n);
};

//! \asdraft
inline gadget::gadget(int) {}

} // namespace std
