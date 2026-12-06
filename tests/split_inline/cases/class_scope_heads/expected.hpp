// tests/split_inline/cases/class_scope_heads/input.hpp            -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A member template's own head moves before the qualified declarator-id, out
// of the class's scope (issue #547). The class's own name in it, bare, is the
// injected class name in the class and the template outside it, so it is
// written as the class's template-id; that matches for a class template. For
// a partial specialization Clang does not match it, and a member of the class
// named in the head has no spelling out of line that matches, so those two
// stay in the class.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_CLASS_SCOPE_HEADS_INPUT_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_CLASS_SCOPE_HEADS_INPUT_HPP

namespace demo {

template <class A, class B>
inline constexpr bool same = false;
template <class A>
inline constexpr bool same<A, A> = true;

template <class T>
class holder {
  public:
    template <class F>
        requires(!same<F, holder>)
    explicit holder(F&&);

    template <class F>
    static constexpr bool fits = sizeof(F) <= sizeof(T);

    template <class F>
        requires fits<F>
    void store(F&&) {}
};

template <class T>
template <class F>
    requires(!same<F, holder<T>>)
holder<T>::holder(F&&) {}

template <class... S>
class wrapper;

template <class R, class... A>
class wrapper<R(A...)> {
  public:
    template <class F>
        requires(!same<F, wrapper>)
    wrapper(F&&) {}

    R call(A...) const;
};

template <class R, class... A>
R wrapper<R(A...)>::call(A...) const {
    return R();
}

} // namespace demo

#endif // BEMAN_SPECGEN_SPLIT_INLINE_CLASS_SCOPE_HEADS_INPUT_HPP
