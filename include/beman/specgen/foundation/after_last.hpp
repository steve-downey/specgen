// include/beman/specgen/foundation/after_last.hpp                 -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen — the part of a range past its last element satisfying a predicate.

#ifndef BEMAN_SPECGEN_FOUNDATION_AFTER_LAST_HPP
#define BEMAN_SPECGEN_FOUNDATION_AFTER_LAST_HPP

#include <algorithm>
#include <ranges>
#include <utility>

namespace beman::specgen::foundation {

/// The elements of @p range after the last one satisfying @p pred: all of
/// them, when none does.
template <std::ranges::bidirectional_range Range, class Pred>
    requires std::ranges::borrowed_range<Range> && std::ranges::common_range<Range>
constexpr auto after_last(Range&& range, Pred pred) {
    const auto found = std::ranges::find_last_if(range, std::move(pred));
    return std::ranges::subrange(found.empty() ? std::ranges::begin(range) : std::ranges::next(found.begin()),
                                 std::ranges::end(range));
}

} // namespace beman::specgen::foundation

#endif // BEMAN_SPECGEN_FOUNDATION_AFTER_LAST_HPP
