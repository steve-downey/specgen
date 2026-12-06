// src/beman/specgen/frontend/external_ast_source_nonnull.hpp     -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Force-included, by the build, ahead of every translation unit that links
// the front end (issue #462). Never #include it by hand: it works only as the
// translation unit's first inclusion of ExternalASTSource.h, and only the
// build can promise that.
//
// GCC reports -Wnonnull from inside LLVM's own headers when it inlines a
// RecursiveASTVisitor's traversal at -O2 and above: LazyOffsetPtr::get makes
// a pointer-to-member call on an ExternalASTSource* that is null whenever
// there is no PCH or module, which is exactly when the branch is not taken, a
// precondition GCC cannot see through. -isystem does not silence it, because
// the diagnostic comes from the middle end after inlining, not from the
// parse. GCC judges it by where the statement was written, so suppressing it
// around this one header, included first, silences exactly these statements
// and leaves every other line, ours and LLVM's, checked.

#ifndef BEMAN_SPECGEN_FRONTEND_EXTERNAL_AST_SOURCE_NONNULL_HPP
#define BEMAN_SPECGEN_FRONTEND_EXTERNAL_AST_SOURCE_NONNULL_HPP

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnonnull"
#include <clang/AST/ExternalASTSource.h> // IWYU pragma: keep
#pragma GCC diagnostic pop

#endif
