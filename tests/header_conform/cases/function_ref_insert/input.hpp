// tests/header_conform/cases/function_ref_insert/input.hpp       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// A header with the first and the last of [func.wrap.ref]'s constructors and
// assignment operators and none of its invocation: `--insert` writes the
// rest. `constant_wrapper` is declared, as the inserted declarations name it,
// and in a namespace of its own: `--insert` includes <utility>, and a standard
// library that has a `std::constant_wrapper` declares it in its own way.

namespace beman {

template <auto c, class F>
struct constant_wrapper;

template <class Sig>
class function_ref;

template <class R, class... ArgTypes>
class function_ref<R(ArgTypes...)> {
  public:
    template <class F>
    function_ref(F*) noexcept;

    // Not assignable from anything else.
    template <class T>
    function_ref& operator=(T) = delete;

  private:
    void* bound_entity = nullptr;
};

} // namespace beman
