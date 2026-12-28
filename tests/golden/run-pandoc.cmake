# tests/golden/run-pandoc.cmake                                    -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Converts every Markdown golden with pandoc to one output format and fails
# when pandoc refuses one or says anything about it: its warnings, such as
# mathematics it cannot read, go to standard error and leave the status zero.
#
#     cmake -DPANDOC=<pandoc> -DGOLDEN_DIR=<tests/golden> -DTO=html|latex \
#           -P run-pandoc.cmake
#
# With no pandoc the case is reported as skipped (the registration matches the
# line printed here).

if(NOT PANDOC)
    message("specgen: pandoc not found; skipped")
    return()
endif()

# A case's expected.md, and the fragments of a --split case.
file(
    GLOB goldens
    "${GOLDEN_DIR}/*/expected.md"
    "${GOLDEN_DIR}/*/expected.mpark/*.md"
)
if(NOT goldens)
    message(FATAL_ERROR "no Markdown goldens under '${GOLDEN_DIR}'")
endif()

set(options -f markdown -t "${TO}")
if(TO STREQUAL "html")
    list(APPEND options --mathjax)
endif()

set(failures "")
foreach(golden IN LISTS goldens)
    execute_process(
        COMMAND "${PANDOC}" ${options} "${golden}"
        RESULT_VARIABLE result
        OUTPUT_QUIET
        ERROR_VARIABLE diagnostics
    )
    if(NOT result STREQUAL "0" OR NOT diagnostics STREQUAL "")
        string(APPEND failures "\n${golden}: exit ${result}\n${diagnostics}")
    endif()
endforeach()

list(LENGTH goldens count)
if(failures)
    message(FATAL_ERROR "pandoc -t ${TO}, of ${count} goldens:${failures}")
endif()
message("pandoc -t ${TO}: ${count} goldens converted")
