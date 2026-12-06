// tests/corpus/spec_internal_linkage.hpp                           -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A declaration written with internal linkage, `static` at namespace scope or
// in an unnamed namespace, is not specified (issue #494): nothing outside the
// header can name it. Undescribed, it is left out silently; described, the
// description is dropped with a Warning, since only the author knows whether
// the linkage or the description is the mistake.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_INTERNAL_LINKAGE_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_INTERNAL_LINKAGE_HPP

namespace demo {

// \rSec2[demo.syn]{Header \tcode{<demo>} synopsis}
void        exported();
static void internal();
static int  counter = 0;
namespace {
void hidden();
}
/// END [demo.syn]

// \rSec2[demo.fns]{Functions}

//! \effects None.
inline void exported() {}

//! \effects None.
static void internal() {}

namespace {
//! \effects None.
void hidden() {}
} // namespace

} // namespace demo

#endif // BEMAN_SPECGEN_CORPUS_SPEC_INTERNAL_LINKAGE_HPP
