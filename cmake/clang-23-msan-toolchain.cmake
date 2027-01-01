# cmake/clang-23-msan-toolchain.cmake                               -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# MemorySanitizer build against the instrumented libc++ and LLVM/Clang that
# tools/msan/build-toolchain.sh installs. Point BEMAN_SPECGEN_MSAN_ROOT, a
# cache or environment variable, at that script's work directory.

include_guard(GLOBAL)

if(NOT BEMAN_SPECGEN_MSAN_ROOT)
    set(BEMAN_SPECGEN_MSAN_ROOT "$ENV{BEMAN_SPECGEN_MSAN_ROOT}")
endif()
if(NOT IS_DIRECTORY "${BEMAN_SPECGEN_MSAN_ROOT}/libcxx")
    message(
        FATAL_ERROR
        "Set BEMAN_SPECGEN_MSAN_ROOT to the work directory of tools/msan/build-toolchain.sh"
    )
endif()
# try_compile projects read this file again without the caller's cache.
set(ENV{BEMAN_SPECGEN_MSAN_ROOT} "${BEMAN_SPECGEN_MSAN_ROOT}")

set(CMAKE_C_COMPILER clang-23)
set(CMAKE_CXX_COMPILER clang++-23)

set(_msan_libcxx "${BEMAN_SPECGEN_MSAN_ROOT}/libcxx")
set(_msan_flags
    "-fsanitize=memory -fsanitize-memory-track-origins=2 -fno-omit-frame-pointer -fno-optimize-sibling-calls"
)

set(CMAKE_C_FLAGS_INIT "${_msan_flags}")
set(CMAKE_CXX_FLAGS_INIT
    "${_msan_flags} -stdlib=libc++ -nostdinc++ -isystem ${_msan_libcxx}/include/c++/v1 -isystem ${CMAKE_CURRENT_LIST_DIR}/../tools/msan/include -include ${CMAKE_CURRENT_LIST_DIR}/../tools/msan/libcxx-compat.hpp"
)
set(CMAKE_CXX_FLAGS_RELWITHDEBINFO
    "-O1 -g -DNDEBUG"
    CACHE STRING
    "C++ RelWithDebInfo Flags"
)

set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-fsanitize=memory -stdlib=libc++ -L${_msan_libcxx}/lib -Wl,-rpath,${_msan_libcxx}/lib -lc++abi"
)

set(Clang_DIR
    "${BEMAN_SPECGEN_MSAN_ROOT}/llvm/lib/cmake/clang"
    CACHE PATH
    "The instrumented Clang package"
)

# The tests also run clang and clang-format, as separate processes over what
# specgen wrote. They share no memory with it, so the distribution's will do.
set(BEMAN_SPECGEN_MSAN_HOST_LLVM_BIN
    "/usr/lib/llvm-23/bin"
    CACHE PATH
    "Where the uninstrumented clang and clang-format are"
)
set(SPECGEN_CLANG_FORMAT
    "${BEMAN_SPECGEN_MSAN_HOST_LLVM_BIN}/clang-format"
    CACHE FILEPATH
    "clang-format for the east-const goldens"
)
set(SPLIT_INLINE_CLANG
    "${BEMAN_SPECGEN_MSAN_HOST_LLVM_BIN}/clang"
    CACHE FILEPATH
    "clang for the split_inline .compiles siblings"
)

# Add this dir to the module path so that `find_package(beman-install-library)` works
list(APPEND CMAKE_PREFIX_PATH "${CMAKE_CURRENT_LIST_DIR}/../infra/cmake")
