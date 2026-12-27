// src/smd/algorithms_check/no_raw_link_walk.hpp                    -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_LINK_WALK
#define INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_LINK_WALK

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/ASTMatchers/ASTMatchFinder.h>

#include <llvm/ADT/StringRef.h>

#include <string>

namespace smd::algorithms_check {

// The no-raw-link-walk check: a loop that follows a link from node to node
// until it runs out is a range of the nodes written by hand, and the question
// the loop asks of the chain (is there one that, which is the last that, do
// this to each) is a named algorithm over that range. The range is written
// once, as a primitive, and every walk is a use of it.
//
// A walk is a `for`, `while` or `do` loop whose condition tests a pointer
// against null, directly or as an operand of `&&`, and which assigns that
// pointer the next node, reached from the pointer itself: `p->next`,
// `p->getParent()`, `parent(p)`, or one of those passed through a call such
// as a cast. Stepping by arithmetic (`p = p + 1`, `++p`) or through a
// standard-library call other than `std::invoke` (`std::next(p)`,
// `std::find(p, ...)`) is a cursor,
// not a link, and is no-raw-loops' business.
//
// The primitive's own loop is exempt when its marker's reason opens with the
// implements kind. A walk marked with any other kind is still reported: the
// rule's point is that a walk is not a kind of loop to be marked but a range
// to be named.
//
// Options:
//   Marker          the marker text; default `substrate generic algorithm`
//   ImplementsKind  the kind that exempts the primitive; default `implements`
//   Suggestion      what the finding asks for instead, as a clause
class NoRawLinkWalkCheck : public clang::tidy::ClangTidyCheck {
  public:
    NoRawLinkWalkCheck(llvm::StringRef name, clang::tidy::ClangTidyContext* context);

    void storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) override;
    void registerMatchers(clang::ast_matchers::MatchFinder* finder) override;
    void check(const clang::ast_matchers::MatchFinder::MatchResult& result) override;

  private:
    std::string d_marker;
    std::string d_implements_kind;
    std::string d_suggestion;
};

} // namespace smd::algorithms_check

#endif // INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_LINK_WALK
