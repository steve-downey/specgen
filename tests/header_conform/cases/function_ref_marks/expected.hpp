// tests/header_conform/cases/function_ref_marks/input.hpp        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// A header of [func.wrap.ref] with its members defined after the class: one
// with a docblock of its own, one with a plain comment, one defined in the
// class, and one of the header's own.

namespace std {

template <class Sig>
class function_ref;

template <class R, class... ArgTypes>
class function_ref<R(ArgTypes...)> {
  public:
    // \ref{func.wrap.ref.ctor}, constructors and assignment operators
    template <class F>
    function_ref(F*) noexcept;
    template <class F>
    constexpr function_ref(F&&) noexcept {}

    constexpr function_ref(const function_ref&) noexcept            = default;
    constexpr function_ref& operator=(const function_ref&) noexcept = default;

    // \ref{func.wrap.ref.inv}, invocation
    R operator()(ArgTypes...) const;

    void reset() noexcept;

  private:
    void* bound_entity = nullptr;
};

// \rSec3[func.wrap.ref]{Non-owning wrapper}

// \rSec4[func.wrap.ref.ctor]{Constructors and assignment operators}

//! \effects Initializes `bound-entity` with `f`.
template <class R, class... ArgTypes>
template <class F>
function_ref<R(ArgTypes...)>::function_ref(F*) noexcept {}

// \rSec4[func.wrap.ref.inv]{Invocation}

// Calls through.
//! \asdraft
template <class R, class... ArgTypes>
R function_ref<R(ArgTypes...)>::operator()(ArgTypes...) const {
    return R();
}

template <class R, class... ArgTypes>
void function_ref<R(ArgTypes...)>::reset() noexcept {
    bound_entity = nullptr;
}

// \rSec4[func.wrap.ref.deduct]{Deduction guides}

} // namespace std
