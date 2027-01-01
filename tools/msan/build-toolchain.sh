#!/bin/sh
# tools/msan/build-toolchain.sh                                      -*-sh-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Build the MemorySanitizer-instrumented libc++ and LLVM/Clang that
# cmake/clang-23-msan-toolchain.cmake builds specgen against. MSan reports a
# false positive for any memory written by code it did not instrument, so the
# distribution's libLLVM, clang-cpp and libstdc++ cannot be used.
#
# Usage: build-toolchain.sh <llvm-project checkout> <work dir> [<jobs>]
#
# Installs into <work dir>/libcxx and <work dir>/llvm.

set -eu

if [ $# -lt 2 ]; then
    echo "usage: $0 <llvm-project checkout> <work dir> [<jobs>]" >&2
    exit 2
fi
src=$(realpath "$1")
mkdir -p "$2"
work=$(realpath "$2")
jobs=${3:-$((($(nproc) + 2) / 3))}

cc=${CC:-clang-23}
cxx=${CXX:-clang++-23}
host_tools=${HOST_LLVM_BIN:-/usr/lib/llvm-23/bin}

cmake -G Ninja -S "$src/runtimes" -B "$work/build-libcxx" \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_C_COMPILER="$cc" \
    -DCMAKE_CXX_COMPILER="$cxx" \
    -DCMAKE_INSTALL_PREFIX="$work/libcxx" \
    -DLLVM_ENABLE_RUNTIMES="libcxx;libcxxabi;libunwind" \
    -DLLVM_ENABLE_PER_TARGET_RUNTIME_DIR=OFF \
    -DLLVM_USE_SANITIZER=MemoryWithOrigins \
    -DLLVM_INCLUDE_TESTS=OFF
cmake --build "$work/build-libcxx" -j "$jobs" --target install

includes="-nostdinc++ -isystem $work/libcxx/include/c++/v1"
libs="-fsanitize=memory -stdlib=libc++ -L$work/libcxx/lib -Wl,-rpath,$work/libcxx/lib -lc++abi"

cmake -G Ninja -S "$src/llvm" -B "$work/build-llvm" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="$cc" \
    -DCMAKE_CXX_COMPILER="$cxx" \
    -DCMAKE_C_FLAGS="-gline-tables-only" \
    -DCMAKE_CXX_FLAGS="-gline-tables-only -stdlib=libc++ $includes" \
    -DCMAKE_EXE_LINKER_FLAGS="$libs" \
    -DCMAKE_SHARED_LINKER_FLAGS="$libs" \
    -DCMAKE_MODULE_LINKER_FLAGS="$libs" \
    -DCMAKE_INSTALL_PREFIX="$work/llvm" \
    -DLLVM_USE_SANITIZER=MemoryWithOrigins \
    -DLLVM_ENABLE_PROJECTS=clang \
    -DLLVM_TARGETS_TO_BUILD=Native \
    -DLLVM_TOOL_LTO_BUILD=OFF \
    -DLLVM_TOOL_REMARKS_SHLIB_BUILD=OFF \
    -DCLANG_TOOL_CLANG_SHLIB_BUILD=OFF \
    -DCLANG_TOOL_LIBCLANG_BUILD=OFF \
    -DLLVM_ENABLE_RTTI=ON \
    -DLLVM_ENABLE_ZLIB=OFF \
    -DLLVM_ENABLE_ZSTD=OFF \
    -DLLVM_ENABLE_LIBXML2=OFF \
    -DLLVM_ENABLE_LIBEDIT=OFF \
    -DLLVM_ENABLE_LIBPFM=OFF \
    -DLLVM_ENABLE_Z3_SOLVER=OFF \
    -DLLVM_INCLUDE_TESTS=OFF \
    -DLLVM_INCLUDE_EXAMPLES=OFF \
    -DLLVM_INCLUDE_BENCHMARKS=OFF \
    -DLLVM_INCLUDE_DOCS=OFF \
    -DCLANG_INCLUDE_TESTS=OFF \
    -DCLANG_ENABLE_STATIC_ANALYZER=OFF \
    -DLLVM_NATIVE_TOOL_DIR="$host_tools" \
    -DLLVM_PARALLEL_LINK_JOBS=1 \
    -DLLVM_DISTRIBUTION_COMPONENTS="llvm-headers;llvm-libraries;cmake-exports;clang-headers;clang-libraries;clang-cmake-exports;clang-resource-headers"
cmake --build "$work/build-llvm" -j "$jobs" --target install-distribution
