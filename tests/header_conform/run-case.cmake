# tests/header_conform/run-case.cmake                              -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Run one `specgen header conform` case: SPECGEN over INPUT against the draft
# subclauses SECTIONS, read from SLICES, and compare its standard error with
# EXPECTED and its exit status with EXPECTED_STATUS. The command writes
# nothing, so its standard output must be empty.
#
# The draft importer reads the `*.tex` files of a directory, and the corpus
# keeps its pieces of the draft as `.slice` files (tests/corpus/standard-slices),
# so each slice is copied to SCRATCH under the name the importer looks for.
# Run from INPUT's own directory with the file's bare name, so a finding names
# `input.hpp` and not a build path, and with `--no-compile-commands`, for the
# reason tests/golden has.

foreach(
    var
    SPECGEN
    INPUT
    EXPECTED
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

get_filename_component(input_dir "${INPUT}" DIRECTORY)
get_filename_component(input_name "${INPUT}" NAME)
execute_process(
    COMMAND
        "${SPECGEN}" header conform "${input_name}" --draft "${SCRATCH}/draft"
        ${section_options} --no-compile-commands -- -std=c++2c
    WORKING_DIRECTORY "${input_dir}"
    OUTPUT_VARIABLE out
    ERROR_FILE "${SCRATCH}/actual.stderr"
    RESULT_VARIABLE status
)
if(NOT status EQUAL EXPECTED_STATUS)
    file(READ "${SCRATCH}/actual.stderr" err)
    message(
        FATAL_ERROR
        "specgen header conform exited ${status}, not ${EXPECTED_STATUS}:\n${err}"
    )
endif()
if(NOT out STREQUAL "")
    message(
        FATAL_ERROR
        "specgen header conform wrote to standard output:\n${out}"
    )
endif()
execute_process(
    COMMAND
        ${CMAKE_COMMAND} -E compare_files "${EXPECTED}"
        "${SCRATCH}/actual.stderr"
    RESULT_VARIABLE differ
)
if(differ)
    execute_process(
        COMMAND diff -u "${EXPECTED}" "${SCRATCH}/actual.stderr"
        OUTPUT_VARIABLE delta
        ERROR_VARIABLE delta
    )
    message(FATAL_ERROR "the report differs from ${EXPECTED}:\n${delta}")
endif()
