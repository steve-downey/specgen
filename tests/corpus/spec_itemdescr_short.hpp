// tests/corpus/spec_itemdescr_short.hpp                            -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// One description with no declaration where the section of the made-up [gad]
// of standard-slices/bare.itemdescr.slice has two: the draft's second is in
// neither, which `--inherit-draft` warns of.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_ITEMDESCR_SHORT_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_ITEMDESCR_SHORT_HPP

namespace demo {

class gadget {
  public:
    // \ref{gad.ctor}, constructors
    gadget();
    explicit gadget(int n);
};

// \rSec3[gad.ctor]{Constructors}

//! \itemdescr
//! \asdraft

//! \asdraft
inline gadget::gadget() {}

//! \asdraft
inline gadget::gadget(int) {}

} // namespace demo

#endif // BEMAN_SPECGEN_CORPUS_SPEC_ITEMDESCR_SHORT_HPP
