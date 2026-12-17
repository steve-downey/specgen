// src/smd/algorithms_check/no_raw_switch.hpp                       -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_SWITCH
#define INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_SWITCH

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/ASTMatchers/ASTMatchFinder.h>

#include <llvm/ADT/StringRef.h>

#include <string>

namespace smd::algorithms_check {

// The no-raw-switch check: a `switch` whose condition has enumeration type
// is a defect unless it carries the marker. An enumeration is a sum type,
// and an exhaustive table or match over its enumerators is its eliminator: a
// case missing from either fails to compile, where `-Wswitch` is a warning
// that a fallback `return` or a `default:` silences. A `switch` over a
// `char` or an `int` is not an enumeration's and is outside the rule by
// construction.
//
// Options:
//   Marker      the marker text; default `enumeration eliminator`
//   Suggestion  what the finding asks for instead, as a clause
class NoRawSwitchCheck : public clang::tidy::ClangTidyCheck {
  public:
    NoRawSwitchCheck(llvm::StringRef name, clang::tidy::ClangTidyContext* context);

    void storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) override;
    void registerMatchers(clang::ast_matchers::MatchFinder* finder) override;
    void check(const clang::ast_matchers::MatchFinder::MatchResult& result) override;

  private:
    std::string d_marker;
    std::string d_suggestion;
};

} // namespace smd::algorithms_check

#endif // INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_SWITCH
