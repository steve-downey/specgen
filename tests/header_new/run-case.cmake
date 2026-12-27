# tests/header_new/run-case.cmake                                  -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Run one `specgen header new` case: SPECGEN over the draft subclauses
# SECTIONS, read from SLICES, into NAMESPACE, under `-o -`. Its standard
# output is compared with CASE_DIR/expected.out, its standard error with
# CASE_DIR/expected.stderr and its exit status with EXPECTED_STATUS.
#
# With FILES, the headers the command writes for several sections: it runs
# under `-o <directory>`, and each `<file>` of FILES there is compared with
# CASE_DIR/expected.<file>.out; the directory holds nothing else.
#
# The slices are copied to SCRATCH under the names the importer looks for, and
# the command runs from CASE_DIR, so that what it writes takes the style found
# above the case, as tests/header_conform/run-case.cmake has it.

foreach(
    var
    SPECGEN
    CASE_DIR
    NAMESPACE
    SCRATCH
    SECTIONS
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

set(section_options "")
foreach(section IN LISTS SECTIONS)
    list(APPEND section_options --section "${section}")
endforeach()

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

set(output "-")
if(FILES)
    set(output "${SCRATCH}/out")
endif()
execute_process(
    COMMAND
        "${SPECGEN}" header new --draft "${SCRATCH}/draft" ${section_options}
        --namespace "${NAMESPACE}" -o "${output}" ${OPTIONS}
        --no-compile-commands -- -std=c++2c ${STDLIB_ARG}
    WORKING_DIRECTORY "${CASE_DIR}"
    OUTPUT_FILE "${SCRATCH}/actual.hpp"
    ERROR_FILE "${SCRATCH}/actual.stderr"
    RESULT_VARIABLE status
)
if(NOT status EQUAL EXPECTED_STATUS)
    file(READ "${SCRATCH}/actual.stderr" err)
    message(
        FATAL_ERROR
        "specgen header new exited ${status}, not ${EXPECTED_STATUS}:\n${err}"
    )
endif()
require_same("the report" "${CASE_DIR}/expected.stderr" "${SCRATCH}/actual.stderr")
if(NOT FILES)
    require_same("the header" "${CASE_DIR}/expected.out" "${SCRATCH}/actual.hpp")
    return()
endif()
file(GLOB written RELATIVE "${SCRATCH}/out" "${SCRATCH}/out/*")
list(SORT written)
set(wanted ${FILES})
list(SORT wanted)
if(NOT written STREQUAL wanted)
    message(FATAL_ERROR "the directory holds '${written}', not '${wanted}'")
endif()
foreach(file IN LISTS FILES)
    require_same(
        "${file}"
        "${CASE_DIR}/expected.${file}.out"
        "${SCRATCH}/out/${file}"
    )
endforeach()
