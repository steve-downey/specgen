// src/smd/algorithms_check/no_type_dispatch.hpp                    -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef INCLUDED_SMD_ALGORITHMS_CHECK_NO_TYPE_DISPATCH
#define INCLUDED_SMD_ALGORITHMS_CHECK_NO_TYPE_DISPATCH

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/ASTMatchers/ASTMatchFinder.h>

#include <llvm/ADT/StringRef.h>

#include <string>

namespace smd::algorithms_check {

// The no-type-dispatch check: a visitor that is one generic lambda, with an
// `if constexpr` chain over the type of what it was handed, falls through
// silently on an alternative it does not name. An overload set, one case per
// alternative, makes the missing case a compile error. So in a generic
// lambda passed to `std::visit` or `std::variant::visit` -- written in the
// call, or held in a variable the call names -- an `if constexpr` whose
// condition refers to the lambda's own parameter or template parameter is a
// defect unless it carries the marker. An `if constexpr` on an enclosing
// template's parameter is not dispatch over the alternatives, and is left
// alone. A chain is reported once, at its first `if`.
//
// Options:
//   Marker          the marker text; default `type dispatch`
//   Suggestion      what the finding asks for instead, as a clause
//   VisitFunctions  the `;`-separated functions that visit; default
//                   `::std::visit`
class NoTypeDispatchCheck : public clang::tidy::ClangTidyCheck {
  public:
    NoTypeDispatchCheck(llvm::StringRef name, clang::tidy::ClangTidyContext* context);

    void storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) override;
    void registerMatchers(clang::ast_matchers::MatchFinder* finder) override;
    void check(const clang::ast_matchers::MatchFinder::MatchResult& result) override;

  private:
    std::string d_marker;
    std::string d_suggestion;
    std::string d_visit_functions;
};

} // namespace smd::algorithms_check

#endif // INCLUDED_SMD_ALGORITHMS_CHECK_NO_TYPE_DISPATCH
