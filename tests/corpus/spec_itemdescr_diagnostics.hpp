// tests/corpus/spec_itemdescr_diagnostics.hpp                      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// What `\itemdescr` refuses, and what a blank line under it makes of it.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_ITEMDESCR_DIAGNOSTICS_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_ITEMDESCR_DIAGNOSTICS_HPP

namespace demo {

//! \itemdescr
//! \remarks Outside every section.

// \rSec3[itemdescr.general]{General}

//! \itemdescr
//! \remarks A blank line under it: a description of its own, and the
//! function below has none.

inline void undocumented() {}

//! \itemdescr
//! \remarks On a declaration.
inline void attached() {}

//! \remarks Not first.
//! \itemdescr

//! \itemdescr
//! \effects-equiv

//! \itemdescr

} // namespace demo

#endif // BEMAN_SPECGEN_CORPUS_SPEC_ITEMDESCR_DIAGNOSTICS_HPP
