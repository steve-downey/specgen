// src/smd/algorithms_check/module.cpp                              -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The algorithms-check clang-tidy module, loaded into clang-tidy with
// --load. The static registrar below runs at dlopen time and appends this
// module to the same llvm::Registry the built-in modules use, which is why
// this library must never link against libclangTidy.a: that would hand it a
// private copy of the registry, and the checks would register where nobody
// reads. Its only link inputs are its own objects; every undefined symbol
// resolves at load time against the clang-tidy binary that dlopens it, so it
// loads only into the clang-tidy of the LLVM it was built against.
//
// ClangTidyModuleRegistry is declared in ClangTidyModule.h; the separate
// ClangTidyModuleRegistry.h spelling is deprecated in LLVM 22 and removed in
// 24, so only ClangTidyModule.h is included.

#include <smd/algorithms_check/census.hpp>
#include <smd/algorithms_check/no_index_only_iota.hpp>
#include <smd/algorithms_check/no_neighbour_read.hpp>
#include <smd/algorithms_check/no_raw_for_each.hpp>
#include <smd/algorithms_check/no_raw_link_walk.hpp>
#include <smd/algorithms_check/no_raw_loops.hpp>
#include <smd/algorithms_check/no_raw_switch.hpp>
#include <smd/algorithms_check/no_stream_formatting.hpp>
#include <smd/algorithms_check/no_type_dispatch.hpp>

#include "clang-tidy/ClangTidyModule.h"

namespace smd::algorithms_check {
namespace {

class AlgorithmsCheckModule : public clang::tidy::ClangTidyModule {
  public:
    void addCheckFactories(clang::tidy::ClangTidyCheckFactories& factories) override;
};

} // namespace
} // namespace smd::algorithms_check

void smd::algorithms_check::AlgorithmsCheckModule::addCheckFactories(clang::tidy::ClangTidyCheckFactories& factories) {
    factories.registerCheck<NoRawLoopsCheck>("algorithms-no-raw-loops");
    factories.registerCheck<NoRawSwitchCheck>("algorithms-no-raw-switch");
    factories.registerCheck<NoRawLinkWalkCheck>("algorithms-no-raw-link-walk");
    factories.registerCheck<NoStreamFormattingCheck>("algorithms-no-stream-formatting");
    factories.registerCheck<NoTypeDispatchCheck>("algorithms-no-type-dispatch");
    factories.registerCheck<NoIndexOnlyIotaCheck>("algorithms-no-index-only-iota");
    factories.registerCheck<NoNeighbourReadCheck>("algorithms-no-neighbour-read");
    factories.registerCheck<NoRawForEachCheck>("algorithms-no-raw-for-each");
    register_census(factories, "algorithms-census");
}

namespace {

// The registrar object whose constructor performs the registration at
// dlopen time.
const clang::tidy::ClangTidyModuleRegistry::Add<smd::algorithms_check::AlgorithmsCheckModule>
    algorithms_check_registration("algorithms-check-module", "checks that ask for the named algorithm");

} // namespace
