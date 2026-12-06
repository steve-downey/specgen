// include/beman/specgen/frontend/declaration_trace.hpp           -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// What the front end was doing, and to which declaration, for a crash report
// (issue #485). A DeclarationTrace lives on the stack for as long as the work
// on one declaration does; if specgen crashes meanwhile, LLVM's crash handler
// prints every live one, outermost first, as
//
//   0.  <header.hpp>:75:7: classifying 'census::members'
//   1.  <header.hpp>:75:7: extracting the synopsis of 'census::members'
//   2.  <header.hpp>:89:16: placing in its class synopsis 'census::members::scoped'
//
// which is enough to cut a header down to a reproduction. Printing it is
// switched on by install_crash_handler.

#ifndef BEMAN_SPECGEN_FRONTEND_DECLARATION_TRACE_HPP
#define BEMAN_SPECGEN_FRONTEND_DECLARATION_TRACE_HPP

#include <llvm/Support/PrettyStackTrace.h>

namespace clang {
class Decl;
class SourceManager;
} // namespace clang
namespace llvm {
class raw_ostream;
} // namespace llvm

namespace beman::specgen::frontend {

class DeclarationTrace final : public llvm::PrettyStackTraceEntry {
  public:
    // `doing` is a string literal, as "classifying"; `decl` may be null, and
    // then only `doing` is printed.
    DeclarationTrace(const char* doing, const clang::Decl* decl, const clang::SourceManager& sm);

    DeclarationTrace(const DeclarationTrace&)            = delete;
    DeclarationTrace& operator=(const DeclarationTrace&) = delete;
    DeclarationTrace(DeclarationTrace&&)                 = delete;
    DeclarationTrace& operator=(DeclarationTrace&&)      = delete;
    ~DeclarationTrace() override                         = default;

    void print(llvm::raw_ostream& os) const override;

  private:
    const char*                 doing_;
    const clang::Decl*          decl_;
    const clang::SourceManager& sm_;
};

} // namespace beman::specgen::frontend

#endif // BEMAN_SPECGEN_FRONTEND_DECLARATION_TRACE_HPP
