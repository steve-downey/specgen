// src/smd/algorithms_check/no_raw_loops.hpp                        -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_LOOPS
#define INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_LOOPS

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/ASTMatchers/ASTMatchFinder.h>

#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringRef.h>

#include <string>

namespace smd::algorithms_check {

// The no-raw-loops check: every `for`, range-`for`, `while`, and `do` is a
// defect unless it carries the marker on the loop line (trailing-comment
// form) or in the contiguous run of comment lines directly above it (block
// form), and the marker's reason opens with the kind of loop it is. The AST
// supplies the loop sites -- one per template, at the macro *use* for a loop
// a macro produces -- and the raw source buffer supplies the marker.
//
// An unmarked loop that returns an error value from its own function, out of
// its body, stops at its first error, and is reported with the advice for
// that case: a fold that stops at the first error, not a named algorithm in
// general.
//
// Options:
//   Marker          the marker text; default `substrate generic algorithm`
//   Kinds           the `;`-separated kinds a reason opens with; empty means
//                   a marker needs no kind
//   ImplementsKind  the kind that names what the loop implements; default
//                   `implements`
//   ErrorTypes      the `;`-separated class templates whose values are
//                   errors; default `::std::unexpected`
//   ShortCircuitSuggestion
//                   the advice for a loop that stops at its first error
class NoRawLoopsCheck : public clang::tidy::ClangTidyCheck {
  public:
    NoRawLoopsCheck(llvm::StringRef name, clang::tidy::ClangTidyContext* context);

    void storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) override;
    void registerMatchers(clang::ast_matchers::MatchFinder* finder) override;
    void check(const clang::ast_matchers::MatchFinder::MatchResult& result) override;

  private:
    std::string                       d_marker;
    std::string                       d_kinds_option;
    llvm::SmallVector<std::string, 8> d_kinds;
    std::string                       d_implements_kind;
    std::string                       d_error_types_option;
    llvm::SmallVector<std::string, 8> d_error_types;
    std::string                       d_short_circuit_suggestion;
};

} // namespace smd::algorithms_check

#endif // INCLUDED_SMD_ALGORITHMS_CHECK_NO_RAW_LOOPS
