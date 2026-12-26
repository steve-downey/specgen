# cmake/tidy-scan.cmake                                          -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# One gate: read the logs the style edges kept (tidy-run.cmake) and report
# every finding of CHECK, each once, though a header's finding appears in
# the log of every TU that includes it. Fails when there is any. It reads
# every log on every build, so a finding stays reported until its TU is
# fixed, however many builds ago the TU was checked.
#
#   cmake -DCHECK=<check> -DLOGS=<file listing the logs> -P tidy-scan.cmake

foreach(_required CHECK LOGS)
    if(NOT DEFINED ${_required})
        message(FATAL_ERROR "tidy-scan.cmake: pass -D${_required}=...")
    endif()
endforeach()

set(_opens "\n([^ \n][^\n]*:[0-9]+:[0-9]+: (warning|error): )")
# A semicolon in a message would split CMake's lists; it travels as this
# control character until the findings are printed.
string(ASCII 1 _semicolon)

file(STRINGS "${LOGS}" _logs)
set(_findings "")
foreach(_log IN LISTS _logs)
    if(NOT EXISTS "${_log}")
        continue()
    endif()
    file(READ "${_log}" _text)
    # Each diagnostic opens a line `<file>:<line>:<col>: <severity>:`; the
    # source excerpt and any notes that follow belong to it. Split before
    # each such line.
    string(REPLACE ";" "${_semicolon}" _text "\n${_text}")
    string(REGEX REPLACE "${_opens}" ";\\1" _blocks "${_text}")
    foreach(_block IN LISTS _blocks)
        string(REGEX MATCH "^[^\n]*" _head "${_block}")
        if(_head MATCHES "\\[(.*,)?${CHECK}(,[^]]*)?\\]$")
            string(STRIP "${_block}" _block)
            list(APPEND _findings "${_block}")
        endif()
    endforeach()
endforeach()
list(REMOVE_DUPLICATES _findings)
list(LENGTH _findings _count)
if(_count GREATER 0)
    list(JOIN _findings "\n" _shown)
    string(REPLACE "${_semicolon}" ";" _shown "${_shown}")
    message(NOTICE "${_shown}")
    message(FATAL_ERROR "${CHECK}: ${_count} finding(s)")
endif()
