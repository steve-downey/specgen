// src/smd/algorithms_check/no_index_only_iota.hpp                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef INCLUDED_SMD_ALGORITHMS_CHECK_NO_INDEX_ONLY_IOTA
#define INCLUDED_SMD_ALGORITHMS_CHECK_NO_INDEX_ONLY_IOTA

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/ASTMatchers/ASTMatchFinder.h>

#include <llvm/ADT/StringRef.h>

#include <string>

namespace smd::algorithms_check {

// The no-index-only-iota check: a range of indices whose every index is used
// only to read an element, and then dropped, is the range of those elements
// in disguise. So `std::views::iota` piped into, or handed to,
// `std::views::transform`, or handed to `std::ranges::for_each`, is a
// defect when the lambda's one integer parameter is used only as a plain
// subscript that is read, unless the line carries the marker. An index that
// is kept (a filter or a search over indices yields indices), written
// through, offset, or used in any other way is the result or a position in
// its own right, and is left alone.
//
// Options:
//   Marker      the marker text; default `substrate generic algorithm`
//   Suggestion  what the finding asks for instead, as a clause
class NoIndexOnlyIotaCheck : public clang::tidy::ClangTidyCheck {
  public:
    NoIndexOnlyIotaCheck(llvm::StringRef name, clang::tidy::ClangTidyContext* context);

    void storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) override;
    void registerMatchers(clang::ast_matchers::MatchFinder* finder) override;
    void check(const clang::ast_matchers::MatchFinder::MatchResult& result) override;

  private:
    std::string d_marker;
    std::string d_suggestion;
};

} // namespace smd::algorithms_check

#endif // INCLUDED_SMD_ALGORITHMS_CHECK_NO_INDEX_ONLY_IOTA
