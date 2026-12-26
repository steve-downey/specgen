# cmake/tidy-run.cmake                                           -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# One style edge: run clang-tidy once over one TU with every gate's check,
# keep what it printed in LOG, and touch STAMP. A finding is not a failure
# here; each gate's target reads the logs for its own check
# (tidy-scan.cmake), so one parse serves every check. A TU clang-tidy cannot
# parse is a failure, with clang-tidy's output, and leaves no stamp.
#
#   cmake -DLOG=<file> -DSTAMP=<file> -DCOMMAND=<clang-tidy command line>
#         -P tidy-run.cmake

foreach(_required LOG STAMP COMMAND)
    if(NOT DEFINED ${_required})
        message(FATAL_ERROR "tidy-run.cmake: pass -D${_required}=...")
    endif()
endforeach()

execute_process(
    COMMAND ${COMMAND}
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _err
    RESULT_VARIABLE _status
)
file(WRITE "${LOG}" "${_out}")

string(FIND "${_out}" "[clang-diagnostic-error]" _compile_error)
string(FIND "${_err}" "Error while processing" _processing_error)
if(
    NOT _status MATCHES "^[01]$"
    OR NOT _compile_error EQUAL -1
    OR NOT _processing_error EQUAL -1
)
    file(REMOVE "${STAMP}")
    message(NOTICE "${_out}${_err}")
    message(FATAL_ERROR "clang-tidy could not check this TU (${_status})")
endif()
file(TOUCH "${STAMP}")
