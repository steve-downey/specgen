# CMakeLists.txt                                                   -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

cmake_minimum_required(VERSION 3.30...4.3)

include(infra/cmake/enable-experimental-import-std.cmake)

project(
    beman.specgen
    DESCRIPTION "Standard-library description wording generator"
    LANGUAGES CXX
    VERSION 0.69.5
)

# The language floor is C++26, and the GCC that builds it is 16 (decision
# cxx26-baseline). An older GCC is rejected rather than used: GCC 15 still
# compiles the tree, but it is no lane in CI and nobody fixes what only it
# reports, such as the -Wmaybe-uninitialized it prints for ir.cpp (issue
# #530). The presets name plain `g++`, which on a box with several GCCs may
# be any of them.
if(
    CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
    AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 16
)
    message(
        FATAL_ERROR
        "beman.specgen needs GCC 16 or later; ${CMAKE_CXX_COMPILER} is GCC ${CMAKE_CXX_COMPILER_VERSION}. "
        "In a fresh build directory, add -DCMAKE_TOOLCHAIN_FILE=cmake/gcc-16-toolchain.cmake to the preset, "
        "or run `make TOOLCHAIN=gcc-16`."
    )
endif()

# `specgen --version` identifies both the release and the exact source
# revision. The cache entry is an escape hatch for source archives, which do
# not carry Git metadata; ordinary repository builds derive it afresh whenever
# HEAD or its branch ref moves.
set(BEMAN_SPECGEN_GIT_COMMIT
    ""
    CACHE STRING
    "Git commit to report in specgen --version (derived from the source tree when empty)"
)
if(NOT BEMAN_SPECGEN_GIT_COMMIT)
    find_package(Git QUIET)
    if(Git_FOUND)
        execute_process(
            COMMAND
                "${GIT_EXECUTABLE}" -C "${PROJECT_SOURCE_DIR}" rev-parse
                --show-toplevel
            OUTPUT_VARIABLE _specgen_git_toplevel
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
            RESULT_VARIABLE _specgen_git_toplevel_result
        )
        cmake_path(
            ABSOLUTE_PATH _specgen_git_toplevel
            NORMALIZE
            OUTPUT_VARIABLE _specgen_git_toplevel
        )
        cmake_path(
            ABSOLUTE_PATH PROJECT_SOURCE_DIR
            NORMALIZE
            OUTPUT_VARIABLE _specgen_source_dir
        )
        if(
            _specgen_git_toplevel_result EQUAL 0
            AND _specgen_git_toplevel STREQUAL _specgen_source_dir
        )
            execute_process(
                COMMAND
                    "${GIT_EXECUTABLE}" -C "${PROJECT_SOURCE_DIR}" rev-parse
                    --verify HEAD
                OUTPUT_VARIABLE BEMAN_SPECGEN_GIT_COMMIT
                OUTPUT_STRIP_TRAILING_WHITESPACE
                COMMAND_ERROR_IS_FATAL ANY
            )
            execute_process(
                COMMAND
                    "${GIT_EXECUTABLE}" -C "${PROJECT_SOURCE_DIR}" rev-parse
                    --git-path HEAD
                OUTPUT_VARIABLE _specgen_git_head
                OUTPUT_STRIP_TRAILING_WHITESPACE
                COMMAND_ERROR_IS_FATAL ANY
            )
            execute_process(
                COMMAND
                    "${GIT_EXECUTABLE}" -C "${PROJECT_SOURCE_DIR}" symbolic-ref
                    --quiet HEAD
                OUTPUT_VARIABLE _specgen_git_ref
                OUTPUT_STRIP_TRAILING_WHITESPACE
                ERROR_QUIET
                RESULT_VARIABLE _specgen_git_ref_result
            )
            cmake_path(
                ABSOLUTE_PATH _specgen_git_head
                BASE_DIRECTORY "${PROJECT_SOURCE_DIR}"
                NORMALIZE
            )
            set_property(
                DIRECTORY
                APPEND
                PROPERTY CMAKE_CONFIGURE_DEPENDS "${_specgen_git_head}"
            )
            if(_specgen_git_ref_result EQUAL 0)
                execute_process(
                    COMMAND
                        "${GIT_EXECUTABLE}" -C "${PROJECT_SOURCE_DIR}" rev-parse
                        --git-path "${_specgen_git_ref}"
                    OUTPUT_VARIABLE _specgen_git_ref_path
                    OUTPUT_STRIP_TRAILING_WHITESPACE
                    COMMAND_ERROR_IS_FATAL ANY
                )
                cmake_path(
                    ABSOLUTE_PATH _specgen_git_ref_path
                    BASE_DIRECTORY "${PROJECT_SOURCE_DIR}"
                    NORMALIZE
                )
                set_property(
                    DIRECTORY
                    APPEND
                    PROPERTY CMAKE_CONFIGURE_DEPENDS "${_specgen_git_ref_path}"
                )
            endif()
        endif()
    endif()
    if(NOT BEMAN_SPECGEN_GIT_COMMIT)
        set(BEMAN_SPECGEN_GIT_COMMIT "unknown")
    endif()
endif()
message(
    STATUS
    "beman.specgen: version ${PROJECT_VERSION} (git ${BEMAN_SPECGEN_GIT_COMMIT})"
)

# [CMAKE.SKIP_TESTS]
option(
    BEMAN_SPECGEN_BUILD_TESTS
    "Enable building tests and test infrastructure. Default: ${PROJECT_IS_TOP_LEVEL}. Values: { ON, OFF }."
    ${PROJECT_IS_TOP_LEVEL}
)

# [CMAKE.SKIP_EXAMPLES]
option(
    BEMAN_SPECGEN_BUILD_EXAMPLES
    "Enable building examples. Default: ${PROJECT_IS_TOP_LEVEL}. Values: { ON, OFF }."
    ${PROJECT_IS_TOP_LEVEL}
)

# [CMAKE.SKIP_TOOLS]
option(
    BEMAN_SPECGEN_BUILD_TOOLS
    "Enable building the specgen driver. Default: ${PROJECT_IS_TOP_LEVEL}. Values: { ON, OFF }."
    ${PROJECT_IS_TOP_LEVEL}
)

option(BEMAN_SPECGEN_USE_MODULES "Provide beman.specgen as a C++ module" OFF)

if(BEMAN_SPECGEN_USE_MODULES)
    set(CMAKE_CXX_SCAN_FOR_MODULES ON)
endif()

# Links run in a job pool of their own. A cold build reaches a point where
# nearly every remaining edge is a link -- each test executable against
# libclang-cpp and libLLVM, about 2.3 GB resident under Asan -- and the build
# tool's default -j (cores + 2) starts them all at once: 22 links exhausted a
# 48 GB WSL VM with no swap and took it down. The default is one link per
# 8 GB of physical memory, at least one. Job pools are a Ninja feature; other
# generators ignore them. A parent project that sets CMAKE_JOB_POOL_LINK
# keeps its own pool.
if(PROJECT_IS_TOP_LEVEL AND NOT DEFINED CMAKE_JOB_POOL_LINK)
    cmake_host_system_information(
        RESULT _specgen_memory_mib
        QUERY TOTAL_PHYSICAL_MEMORY
    )
    math(EXPR _specgen_link_jobs "${_specgen_memory_mib} / 8192")
    if(_specgen_link_jobs LESS 1)
        set(_specgen_link_jobs 1)
    endif()
    set(BEMAN_SPECGEN_LINK_JOBS
        ${_specgen_link_jobs}
        CACHE STRING
        "Links the build may run at once (Ninja job pool). Default: one per 8 GB of physical memory."
    )
    if(NOT BEMAN_SPECGEN_LINK_JOBS MATCHES "^[1-9][0-9]*$")
        message(
            FATAL_ERROR
            "BEMAN_SPECGEN_LINK_JOBS must be a positive integer, not '${BEMAN_SPECGEN_LINK_JOBS}'"
        )
    endif()
    set_property(
        GLOBAL
        APPEND
        PROPERTY JOB_POOLS beman_specgen_link=${BEMAN_SPECGEN_LINK_JOBS}
    )
    set(CMAKE_JOB_POOL_LINK beman_specgen_link)
    message(
        STATUS
        "beman.specgen: at most ${BEMAN_SPECGEN_LINK_JOBS} links at once (BEMAN_SPECGEN_LINK_JOBS)"
    )
endif()

configure_file(
    "${PROJECT_SOURCE_DIR}/include/beman/specgen/config_generated.hpp.in"
    "${PROJECT_BINARY_DIR}/include/beman/specgen/config_generated.hpp"
    @ONLY
)

# for find of beman_install_library and configure_build_telemetry
include(infra/cmake/beman-install-library.cmake)
include(infra/cmake/BuildTelemetryConfig.cmake)

# beman.specgen is a compiled library: the specgen core (semantic IR + docblock
# grammar) provides real translation units, so the target is STATIC in every
# configuration. Sources are attached under src/beman/specgen.
add_library(beman.specgen STATIC)
add_library(beman::specgen ALIAS beman.specgen)

target_compile_features(beman.specgen PUBLIC cxx_std_26)

# Vendored recursion verbs (decision subtree-consumption): fold_with/unfold_with
# and the Fix verbs, consumed header-only from the subtree include path, explicit-
# parameter tier only (decision no-typeclass-objects). Taken SYSTEM so -Werror stays meaningful for our
# own code; local edits to vendored files are forbidden (friction is logged in
# include/beman/specgen/foundation/DIVERGENCES.md and pushed upstream instead).
target_include_directories(
    beman.specgen
    SYSTEM
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/vendor/tree_algorithms/include>
)

if(BEMAN_SPECGEN_USE_MODULES)
    target_sources(
        beman.specgen
        PUBLIC
            FILE_SET CXX_MODULES
            FILE_SET HEADERS
                BASE_DIRS
                    "${CMAKE_CURRENT_SOURCE_DIR}/include"
                    "${CMAKE_CURRENT_BINARY_DIR}/include"
    )
    set_target_properties(beman.specgen PROPERTIES CXX_MODULE_STD ON)
else()
    target_sources(
        beman.specgen
        PUBLIC
            FILE_SET HEADERS
                BASE_DIRS
                    "${CMAKE_CURRENT_SOURCE_DIR}/include"
                    "${CMAKE_CURRENT_BINARY_DIR}/include"
    )
endif()

set_target_properties(
    beman.specgen
    PROPERTIES VERIFY_INTERFACE_HEADER_SETS ${PROJECT_IS_TOP_LEVEL}
)

# An enumerator a `switch` leaves out is an error, not a warning that a
# fallback silences (docs/CODING_RULES.md, "No raw switch over an
# enumeration"). Put here, where every build reads it, and not in a
# toolchain file only the Makefile lane reaches. Directory scope: the tests
# directory clears it before it fetches Catch2, which is not ours to police.
add_compile_options(
    "$<$<COMPILE_LANG_AND_ID:CXX,GNU,Clang,AppleClang>:-Werror=switch;-Werror=switch-enum>"
)

add_subdirectory(include/beman/specgen)
add_subdirectory(src/beman/specgen)

beman_install_library(beman.specgen TARGETS beman.specgen)
configure_build_telemetry()

# The Clang front end, required rather than optional (decision llvm-toolchain-pin).
# A distribution LLVM 23 links via shared clang-cpp + LLVM; one with no clang-cpp
# links Clang statically (BEMAN_SPECGEN_LLVM_LINK, src/beman/specgen/frontend).
# ClangConfig pulls in LLVMConfig, so LLVM_INCLUDE_DIRS and CLANG_INCLUDE_DIRS
# are both defined after this. LLVMConfig's transitive FindFFI/FindLibEdit run
# C-compiler probes, so C must be enabled first.
#
# The version request is the point of this block, not decoration. Clang's own
# ClangConfigVersion.cmake accepts only a matching major.minor, and CMake's
# config search globs `lib/cmake/clang*`, so on a box with several LLVMs
# installed side by side an unversioned find_package(Clang) silently takes the
# newest one, which is how a freshly released LLVM breaks the build. That is
# not hypothetical: 23 renamed ASTContext::getRawCommentForDeclNoCache out from
# under frontend.cpp, and the pin is what turned that into a one-line port
# instead of a morning. Asking for the major.minor the front end is written
# against makes the search pick that LLVM and report every rejected candidate
# by version when it is missing. The request outranks a -DClang_DIR= pointing
# at some other version, so moving to a new LLVM is one deliberate flag, not an
# accident of what is installed:
#   -DBEMAN_SPECGEN_LLVM_VERSION=24.1
# and -DClang_DIR=<prefix>/lib/cmake/clang still points at one installed off
# the default search path.
set(BEMAN_SPECGEN_LLVM_VERSION
    "23.1"
    CACHE STRING
    "major.minor of the LLVM/Clang the front end is built against"
)
enable_language(C)
find_package(Clang ${BEMAN_SPECGEN_LLVM_VERSION} REQUIRED CONFIG)
message(STATUS "beman.specgen: Clang front end (LLVM ${LLVM_PACKAGE_VERSION})")

add_subdirectory(src/beman/specgen/frontend)
# The split_inline rewrite, on the front end (docs/plans/split-inline.md).
add_subdirectory(src/beman/specgen/split_inline)

# The clang-tidy checks and the style gates built on them come from the
# algorithms-check subtree (docs/plans/clang-tidy-extraction.md), built
# against the same pinned LLVM (decision llvm-toolchain-pin: the pin covers
# clang-tidy and any plugin built against it). It is lint infrastructure, not
# the driver, so it does not ride BEMAN_SPECGEN_BUILD_TOOLS; and a missing
# clang-tidy or clang-tidy headers does not fail the configure: the gates
# then fail as tests that name what is missing, never a silent green.
set(ALGORITHMS_CHECK_LLVM_VERSION "${BEMAN_SPECGEN_LLVM_VERSION}")
set(ALGORITHMS_CHECK_REQUIRED OFF)
add_subdirectory(vendor/algorithms-check)

if(BEMAN_SPECGEN_BUILD_TOOLS)
    add_subdirectory(tools/specgen)
    add_subdirectory(tools/docblock_census)
endif()

if(BEMAN_SPECGEN_BUILD_TESTS)
    enable_testing()

    # The ratchet on `cursor scan` and `awaiting rewrite` loop markers per
    # file (docs/CODING_RULES.md, "No raw loops"): plain CMake over the
    # sources, so it runs with or without the plugin toolchain.
    algorithms_check_marker_baseline(
        NAME style.marker-baseline
        BASELINE "${PROJECT_SOURCE_DIR}/tools/tidy/marker-baseline.tsv"
        KINDS "cursor scan" "awaiting rewrite"
        GLOBS
            "src/*.cpp"
            "src/*.hpp"
            "include/*.hpp"
            "tools/*.cpp"
            "tools/*.hpp"
            "examples/*.cpp"
            "examples/*.hpp"
    )

    # Every marker in a production file is needed: break them all in a copy
    # and require one finding for each. Registered only where the plugin
    # toolchain is: the release image has none, and runs every test but the
    # style.* gates, whose absence those gates already report.
    get_property(_specgen_tidy GLOBAL PROPERTY ALGORITHMS_CHECK_AVAILABLE)
    if(_specgen_tidy)
        algorithms_check_strip_test(
            NAME tidy.no-raw-loops.strip-markers
            SOURCE "${PROJECT_SOURCE_DIR}/src/beman/specgen/docblock.cpp"
            INCLUDE_DIRS "${PROJECT_SOURCE_DIR}/include"
            STANDARD c++2c
        )
    endif()
    unset(_specgen_tidy)

    add_subdirectory(tests/beman/specgen)
    # Golden and example-rerun cases run through the driver, so they are
    # registered only where it is built. The example parity cases are not: they
    # compare two checked-in files, so they run even with BUILD_TOOLS off.
    if(TARGET specgen)
        add_test(
            NAME driver.version
            COMMAND
                ${CMAKE_COMMAND} "-DDRIVER=$<TARGET_FILE:specgen>"
                "-DEXPECTED_VERSION=${PROJECT_VERSION}"
                "-DEXPECTED_COMMIT=${BEMAN_SPECGEN_GIT_COMMIT}" -P
                "${PROJECT_SOURCE_DIR}/tests/run-version.cmake"
        )
        add_test(
            NAME driver.resource-dir
            COMMAND
                ${CMAKE_COMMAND} "-DDRIVER=$<TARGET_FILE:specgen>"
                "-DHEADER=${PROJECT_SOURCE_DIR}/tests/corpus/spec_builtin_include.hpp"
                "-DWORK_DIR=${PROJECT_BINARY_DIR}/tests/resource-dir" -P
                "${PROJECT_SOURCE_DIR}/tests/run-resource-dir.cmake"
        )
        add_test(
            NAME driver.dump-decls
            COMMAND
                ${CMAKE_COMMAND} "-DDRIVER=$<TARGET_FILE:specgen>"
                "-DHEADER=${PROJECT_SOURCE_DIR}/tests/corpus/spec_widget.hpp"
                "-DWORK_DIR=${PROJECT_BINARY_DIR}/tests/dump-decls" -P
                "${PROJECT_SOURCE_DIR}/tests/run-dump-decls.cmake"
        )
        add_test(
            NAME driver.standard-streams
            COMMAND
                ${CMAKE_COMMAND} "-DDRIVER=$<TARGET_FILE:specgen>"
                "-DIR=${PROJECT_SOURCE_DIR}/tests/golden/widget_skeleton/expected.json"
                "-DWORK_DIR=${PROJECT_BINARY_DIR}/tests/standard-streams" -P
                "${PROJECT_SOURCE_DIR}/tests/run-standard-streams.cmake"
        )
        # The cases of the header commands whose header includes the standard
        # library parse it with the build compiler's own, where that is GCC.
        # Clang's search for a GCC does not reach a toolset under /opt/rh,
        # which is all the release image has, so it is named, as
        # tools/release/smoke.sh names it there.
        set(BEMAN_SPECGEN_TEST_STDLIB_ARG "")
        if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            execute_process(
                COMMAND "${CMAKE_CXX_COMPILER}" -print-libgcc-file-name
                OUTPUT_VARIABLE beman_specgen_libgcc
                OUTPUT_STRIP_TRAILING_WHITESPACE
                RESULT_VARIABLE beman_specgen_libgcc_failed
            )
            if(NOT beman_specgen_libgcc_failed AND beman_specgen_libgcc)
                get_filename_component(
                    beman_specgen_gcc_dir
                    "${beman_specgen_libgcc}"
                    DIRECTORY
                )
                set(BEMAN_SPECGEN_TEST_STDLIB_ARG
                    "--gcc-install-dir=${beman_specgen_gcc_dir}"
                )
            endif()
        endif()
        add_subdirectory(tests/golden)
        add_subdirectory(tests/split_inline)
        add_subdirectory(tests/header_conform)
        add_subdirectory(tests/header_expand)
        add_subdirectory(tests/header_new)
    endif()
    add_subdirectory(tests/examples)
endif()

if(BEMAN_SPECGEN_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

# The clang-tidy style gates (docs/CODING_RULES.md): "no raw loops", "no raw
# switch", and include-what-you-use, as build edges, after every target they
# scan: one clang-tidy per check per TU, scheduled by the build tool like any
# compile. With the tests, each is a ctest case style.<check> that builds its
# target serially, and style.plugin-loads checks the plugin loads. The
# census is built by name (docs/plans/loop-expression-review.md).
set(_specgen_style_tests "")
if(BEMAN_SPECGEN_BUILD_TESTS)
    set(_specgen_style_tests TESTS)
endif()
algorithms_check_style_gates(
    CHECKS
        no-raw-loops=algorithms-no-raw-loops
        no-raw-switch=algorithms-no-raw-switch
        no-raw-link-walk=algorithms-no-raw-link-walk
        no-raw-for-each=algorithms-no-raw-for-each
        no-index-only-iota=algorithms-no-index-only-iota
        no-neighbour-read=algorithms-no-neighbour-read
        no-type-dispatch=algorithms-no-type-dispatch
        no-stream-formatting=algorithms-no-stream-formatting
        include-cleaner=misc-include-cleaner
    HEADER_FILTER "^${PROJECT_SOURCE_DIR}/(include|src|tools|examples)/"
    DEPENDS beman.specgen
    CENSUS_TARGET census
    CENSUS_OUT "${PROJECT_SOURCE_DIR}/docs/plans/loop-expression-census.md"
    CENSUS_SHAPES "${PROJECT_SOURCE_DIR}/docs/plans/loop-expression-shapes.tsv"
    CENSUS_PREAMBLE "${PROJECT_SOURCE_DIR}/tools/tidy/census-preamble.txt"
    ${_specgen_style_tests}
)
unset(_specgen_style_tests)

# Coverage
configure_file("cmake/gcovr.cfg.in" gcovr.cfg @ONLY)

add_custom_target(
    process_coverage
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "Running gcovr to process coverage results"
    COMMAND mkdir -p coverage
    COMMAND gcovr --config gcovr.cfg .
)
