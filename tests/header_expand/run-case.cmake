# tests/header_expand/run-case.cmake                               -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Run one `specgen header expand` case: SPECGEN over INPUT against the draft
# pieces SLICES, for NAMES or with `--all` when NAMES is empty, under `-o -`.
# Its standard output is compared with EXPECTED_HEADER, its standard error
# with EXPECTED and its exit status with EXPECTED_STATUS.
#
# The slices are copied to SCRATCH under the names the importer looks for, and
# the command runs from INPUT's own directory with the file's bare name, as
# tests/header_conform/run-case.cmake does and for its reasons.

foreach(
    var
    SPECGEN
    INPUT
    EXPECTED
    EXPECTED_HEADER
    SCRATCH
    SLICES
    EXPECTED_STATUS
)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "run-case: ${var} is required")
    endif()
endforeach()

file(REMOVE_RECURSE "${SCRATCH}")
file(MAKE_DIRECTORY "${SCRATCH}/draft")
foreach(slice IN LISTS SLICES)
    get_filename_component(stem "${slice}" NAME_WLE)
    configure_file("${slice}" "${SCRATCH}/draft/${stem}.tex" COPYONLY)
endforeach()

set(what --all)
if(NAMES)
    set(what ${NAMES})
endif()

function(require_same what a b)
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E compare_files "${a}" "${b}"
        RESULT_VARIABLE differ
    )
    if(differ)
        execute_process(
            COMMAND diff -u "${a}" "${b}"
            OUTPUT_VARIABLE delta
            ERROR_VARIABLE delta
        )
        message(FATAL_ERROR "${what} differs from ${a}:\n${delta}")
    endif()
endfunction()

get_filename_component(input_dir "${INPUT}" DIRECTORY)
get_filename_component(input_name "${INPUT}" NAME)
execute_process(
    COMMAND
        "${SPECGEN}" header expand "${input_name}" --draft "${SCRATCH}/draft"
        ${what} -o - --no-compile-commands -- -std=c++2c ${STDLIB_ARG}
    WORKING_DIRECTORY "${input_dir}"
    OUTPUT_FILE "${SCRATCH}/actual.hpp"
    ERROR_FILE "${SCRATCH}/actual.stderr"
    RESULT_VARIABLE status
)
if(NOT status EQUAL EXPECTED_STATUS)
    file(READ "${SCRATCH}/actual.stderr" err)
    message(
        FATAL_ERROR
        "specgen header expand exited ${status}, not ${EXPECTED_STATUS}:\n${err}"
    )
endif()
require_same("the report" "${EXPECTED}" "${SCRATCH}/actual.stderr")
require_same("the expanded header" "${EXPECTED_HEADER}" "${SCRATCH}/actual.hpp")
