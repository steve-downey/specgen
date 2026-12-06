// tests/corpus/spec_specified_macro_diagnostics.hpp                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// What a `//! \specified` docblock on a `#define` may not be (issue #494): a
// macro has no wording of its own, so a docblock that says anything else is
// an Error, and one that says `\specified` and more is an Error whose macro
// is still shown. A specified macro outside every header synopsis region is
// shown nowhere, a Warning. A `//` comment above a macro is no marker, and a
// docblock with a blank line before the macro is not the macro's.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_SPECIFIED_MACRO_DIAGNOSTICS_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_SPECIFIED_MACRO_DIAGNOSTICS_HPP

//! \specified
#define DEMO_OUTSIDE 1

// \rSec2[demo.syn]{Header \tcode{<demo>} synopsis}

//! \specified
#define DEMO_SHOWN 1

//! \specified
//! \effects None.
#define DEMO_SAID_MORE 2

//! \effects None.
#define DEMO_DESCRIBED 3

// \specified
#define DEMO_PLAIN_COMMENT 4

namespace demo {
void f();
} // namespace demo

/// END [demo.syn]

#endif // BEMAN_SPECGEN_CORPUS_SPEC_SPECIFIED_MACRO_DIAGNOSTICS_HPP
