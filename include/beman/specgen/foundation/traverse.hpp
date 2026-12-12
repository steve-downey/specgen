// include/beman/specgen/foundation/traverse.hpp                   -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen — map a fallible step over a range and keep every result, or the first
// failure (decision expected-error-taxonomy). The shape is transpose's
// `traverse`, at std::vector and std::expected; see DIVERGENCES.md.

#ifndef BEMAN_SPECGEN_FOUNDATION_TRAVERSE_HPP
#define BEMAN_SPECGEN_FOUNDATION_TRAVERSE_HPP

#include <expected>
#include <functional>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

namespace beman::specgen::foundation {

/// Applies @p f, returning a @c std::expected<T, E>, to each element of
/// @p range in order. The result is every @c T, in order, or the first error,
/// in which case @p f is called on no later element.
///
/// @c fold_left_short is for a step that consumes what came before it; this is
/// for steps that do not know about each other.
template <std::ranges::input_range Range, class F>
constexpr auto traverse(Range&& range, F f) {
    using effect_type = std::remove_cvref_t<std::invoke_result_t<F&, std::ranges::range_reference_t<Range>>>;
    using result_type = std::expected<std::vector<typename effect_type::value_type>, typename effect_type::error_type>;
    std::vector<typename effect_type::value_type> out;
    for (auto&& element : range) { // substrate generic algorithm: implements traverse
        effect_type step = std::invoke(f, std::forward<decltype(element)>(element));
        if (!step.has_value())
            return result_type(std::unexpected(std::move(step).error()));
        out.push_back(std::move(step).value());
    }
    return result_type(std::move(out));
}

} // namespace beman::specgen::foundation

#endif // BEMAN_SPECGEN_FOUNDATION_TRAVERSE_HPP
