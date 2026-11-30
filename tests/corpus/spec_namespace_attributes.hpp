// tests/corpus/spec_namespace_attributes.hpp                        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Attributes written before a namespace-scope declaration (issue #492). Clang
// starts such a declaration's range after its attribute-specifier-seq, so the
// header synopsis line and the item declaration, both taken from that range,
// lost `[[nodiscard]]` and `[[noreturn]]`, which a class member kept.
//
// Each shape the specifier sequence can take is here: two specifiers, two
// attributes in one, an attribute with an argument, a variable's, and one
// written only on the definition. Two are controls. `after_template_head`'s
// attribute follows the template head and was always inside the range.
// `defined_later`'s definition inherits `[[maybe_unused]]` from the
// declaration; the attribute is written there, and the item declaration takes
// it from there and does not reach back for it from the definition.
//
// Still dropped: an attribute spelled through a macro (`through_a_macro`).
//
// Self-contained (no #includes), so it parses standalone under -std=c++2c.

#ifndef BEMAN_SPECGEN_CORPUS_SPEC_NAMESPACE_ATTRIBUTES_HPP
#define BEMAN_SPECGEN_CORPUS_SPEC_NAMESPACE_ATTRIBUTES_HPP

// \rSec2[a.syn]{Header `<a>` synopsis}

#define A_NODISCARD [[nodiscard]]

namespace a {
// \ref{a.fns}, functions
[[nodiscard]] [[deprecated]] int               two_specifiers();
[[nodiscard, deprecated("with a reason")]] int one_specifier_two_attributes();
[[nodiscard("because")]] int                   with_argument();
template <class T>
[[nodiscard]] T                     after_template_head(T);
A_NODISCARD int                     through_a_macro();
int                                 plain();
[[deprecated]] inline constexpr int variable = 1;
[[maybe_unused]] void               defined_later();
} // namespace a

/// END [a.syn]

// \rSec2[a.fns]{Functions}

namespace a {
//! \returns Zero.
inline int two_specifiers() { return 0; }
//! \returns Zero.
inline int one_specifier_two_attributes() { return 0; }
//! \returns Zero.
inline int with_argument() { return 0; }
//! \returns `t`.
template <class T>
T after_template_head(T t) {
    return t;
}
//! \returns Zero.
inline int through_a_macro() { return 0; }
//! \returns Zero.
inline int plain() { return 0; }
//! \effects None.
inline void defined_later() {}
//! \returns Zero.
[[nodiscard]] inline int only_on_the_definition() { return 0; }
} // namespace a

#endif // BEMAN_SPECGEN_CORPUS_SPEC_NAMESPACE_ATTRIBUTES_HPP
