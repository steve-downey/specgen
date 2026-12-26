// include/beman/specgen/split_inline/shape.hpp             -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header tidy` -- its oracle (docs/plans/spectidy-specread.md,
// part 3): the set of declarations and each record's layout are the same
// before and after. A header's shape is what a rewrite that only moves text
// must leave alone: every class of the main file with its bases and its
// non-static data members in order, and every function with its type.
// Where a thing is written, and whether a function is defined in its class,
// are not part of it.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_SHAPE_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_SHAPE_HPP

#include <clang/Frontend/ASTUnit.h>

#include <optional>
#include <string>
#include <vector>

namespace beman::specgen::split_inline {

// The shape of the main file of `ast`: one line a class and one a function,
// sorted, each once.
std::vector<std::string> shape(clang::ASTUnit& ast);

// The first line that one of two shapes has and the other lacks, said as
// what was lost or gained; none when they are the same.
std::optional<std::string> shape_difference(const std::vector<std::string>& before,
                                            const std::vector<std::string>& after);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_SHAPE_HPP
