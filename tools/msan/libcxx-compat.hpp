// tools/msan/libcxx-compat.hpp                                      -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// What specgen uses of the C++26 library that libc++ 23 does not have yet,
// force-included by cmake/clang-23-msan-toolchain.cmake and by nothing else.
// std::generator is beside it, in include/generator.
// Only as much of each facility as specgen's own uses need. Adding names to
// std is not something a shipped header may do; this one is never shipped.

#ifndef BEMAN_SPECGEN_TOOLS_MSAN_LIBCXX_COMPAT_HPP
#define BEMAN_SPECGEN_TOOLS_MSAN_LIBCXX_COMPAT_HPP

#if __cplusplus > 202302L // CMake probes the compiler in older modes

    #include <functional> // a test relies on getting this transitively
    #include <ranges>
    #include <tuple>
    #include <vector>
    #include <version>

    #ifndef __cpp_lib_ranges_cartesian_product
namespace std::ranges::views {

// Two ranges, materialized. The elements are tuples of the ranges' reference
// types, so the ranges must outlive the result, as they must for the view.
inline constexpr auto cartesian_product = []<class A, class B>(A&& a, B&& b) {
    vector<tuple<range_reference_t<A>, range_reference_t<B>>> pairs;
    for (auto&& x : a) {
        for (auto&& y : b) {
            pairs.emplace_back(x, y);
        }
    }
    return pairs;
};

} // namespace std::ranges::views
    #endif // __cpp_lib_ranges_cartesian_product

#endif // __cplusplus

#endif // BEMAN_SPECGEN_TOOLS_MSAN_LIBCXX_COMPAT_HPP
