# tests/golden/run-golden.cmake                                    -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Run one golden case, in one of these MODEs:
#   render    (default) INPUT is IR JSON; run it through `specgen render`.
#             ALSO_INPUTS adds further `--from-ir` occurrences, and several
#             documents with no `--split` render as one joined output — the
#             assembled clause, in document then section order.
#   generate  INPUT is a header; run it through `specgen generate --emit-ir`.
#             Always passes
#             `--no-compile-commands`: the repository keeps a
#             gitignored `compile_commands.json` symlink at its root, and
#             `specgen generate`'s own default is to probe for one, so a
#             golden that omitted this would parse differently depending on
#             whether a developer happens to have configured a build — exactly
#             the nondeterminism a golden suite must not have. EXTRA_ARGS (a
#             space-separated string, split with separate_arguments) is
#             appended after a `--`, and COMPILE_COMMANDS_DIR, if set, is
#             passed as `--compile-commands <dir>`; both come from
#             specgen_add_golden()'s matching arguments and are how a
#             generate-mode case exercises the two ways compiler
#             arguments reach the front end.
#   diagnose  INPUT is a header; run the same `generate --emit-ir` but compare
#             its *stderr* — the build-time findings — instead of the
#             IR, which goes to a scratch file. Run from the header's own directory so the paths specgen prints
#             are the file name alone: an absolute build path would make the
#             golden machine-specific. Also always passes
#             `--no-compile-commands`, for the same reason `generate` does —
#             this mode's whole point is a byte-exact stderr comparison, which
#             a stray "using compile flags..." diagnostic would break on any
#             machine that happens to have a build configured.
#   depfile   INPUT is a header; run `specgen generate --depfile` and compare
#             the *dependency fragment* — the wording goes to a scratch file.
#             Run from the header's own
#             directory and with a fixed `--dep-target wording.tex`, because a
#             fragment is nothing but paths: an absolute build path on either
#             side of the rule would make the golden machine-specific.
#             ALSO_INPUTS adds further headers, pinning the fragment for a whole
#             paper — the union of what all its parses read, deduplicated.
#   import    INPUT is a slice of the working draft's LaTeX; run it through
#             `specgen import` for the stable names in SECTIONS and compare
#             the IR JSON it writes. Needs no Clang.
#   import-diagnose  The same `specgen import`, comparing its *stderr* -- what
#             the importer could not read into a kind, one warning each --
#             instead of the IR, which goes to a scratch file. An empty
#             expected file pins that a subclause imports with no finding.
#   split     INPUT is IR JSON; run it through `specgen render --split`
#             and compare the *directory* of fragments it writes, plus the
#             manifest it prints, against a checked-in directory. ACTUAL is a
#             scratch directory rather than a file, and specgen is run from
#             inside it with a relative `--split wording`, so the manifest
#             holds `wording/optional.ctor.tex` and not a build path. Design
#             §8 says regeneration is *wholesale and idempotent*, so the run
#             happens twice into the same directory and the two manifests must
#             agree — a second write that changed anything would show up as a
#             mismatch against the goldens, which were captured from a first
#             run into an empty one. Needs no Clang, like render.
#   validate  INPUT is IR JSON; run it through
#             `specgen render --from-ir INPUT --validate`, capturing stderr
#             (stdout discarded) and requiring exit code 1 — needs no Clang,
#             like `render`. Pass EXPECT_EXIT=0 for a fixture whose findings
#             are all below Error severity: `--validate` reports those and
#             still renders, so exit 0 *is* that fixture's expected outcome,
#             and pinning it is what keeps a warning-severity rule
#             from silently becoming an output-suppressing one.
# Either way the result is compared against EXPECTED, byte for byte. With
# -DUPDATE_GOLDEN=ON the actual output replaces EXPECTED instead, which is how
# `make goldens` regenerates them.
#
# Driven through CMake rather than a shell script so the harness works
# unchanged on every platform the project builds on.

if(NOT SPECGEN OR NOT INPUT OR NOT EXPECTED OR NOT ACTUAL)
    message(
        FATAL_ERROR
        "run-golden.cmake: SPECGEN, INPUT, EXPECTED, and ACTUAL are required"
    )
endif()

if(NOT MODE)
    set(MODE render)
endif()

if(MODE STREQUAL "generate")
    # --no-compile-commands is unconditional (see the mode's note
    # above); COMPILE_COMMANDS_DIR and EXTRA_ARGS are each this case's own
    # opt-in to the other two sources, and specgen_add_golden's own precedence
    # documentation applies (a caller setting EXTRA_ARGS is not asking
    # COMPILE_COMMANDS_DIR to be second-guessed either, so both may be passed
    # at once only when a case genuinely wants to exercise that).
    set(generate_args
        generate
        --emit-ir
        "${INPUT}"
        -o
        "${ACTUAL}"
        --no-compile-commands
    )
    if(SOURCES)
        string(REPLACE "|" ";" _sources "${SOURCES}")
        foreach(_source IN LISTS _sources)
            list(APPEND generate_args --source "${_source}")
        endforeach()
    endif()
    if(COMPILE_COMMANDS_DIR)
        list(APPEND generate_args --compile-commands "${COMPILE_COMMANDS_DIR}")
    endif()
    # The wording diff (docs/plans/wording-diff.md): BASELINE is a header the
    # emitted IR is diffed against, so the golden is the *marked* document;
    # DIFF_CONTEXT is the `--diff-context` level.
    if(BASELINE)
        list(APPEND generate_args --baseline-header "${BASELINE}")
    endif()
    if(BASELINE_DRAFT)
        list(APPEND generate_args --baseline-draft "${BASELINE_DRAFT}")
    endif()
    if(INHERIT_DRAFT)
        list(APPEND generate_args --inherit-draft "${INHERIT_DRAFT}")
    endif()
    if(DIFF_CONTEXT)
        list(APPEND generate_args --diff-context "${DIFF_CONTEXT}")
    endif()
    if(EXTRA_ARGS)
        separate_arguments(extra_args_list UNIX_COMMAND "${EXTRA_ARGS}")
        list(APPEND generate_args -- ${extra_args_list})
    endif()
    execute_process(
        COMMAND "${SPECGEN}" ${generate_args}
        RESULT_VARIABLE render_result
        ERROR_VARIABLE render_error
    )
elseif(MODE STREQUAL "import")
    # The draft importer: INPUT is a slice of the working draft's LaTeX and
    # SECTIONS the |-joined stable names to read from it. The IR it writes is
    # the artifact; its warnings go to stderr, where a case that expects some
    # is read through the `render` goldens over the same IR. Needs no Clang.
    set(import_args import "${INPUT}" -o "${ACTUAL}")
    string(REPLACE "|" ";" _sections "${SECTIONS}")
    foreach(_section IN LISTS _sections)
        list(APPEND import_args --section "${_section}")
    endforeach()
    execute_process(
        COMMAND "${SPECGEN}" ${import_args}
        RESULT_VARIABLE render_result
        ERROR_VARIABLE render_error
    )
elseif(MODE STREQUAL "import-diagnose")
    # The importer's findings are the artifact, so the IR is discarded. They
    # name the subclause and the macro and no path, so the run needs no
    # particular working directory.
    set(import_args import "${INPUT}" -o "${ACTUAL}.json")
    string(REPLACE "|" ";" _sections "${SECTIONS}")
    foreach(_section IN LISTS _sections)
        list(APPEND import_args --section "${_section}")
    endforeach()
    execute_process(
        COMMAND "${SPECGEN}" ${import_args}
        RESULT_VARIABLE render_result
        ERROR_FILE "${ACTUAL}"
    )
elseif(MODE STREQUAL "diagnose")
    # The findings are the artifact here, so the IR is the thing discarded.
    # cmake_path keeps the invocation relative to the header's directory; see
    # the mode's note at the top of this file for why that matters.
    cmake_path(GET INPUT PARENT_PATH input_dir)
    cmake_path(GET INPUT FILENAME input_name)
    # Source files are named relative to the header's directory too, so the
    # findings positioned in them are as well.
    set(source_args "")
    if(SOURCES)
        string(REPLACE "|" ";" _sources "${SOURCES}")
        foreach(_source IN LISTS _sources)
            cmake_path(
                RELATIVE_PATH _source
                BASE_DIRECTORY "${input_dir}"
                OUTPUT_VARIABLE _relative
            )
            list(APPEND source_args --source "${_relative}")
        endforeach()
    endif()
    if(INHERIT_DRAFT)
        list(APPEND source_args --inherit-draft "${INHERIT_DRAFT}")
    endif()
    execute_process(
        COMMAND
            "${SPECGEN}" generate --emit-ir "${input_name}" ${source_args} -o
            "${ACTUAL}.json" --no-compile-commands
        WORKING_DIRECTORY "${input_dir}"
        RESULT_VARIABLE render_result
        ERROR_FILE "${ACTUAL}"
    )
elseif(MODE STREQUAL "depfile")
    # The dependency fragment is the artifact; the wording goes to a scratch
    # file. Run from the header's own directory, like diagnose, and with a fixed
    # --dep-target: a fragment is nothing but paths, so both halves of every
    # rule have to be relative or the golden is machine-specific. The target
    # name is what a build system would have supplied anyway.
    cmake_path(GET INPUT PARENT_PATH input_dir)
    cmake_path(GET INPUT FILENAME input_name)
    set(header_args "${input_name}")
    if(ALSO_INPUTS)
        string(REPLACE "|" ";" _also "${ALSO_INPUTS}")
        foreach(_input IN LISTS _also)
            cmake_path(GET _input FILENAME _also_name)
            list(APPEND header_args "${_also_name}")
        endforeach()
    endif()
    execute_process(
        COMMAND
            "${SPECGEN}" generate ${header_args} -o "${ACTUAL}.tex" --dep-target
            wording.tex --depfile "${ACTUAL}" --no-compile-commands
        WORKING_DIRECTORY "${input_dir}"
        RESULT_VARIABLE render_result
        ERROR_VARIABLE render_error
    )
elseif(MODE STREQUAL "render")
    if(NOT BACKEND)
        set(BACKEND latex)
    endif()

    # Paper mode is an extra render flag, not a mode of its own -- the
    # comparison, the exit code and the expected file all behave exactly as
    # they do without it.
    set(paper_args "")
    if(PAPER)
        set(paper_args "--paper")
    endif()

    # Likewise the base level: one more render flag, in whichever of the two
    # spellings this backend measures a top-level section in. A case passes the
    # one that belongs to its BACKEND -- the driver rejects the other as a
    # usage error, which is the point of there being two (issue #97).
    set(level_args "")
    if(BASE_HEADING_LEVEL)
        set(level_args --base-heading-level "${BASE_HEADING_LEVEL}")
    endif()
    if(BASE_SECTION_DEPTH)
        list(APPEND level_args --base-section-depth "${BASE_SECTION_DEPTH}")
    endif()

    # SECTION_NUMBERS arrives |-joined, one `name=number` per entry: each
    # becomes its own --section-number (issue #265).
    if(SECTION_NUMBERS)
        string(REPLACE "|" ";" _numbers "${SECTION_NUMBERS}")
        foreach(_number IN LISTS _numbers)
            list(APPEND level_args --section-number "${_number}")
        endforeach()
    endif()

    # ALSO_INPUTS arrives |-joined (a ;-list would not survive the test command
    # line): the extra inputs become further --from-ir occurrences, and several
    # documents with no --split render as one joined output -- the assembled
    # clause a paper diffs against the draft. VALIDATE then also pins that the
    # paper validates across the union of its documents' names.
    set(input_args --from-ir "${INPUT}")
    if(ALSO_INPUTS)
        string(REPLACE "|" ";" _also "${ALSO_INPUTS}")
        foreach(_input IN LISTS _also)
            list(APPEND input_args --from-ir "${_input}")
        endforeach()
    endif()
    # BASELINE_IR: the wording diff's baseline for a render-mode case, with
    # DIFF_CONTEXT its level; the compared output is the marked rendering.
    if(BASELINE_IR)
        list(APPEND input_args --baseline-ir "${BASELINE_IR}")
    endif()
    if(DIFF_CONTEXT)
        list(APPEND input_args --diff-context "${DIFF_CONTEXT}")
    endif()
    if(VALIDATE)
        list(APPEND input_args --validate)
    endif()

    execute_process(
        COMMAND
            "${SPECGEN}" render ${input_args} --backend "${BACKEND}"
            ${paper_args} ${level_args} -o "${ACTUAL}"
        RESULT_VARIABLE render_result
        ERROR_VARIABLE render_error
    )
elseif(MODE STREQUAL "split")
    if(NOT BACKEND)
        set(BACKEND latex)
    endif()

    # ROOT and ALSO_INPUTS arrive |-joined (a ;-list would not survive the
    # test command line): the extra inputs become further --from-ir
    # occurrences — the several documents of one paper (issue #109) — and
    # each ROOT entry becomes its own --root, pairing with the inputs in
    # order. VALIDATE adds --validate, so the run also asserts the paper
    # validates across the union of its documents' names.
    set(root_args "")
    if(ROOT)
        string(REPLACE "|" ";" _roots "${ROOT}")
        foreach(_root IN LISTS _roots)
            list(APPEND root_args --root "${_root}")
        endforeach()
    endif()
    set(input_args --from-ir "${INPUT}")
    if(ALSO_INPUTS)
        string(REPLACE "|" ";" _also "${ALSO_INPUTS}")
        foreach(_input IN LISTS _also)
            list(APPEND input_args --from-ir "${_input}")
        endforeach()
    endif()
    if(VALIDATE)
        list(APPEND input_args --validate)
    endif()

    # A scratch directory of this run's own, emptied first: idempotence is
    # what this mode tests, and inheriting a previous *version's* output would
    # test something else.
    file(REMOVE_RECURSE "${ACTUAL}")
    file(MAKE_DIRECTORY "${ACTUAL}")

    execute_process(
        COMMAND
            "${SPECGEN}" render ${input_args} --backend "${BACKEND}"
            ${root_args} --split wording
        WORKING_DIRECTORY "${ACTUAL}"
        RESULT_VARIABLE render_result
        OUTPUT_FILE "${ACTUAL}/manifest.first"
        ERROR_VARIABLE render_error
    )
    if(render_result EQUAL 0)
        execute_process(
            COMMAND
                "${SPECGEN}" render ${input_args} --backend "${BACKEND}"
                ${root_args} --split wording
            WORKING_DIRECTORY "${ACTUAL}"
            RESULT_VARIABLE render_result
            OUTPUT_FILE "${ACTUAL}/manifest"
            ERROR_VARIABLE render_error
        )
    endif()
elseif(MODE STREQUAL "validate")
    # --validate reports to stderr and exits 1 when a finding is at error
    # severity, which is the whole point of this mode — that is the "success"
    # this case checks for, not a failure. Stdout is quiet by construction
    # (rendering is skipped once any Error finding is reported).
    execute_process(
        COMMAND "${SPECGEN}" render --from-ir "${INPUT}" --validate
        RESULT_VARIABLE render_result
        OUTPUT_QUIET
        ERROR_FILE "${ACTUAL}"
    )
else()
    message(FATAL_ERROR "run-golden.cmake: unknown MODE '${MODE}'")
endif()

if(DEFINED EXPECT_EXIT)
    set(expected_result "${EXPECT_EXIT}")
elseif(MODE STREQUAL "validate")
    set(expected_result 1)
else()
    set(expected_result 0)
endif()

if(NOT render_result EQUAL expected_result)
    if(NOT DEFINED render_error AND EXISTS "${ACTUAL}")
        file(READ "${ACTUAL}" render_error)
    endif()
    message(
        FATAL_ERROR
        "specgen failed (expected exit ${expected_result}, got ${render_result}):\n${render_error}"
    )
endif()

# The split mode compares a directory and a manifest rather than one file, so
# it does its own updating and comparing and returns before the single-file
# tail below.
if(MODE STREQUAL "split")
    if(UPDATE_GOLDEN)
        file(REMOVE_RECURSE "${EXPECTED}")
        file(COPY "${ACTUAL}/wording/" DESTINATION "${EXPECTED}")
        configure_file("${ACTUAL}/manifest" "${EXPECTED}.manifest" COPYONLY)
        message(STATUS "updated ${EXPECTED}")
        return()
    endif()

    if(NOT EXISTS "${EXPECTED}")
        message(
            FATAL_ERROR
            "missing golden directory ${EXPECTED}; run `make goldens` to create it"
        )
    endif()

    # Wholesale and idempotent (design §8): the second run wrote the same
    # manifest as the first, and — since the goldens below were captured from a
    # first run into an empty directory — the same bytes into the same files.
    execute_process(
        COMMAND
            "${CMAKE_COMMAND}" -E compare_files "${ACTUAL}/manifest.first"
            "${ACTUAL}/manifest"
        RESULT_VARIABLE compare_result
    )
    if(NOT compare_result EQUAL 0)
        message(
            FATAL_ERROR
            "regenerating twice was not a no-op: the two runs printed different manifests\n"
            "  diff -u '${ACTUAL}/manifest.first' '${ACTUAL}/manifest'"
        )
    endif()

    execute_process(
        COMMAND
            "${CMAKE_COMMAND}" -E compare_files "${ACTUAL}/manifest"
            "${EXPECTED}.manifest"
        RESULT_VARIABLE compare_result
    )
    if(NOT compare_result EQUAL 0)
        message(
            FATAL_ERROR
            "fragment manifest mismatch\n"
            "  expected: ${EXPECTED}.manifest\n"
            "  actual:   ${ACTUAL}/manifest\n"
            "  diff -u '${EXPECTED}.manifest' '${ACTUAL}/manifest'\n"
            "If the new output is correct, run `make goldens` to update."
        )
    endif()

    # The manifest agrees; now the set of files on disk and their contents.
    # The file *set* is checked separately from the manifest because a stale
    # fragment left behind by an earlier run is exactly what a manifest cannot
    # report.
    file(GLOB actual_files RELATIVE "${ACTUAL}/wording" "${ACTUAL}/wording/*")
    file(GLOB expected_files RELATIVE "${EXPECTED}" "${EXPECTED}/*")
    list(SORT actual_files)
    list(SORT expected_files)
    if(NOT actual_files STREQUAL expected_files)
        message(
            FATAL_ERROR
            "fragment set mismatch\n"
            "  expected: ${expected_files}\n"
            "  actual:   ${actual_files}\n"
            "If the new set is correct, run `make goldens` to update."
        )
    endif()

    foreach(fragment IN LISTS expected_files)
        execute_process(
            COMMAND
                "${CMAKE_COMMAND}" -E compare_files
                "${ACTUAL}/wording/${fragment}" "${EXPECTED}/${fragment}"
            RESULT_VARIABLE compare_result
        )
        if(NOT compare_result EQUAL 0)
            message(
                FATAL_ERROR
                "golden mismatch in fragment ${fragment}\n"
                "  expected: ${EXPECTED}/${fragment}\n"
                "  actual:   ${ACTUAL}/wording/${fragment}\n"
                "  diff -u '${EXPECTED}/${fragment}' '${ACTUAL}/wording/${fragment}'\n"
                "If the new output is correct, run `make goldens` to update."
            )
        endif()
    endforeach()
    return()
endif()

if(UPDATE_GOLDEN)
    configure_file("${ACTUAL}" "${EXPECTED}" COPYONLY)
    message(STATUS "updated ${EXPECTED}")
    return()
endif()

if(NOT EXISTS "${EXPECTED}")
    message(
        FATAL_ERROR
        "missing golden ${EXPECTED}; run `make goldens` to create it"
    )
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E compare_files "${ACTUAL}" "${EXPECTED}"
    RESULT_VARIABLE compare_result
)

if(NOT compare_result EQUAL 0)
    # message() reflows its argument, which mangles LaTeX beyond reading, so
    # report locations and let the reader use a real diff tool. Try to show one
    # if `diff` is present; either way the paths are the useful part.
    find_program(DIFF_TOOL diff)
    if(DIFF_TOOL)
        execute_process(
            COMMAND "${DIFF_TOOL}" -u "${EXPECTED}" "${ACTUAL}"
            OUTPUT_VARIABLE diff_text
            ERROR_QUIET
        )
    endif()
    message(
        FATAL_ERROR
        "golden mismatch\n"
        "  expected: ${EXPECTED}\n"
        "  actual:   ${ACTUAL}\n"
        "  diff -u '${EXPECTED}' '${ACTUAL}'\n"
        "${diff_text}\n"
        "If the new output is correct, run `make goldens` to update."
    )
endif()
