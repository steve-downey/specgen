# CMakeLists.txt                                                   -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

cmake_minimum_required(VERSION 3.28...4.3)

# C is enabled because LLVMConfig's transitive FindFFI and FindLibEdit run C
# compiler probes.
project(
    algorithms_check
    VERSION 0.1.0
    DESCRIPTION "clang-tidy checks that ask for the named algorithm"
    LANGUAGES C CXX
)

# Taken with add_subdirectory, the project builds the plugin and defines the
# package's functions (cmake/algorithms-check.cmake) for its parent; its own
# tests are built only when it is the top-level project.
if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
    # The style gates read the compile database (cmake/scope.cmake).
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
endif()

# Whether a missing toolchain fails the configure. A project that would
# rather configure without the checks turns this off: the style gates then
# exist as failing tests that name what is missing, never a silent green.
option(
    ALGORITHMS_CHECK_REQUIRED
    "Fail the configure when the plugin cannot be built or loaded"
    ON
)

# A plugin already built, used instead of building one: the same LLVM and
# the same configure checks apply.
set(ALGORITHMS_CHECK_PLUGIN
    ""
    CACHE FILEPATH
    "An algorithms-check plugin already built, used instead of building one"
)

set(_algorithms_check_missing "")

# The LLVM the checks are built against. A plugin loads only into the
# clang-tidy of the LLVM whose headers it was compiled with, so the version
# is a request, not a floor: Clang's own ClangConfigVersion.cmake accepts
# only a matching major.minor, and the search reports every rejected
# candidate by version when it is missing. Moving to a new LLVM is one
# deliberate flag:
#   -DALGORITHMS_CHECK_LLVM_VERSION=24.1
# and -DClang_DIR=<prefix>/lib/cmake/clang still points at one installed off
# the default search path.
set(ALGORITHMS_CHECK_LLVM_VERSION
    "23.1"
    CACHE STRING
    "major.minor of the LLVM/Clang the checks are built against"
)
if(ALGORITHMS_CHECK_REQUIRED)
    find_package(Clang ${ALGORITHMS_CHECK_LLVM_VERSION} REQUIRED CONFIG)
else()
    find_package(Clang ${ALGORITHMS_CHECK_LLVM_VERSION} QUIET CONFIG)
endif()
if(Clang_FOUND)
    message(STATUS "algorithms-check: LLVM ${LLVM_PACKAGE_VERSION}")
else()
    list(
        APPEND _algorithms_check_missing
        "Clang ${ALGORITHMS_CHECK_LLVM_VERSION}"
    )
endif()

# The clang-tidy that loads the plugin, from the same LLVM unless named: the
# Makefile names it with CLANG_TIDY. Whichever it is, its major must be the
# one the plugin is built against.
find_program(
    ALGORITHMS_CHECK_CLANG_TIDY
    clang-tidy
    PATHS ${LLVM_TOOLS_BINARY_DIR}
    NO_DEFAULT_PATH
)
if(NOT ALGORITHMS_CHECK_CLANG_TIDY)
    list(
        APPEND _algorithms_check_missing
        "clang-tidy in ${LLVM_TOOLS_BINARY_DIR} (name one with -DALGORITHMS_CHECK_CLANG_TIDY=)"
    )
elseif(Clang_FOUND)
    execute_process(
        COMMAND ${ALGORITHMS_CHECK_CLANG_TIDY} --version
        OUTPUT_VARIABLE _tidy_version
        RESULT_VARIABLE _tidy_status
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    # The version may be on any line: a release build opens with
    # "LLVM (http://llvm.org/):" and a distribution's with its own name.
    string(REGEX REPLACE "[ \n]+" " " _tidy_said "${_tidy_version}")
    if(
        NOT _tidy_status EQUAL 0
        OR NOT _tidy_version MATCHES "version ${LLVM_VERSION_MAJOR}\\."
    )
        list(
            APPEND _algorithms_check_missing
            "clang-tidy ${LLVM_VERSION_MAJOR}: ${ALGORITHMS_CHECK_CLANG_TIDY} says ${_tidy_said}"
        )
    endif()
    unset(_tidy_version)
    unset(_tidy_said)
    unset(_tidy_status)
endif()

# The clang-tidy headers come from clang-tools-extra, which some
# distributions package apart from Clang's own.
find_path(
    ALGORITHMS_CHECK_CLANG_TIDY_INCLUDE_DIR
    clang-tidy/ClangTidyCheck.h
    PATHS ${CLANG_INCLUDE_DIRS}
    NO_DEFAULT_PATH
)
if(NOT ALGORITHMS_CHECK_PLUGIN AND NOT ALGORITHMS_CHECK_CLANG_TIDY_INCLUDE_DIR)
    list(
        APPEND _algorithms_check_missing
        "clang-tidy/ClangTidyCheck.h under '${CLANG_INCLUDE_DIRS}' (install clang-tools-extra's headers)"
    )
endif()

# The C++ runtime the plugin needs at load time. A plugin compiled by a
# newer GCC than the one clang-tidy was built with needs a newer libstdc++
# than the loader finds by default (GLIBCXX_3.4.36 for GCC 16 under a
# distribution's clang-tidy-23), and fails to load with a symbol-version
# error. Every edge that runs clang-tidy with the plugin puts this directory
# first on the loader's path, so nobody has to export LD_LIBRARY_PATH. Set it
# to override what the compiler reports.
if(NOT DEFINED ALGORITHMS_CHECK_RUNTIME_DIR)
    set(_runtime "")
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        execute_process(
            COMMAND ${CMAKE_CXX_COMPILER} -print-file-name=libstdc++.so
            OUTPUT_VARIABLE _libstdcxx
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if(IS_ABSOLUTE "${_libstdcxx}")
            get_filename_component(_libstdcxx "${_libstdcxx}" REALPATH)
            get_filename_component(_runtime "${_libstdcxx}" DIRECTORY)
        endif()
        unset(_libstdcxx)
    endif()
    set(ALGORITHMS_CHECK_RUNTIME_DIR
        "${_runtime}"
        CACHE PATH
        "The C++ runtime directory the plugin needs first on the loader's path"
    )
    unset(_runtime)
endif()

if(_algorithms_check_missing)
    list(JOIN _algorithms_check_missing "; " _algorithms_check_missing)
    if(ALGORITHMS_CHECK_REQUIRED)
        message(
            FATAL_ERROR
            "algorithms-check: missing ${_algorithms_check_missing}"
        )
    endif()
    message(
        STATUS
        "algorithms-check: unavailable (missing ${_algorithms_check_missing})"
    )
    set(_algorithms_check_available FALSE)
else()
    message(
        STATUS
        "algorithms-check: ${ALGORITHMS_CHECK_CLANG_TIDY}; runtime '${ALGORITHMS_CHECK_RUNTIME_DIR}'"
    )
    set(_algorithms_check_available TRUE)
endif()
unset(_algorithms_check_missing)

# What the package's functions read, wherever they are called from.
set_property(
    GLOBAL
    PROPERTY ALGORITHMS_CHECK_AVAILABLE ${_algorithms_check_available}
)
set_property(
    GLOBAL
    PROPERTY ALGORITHMS_CHECK_SOURCE_DIR "${PROJECT_SOURCE_DIR}"
)
set_property(
    GLOBAL
    PROPERTY ALGORITHMS_CHECK_CLANG_TIDY "${ALGORITHMS_CHECK_CLANG_TIDY}"
)
set_property(
    GLOBAL
    PROPERTY ALGORITHMS_CHECK_RUNTIME_DIR "${ALGORITHMS_CHECK_RUNTIME_DIR}"
)
# The plugin's own sources, left out of a consuming project's gates: they
# belong to this project, which gates them itself when it is the top-level
# project, and to nobody's scope otherwise.
if(PROJECT_IS_TOP_LEVEL)
    set(_algorithms_check_plugin_sources "")
else()
    set(_algorithms_check_plugin_sources "${PROJECT_SOURCE_DIR}/src")
endif()
set_property(
    GLOBAL
    PROPERTY
        ALGORITHMS_CHECK_PLUGIN_SOURCES "${_algorithms_check_plugin_sources}"
)
unset(_algorithms_check_plugin_sources)
include(cmake/algorithms-check.cmake)

if(NOT _algorithms_check_available)
    return()
endif()

if(ALGORITHMS_CHECK_PLUGIN)
    add_library(algorithms_check MODULE IMPORTED GLOBAL)
    set_target_properties(
        algorithms_check
        PROPERTIES IMPORTED_LOCATION "${ALGORITHMS_CHECK_PLUGIN}"
    )
else()
    add_subdirectory(src)
endif()

if(PROJECT_IS_TOP_LEVEL AND BUILD_TESTING)
    add_subdirectory(tests)

    # The checks hold their own sources to the rules they enforce, through
    # the same gates a consuming project calls.
    algorithms_check_style_gates(
        CHECKS
            no-raw-loops=algorithms-no-raw-loops
            no-raw-switch=algorithms-no-raw-switch
            no-raw-link-walk=algorithms-no-raw-link-walk
            no-stream-formatting=algorithms-no-stream-formatting
            no-type-dispatch=algorithms-no-type-dispatch
            no-index-only-iota=algorithms-no-index-only-iota
            no-neighbour-read=algorithms-no-neighbour-read
            no-raw-for-each=algorithms-no-raw-for-each
            include-cleaner=misc-include-cleaner
        TESTS
    )
endif()
