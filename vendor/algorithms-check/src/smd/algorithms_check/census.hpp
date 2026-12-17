// src/smd/algorithms_check/census.hpp                             -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#ifndef INCLUDED_SMD_ALGORITHMS_CHECK_CENSUS
#define INCLUDED_SMD_ALGORITHMS_CHECK_CENSUS

#include "clang-tidy/ClangTidyModule.h"

#include <llvm/ADT/StringRef.h>

namespace smd::algorithms_check {

// Register the report-only loop-expression census under `name`. The check
// itself stays private to census.cpp; nothing but the module names it.
void register_census(clang::tidy::ClangTidyCheckFactories& factories, llvm::StringRef name);

} // namespace smd::algorithms_check

#endif // INCLUDED_SMD_ALGORITHMS_CHECK_CENSUS
