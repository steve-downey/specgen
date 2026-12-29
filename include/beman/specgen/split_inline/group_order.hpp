// include/beman/specgen/split_inline/group_order.hpp     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// `specgen header tidy` -- the pass that puts the `\ref` groups of a class
// body into the order the Standard's synopses keep
// (docs/plans/spectidy-specread.md, part 3). The order is synopsis_order's
// table, the one the validator's Note reads.
//
// A group is a `// \ref{stable}, title` comment line and the lines under it,
// up to the next group's heading, an access specifier, or the end of the
// class. A group moves whole, and only among the groups between the same two
// access specifiers, so no member changes its access. A group whose title the
// table does not know travels with the group above it; ones above the first
// known group stay where they are. A class is left as written, with a
// refusal, when ordering its groups would change the order of its non-static
// data members, which is their initialization order and the class's layout,
// or when a preprocessor directive stands among the groups.
//
// The pass is text over a description of where the classes are, so that it
// can be tested without Clang; class_bodies is the half that reaches it.

#ifndef BEMAN_SPECGEN_SPLIT_INLINE_GROUP_ORDER_HPP
#define BEMAN_SPECGEN_SPLIT_INLINE_GROUP_ORDER_HPP

#include <beman/specgen/split_inline/edits.hpp>
#include <beman/specgen/split_inline/rewrite.hpp>

#include <clang/Frontend/ASTUnit.h>

#include <string>
#include <string_view>
#include <vector>

namespace beman::specgen::split_inline {

// A class definition of the main file, by byte offsets into it.
struct ClassBody {
    std::string            name;
    unsigned               line  = 0;          // of the class's name, for a refusal
    unsigned               begin = 0;          // just past the opening brace
    unsigned               end   = 0;          // the closing brace
    std::vector<unsigned>  fields;             // its own non-static data members, in order
    std::vector<unsigned>  functions;          // where each member function it declares, friends included, begins
    std::vector<unsigned>  function_ends = {}; // and where the last token of each begins
    std::vector<ClassBody> nested;             // the classes defined directly in it, in order
};

// The outermost class definitions of the main file of `ast`, each with the
// classes nested in it.
std::vector<ClassBody> class_bodies(clang::ASTUnit& ast);

// The edits that order the groups of `classes` in `source`, the classes it
// refused, and in `moved` how many groups change place.
Rewrite order_groups(std::string_view source, const std::vector<ClassBody>& classes);

} // namespace beman::specgen::split_inline

#endif // BEMAN_SPECGEN_SPLIT_INLINE_GROUP_ORDER_HPP
