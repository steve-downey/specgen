// src/smd/algorithms_check/no_raw_for_each.hpp                     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_FOR_EACH
#define INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_FOR_EACH

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/ASTMatchers/ASTMatchFinder.h>

#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringRef.h>

#include <string>

namespace smd::algorithms_check {

// The no-raw-for-each check: a `for_each` whose callable returns nothing and
// captures by reference does its work by writing through the capture, which
// is a loop with the loop's own name taken off. It is held to the loop rule:
// a `std::ranges::for_each` or `std::for_each` handed such a lambda --
// written in the call, or held in a variable the call names -- is a defect
// unless it carries the loop marker, and the marker's reason opens with its
// kind, as a loop's does. Capturing `this` counts as capturing by reference.
// A lambda that returns a value, or captures only by copy, is left alone.
//
// Options, read the same way as `algorithms-no-raw-loops` reads its own:
//   Marker          the marker text; default `substrate generic algorithm`
//   Kinds           the `;`-separated kinds a reason opens with
//   ImplementsKind  the kind that names what the loop implements
class NoRawForEachCheck : public clang::tidy::ClangTidyCheck {
  public:
    NoRawForEachCheck(llvm::StringRef name, clang::tidy::ClangTidyContext* context);

    void storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) override;
    void registerMatchers(clang::ast_matchers::MatchFinder* finder) override;
    void check(const clang::ast_matchers::MatchFinder::MatchResult& result) override;

  private:
    std::string                       d_marker;
    std::string                       d_kinds_option;
    llvm::SmallVector<std::string, 8> d_kinds;
    std::string                       d_implements_kind;
};

} // namespace smd::algorithms_check

#endif // INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_FOR_EACH
