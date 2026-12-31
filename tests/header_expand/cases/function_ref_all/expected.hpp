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
    //! \constraints
    //! \item `@\exposid{is-convertible-from-specialization}@<T>` is `false`,
    //! \item `is_pointer_v<T>` is `false`, and
    //! \item `T` is not a specialization of `constant_wrapper`.
    template <class T>
    function_ref& operator=(T) = delete;

  private:
    void* bound_entity = nullptr;
};

// \rSec3[func.wrap.ref]{Non-owning wrapper}

// \rSec4[func.wrap.ref.ctor]{Constructors and assignment operators}

//! Let `T` be `remove_reference_t<F>`.
//! \constraints
//! \item `remove_cvref_t<F>` is not the same type as `function_ref`,
//! \item `is_member_pointer_v<T>` is `false`, and
//! \item `@\exposid{is-invocable-using}@<@\cv{}@ T&>` is `true`.
//! \effects If `@\exposid{is-convertible-from-specialization}@<remove_cv_t<T>>` is `false`,
//! initializes `@\exposid{bound-entity}@` with `addressof(f)`, and `@\exposid{thunk-ptr}@` with the
//! address of a function `@\placeholder{thunk}@` such that
//! `@\placeholder{thunk}@(@\exposid{bound-entity}@, @\placeholder{call-args}@...)` is
//! expression-equivalent\iref{defns.expression.equivalent} to `invoke_r<R>(static_cast<@\cv{}@
//! T&>(f), @\placeholder{call-args}@...)`. Otherwise, initializes `@\exposid{bound-entity}@` with
//! the value of `f.@\exposid{bound-entity}@` and `@\exposid{thunk-ptr}@` with the value of
//! `f.@\exposid{thunk-ptr}@`.
//! \remarks If `remove_cvref_t<F>` is a specialization of `function_ref`, an implementation may
//! initialize `@\exposid{bound-entity}@` with the value of `f.@\exposid{bound-entity}@` and
//! `@\exposid{thunk-ptr}@` with the value of `f.@\exposid{thunk-ptr}@`.
//! \example
//! \codeblock
//! void f1(std::string);
//! void f2(std::string);
//!
//! function_ref<void(std::string)> r1(&f1);
//! function_ref<void(std::string&&)> r2(r1);
//! r2("");                 // \tcode{f1} is invoked
//! r1 = &f2;
//! r2("");                 // it is unspecified if \tcode{f1} or \tcode{f2} is invoked
//! \endcodeblock
//! \endexample
template <class R, class... ArgTypes>
template <class F>
constexpr function_ref<R(ArgTypes...)>::function_ref(F&&) noexcept {
    std::unreachable();
}

//! \constraints `@\exposid{is-invocable-using}@<const F&>` is `true`.
//! \mandates
//! \item If `is_pointer_v<F> || is_member_pointer_v<F>` is `true`, then `f.value != nullptr` is
//! `true`, and
//! \item if `ArgTypes` is not an empty pack and all types in `remove_cvref_t<ArgTypes>...` satisfy
//! \exposconcept{constexpr-param} then `constant_wrapper<@\placeholder{INVOKE}@(f.value,
//! remove_cvref_t<ArgTypes>::value...)>` is not a valid type.
//! \effects Initializes `@\exposid{bound-entity}@` with a pointer to an unspecified object or null
//! pointer value, and `@\exposid{thunk-ptr}@` with the address of a function
//! `@\placeholder{thunk}@` such that `@\placeholder{thunk}@(@\exposid{bound-entity}@,
//! @\placeholder{call-args}@...)` is expression-equivalent\iref{defns.expression.equivalent} to
//! `invoke_r<R>(f.value, @\placeholder{call-args}@...)`.
template <class R, class... ArgTypes>
template <auto c, class F>
constexpr function_ref<R(ArgTypes...)>::function_ref(constant_wrapper<c, F>) noexcept {
    std::unreachable();
}

//! Let `T` be `remove_reference_t<U>`.
//! \constraints
//! \item `is_rvalue_reference_v<U&&>` is `false`, and
//! \item `@\exposid{is-invocable-using}@<const F&, @\cv{}@ T&>` is `true`.
//! \mandates If `is_pointer_v<F> || is_member_pointer_v<F>` is `true`, then `f.value != nullptr` is
//! `true`.
//! \effects Initializes `@\exposid{bound-entity}@` with `addressof(obj)`, and
//! `@\exposid{thunk-ptr}@` with the address of a function `@\placeholder{thunk}@` such that
//! `@\placeholder{thunk}@(@\exposid{bound-entity}@, @\placeholder{call-args}@...)` is
//! expression-equivalent\iref{defns.expression.equivalent} to `invoke_r<R>(f.value,
//! static_cast<@\cv{}@ T&>(obj), @\placeholder{call-args}@...)`.
template <class R, class... ArgTypes>
template <auto c, class F, class U>
constexpr function_ref<R(ArgTypes...)>::function_ref(constant_wrapper<c, F>, U&&) noexcept {
    std::unreachable();
}

//! \constraints `@\exposid{is-invocable-using}@<const F&, @\cv{}@ T*>` is `true`.
//! \mandates If `is_pointer_v<F> || is_member_pointer_v<F>` is `true`, then `f.value != nullptr` is
//! `true`.
//! \expects If `is_member_pointer_v<F>` is `true`, `obj` is not a null pointer.
//! \effects Initializes `@\exposid{bound-entity}@` with `obj`, and `@\exposid{thunk-ptr}@` with the
//! address of a function `@\placeholder{thunk}@` such that
//! `@\placeholder{thunk}@(@\exposid{bound-entity}@, @\placeholder{call-args}@...)` is
//! expression-equivalent\iref{defns.expression.equivalent} to `invoke_r<R>(f.value, obj,
//! @\placeholder{call-args}@...)`.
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
