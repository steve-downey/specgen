// tests/header_conform/cases/function_ref_reorder/input.hpp      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// A header of [func.wrap.ref] with its members out of the draft's order:
// the invocation first, with a member of the header's own under it, and the
// constructors and assignment operators backwards.

namespace std {

template <class Sig>
class function_ref;

template <class R, class... ArgTypes>
class function_ref<R(ArgTypes...)> {
  public:
    // Calls through.
    R    operator()(ArgTypes...) const;
    void reset() noexcept;

    // Not assignable from anything else.
    template <class T>
    function_ref& operator=(T) = delete;

    constexpr function_ref& operator=(const function_ref&) noexcept = default;
    constexpr function_ref(const function_ref&) noexcept            = default;
    template <class F>
    constexpr function_ref(F&&) noexcept;
    template <class F>
    function_ref(F*) noexcept;

  private:
    void* bound_entity = nullptr;
};

} // namespace std
