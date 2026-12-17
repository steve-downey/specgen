# cmake/load-check.cmake                                         -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Load the plugin into clang-tidy once and list its checks, which proves
# registration reached the registry the binary reads: the exact seam a
# mismatched toolchain breaks. On failure, say which mismatch it is and what
# to do about it, with the loader's own message.
#
#   cmake -DCLANG_TIDY=<clang-tidy> -DPLUGIN=<plugin> [-DRUNTIME_DIR=<dir>]
#         -P cmake/load-check.cmake

foreach(_required CLANG_TIDY PLUGIN)
    if(NOT DEFINED ${_required})
        message(FATAL_ERROR "load-check.cmake: pass -D${_required}=...")
    endif()
endforeach()

if(RUNTIME_DIR)
    if(DEFINED ENV{LD_LIBRARY_PATH} AND NOT "$ENV{LD_LIBRARY_PATH}" STREQUAL "")
        set(ENV{LD_LIBRARY_PATH} "${RUNTIME_DIR}:$ENV{LD_LIBRARY_PATH}")
    else()
        set(ENV{LD_LIBRARY_PATH} "${RUNTIME_DIR}")
    endif()
endif()

execute_process(
    COMMAND
        "${CLANG_TIDY}" "--load=${PLUGIN}" --list-checks
        "--checks=-*,algorithms-*"
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _err
    RESULT_VARIABLE _status
)
if(_status EQUAL 0 AND _out MATCHES "algorithms-no-raw-loops")
    return()
endif()

if(_err MATCHES "GLIBCXX_[0-9.]+|CXXABI_[0-9.]+")
    set(_why
        "The plugin needs a newer C++ runtime (${CMAKE_MATCH_0}) than the one ${CLANG_TIDY} loads. "
        "It was compiled by a newer compiler than clang-tidy was. Set ALGORITHMS_CHECK_RUNTIME_DIR "
        "to the directory of that compiler's libstdc++.so (now '${RUNTIME_DIR}'), or build the plugin "
        "with the compiler that built clang-tidy."
    )
elseif(_err MATCHES "undefined symbol: ([^ \n]*)")
    set(_why
        "The plugin refers to a symbol ${CLANG_TIDY} does not define (${CMAKE_MATCH_1}). "
        "It was built against a different LLVM, or with RTTI where LLVM has none: build it against "
        "the LLVM whose clang-tidy loads it (ALGORITHMS_CHECK_LLVM_VERSION, Clang_DIR)."
    )
elseif(_status EQUAL 0)
    set(_why
        "clang-tidy loaded the plugin but lists none of its checks: the plugin's registry is not "
        "the binary's, which happens when the plugin is linked with libclangTidy. It must link "
        "nothing."
    )
else()
    set(_why "clang-tidy failed to load the plugin.")
endif()
string(JOIN "" _why ${_why})
message(
    FATAL_ERROR
    "algorithms-check: ${PLUGIN} does not load into ${CLANG_TIDY}.\n"
    "${_why}\n"
    "--- clang-tidy said (exit ${_status}) ---\n${_err}${_out}"
)
