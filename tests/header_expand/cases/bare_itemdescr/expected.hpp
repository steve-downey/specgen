// tests/header_conform/cases/bare_itemdescr/input.hpp            -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// A header with the second constructor of the made-up [gad] and its
// definition: `--insert` writes the first, and the two descriptions that no
// declaration stands before, one under the section's header and one above the
// definition it is ahead of.

#include <utility>

namespace std {

class gadget {
  public:
    // \ref{gad.ctor}, constructors
    gadget();
    explicit gadget(int n);
};

// \rSec1[gad]{Gadgets}

// \rSec2[gad.ctor]{Constructors}

//! The following element applies to all functions in \ref{gad.ctor}:

//! \itemdescr
//! \throws Nothing.

//! \effects Makes a gadget.
inline gadget::gadget() { std::unreachable(); }

//! A gadget of `n` parts has the following semantics:

//! \itemdescr
//! \expects `n` is positive.

//! \effects Makes a gadget of `n` parts.
inline gadget::gadget(int) {}

//! A gadget can be moved, and not copied.

} // namespace std
