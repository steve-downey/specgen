// include/beman/specgen/foundation/linked.hpp                     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// specgen — the nodes of a linked structure, from one node to the end of its
// links: a declaration's enclosing contexts, a macro's earlier definitions. The
// unfold every such walk spells out by hand.

#ifndef BEMAN_SPECGEN_FOUNDATION_LINKED_HPP
#define BEMAN_SPECGEN_FOUNDATION_LINKED_HPP

#include <functional>
#include <generator>

namespace beman::specgen::foundation {

/// @p first, then @p next of it, and so on, up to the first null pointer.
template <class T, class Next>
std::generator<T*> linked(T* first, Next next) {
    for (T* at = first; at != nullptr; at = std::invoke(next, at)) // substrate generic algorithm: implements linked
        co_yield at;
}

} // namespace beman::specgen::foundation

#endif // BEMAN_SPECGEN_FOUNDATION_LINKED_HPP
