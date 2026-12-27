// src/smd/algorithms_check/no_stream_formatting.hpp                -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef INCLUDED_SMD_ALGORITHMS_CHECK_NO_STREAM_FORMATTING
#define INCLUDED_SMD_ALGORITHMS_CHECK_NO_STREAM_FORMATTING

#include "clang-tidy/ClangTidyCheck.h"
#include "clang-tidy/ClangTidyOptions.h"

#include <clang/ASTMatchers/ASTMatchFinder.h>

#include <llvm/ADT/StringRef.h>

#include <string>

namespace smd::algorithms_check {

// The no-stream-formatting check: a stream moves bytes that are already
// built, and formatting a value is `std::format`'s job. So an insertion into
// a `std::basic_ostream` of anything but text -- a string, a string view, a
// character, an array of or pointer to characters -- or of a stream buffer,
// which is how a file is copied whole, is a defect unless it carries the
// marker. Numbers, a type's own `operator<<`, and manipulators are all
// formatting, and are reported. In a template body, an operand whose type
// depends on a template parameter may yet be text, and is left alone.
//
// Options:
//   Marker      the marker text; default `stream formatting`
//   Suggestion  what the finding asks for instead, as a clause
class NoStreamFormattingCheck : public clang::tidy::ClangTidyCheck {
  public:
    NoStreamFormattingCheck(llvm::StringRef name, clang::tidy::ClangTidyContext* context);

    void storeOptions(clang::tidy::ClangTidyOptions::OptionMap& options) override;
    void registerMatchers(clang::ast_matchers::MatchFinder* finder) override;
    void check(const clang::ast_matchers::MatchFinder::MatchResult& result) override;

  private:
    std::string d_marker;
    std::string d_suggestion;
};

} // namespace smd::algorithms_check

#endif // INCLUDED_SMD_ALGORITHMS_CHECK_NO_STREAM_FORMATTING
