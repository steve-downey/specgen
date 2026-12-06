# tools/tidy/census-run.cmake                                       -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Runs one clang-tidy for the loop-expression census
# (docs/plans/loop-expression-review.md) and keeps what it printed in OUT.
# A build edge cannot redirect on its own, and the census check reports by
# warning, so the run's exit status says only whether the TU parsed.
#
#   cmake -DOUT=<file> -P census-run.cmake -- <clang-tidy> <arguments...>

set(_command "")
set(_seen FALSE)
math(EXPR _last "${CMAKE_ARGC} - 1")
foreach(_index RANGE 0 ${_last})
    if(_seen)
        list(APPEND _command "${CMAKE_ARGV${_index}}")
    elseif("${CMAKE_ARGV${_index}}" STREQUAL "--")
        set(_seen TRUE)
    endif()
endforeach()

execute_process(
    COMMAND ${_command}
    OUTPUT_FILE "${OUT}.tmp"
    ERROR_VARIABLE _errors
    RESULT_VARIABLE _status
)
if(NOT _status EQUAL 0)
    file(REMOVE "${OUT}.tmp")
    message(FATAL_ERROR "census: clang-tidy failed (${_status})\n${_errors}")
endif()
file(RENAME "${OUT}.tmp" "${OUT}")
