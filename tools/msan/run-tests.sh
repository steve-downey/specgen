#!/bin/sh
# tools/msan/run-tests.sh                                            -*-sh-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Run the test suite of a cmake/clang-23-msan-toolchain.cmake build tree.
# The style.* gates are left out: the instrumented LLVM has no clang-tidy.
#
# Usage: run-tests.sh <build dir> [<ctest argument>...]

set -eu

if [ $# -lt 1 ]; then
    echo "usage: $0 <build dir> [<ctest argument>...]" >&2
    exit 2
fi
build=$1
shift

# Unwind by frame pointer. The slow unwinder is the instrumented libunwind,
# which MSan recurses into until the stack overflows, losing the report.
export MSAN_OPTIONS="fast_unwind_on_fatal=1${MSAN_OPTIONS:+:$MSAN_OPTIONS}"
export MSAN_SYMBOLIZER_PATH="${MSAN_SYMBOLIZER_PATH:-/usr/bin/llvm-symbolizer-23}"

exec ctest --test-dir "$build" -j "$((($(nproc) + 2) / 3))" -E '^style\.' --output-on-failure "$@"
