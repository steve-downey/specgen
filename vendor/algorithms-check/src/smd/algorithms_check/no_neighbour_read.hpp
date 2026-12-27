// src/smd/algorithms_check/no_neighbour_read.hpp                   -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef INCLUDED_SMD_ALGORITHMS_CHECK_NO_NEIGHBOUR_READ
#define INCLUDED_SMD_ALGORITHMS_CHECK_NO_NEIGHBOUR_READ

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/ASTMatchers/ASTMatchFinder.h>

#include <llvm/ADT/StringRef.h>

#include <string>

namespace smd::algorithms_check {

// The no-neighbour-read check: an index from `std::views::iota` that reaches
// the element beside its own, `xs[i + 1]` or `xs[i - 1]`, is a window over
// the range spelled by hand. So in a lambda fed from an iota -- handed to a
// call that is also handed a range headed by one, or piped onto such a range
// -- a subscript that is read, at an integer parameter plus or minus a
// literal, is a defect unless its line carries the marker. A write through
// such a subscript is a scatter and is left alone, as is a neighbour read
// indexed by a loop's own variable, which the loop's marker covers, or by
// anything else.
//
// Options:
//   Marker      the marker text; default `substrate generic algorithm`
//   Suggestion  what the finding asks for instead, as a clause
class NoNeighbourReadCheck : public clang::tidy::ClangTidyCheck {
  public:
    NoNeighbourReadCheck(llvm::StringRef name, clang::tidy::ClangTidyContext* context);

    void storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) override;
    void registerMatchers(clang::ast_matchers::MatchFinder* finder) override;
    void check(const clang::ast_matchers::MatchFinder::MatchResult& result) override;

  private:
    std::string d_marker;
    std::string d_suggestion;
};

} // namespace smd::algorithms_check

#endif // INCLUDED_SMD_ALGORITHMS_CHECK_NO_NEIGHBOUR_READ
