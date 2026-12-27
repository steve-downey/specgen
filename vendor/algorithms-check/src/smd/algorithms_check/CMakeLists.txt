# src/smd/algorithms_check/CMakeLists.txt                          -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# The plugin. A MODULE library, not SHARED: nothing links against it, it is
# only ever dlopened by clang-tidy --load. It takes *no*
# target_link_libraries at all -- in particular never libclangTidy.a, which
# would give it a private copy of the module registry (see module.cpp); its
# undefined symbols resolve at load time against the clang-tidy binary.
add_library(algorithms_check MODULE)

target_sources(
    algorithms_check
    PRIVATE
        census.cpp
        marker.cpp
        module.cpp
        no_index_only_iota.cpp
        no_neighbour_read.cpp
        no_raw_for_each.cpp
        no_raw_link_walk.cpp
        no_raw_loops.cpp
        no_raw_switch.cpp
        no_stream_formatting.cpp
        no_type_dispatch.cpp
    PRIVATE
        FILE_SET algorithms_check_headers
            TYPE HEADERS
            BASE_DIRS ${PROJECT_SOURCE_DIR}/src
            FILES
                census.hpp
                marker.hpp
                no_index_only_iota.hpp
                no_neighbour_read.hpp
                no_raw_for_each.hpp
                no_raw_link_walk.hpp
                no_raw_loops.hpp
                no_raw_switch.hpp
                no_stream_formatting.hpp
                no_type_dispatch.hpp
)

target_compile_features(algorithms_check PRIVATE cxx_std_23)

# GCC reports a null `this` inside clang's own ExternalASTSource.h once a
# check is inlined into it. It is in LLVM's header, and a warnings-as-errors
# build must not fail on it.
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(algorithms_check PRIVATE -Wno-nonnull)
endif()

# Match the LLVM build's RTTI setting: the official release binaries build
# LLVM without RTTI, and our own emitted typeinfo would reference base-class
# typeinfo the loading binary never defines.
if(NOT LLVM_ENABLE_RTTI)
    target_compile_options(algorithms_check PRIVATE -fno-rtti)
endif()

# A sanitizer configuration must not instrument the plugin: clang-tidy
# carries no sanitizer runtime, so instrumented objects leave
# __asan_*-style references undefined and the load is rejected. The compiler
# honours the last -f[no-]sanitize spelling, so appending -fno-sanitize=all
# cancels whatever the configuration's global flags enabled.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(algorithms_check PRIVATE -fno-sanitize=all)
    target_link_options(algorithms_check PRIVATE -fno-sanitize=all)
endif()

# The clang-tidy headers live where the probe found them, beside Clang's
# elsewhere; all three are noisy under strict warnings and are taken as
# SYSTEM so -Werror stays meaningful for our own code.
target_include_directories(
    algorithms_check
    SYSTEM
    PRIVATE
        ${ALGORITHMS_CHECK_CLANG_TIDY_INCLUDE_DIR}
        ${LLVM_INCLUDE_DIRS}
        ${CLANG_INCLUDE_DIRS}
)
