// tests/corpus/spec_implementation_record.hpp                     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A class defined in an unmarked nested namespace renders where the namespace
// flattens to, as a public name of the one enclosing it (issue #482). A use
// inside the namespace writes no qualifier, so the qualifier half of the
// leakage check never sees it; the front end records the name, and the
// validator reports it wherever it renders unqualified: in its own synopsis,
// and in the exposition-only alias that names it. This header's standing
// finding is `unwrap`'s, pinned by `implementation_record_validate`.
//
// Not reported: the classes in the same namespace that are `\expos`, `\omit`
// or documented; and, undocumented as `unwrap` is, a class in a `\specified`
// namespace, which renders inside it, and one in an unmarked inline namespace,
// whose names are its parent's already.
//
// Self-contained (no #includes), so it parses standalone under -std=c++2c.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_IMPLEMENTATION_RECORD_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_IMPLEMENTATION_RECORD_HPP

namespace demo {
namespace detail {

template <class T>
struct unwrap {
    using type = T;
};

//! \expos
struct marked {};

//! \omit
struct omitted {};

//! \remarks A documented helper is specified, wherever it is declared.
struct documented {};

//! \expos
template <class T>
using unwrapped_t = typename unwrap<T>::type;

} // namespace detail

//! \specified
namespace views {
struct view {};
} // namespace views

inline namespace v1 {
struct versioned {};
} // namespace v1

//! \returns `x`.
template <class T>
detail::unwrapped_t<T> pass(T x) {
    return x;
}

} // namespace demo

#endif // BEMAN_SPECGEN_CORPUS_SPEC_IMPLEMENTATION_RECORD_HPP
