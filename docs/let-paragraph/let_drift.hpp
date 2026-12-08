// docs/let-paragraph/let_drift.hpp                                 -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A "Let" written by hand that no longer says what the code does. The sentence
// was right for the `&` overload of and_then and was carried to the `const &`
// overload, whose alias names `const T&`.

#ifndef BEMAN_SPECGEN_DOCS_LET_DRIFT_HPP
#define BEMAN_SPECGEN_DOCS_LET_DRIFT_HPP

#include <functional>
#include <type_traits>
#include <utility>

namespace example {

//! \elsewhere
struct unexpect_t {
    explicit unexpect_t() = default;
};

//! \elsewhere
inline constexpr unexpect_t unexpect{};

// \rSec3[expected.object.general]{General}

template <class T, class E>
class expected {
  public:
    //! \omit
    template <class... Args>
    constexpr explicit expected(unexpect_t, Args&&... args);

    //! \elsewhere
    constexpr bool has_value() const noexcept;

    //! \elsewhere
    constexpr const E& error() const& noexcept;

    // \ref{expected.object.monadic}, monadic operations
    template <class F>
    constexpr auto and_then(F&& f) const&;

  private:
    union {
        //! \expos(val)
        T val_;
        //! \expos(unex)
        E unex_;
    };
};

// \rSec3[expected.object.monadic]{Monadic operations}

//! Let `U` be `remove_cvref_t<invoke_result_t<F, T&>>`.
//! \effects-equiv
template <class T, class E>
template <class F>
constexpr auto expected<T, E>::and_then(F&& f) const& {
    using U = std::remove_cvref_t<std::invoke_result_t<F, const T&>>;
    static_assert(std::is_same_v<typename U::error_type, E>);
    if (has_value())
        return std::invoke(std::forward<F>(f), val_);
    else
        return U(unexpect, error());
}

} // namespace example

#endif // BEMAN_SPECGEN_DOCS_LET_DRIFT_HPP
