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
    // \ref{func.wrap.ref.ctor}, constructors and assignment operators
    template <class F>
    function_ref(F*) noexcept;
    template <class F>
    constexpr function_ref(F&&) noexcept;
    constexpr function_ref(const function_ref&) noexcept            = default;
    constexpr function_ref& operator=(const function_ref&) noexcept = default;
    // Not assignable from anything else.
    //! \asdraft
    template <class T>
    function_ref& operator=(T) = delete;

    // \ref{func.wrap.ref.inv}, invocation
    // Calls through.
    R    operator()(ArgTypes...) const;
    void reset() noexcept;

  private:
    void* bound_entity = nullptr;
};

// \rSec3[func.wrap.ref]{Non-owning wrapper}

// \rSec4[func.wrap.ref.ctor]{Constructors and assignment operators}

// \rSec4[func.wrap.ref.inv]{Invocation}

// \rSec4[func.wrap.ref.deduct]{Deduction guides}

} // namespace std
