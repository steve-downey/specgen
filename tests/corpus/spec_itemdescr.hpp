// tests/corpus/spec_itemdescr.hpp                                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// Descriptions with no declaration (`\itemdescr`) beside the made-up [gad] of
// standard-slices/bare.itemdescr.slice: the first words its own, and the
// second takes the draft's second, by its place in the section.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_ITEMDESCR_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_ITEMDESCR_HPP

namespace demo {

class gadget {
  public:
    // \ref{gad.ctor}, constructors
    gadget();
    explicit gadget(int n);
};

// \rSec3[gad.ctor]{Constructors}

//! \itemdescr
//! The header's own words.
//!
//! \remarks Every constructor of `gadget` is like this.

//! \asdraft
inline gadget::gadget() {}

//! \itemdescr
//! \asdraft

//! \asdraft
inline gadget::gadget(int) {}

} // namespace demo

#endif // BEMAN_SPECGEN_CORPUS_SPEC_ITEMDESCR_HPP
