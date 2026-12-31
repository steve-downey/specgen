// tests/header_conform/cases/function_ref_insert/input.hpp       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// A header with the first and the last of [func.wrap.ref]'s constructors and
// assignment operators and none of its invocation: `--insert` writes the
// rest. `constant_wrapper` is declared, as the inserted declarations name it,
// and in a namespace of its own: `--insert` includes <utility>, and a standard
// library that has a `std::constant_wrapper` declares it in its own way.

#include <utility>

namespace beman {

template <auto c, class F>
struct constant_wrapper;

template <class Sig>
class function_ref;

template <class R, class... ArgTypes>
class function_ref<R(ArgTypes...)> {
  public:
    // \ref{func.wrap.ref.ctor}, constructors and assignment operators
    template <class F>
    function_ref(F*) noexcept;
    template <class F>
    constexpr function_ref(F&&) noexcept;
    template <auto c, class F>
    constexpr function_ref(constant_wrapper<c, F>) noexcept;
    template <auto c, class F, class U>
    constexpr function_ref(constant_wrapper<c, F>, U&&) noexcept;
    constexpr function_ref(const function_ref&) noexcept            = default;
    constexpr function_ref& operator=(const function_ref&) noexcept = default;

    // Not assignable from anything else.
    //! \asdraft
    template <class T>
    function_ref& operator=(T) = delete;

  private:
    void* bound_entity = nullptr;
};

// \rSec3[func.wrap.ref]{Non-owning wrapper}

// \rSec4[func.wrap.ref.ctor]{Constructors and assignment operators}

//! \asdraft
template <class R, class... ArgTypes>
template <class F>
constexpr function_ref<R(ArgTypes...)>::function_ref(F&&) noexcept {
    std::unreachable();
}

//! \asdraft
template <class R, class... ArgTypes>
template <auto c, class F>
constexpr function_ref<R(ArgTypes...)>::function_ref(constant_wrapper<c, F>) noexcept {
    std::unreachable();
}

//! \asdraft
template <class R, class... ArgTypes>
template <auto c, class F, class U>
constexpr function_ref<R(ArgTypes...)>::function_ref(constant_wrapper<c, F>, U&&) noexcept {
    std::unreachable();
}

//! \asdraft
//! \verbatim-itemdecl
//! template<auto c, class F, class T>
//!   constexpr function_ref(constant_wrapper<c, F> f, @\cv{}@ T* obj) noexcept;

// \rSec4[func.wrap.ref.inv]{Invocation}

//! \effects Equivalent to: `return @\exposid{thunk-ptr}@(@\exposid{bound-entity}@,
//! std::forward<ArgTypes>(args)...);`
//! \verbatim-itemdecl
//! R operator()(ArgTypes... args) const noexcept(@\placeholder{noex}@);

// \rSec4[func.wrap.ref.deduct]{Deduction guides}

} // namespace beman
