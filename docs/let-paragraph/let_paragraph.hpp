// docs/let-paragraph/let_paragraph.hpp                             -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// One member each of three subclauses of the working draft whose description
// opens by naming types: [expected.object.monadic] names one, [format.arg]
// two, and [simd.loadstore], as written here, three. Everything else in the
// classes is left out. The "Let" paragraphs are not written in this file: each
// is derived from the aliases that open a body.

#ifndef BEMAN_SPECGEN_DOCS_LET_PARAGRAPH_HPP
#define BEMAN_SPECGEN_DOCS_LET_PARAGRAPH_HPP

#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <ranges>
#include <type_traits>
#include <utility>

namespace example {

//! \elsewhere
struct unexpect_t {
    explicit unexpect_t() = default;
};

//! \elsewhere
inline constexpr unexpect_t unexpect{};

template <class T, class E>
class expected;

//! \omit
namespace detail {
template <class T>
inline constexpr bool is_expected = false;
template <class T, class E>
inline constexpr bool is_expected<expected<T, E>> = true;
} // namespace detail

//! \elsewhere
template <class T>
class basic_vec;

//! \expos(formattable-with)
template <class T, class Context>
concept formattable_with = requires(T& t, Context& ctx) { ctx.format(t); };

//! \expos(explicitly-convertible-to)
template <class From, class To>
concept explicitly_convertible_to = requires(From from) { static_cast<To>(from); };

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

    //! \elsewhere
    constexpr E& error() & noexcept;

    // \ref{expected.object.monadic}, monadic operations
    template <class F>
        requires std::is_constructible_v<E, E&>
    constexpr auto and_then(F&& f) &;

  private:
    union {
        //! \expos(val)
        T val_;
        //! \expos(unex)
        E unex_;
    };
};

// \rSec3[expected.object.monadic]{Monadic operations}

//! \mandates `U` is a specialization of `expected` and
//! `is_same_v<typename U::error_type, E>` is `true`.
//! \covers detail::is_expected<U>
//! \effects-equiv
template <class T, class E>
template <class F>
    requires std::is_constructible_v<E, E&>
constexpr auto expected<T, E>::and_then(F&& f) & {
    using U = std::remove_cvref_t<std::invoke_result_t<F, decltype((val_))>>;
    static_assert(detail::is_expected<U>);
    static_assert(std::is_same_v<typename U::error_type, E>);
    if (has_value())
        return std::invoke(std::forward<F>(f), val_);
    else
        return U(unexpect, error());
}

// \rSec3[format.arg]{Class template basic_format_arg}

template <class Context>
class handle {
  public:
    template <class T>
    explicit handle(T& val) noexcept;

  private:
    //! \expos(ptr_)
    const void* ptr_;
    //! \expos(format_)
    void (*format_)(Context&, const void*);
};

//! \effects Initializes `ptr_` with `addressof(val)` and `format_` with
//! \codeblock
//! [](Context& ctx, const void* ptr) {
//!   ctx.format(*const_cast<TQ*>(static_cast<const TD*>(ptr)));
//! }
//! \endcodeblock
template <class Context>
template <class T>
handle<Context>::handle(T& val) noexcept : ptr_(std::addressof(val)) {
    using TD = std::remove_const_t<T>;
    using TQ = std::conditional_t<formattable_with<const TD, Context>, const TD, TD>;
    static_assert(formattable_with<TQ, Context>);
    format_ = [](Context& ctx, const void* ptr) { ctx.format(*const_cast<TQ*>(static_cast<const TD*>(ptr))); };
}

// \rSec3[simd.loadstore]{Load and store functions}

//! \returns A `W` object whose element `i` is `static_cast<T>(ranges::data(r)[i])`,
//! for each `i` in the range [`0`, `W::size()`).
template <class V = void, std::ranges::contiguous_range R>
    requires std::ranges::sized_range<R>
constexpr auto unchecked_load(R&& r) {
    using U = std::ranges::range_value_t<R>;
    using W = std::conditional_t<std::is_void_v<V>, basic_vec<U>, V>;
    using T = typename W::value_type;
    static_assert(std::same_as<std::remove_cvref_t<W>, W>);
    static_assert(explicitly_convertible_to<U, T>);
    return W([&](std::size_t i) { return static_cast<T>(std::ranges::data(r)[i]); });
}

} // namespace example

#endif // BEMAN_SPECGEN_DOCS_LET_PARAGRAPH_HPP
