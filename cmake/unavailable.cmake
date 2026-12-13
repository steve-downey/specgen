# cmake/unavailable.cmake                                        -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# What a style gate runs when configure found no toolchain to build or load
# the plugin (ALGORITHMS_CHECK_REQUIRED=OFF): the gate's absence is a visible
# test failure, never a silent green.
message(
    FATAL_ERROR
    "algorithms-check cannot run: configure found no clang-tidy plugin "
    "toolchain for the pinned LLVM (the 'algorithms-check: unavailable' "
    "STATUS line names the missing piece; clang-tidy/ClangTidyCheck.h ships "
    "in clang-tools-extra's development package). The checks are not being "
    "enforced until it is installed."
)
