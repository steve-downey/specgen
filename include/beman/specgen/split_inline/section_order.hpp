// include/beman/specgen/split_inline/section_order.hpp     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header tidy` -- the two passes over the `\rSec` sections that
// follow a class (docs/plans/spectidy-specread.md, part 3):
//
//   place_definitions  an out-of-line member definition that sits under
//                      another section than the one its `\ref` group names
//                      goes to the end of its own, which is written after the
//                      last, at the first one's depth, when the class has
//                      sections and none for that group;
//   order_sections     the sections into the order of the class's groups.
//
// The sections of a class are the `// \rSec<n>[stable]{...}` headers between
// its closing brace and the next class, from the first to the last one a
// group of the class names. A section runs to the next header; the last one
// ends with the last of the class's definitions under it, so what follows
// that stays where it is. A section no group names travels with the one
// above it, as a group of an unknown title does in the class body.
//
// A class whose sections hold a preprocessor directive, or one that does not
// close every brace it opens, is left as written; order_sections says so.
//
// Text over a description of where things are, as group_order is.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_SECTION_ORDER_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_SECTION_ORDER_HPP

#include <beman/specgen/split_inline/definition_order.hpp>
#include <beman/specgen/split_inline/group_order.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// The edits that move each of `definitions` to the section its group names.
Rewrite place_definitions(std::string_view                     source,
                          const std::vector<ClassBody>&        classes,
                          const std::vector<MemberDefinition>& definitions);

// The edits that put the sections after each of `classes` into the order of
// its groups, and the classes it refused.
Rewrite order_sections(std::string_view                     source,
                       const std::vector<ClassBody>&        classes,
                       const std::vector<MemberDefinition>& definitions);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_SECTION_ORDER_HPP
