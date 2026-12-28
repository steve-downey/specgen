# tests/header_conform/run-case.cmake                              -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Run one `specgen header conform` case: SPECGEN over INPUT against the draft
# subclauses SECTIONS, read from SLICES, and compare its standard error with
# EXPECTED and its exit status with EXPECTED_STATUS. With no EXPECTED_HEADER
# the command writes nothing, so its standard output must be empty. With one,
# the run passes `-o -` and its standard output is compared with that file,
# and a second run over that file must write it again unchanged: the scaffold
# is a fixed point. EXTRA_OPTIONS are more options for such a run, `--insert`;
# with DRY they are given and `-o -` is not.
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
set(output_options "")
if(DEFINED EXPECTED_HEADER)
    set(output_options -o - ${EXTRA_OPTIONS})
elseif(DRY)
    set(output_options ${EXTRA_OPTIONS})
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
        "${SPECGEN}" header conform "${input_name}" --draft "${SCRATCH}/draft"
        ${section_options} ${output_options} --no-compile-commands -- -std=c++2c
        ${STDLIB_ARG}
    WORKING_DIRECTORY "${input_dir}"
    OUTPUT_FILE "${SCRATCH}/actual.hpp"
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
require_same("the report" "${EXPECTED}" "${SCRATCH}/actual.stderr")

if(DEFINED EXPECTED_HEADER)
    require_same(
        "the scaffolded header"
        "${EXPECTED_HEADER}"
        "${SCRATCH}/actual.hpp"
    )
    get_filename_component(expected_dir "${EXPECTED_HEADER}" DIRECTORY)
    get_filename_component(expected_name "${EXPECTED_HEADER}" NAME)
    execute_process(
        COMMAND
            "${SPECGEN}" header conform "${expected_name}" --draft
            "${SCRATCH}/draft" ${section_options} ${output_options}
            --no-compile-commands -- -std=c++2c ${STDLIB_ARG}
        WORKING_DIRECTORY "${expected_dir}"
        OUTPUT_FILE "${SCRATCH}/again.hpp"
        ERROR_QUIET
    )
    require_same(
        "a second scaffold"
        "${EXPECTED_HEADER}"
        "${SCRATCH}/again.hpp"
    )
else()
    file(READ "${SCRATCH}/actual.hpp" out)
    if(NOT out STREQUAL "")
        message(
            FATAL_ERROR
            "specgen header conform wrote to standard output:\n${out}"
        )
    endif()
endif()
