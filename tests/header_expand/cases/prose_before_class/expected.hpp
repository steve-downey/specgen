// tests/header_expand/cases/prose_before_class/input.hpp   -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
namespace demo {

// \rSec1[gad]{Gadgets}

// \rSec2[gad.ctor]{Constructors}

//! The following element applies to all functions in \ref{gad.ctor}:

class later {
  public:
    void touch();
};

} // namespace demo
