// tests/corpus/spec_constant_when.hpp                            -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// An authored `\constantwhen` is the Constant When element of
// [structure.specifications], which stands after Mandates and before
// Preconditions (issue #566).

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_CONSTANT_WHEN_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_CONSTANT_WHEN_HPP

namespace demo {

// \rSec2[demo.cast]{Function template \tcode{reinterpret_bits}}

//! \mandates `sizeof(To) == sizeof(From)` is `true`.
//! \constantwhen `To`, `From`, and the types of all subobjects of `To` and
//! `From` are not union types.
//! \returns An object of type `To` with the value representation of `from`.
template <class To, class From>
constexpr To reinterpret_bits(const From& from) noexcept {
    return __builtin_bit_cast(To, from);
}

} // namespace demo

#endif // BEMAN_SPECGEN_CORPUS_SPEC_CONSTANT_WHEN_HPP
