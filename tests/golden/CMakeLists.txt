# tests/golden/CMakeLists.txt                                      -*-CMake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Golden cases: checked-in input in, checked-in wording or IR out, compared
# byte for byte. `specgen_add_golden()` is the one registration path; every
# case below is just its distinguishing arguments.
set(GOLDEN_UPDATE_COMMANDS "")

# The clang-format that writes each generate-mode case's east-const twin (see
# the `.eastconst` sibling below). It comes from the pinned LLVM, the same one
# the front end links, so the flip and the formatting specgen itself does can
# never be two different clang-formats. Absent, the siblings are not
# registered -- they are a property check over the corpus, not a build
# requirement.
find_program(
    SPECGEN_CLANG_FORMAT
    NAMES clang-format
    HINTS "${LLVM_TOOLS_BINARY_DIR}"
    NO_DEFAULT_PATH
)
if(NOT SPECGEN_CLANG_FORMAT)
    message(
        STATUS
        "beman.specgen: no clang-format in ${LLVM_TOOLS_BINARY_DIR}; skipping the east-const goldens"
    )
endif()

# specgen_add_golden(<case> INPUT <path> [MODE generate|validate]
#                    [BACKEND <name>] [NO_VALIDATE]
#                    [EXTRA_ARGS <clang args>] [COMPILE_COMMANDS_DIR <dir>]
#                    [EXPECTED_DIR <dir>])
#
# Registers `golden.<case>` (run specgen, compare its output byte for byte
# against the checked-in expected file) and appends the matching
# regeneration step to GOLDEN_UPDATE_COMMANDS (propagated to the caller's
# scope), so `make goldens` stays wholesale.
#
# MODE omitted (render, the default): INPUT is checked-in IR JSON, run
# through `specgen render --backend latex`, compared against
# <case>/expected.tex. Runs on every lane.
#
# PAPER (render mode): add `--paper`, so the fragment comes out marked as
# added wording in the backend's own form -- an `::: add` div with
# added-paragraph numbering under mpark, `addedblock` and `WG21_CHANGE` under
# org, the draft's `addedblock` under latex.
#
# BASE_HEADING_LEVEL (render mode, mpark and org) and BASE_SECTION_DEPTH
# (render mode, latex): pass the matching `--base-<...>` option, moving where a
# top-level section starts. Two arguments rather than one because the two
# options are two quantities and the driver refuses each on the other's
# backends (issue #97); a case naming the wrong one for its BACKEND fails as
# the usage error it is, which is itself worth having a harness that cannot
# paper over.
#
# BACKEND (render mode only): render through a non-default backend. The
# test registers as `golden.<case>.<backend>` and compares against that
# backend's own extension in the same case directory (mpark -> expected.md,
# org -> expected.org), so one input renders to one expected file per backend
# and a case exercising three backends is three calls sharing a directory.
#
# MODE generate: INPUT is a corpus header, run through
# `specgen generate --emit-ir`, compared against <case>/expected.json.
# Needs the front end, which every build has.
# run-golden.cmake always adds `--no-compile-commands` to this invocation: the golden harness must never probe for a
# compile_commands.json, since a gitignored one at the repo root would make a
# generate-mode case's parse depend on whether a developer happens to have a
# build configured. Two arguments let a case supply compiler arguments
# instead, the two ways the front end accepts them:
#
# EXTRA_ARGS (generate mode only): a single string of clang arguments,
# space-split by run-golden.cmake and passed after a `--`, e.g.
# `EXTRA_ARGS "-I ${dir}"`. Exercises the `--` tail.
#
# COMPILE_COMMANDS_DIR (generate mode only): a directory holding a
# compile_commands.json, passed as `--compile-commands <dir>`. Exercises the
# database path. Generate this directory's compile_commands.json with
# `file(GENERATE ...)`/`configure_file()` before registering the case that
# names it.
#
# BASELINE (generate mode) and BASELINE_IR (render mode): the wording diff's
# baseline (docs/plans/wording-diff.md), a corpus header the INPUT header is
# diffed against, or an IR JSON the INPUT IR is. The compared output is then
# the *marked* document or its rendering. DIFF_CONTEXT passes `--diff-context`.
# A BASELINE case registers the `.roundtrip`, `.validate` and `.singlepass`
# siblings -- the last with the baseline on its one-pass side -- but not the
# `.quiet` or `.eastconst` ones, which the pair's own plain cases carry.
#
# SELFDIFF_IR (any mode): also register `golden.<case>.selfdiff`, the identity
# law at the command line: that IR diffed against itself under `all` renders
# the plain render's bytes.
#
# SOURCE (multi-valued; generate and diagnose modes): source files passed as
# `--source` after the header, whose documented member definitions supply the
# header's wording (issue #149). The `.eastconst` sibling is skipped for such a
# case: the flipped header is written to the build tree, and the source file
# goes on including the original.
#
# EXPECTED_DIR (generate mode only): read `expected.json` from this
# directory instead of `<case>/`, so a second way of reaching one parse (e.g.
# EXTRA_ARGS vs. COMPILE_COMMANDS_DIR) can be pinned against the *same*
# checked-in IR as the first — the strongest form of "these two are the same
# parse", since a diff between them would have to be a real difference rather
# than two golden files that merely happen to agree.
#
# MODE validate: INPUT is checked-in IR JSON, run through
# `specgen render --from-ir INPUT --validate`, its stderr compared against
# <case>/expected.diag (run-golden.cmake requires exit code 1, since a
# reported finding is the point of this mode). Needs no Clang, so it runs on
# every lane like the render-mode cases.
#
# MODE diagnose: INPUT is a corpus header, run through the same
# `generate --emit-ir` the generate mode uses, but with its *stderr* compared
# against <case>/expected.diag and the IR discarded — the build-time findings
# as golden text. A case whose findings include an error says EXPECT_EXIT 1:
# the IR is written and the run then fails (issue #350).
#
# MODE split: INPUT is checked-in IR JSON, run through
# `specgen render --split` twice into one scratch directory; the fragments are
# compared against <case>/expected.<backend>/ and the printed manifest against
# <case>/expected.<backend>.manifest. BACKEND is required (it picks the
# extension as well as the expected directory) and ROOT, if given, is passed
# through as `--root`. Needs no Clang, like render.
#
# MODE depfile: INPUT is a header, run through `specgen generate` with
# `--depfile`, and the *dependency fragment* is what gets compared. Run from the header's own directory and with a fixed
# `--dep-target`, so every path in the compared bytes is relative: a fragment
# is nothing but paths, and an absolute build path in one would make the golden
# machine-specific. ALSO_INPUT adds further headers, so a paper's fragment —
# the union of what all its parses read — is pinned too.
#
# ALSO_INPUT (multi-valued; split, render and depfile modes): further inputs of
# whatever kind the mode reads — IR JSON for split and render, headers for
# depfile. The several documents of one paper (issue #109), rendered into one
# directory under one manifest, joined into one output, or read for one
# dependency fragment. ROOT may then be multi-valued too, one per input in the
# same order, since `--root` pairs with the inputs. VALIDATE (an option) adds
# `--validate`, so the case also pins that the paper validates across the union
# of its documents' names: a finding at error severity would fail the run.
function(specgen_add_golden case)
    set(one_value_args
        INPUT
        MODE
        BACKEND
        EXPECT_EXIT
        BASE_HEADING_LEVEL
        BASE_SECTION_DEPTH
        EXTRA_ARGS
        COMPILE_COMMANDS_DIR
        EXPECTED_DIR
        BASELINE
        BASELINE_IR
        BASELINE_DRAFT_SLICE
        INHERIT_DRAFT_SLICE
        DIFF_CONTEXT
        SELFDIFF_IR
    )
    # ROOT is multi-valued because --root pairs with the inputs: a paper case
    # names one root per input, in order. ALSO_INPUT carries the further
    # inputs. Both are |-joined below — a ;-list would not survive the test
    # command line, the same trap tests/tidy's harness records.
    cmake_parse_arguments(
        ARG
        "NO_VALIDATE;PAPER;VALIDATE"
        "${one_value_args}"
        "ROOT;ALSO_INPUT;SOURCE;SECTION;SECTION_NUMBERS"
        ${ARGN}
    )

    # A backend-qualified case shares its directory with the default-backend
    # one, so the test name and the scratch file carry the suffix too.
    set(test_name "golden.${case}")
    set(stem "${case}")
    if(ARG_BACKEND)
        set(test_name "golden.${case}.${ARG_BACKEND}")
        set(stem "${case}.${ARG_BACKEND}")
    endif()

    set(case_dir "${CMAKE_CURRENT_SOURCE_DIR}/${case}")
    # EXPECTED_DIR: read expected.json from a different case's
    # directory than this one's, so a second golden reaching the same parse a
    # different way can be pinned against the exact same checked-in IR.
    set(expected_dir "${case_dir}")
    if(ARG_EXPECTED_DIR)
        set(expected_dir "${ARG_EXPECTED_DIR}")
    endif()
    if(ARG_MODE STREQUAL "split")
        # A directory of fragments, not a file; ACTUAL is the scratch root the
        # driver is run from, so the manifest it prints stays relative.
        set(expected "${case_dir}/expected.${ARG_BACKEND}")
        set(actual "${CMAKE_CURRENT_BINARY_DIR}/${stem}.split")
    elseif(ARG_MODE STREQUAL "generate" OR ARG_MODE STREQUAL "import")
        set(expected "${expected_dir}/expected.json")
        set(actual "${CMAKE_CURRENT_BINARY_DIR}/${stem}.json")
    elseif(
        ARG_MODE STREQUAL "diagnose"
        OR ARG_MODE STREQUAL "validate"
        OR ARG_MODE STREQUAL "import-diagnose"
    )
        set(expected "${case_dir}/expected.diag")
        set(actual "${CMAKE_CURRENT_BINARY_DIR}/${stem}.diag")
    elseif(ARG_MODE STREQUAL "depfile")
        set(expected "${case_dir}/expected.d")
        set(actual "${CMAKE_CURRENT_BINARY_DIR}/${stem}.d")
    elseif(ARG_BACKEND STREQUAL "mpark")
        set(expected "${case_dir}/expected.md")
        set(actual "${CMAKE_CURRENT_BINARY_DIR}/${stem}.md")
    elseif(ARG_BACKEND STREQUAL "org")
        set(expected "${case_dir}/expected.org")
        set(actual "${CMAKE_CURRENT_BINARY_DIR}/${stem}.org")
    else()
        set(expected "${case_dir}/expected.tex")
        set(actual "${CMAKE_CURRENT_BINARY_DIR}/${stem}.tex")
    endif()

    set(case_args
        "-DSPECGEN=$<TARGET_FILE:specgen>"
        "-DINPUT=${ARG_INPUT}"
        "-DEXPECTED=${expected}"
        "-DACTUAL=${actual}"
    )
    if(ARG_MODE)
        list(APPEND case_args "-DMODE=${ARG_MODE}")
    endif()
    if(ARG_BACKEND)
        list(APPEND case_args "-DBACKEND=${ARG_BACKEND}")
    endif()
    if(ARG_PAPER)
        list(APPEND case_args "-DPAPER=ON")
    endif()
    if(ARG_ROOT)
        string(REPLACE ";" "|" _root_joined "${ARG_ROOT}")
        list(APPEND case_args "-DROOT=${_root_joined}")
        unset(_root_joined)
    endif()
    if(ARG_ALSO_INPUT)
        string(REPLACE ";" "|" _also_joined "${ARG_ALSO_INPUT}")
        list(APPEND case_args "-DALSO_INPUTS=${_also_joined}")
        unset(_also_joined)
    endif()
    if(ARG_SOURCE)
        string(REPLACE ";" "|" _sources_joined "${ARG_SOURCE}")
        list(APPEND case_args "-DSOURCES=${_sources_joined}")
    endif()
    if(ARG_SECTION)
        string(REPLACE ";" "|" _sections_joined "${ARG_SECTION}")
        list(APPEND case_args "-DSECTIONS=${_sections_joined}")
        unset(_sections_joined)
    endif()
    if(ARG_VALIDATE)
        list(APPEND case_args "-DVALIDATE=ON")
    endif()
    if(ARG_BASE_HEADING_LEVEL)
        list(APPEND case_args "-DBASE_HEADING_LEVEL=${ARG_BASE_HEADING_LEVEL}")
    endif()
    if(ARG_BASE_SECTION_DEPTH)
        list(APPEND case_args "-DBASE_SECTION_DEPTH=${ARG_BASE_SECTION_DEPTH}")
    endif()
    if(ARG_SECTION_NUMBERS)
        string(REPLACE ";" "|" _section_numbers "${ARG_SECTION_NUMBERS}")
        list(APPEND case_args "-DSECTION_NUMBERS=${_section_numbers}")
    endif()
    if(DEFINED ARG_EXPECT_EXIT)
        list(APPEND case_args "-DEXPECT_EXIT=${ARG_EXPECT_EXIT}")
    endif()
    if(ARG_BASELINE)
        list(APPEND case_args "-DBASELINE=${ARG_BASELINE}")
    endif()
    if(ARG_BASELINE_IR)
        list(APPEND case_args "-DBASELINE_IR=${ARG_BASELINE_IR}")
    endif()
    # BASELINE_DRAFT_SLICE: a slice of the working draft (tests/corpus/
    # standard-slices) staged as `<stable-name>.tex` in a scratch directory,
    # which is what `--baseline-draft` reads. The corpus keeps `.slice`
    # files; the staging is a copy at configure time.
    set(inherit_draft_dir "")
    if(ARG_INHERIT_DRAFT_SLICE)
        set(inherit_draft_dir "${CMAKE_CURRENT_BINARY_DIR}/${case}.inherit")
        configure_file(
            "${ARG_INHERIT_DRAFT_SLICE}"
            "${inherit_draft_dir}/utilities.tex"
            COPYONLY
        )
        list(APPEND case_args "-DINHERIT_DRAFT=${inherit_draft_dir}")
    endif()
    set(baseline_draft_dir "")
    if(ARG_BASELINE_DRAFT_SLICE)
        set(baseline_draft_dir "${CMAKE_CURRENT_BINARY_DIR}/${case}.draft")
        cmake_path(GET ARG_BASELINE_DRAFT_SLICE STEM _slice_stem)
        configure_file(
            "${ARG_BASELINE_DRAFT_SLICE}"
            "${baseline_draft_dir}/${_slice_stem}.tex"
            COPYONLY
        )
        list(APPEND case_args "-DBASELINE_DRAFT=${baseline_draft_dir}")
    endif()
    if(ARG_DIFF_CONTEXT)
        list(APPEND case_args "-DDIFF_CONTEXT=${ARG_DIFF_CONTEXT}")
    endif()
    if(ARG_EXTRA_ARGS)
        list(APPEND case_args "-DEXTRA_ARGS=${ARG_EXTRA_ARGS}")
    endif()
    if(ARG_COMPILE_COMMANDS_DIR)
        list(
            APPEND case_args
            "-DCOMPILE_COMMANDS_DIR=${ARG_COMPILE_COMMANDS_DIR}"
        )
    endif()

    add_test(
        NAME ${test_name}
        COMMAND
            ${CMAKE_COMMAND} ${case_args} -P
            "${CMAKE_CURRENT_SOURCE_DIR}/run-golden.cmake"
    )

    # Every generate-mode golden round-trips: the IR JSON checked in as
    # expected.json must read back and render. This gate reads the *checked-in*
    # expected file, not this run's output, which keeps the case independent
    # of test ordering. A nonzero exit fails the test, so no comparison script
    # is needed; the rendered text is written to the build tree and discarded.
    #
    # The `.validate` sibling is the same idea one step further: every
    # corpus header satisfies design §9's coverage invariant, so `--validate`
    # over its checked-in IR must be silent. This is what keeps the corpus
    # honest — without a gate, a header that declares an entity and never
    # specifies it would go unnoticed.
    #
    # NO_VALIDATE is the opt-out: a corpus header written *deliberately* to
    # violate a validator skips the silence demand. It is not a way to stop
    # checking — `spec_namespace.hpp`, the one header that takes it, is
    # validated by a MODE validate case over this same expected.json, which
    # pins the finding as golden text. Demanding the exact diagnostic is a
    # stronger gate than demanding none.
    if(ARG_MODE STREQUAL "generate")
        add_test(
            NAME golden.${case}.roundtrip
            COMMAND
                $<TARGET_FILE:specgen> render --from-ir "${expected}" -o
                "${CMAKE_CURRENT_BINARY_DIR}/${case}.roundtrip.tex"
        )
        # The `.singlepass` sibling: `generate <header>` renders through the
        # backends without the IR ever becoming a file, so its wording must be
        # the bytes `render --from-ir <expected.json>` produces. There is no
        # third golden to keep -- the comparison is against this run's render of
        # the checked-in IR, which golden.<case> already pins.
        set(single_pass_args
            "-DSPECGEN=$<TARGET_FILE:specgen>"
            "-DHEADER=${ARG_INPUT}"
            "-DIR=${expected}"
            "-DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/${case}.singlepass"
        )
        if(ARG_EXTRA_ARGS)
            list(APPEND single_pass_args "-DEXTRA_ARGS=${ARG_EXTRA_ARGS}")
        endif()
        if(ARG_SOURCE)
            list(APPEND single_pass_args "-DSOURCES=${_sources_joined}")
        endif()
        if(ARG_BASELINE)
            list(APPEND single_pass_args "-DBASELINE=${ARG_BASELINE}")
        endif()
        if(baseline_draft_dir)
            list(
                APPEND single_pass_args
                "-DBASELINE_DRAFT=${baseline_draft_dir}"
            )
        endif()
        if(inherit_draft_dir)
            list(APPEND single_pass_args "-DINHERIT_DRAFT=${inherit_draft_dir}")
        endif()
        if(ARG_DIFF_CONTEXT)
            list(APPEND single_pass_args "-DDIFF_CONTEXT=${ARG_DIFF_CONTEXT}")
        endif()
        if(ARG_COMPILE_COMMANDS_DIR)
            list(
                APPEND single_pass_args
                "-DCOMPILE_COMMANDS_DIR=${ARG_COMPILE_COMMANDS_DIR}"
            )
        endif()
        add_test(
            NAME golden.${case}.singlepass
            COMMAND
                ${CMAKE_COMMAND} ${single_pass_args} -P
                "${CMAKE_CURRENT_SOURCE_DIR}/run-single-pass.cmake"
        )
        if(NOT ARG_NO_VALIDATE)
            add_test(
                NAME golden.${case}.validate
                COMMAND
                    $<TARGET_FILE:specgen> render --from-ir "${expected}"
                    --validate -o
                    "${CMAKE_CURRENT_BINARY_DIR}/${case}.validate.tex"
            )
        endif()
        # The `.quiet` sibling: the header's markup must draw no finding. The
        # golden above compares the IR on stdout and never looks at stderr, so
        # a typo in an ordinary corpus header warned on every run and nothing
        # noticed (issue #65) -- the mirror of the silence `.validate` demands
        # from the validator. A header whose finding is the point gets a
        # `MODE diagnose` case, which pins the exact text; that is why there is
        # no opt-out flag here.
        #
        # Skipped for a COMPILE_COMMANDS_DIR case: reading a database is itself
        # reported on stderr, so silence is the wrong demand. Those cases pair
        # with an EXTRA_ARGS twin reaching the same parse, and the twin carries
        # the gate.
        if(
            NOT ARG_COMPILE_COMMANDS_DIR
            AND NOT ARG_BASELINE
            AND NOT ARG_BASELINE_DRAFT_SLICE
            AND NOT ARG_INHERIT_DRAFT_SLICE
        )
            set(quiet_args
                "-DSPECGEN=$<TARGET_FILE:specgen>"
                "-DINPUT=${ARG_INPUT}"
                "-DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/${case}.quiet.json"
            )
            if(ARG_EXTRA_ARGS)
                list(APPEND quiet_args "-DEXTRA_ARGS=${ARG_EXTRA_ARGS}")
            endif()
            if(ARG_SOURCE)
                list(APPEND quiet_args "-DSOURCES=${_sources_joined}")
            endif()
            add_test(
                NAME golden.${case}.quiet
                COMMAND
                    ${CMAKE_COMMAND} ${quiet_args} -P
                    "${CMAKE_CURRENT_SOURCE_DIR}/run-quiet.cmake"
            )
        endif()
        # The `.eastconst` sibling: the same header written `T const&` instead
        # of `const T&` must produce the same IR, because the draft writes
        # `const T&` whatever the library wrote (issue #39). The east-const
        # spelling is generated by clang-format at test time rather than
        # checked in -- corpus headers are clang-format-controlled, so a
        # committed one would be rewritten west by the next `make lint` and the
        # case would stop testing anything.
        #
        # Skipped for a COMPILE_COMMANDS_DIR case: its database names the
        # corpus path, and the flipped header is in the build tree. Nothing is
        # lost -- those cases exist in pairs reaching one parse two ways, and
        # the EXTRA_ARGS half of the pair carries the flip.
        if(
            SPECGEN_CLANG_FORMAT
            AND NOT ARG_COMPILE_COMMANDS_DIR
            AND NOT ARG_SOURCE
            AND NOT ARG_BASELINE
            AND NOT ARG_BASELINE_DRAFT_SLICE
            AND NOT ARG_INHERIT_DRAFT_SLICE
        )
            set(flip_args
                "-DCLANG_FORMAT=${SPECGEN_CLANG_FORMAT}"
                "-DSPECGEN=$<TARGET_FILE:specgen>"
                "-DHEADER=${ARG_INPUT}"
                "-DEXPECTED=${expected}"
                "-DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/${case}.eastconst.json"
            )
            if(ARG_EXTRA_ARGS)
                list(APPEND flip_args "-DEXTRA_ARGS=${ARG_EXTRA_ARGS}")
            endif()
            add_test(
                NAME golden.${case}.eastconst
                COMMAND
                    ${CMAKE_COMMAND} ${flip_args} -P
                    "${CMAKE_CURRENT_SOURCE_DIR}/run-qualifier-flip.cmake"
            )
        endif()
    endif()

    if(ARG_SELFDIFF_IR)
        add_test(
            NAME ${test_name}.selfdiff
            COMMAND
                ${CMAKE_COMMAND} "-DSPECGEN=$<TARGET_FILE:specgen>"
                "-DIR=${ARG_SELFDIFF_IR}"
                "-DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/${stem}.selfdiff" -P
                "${CMAKE_CURRENT_SOURCE_DIR}/run-selfdiff.cmake"
        )
    endif()

    list(
        APPEND GOLDEN_UPDATE_COMMANDS
        COMMAND
        ${CMAKE_COMMAND}
        ${case_args}
        -DUPDATE_GOLDEN=ON
        -P
        "${CMAKE_CURRENT_SOURCE_DIR}/run-golden.cmake"
    )
    set(GOLDEN_UPDATE_COMMANDS "${GOLDEN_UPDATE_COMMANDS}" PARENT_SCOPE)
endfunction()

# Render-mode cases: checked-in IR in, checked-in wording out. Registered on
# every lane.
specgen_add_golden(
    value_or
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/value_or/input.json"
)
specgen_add_golden(
    converting_ctor
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/converting_ctor/input.json"
)

# The same two inputs through the mpark/wg21 backend. Rendering the
# *identical* IR to a second target is the point — a difference between
# expected.tex and expected.md is a backend difference by construction, since
# nothing else in the pipeline moved.
#
# `value_or` covers the itemdecl fence, a sentence-form Mandates, the
# "Equivalent to:" block, and the index entry this backend drops (design §8).
# `converting_ctor` covers the rest of the vocabulary: an itemize as a nested
# `[#.#]{.pnum}` sublist, a `\seebelow` span inside a code fence, and a
# RefInline in prose.
specgen_add_golden(
    value_or
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/value_or/input.json"
)
specgen_add_golden(
    converting_ctor
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/converting_ctor/input.json"
)

# The same two inputs again, through the org backend. Three renderings of
# one IR is what makes a difference between the three expected files a backend
# difference by construction -- and for this pair of backends it also pins the
# *agreement* that matters: the bytes inside an org `#+begin_itemdecl` and
# inside the draft's `\begin{itemdecl}` are the same bytes, because org exports
# the one to the other. Compare `converting_ctor/expected.org`'s `@\seebelow@`
# against `expected.tex`'s.
specgen_add_golden(
    value_or
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/value_or/input.json"
)
specgen_add_golden(
    converting_ctor
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/converting_ctor/input.json"
)

# Paper mode. Its own fixture rather than a second rendering of one of
# the two above, because what it has to show is *sequence* -- the added-paragraph
# literals run x, x+1, x+2 within a wording div and restart in the next one, and
# a sublist takes its lead-in paragraph's literal. That needs several numbered
# paragraphs across two sections, which neither single-item case has. It also
# pins the two nodes that paper mode must leave alone: a top-level synopsis takes
# no wording div, so it takes no numbering either.
specgen_add_golden(
    paper_mode
    BACKEND mpark
    PAPER
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/paper_mode/input.json"
)
specgen_add_golden(
    paper_mode_org
    BACKEND org
    PAPER
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/paper_mode/input.json"
)
# The LaTeX backend, which refused `--paper` until the wording diff gave it
# the draft's own `addedblock` to emit (docs/plans/wording-diff.md).
specgen_add_golden(
    paper_mode_latex
    PAPER
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/paper_mode/input.json"
)

# The wording diff proper (docs/plans/wording-diff.md), over the corpus pair
# tests/corpus/diff/gadget.before.hpp and gadget.after.hpp. The two headers
# are ordinary generate goldens first, with every sibling a corpus header
# gets. `diff_gadget` is the after header diffed against the before one: its
# expected.json is the *marked* document, its `.singlepass` sibling demands
# that `generate --baseline-header` render what `render --from-ir` of that
# marked IR does, and its `.selfdiff` sibling pins the identity law on the
# after header's own IR. `diff_gadget_items` is the same diff under the
# `items` context, where `level()` -- the one member that did not change --
# collapses to the ellipsis. The `_wording` cases render the marked IR through
# each backend, and `diff_gadget_render` reaches the same mpark bytes by the
# other route, `render --baseline-ir` over the two plain IRs.
specgen_add_golden(
    diff_gadget_before
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/diff/gadget.before.hpp"
)
specgen_add_golden(
    diff_gadget_after
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/diff/gadget.after.hpp"
)
specgen_add_golden(
    diff_gadget
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/diff/gadget.after.hpp"
    BASELINE "${PROJECT_SOURCE_DIR}/tests/corpus/diff/gadget.before.hpp"
    SELFDIFF_IR "${CMAKE_CURRENT_SOURCE_DIR}/diff_gadget_after/expected.json"
)
specgen_add_golden(
    diff_gadget_items
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/diff/gadget.after.hpp"
    BASELINE "${PROJECT_SOURCE_DIR}/tests/corpus/diff/gadget.before.hpp"
    DIFF_CONTEXT items
)
specgen_add_golden(
    diff_gadget_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_gadget/expected.json"
)
specgen_add_golden(
    diff_gadget_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_gadget/expected.json"
)
specgen_add_golden(
    diff_gadget_wording
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_gadget/expected.json"
)
specgen_add_golden(
    diff_gadget_items_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_gadget_items/expected.json"
)
specgen_add_golden(
    diff_gadget_render
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_gadget_after/expected.json"
    BASELINE_IR "${CMAKE_CURRENT_SOURCE_DIR}/diff_gadget_before/expected.json"
)

# The wording diff against the working draft (docs/plans/draft-import.md):
# `generate --baseline-draft` reads the top-level section the header generates
# out of a slice of the draft's LaTeX, by stable name, and diffs against it.
# The slice is the importer's own corpus input, so this pins the whole path --
# find the section, import it, pair it, mark it -- in one case, with the
# usual single-pass sibling demanding the same bytes from `render`.
specgen_add_golden(
    diff_optional_assign
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/diff/optional_assign.hpp"
    BASELINE_DRAFT_SLICE
        "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/optional.assign.slice"
)
specgen_add_golden(
    diff_optional_assign_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_optional_assign/expected.json"
)

# `\asdraft` on a class and on a section's prose, and `\asdraft-synopsis`
# (docs/plans/draft-import.md): a header whose whole change to [func.wrap.move]
# is `constexpr` writes none of the draft's wording. The general prose, the
# class's description and every member's description are the draft's; the
# synopsis is the draft's too, patched from the declarations, so the diff is
# the specifier. Its `.validate` sibling is the synopsis check, which must be
# silent once the patch has run.
specgen_add_golden(
    diff_func_wrap_move_asdraft
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/diff/func_wrap_move_asdraft.hpp"
    BASELINE_DRAFT_SLICE
        "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/func.wrap.move.slice"
    DIFF_CONTEXT items
)
specgen_add_golden(
    diff_func_wrap_move_asdraft_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_func_wrap_move_asdraft/expected.json"
)

# A member the class has from a base class (issue #329): `operator()` is
# declared by a detached item and not by the class, so `\asdraft-synopsis` has
# no declaration of the class's to patch its line from. It takes `constexpr`
# from the item, and the diff marks the specifier on the synopsis line and on
# the item alike. Its `.validate` sibling is silent: the synopsis line agrees
# with the base class's declaration of `operator()` (issue #342).
specgen_add_golden(
    diff_func_wrap_move_base_call
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/diff/func_wrap_move_base_call.hpp"
    BASELINE_DRAFT_SLICE
        "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/func.wrap.move.slice"
    DIFF_CONTEXT items
)
specgen_add_golden(
    diff_func_wrap_move_base_call_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_func_wrap_move_base_call/expected.json"
)

# `--inherit-draft`: the same header, with the draft only supplying what
# `\asdraft` inherits and the wording rendered plain, which is the paper's own
# wording and not its diff. The IR is the unmarked document, and the latex
# render is the draft's [func.wrap.move] with `constexpr` on the members.
specgen_add_golden(
    inherit_func_wrap_move
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/diff/func_wrap_move_asdraft.hpp"
    INHERIT_DRAFT_SLICE
        "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/func.wrap.move.slice"
)
specgen_add_golden(
    inherit_func_wrap_move_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/inherit_func_wrap_move/expected.json"
)

# `\asdraft` on an exposition-only concept at namespace scope pairs by its
# synopsis's declaration with the draft's item, which has no description of
# its own, and inherits the paragraphs after it (issue #332).
specgen_add_golden(
    inherit_namespace_expos
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_asdraft_namespace_expos.hpp"
    INHERIT_DRAFT_SLICE
        "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/concept.booleantestable.slice"
)
specgen_add_golden(
    inherit_namespace_expos_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/inherit_namespace_expos/expected.json"
)
specgen_add_golden(
    inherit_func_wrap_move_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/inherit_func_wrap_move/expected.json"
)

# `\asdraft` (docs/plans/draft-import.md): two members take their descriptions
# from the same draft slice, one with a requires-clause whose derived
# Constraints the inherited bullets are validated against, with `\covers` for
# the one predicate the draft spells differently. The marked IR's `.validate`
# sibling is that check: it must be silent. Under the `items` context the
# diff shows what the paper changed -- nothing, for these two members, since
# the draft's one-line template head and the generator's two-line one are
# the same code -- and the rest of the draft's section as removed.
specgen_add_golden(
    diff_optional_asdraft
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/diff/optional_assign_asdraft.hpp"
    BASELINE_DRAFT_SLICE
        "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/optional.assign.slice"
    DIFF_CONTEXT items
)
specgen_add_golden(
    diff_optional_asdraft_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_optional_asdraft/expected.json"
)
# With no baseline there is nothing to inherit from: that is an error naming the
# flags, not wording that quietly lacks its descriptions.
add_test(
    NAME golden.diff_optional_asdraft.nobaseline
    COMMAND
        $<TARGET_FILE:specgen> generate
        "${PROJECT_SOURCE_DIR}/tests/corpus/diff/optional_assign_asdraft.hpp"
        --no-compile-commands -o
        "${CMAKE_CURRENT_BINARY_DIR}/diff_optional_asdraft.nobaseline.tex"
)
set_tests_properties(
    golden.diff_optional_asdraft.nobaseline
    PROPERTIES
        PASS_REGULAR_EXPRESSION
            "takes a description from a baseline; name one with --baseline-draft"
)

# --section-number (issue #265): a fragment cannot know which subclause of the
# draft it is, so the author gives the number and the latex backend writes
# `\\clausenumber{N}` ahead of the section. `gadget.observe` is numbered and
# `gadget.syn` is not, so the case shows both a numbered and a bare section.
specgen_add_golden(
    section_number
    SECTION_NUMBERS "gadget.observe=22.10.17.4"
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/base_level/input.json"
)

# The wording diff's marks (docs/plans/wording-diff.md), rendered by all three
# backends from one hand-marked IR: an added and a removed section, item,
# element and free paragraph; a prose run holding a code inline and a
# cross-reference; a code run holding an exposition-only span, in a synopsis,
# a signature and an *Equivalent to* body, and one holding `&&`, which LaTeX
# must escape there (issue #410); and an added paragraph between
# retained ones, so the numbering shows `#`, `x`, `#`. No `--paper`: the
# marks are the IR's own, and this pins that they render without it.
specgen_add_golden(
    diff_marks
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_marks/input.json"
)
specgen_add_golden(
    diff_marks
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_marks/input.json"
)
specgen_add_golden(
    diff_marks
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_marks/input.json"
)

# The italic inlines the draft's \\placeholder, \\cv and \\oldconcept print as,
# rendered by all three backends from one hand-written IR: placeholders and
# named requirements in running prose, against punctuation, and inside a
# changed run. mpark and org take the look of the LaTeX rendering, in their
# own emphasis forms.
specgen_add_golden(
    inline_kinds
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/inline_kinds/input.json"
)
specgen_add_golden(
    inline_kinds
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/inline_kinds/input.json"
)
specgen_add_golden(
    inline_kinds
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/inline_kinds/input.json"
)

# A block that is not prose and opens a numbered paragraph of its own (issue
# #321): a note, an example, a code block and a list, each after a `\pnum` in
# the middle of a body, as the draft writes a note that stands apart from the
# prose before it. Beside them, the two shapes that already worked: a note
# first in a description, and a note in the paragraph before it.
specgen_add_golden(
    numbered_blocks
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/numbered_blocks/input.json"
)
specgen_add_golden(
    numbered_blocks
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/numbered_blocks/input.json"
)
specgen_add_golden(
    numbered_blocks
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/numbered_blocks/input.json"
)

# The draft importer (docs/plans/draft-import.md): a slice of the working
# draft's LaTeX read into IR, and that IR rendered by each backend. The slices
# are copied into tests/corpus/standard-slices with their revision recorded, so no
# checkout of the draft is needed. The wording goldens read the import golden's
# own expected.json, so one pin covers both halves.
specgen_add_golden(
    draft_func_wrap_move
    MODE import
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/func.wrap.move.slice"
    SECTION func.wrap.move
)
specgen_add_golden(
    draft_func_wrap_move_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_func_wrap_move/expected.json"
)
specgen_add_golden(
    draft_func_wrap_move_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_func_wrap_move/expected.json"
)
specgen_add_golden(
    draft_func_wrap_move_wording
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_func_wrap_move/expected.json"
)

# [func.wrap.ref] is the subclause that uses the draft's vocabulary most widely
# of the three wrappers: a bare `\ref`, `\cvqual`, `\exposconcept`, `\opt`,
# a `\newline` inside `\tcode`, and the no-italic-correction forms (issues
# #306 and #307). The `_findings` case pins what the importer reports for it,
# which is what a paper's build sees on every run.
specgen_add_golden(
    draft_func_wrap_ref
    MODE import
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/func.wrap.ref.slice"
    SECTION func.wrap.ref
)
specgen_add_golden(
    draft_func_wrap_ref_findings
    MODE import-diagnose
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/func.wrap.ref.slice"
    SECTION func.wrap.ref
)
specgen_add_golden(
    draft_func_wrap_ref_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_func_wrap_ref/expected.json"
)
specgen_add_golden(
    draft_func_wrap_ref_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_func_wrap_ref/expected.json"
)
specgen_add_golden(
    draft_func_wrap_ref_wording
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_func_wrap_ref/expected.json"
)

# [bit.cast] has a Constant When element (issue #566), which the draft added to
# [structure.specifications] between Mandates and Preconditions. It is an
# element of its own in the IR and in every backend, and the import reports
# nothing about it.
specgen_add_golden(
    draft_bit_cast
    MODE import
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/bit.cast.slice"
    SECTION bit.cast
)
specgen_add_golden(
    draft_bit_cast_findings
    MODE import-diagnose
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/bit.cast.slice"
    SECTION bit.cast
)
specgen_add_golden(
    draft_bit_cast_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_bit_cast/expected.json"
)
specgen_add_golden(
    draft_bit_cast_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_bit_cast/expected.json"
)
specgen_add_golden(
    draft_bit_cast_wording
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_bit_cast/expected.json"
)

# A keyword named in prose: [optional.ctor] writes "the expression inside
# \keyword{explicit}" three times. It is code that is one keyword span, which
# the LaTeX backend writes back as the macro and the others as code, and the
# import reports nothing about it.
specgen_add_golden(
    draft_optional_ctor
    MODE import
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/optional.ctor.slice"
    SECTION optional.ctor
)
specgen_add_golden(
    draft_optional_ctor_findings
    MODE import-diagnose
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/optional.ctor.slice"
    SECTION optional.ctor
)
specgen_add_golden(
    draft_optional_ctor_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_optional_ctor/expected.json"
)
specgen_add_golden(
    draft_optional_ctor_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_optional_ctor/expected.json"
)
specgen_add_golden(
    draft_optional_ctor_wording
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_optional_ctor/expected.json"
)

# A range in prose: [vector.data] says "\range{data()}{data() + size()} is a
# valid range". It is a range inline, which the LaTeX backend writes back as
# the macro and the others as the code it prints as, and the import reports
# nothing about it.
specgen_add_golden(
    draft_vector_data
    MODE import
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/vector.data.slice"
    SECTION vector.data
)
specgen_add_golden(
    draft_vector_data_findings
    MODE import-diagnose
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/vector.data.slice"
    SECTION vector.data
)
specgen_add_golden(
    draft_vector_data_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_vector_data/expected.json"
)
specgen_add_golden(
    draft_vector_data_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_vector_data/expected.json"
)
specgen_add_golden(
    draft_vector_data_wording
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_vector_data/expected.json"
)

# A list item holding a code block (issue #367): [expected.object.assign]
# writes three `\item`s whose text ends "equivalent to:" and a codeblock. The
# item is its paragraph and the code block after it, in every backend.
specgen_add_golden(
    draft_expected_object_assign
    MODE import
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/expected.object.assign.slice"
    SECTION expected.object.assign
)
specgen_add_golden(
    draft_expected_object_assign_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_expected_object_assign/expected.json"
)
specgen_add_golden(
    draft_expected_object_assign_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_expected_object_assign/expected.json"
)
specgen_add_golden(
    draft_expected_object_assign_wording
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_expected_object_assign/expected.json"
)

# A `floattable` with `\chdr`/`\rhdr`/`\lhdr` headings (issue #367), the
# cross-product shape a `lib2dtab2` has: read as a two-dimensional table, and
# written back by the LaTeX backend as the `floattable` it was, with its
# column specification. mpark and org write it as any such table.
specgen_add_golden(
    draft_expected_object_swap
    MODE import
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/expected.object.swap.slice"
    SECTION expected.object.swap
)
specgen_add_golden(
    draft_expected_object_swap_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_expected_object_swap/expected.json"
)
specgen_add_golden(
    draft_expected_object_swap_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_expected_object_swap/expected.json"
)
specgen_add_golden(
    draft_expected_object_swap_wording
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_expected_object_swap/expected.json"
)

# A subclause with library tables and references to them, which the importer
# reads into the two table kinds and TableRef.
specgen_add_golden(
    draft_optional_assign
    MODE import
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/optional.assign.slice"
    SECTION optional.assign
)
specgen_add_golden(
    draft_optional_assign_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_optional_assign/expected.json"
)
specgen_add_golden(
    draft_optional_assign_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_optional_assign/expected.json"
)
specgen_add_golden(
    draft_optional_assign_wording
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/draft_optional_assign/expected.json"
)

# Base level, all three backends over one nested fixture. The option existed in
# every backend's Options and could not be set from the command line, so a
# paper writing its own sections at `##` got its generated clauses at `##` too
# -- siblings of "Abstract" rather than children of the "Wording" heading that
# introduces them (issue #97). What the three cases have to show is that the
# *origin* moves and the descent does not: the fixture nests three sections
# deep, so each expected file steps 3/4/5 (or `###`/`####`/`#####`) from a base
# one level off its backend's default. Rendering one IR to three targets makes
# a difference between the expected files a backend difference by construction,
# exactly as the value_or/converting_ctor triple does -- and here it also pins
# the thing the two option names exist to keep apart, since a base of 3 means
# `###` to mpark and `\rSec3` is the default the LaTeX case moves *off* of.
specgen_add_golden(
    base_level
    BASE_SECTION_DEPTH 2
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/base_level/input.json"
)
specgen_add_golden(
    base_level
    BACKEND mpark
    BASE_HEADING_LEVEL 3
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/base_level/input.json"
)
specgen_add_golden(
    base_level
    BACKEND org
    BASE_HEADING_LEVEL 3
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/base_level/input.json"
)

# Validate-mode case: a nested section (so the context prefix
# composes), one well-formed CodeText, and one overlapping-span table.
# Needs no Clang, so — like the render-mode cases above — it registers on
# every lane.
specgen_add_golden(
    validate_spans
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/validate_spans/input.json"
)

# Validate-mode case: design §9's coverage invariant, both directions,
# over a hand-written roster — an unaccounted-for declaration, a description
# routed to a section that does not exist, and one routed to nothing, against
# a full set of dispositions that must stay silent. Hand-written IR rather
# than a corpus header precisely so it needs no Clang: the front end records
# what it saw, and the rule that judges it is Tier A's.
specgen_add_golden(
    validate_coverage
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/validate_coverage/input.json"
)

# A synopsis that is text -- authored or inherited -- against the synopsis the
# class's own declarations generate (`declared`): a specifier the two disagree
# on, and a declaration only one side has. Warnings, so the render is not
# suppressed and the exit is 0.
specgen_add_golden(
    validate_synopsis_agreement
    MODE validate
    EXPECT_EXIT 0
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/validate_synopsis_agreement/input.json"
)

# Validate-mode case: the empty-synopsis backstop. A Synopsis whose code
# is empty renders as an empty fenced code block, so it is an Error; the
# front end no longer produces one (a record declaration that defines
# nothing becomes an itemdecl or no node at all), which is exactly why the
# check is pinned over hand-written IR — the only channel that can still
# reach it, and the one a front-end regression would reopen.
specgen_add_golden(
    validate_empty_synopsis
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/validate_empty_synopsis/input.json"
)

# Validate-mode case: design §9's leakage checker, over the same
# hand-written roster channel — each invisible disposition named in a
# different kind of wording fragment, against the visible ones named
# alongside them, which must stay silent. Hand-written IR for the same reason
# validate_coverage is: the rule is Tier A's, so its negative test needs no
# Clang.
specgen_add_golden(
    validate_leakage
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/validate_leakage/input.json"
)

# Validate-mode case: the other half of the same checker -- a
# namespace qualifier that survived the front end's reference-resolved
# mapping, named in a synopsis, an itemdecl and an extracted body, with the
# roster half reporting beside it in the third. Hand-written like its
# siblings: what the front end contributes here is the `foreign` list, and a
# list is as easy to write as to compute.
specgen_add_golden(
    validate_qualifier
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/validate_qualifier/input.json"
)

# Validate-mode case: design §5.2's Mandates/Constraints drift check --
# an authored element and its derived twin, over the same hand-written-IR
# channel validate_coverage/validate_leakage use. Hand-written for the same
# reason: the rule is Tier A's, so its negative test needs no Clang.
specgen_add_golden(
    validate_mandates_drift
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/validate_mandates_drift/input.json"
)

# Validate-mode case: design §5.4's noexcept ↔ *Throws:* cross-check --
# a contradicting authored `\throws` and a redundant `Nothing` one, against
# the six readings of an exception specification that must stay silent.
# Hand-written IR like its three siblings above: the signature text is all
# this rule reads, so it needs no Clang either.
#
# EXPECT_EXIT 0 because both of this rule's findings are Warnings, which is
# itself the thing under test: an Error would make `--validate` skip rendering
# and answer a wrong *Throws:* paragraph with no wording at all. Pinning the
# exit code is what would catch a later promotion to Error. (The sibling above
# needed no such argument only because it borrows an unrelated Error from its
# roster to reach exit 1; it could shed that now.)
specgen_add_golden(
    validate_noexcept_throws
    MODE validate
    EXPECT_EXIT 0
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/validate_noexcept_throws/input.json"
)

# Validate-mode case: design §6's unmarked-private-data nudge, read off
# the roster's `kind` field. The positive is a class that marks one
# data member `\expos` and leaves a sibling unmarked; the controls include the
# shape the *literal* reading of §6 would have reported and the corpus does
# not want reported (a class with private data and no `\expos` at all).
# EXPECT_EXIT 0: the nudge is a Note, so `--validate` renders as usual.
specgen_add_golden(
    validate_private_data
    MODE validate
    EXPECT_EXIT 0
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/validate_private_data/input.json"
)

# Validate-mode case: the last of design §9's leakage clauses, at its
# note severity -- an undocumented helper named only by a body the tool never
# renders. Hand-written IR like its validate siblings: the front end's
# contribution is the `body_uses` list, and the rule that judges it is Tier A's.
#
# No EXPECT_EXIT, so the validate default of 1 applies, and it is earned by the
# fixture's one *leakage* Error rather than by anything this rule reports --
# which is itself under test, since that Error's name is also in `body_uses`
# and must draw no second finding (§9's "only").
specgen_add_golden(
    validate_unextracted_use
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/validate_unextracted_use/input.json"
)

# Validate-mode case: a synopsis `\ref` group header naming a stable
# name that is not a section in the document. Hand-written like every other
# validate case above: the payload a SpanKind::Ref span carries is already
# in the IR, so this rule needs nothing new from the front end and
# runs on every lane. Two synopses, one clean (the negative control) and one
# carrying a Ref span that resolves beside one that does not.
specgen_add_golden(
    validate_dangling_ref
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/validate_dangling_ref/input.json"
)

# Generate-mode cases: header in, IR JSON out via `generate --emit-ir`.
# These need the driver, so like every other case here they are registered only
# where it is built.
specgen_add_golden(
    widget_skeleton
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_widget.hpp"
)

# Subtractive synopsis extraction (design §3.4).
specgen_add_golden(
    synopsis_extract
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_synopsis.hpp"
)

# A terminal verbatim-synopsis payload becomes one anonymous
# ordinary Synopsis without being parsed as C++ or description prose.
specgen_add_golden(
    verbatim_synopsis
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_verbatim.hpp"
)

# One standalone terminal exact-text payload becomes one itemdecl
# signature, retaining the authored description that precedes it.
specgen_add_golden(
    verbatim_itemdecl_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_verbatim_itemdecl.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/verbatim_itemdecl"
)

# A real specialization represented by a standalone exact-text
# item can suppress its implementation synopsis and derived class wording.
specgen_add_golden(
    verbatim_record_merge
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_verbatim_record_merge.hpp"
)

# A verbatim docblock *attached* to its declaration replaces the extracted
# form — one node, the authored one, never both (the duplication was the
# authored copy from the comment event plus the parsed copy from the decl
# event). `\verbatim-synopsis` keeps the class's members, roster, and
# routing; `\verbatim-itemdecl` masks the implementation spelling the
# extraction would have leaked.
specgen_add_golden(
    verbatim_attached
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_verbatim_attached.hpp"
)

# A class template's deduction guide after the class is written in the
# class's synopsis, and an `\omit`ted one is not (issue #384).
specgen_add_golden(
    class_deduction_guide
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_class_deduction_guide.hpp"
)
specgen_add_golden(
    class_deduction_guide_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/class_deduction_guide/expected.json"
)

# `\covers constraints P` on an item without `\asdraft`, and an empty
# `\constraints` (issue #386).
specgen_add_golden(
    item_covers
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_item_covers.hpp"
)
specgen_add_golden(
    item_covers_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/item_covers/expected.json"
)

# A targeted `\omit` leaves a strengthened noexcept, or `= default`, out of
# the synopsis and the item declaration (issue #385).
specgen_add_golden(
    omit_targets
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_omit_targets.hpp"
)
specgen_add_golden(
    omit_targets_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/omit_targets/expected.json"
)

# A list inside a list item, written in a docblock by indenting its `\item`s
# (issue #390), through every backend.
specgen_add_golden(
    nested_items
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_nested_items.hpp"
)
foreach(backend IN ITEMS latex mpark org)
    specgen_add_golden(
        nested_items_wording
        MODE render
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/nested_items/expected.json"
    )
endforeach()

# Clang declaration kinds derive standalone item indexes while
# synopsis-only facilities carry LibraryIndex spans on their names.
specgen_add_golden(
    index
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_index.hpp"
)

# Declarations bounded by the header synopsis's ordinary .syn
# section and exact Doxygen END fence gather into one Synopsis node.
specgen_add_golden(
    header_synopsis
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_header_synopsis.hpp"
)

# An exact Doxygen END fence closes an ordinary section (issue #114), so the
# exposition-only helper between two class clauses becomes a root node rather
# than leaking into the preceding clause. The distinct case name leaves
# `section_end_fragments` below to pin that placement in every split backend.
specgen_add_golden(
    section_end_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_section_end.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/section_end"
)

# Normalization (design §3.6) — a class template exercising the
# draft FormatStyle's template/requires/concept options.
specgen_add_golden(
    template_synopsis
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_template.hpp"
)

# Redeclaration-chain attachment (design §3.3) — overloaded
# out-of-line member definitions, each with its own itemdecl/itemdescr.
specgen_add_golden(
    attach
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_attach.hpp"
)

# Documented namespace free-function definitions attach as ordinary
# items; unannotated implementation helpers remain absent.
specgen_add_golden(
    free_functions
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_free_functions.hpp"
)

# An authored `\constantwhen` (issue #566): the Constant When element, between
# Mandates and Returns, in every backend.
specgen_add_golden(
    constant_when
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_constant_when.hpp"
)
specgen_add_golden(
    constant_when
    MODE render
    BACKEND latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/constant_when/expected.json"
)
specgen_add_golden(
    constant_when
    MODE render
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/constant_when/expected.json"
)
specgen_add_golden(
    constant_when
    MODE render
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/constant_when/expected.json"
)

# Structural markers (design §4.3) — `\also` overload grouping and
# `\omit`.
specgen_add_golden(
    markers
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_markers.hpp"
)

# Documented in-class aliases become routed itemdecls; adjacent
# aliases group with \also and implementation-detail RHS types are masked.
specgen_add_golden(
    aliases
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_aliases.hpp"
)

# A documented record declaration the header never defines is an ordinary
# itemdecl (an undefined class-template primary — never an empty code
# block); adjacent primaries group with \also, and a forward declaration of
# a class defined below, an undocumented never-defined declaration, and an
# `\omit`ted one all contribute nothing. The distinct case name leaves
# `undefined_primary` free for the backend renderings below; all consume one
# checked-in expected.json.
specgen_add_golden(
    undefined_primary_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_undefined_primary.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/undefined_primary"
)

# A class or class-template *definition*'s own docblock (design §6, issue
# #18): its description elements travel beside the synopsis as a
# description-only item, an authored `\mandates` replaces the derived
# class-scope paragraph and inherits its conjuncts, and a routed member's own
# item is unaffected. The distinct case name leaves `class_description` free
# for the backend renderings below; all consume one checked-in expected.json.
specgen_add_golden(
    class_description_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_class_description.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/class_description"
)

# Documented namespace-scope aliases, alias templates, variables, variable
# templates, and concepts are ordinary wording items; adjacent aliases group
# with \also, `\impdef` masks an alias RHS at namespace scope exactly as in
# a class body, and unannotated/`\omit`ted entities stay absent. The distinct
# case name leaves `namespace_entities` free for the backend renderings
# below; all consume one checked-in expected.json.
specgen_add_golden(
    namespace_entities_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_namespace_entities.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/namespace_entities"
)

# Nested namespaces that are part of the specified interface (design §3.5,
# issue #209): `//! \specified` on a namespace makes the header synopsis open
# a `namespace views { ... }` block for it, a class defined in it enclose as
# `namespace std::proto {`, and a function's or variable's itemdecl qualify
# its declarator (`proto::decode`). A `std::ranges` specialization renders in
# its block with no marker, `detail` flattens as before, and a `views::`
# qualifier written in code survives without being a leak -- so unlike
# namespace_map this case validates clean, which its `.validate` sibling
# demands. The distinct case name leaves `nested_namespace` free for the
# backend renderings below; all consume one checked-in expected.json.
specgen_add_golden(
    nested_namespace_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_nested_namespace.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/nested_namespace"
)

# A declaration written with internal linkage, `static` or in an unnamed
# namespace, is not specified (issue #494): the synopsis leaves it out, and a
# description on one is dropped with a Warning.
specgen_add_golden(
    internal_linkage_diagnostics
    MODE diagnose
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_internal_linkage.hpp"
)

# A `\specified` docblock on a `#define` that says more than `\specified`, and
# a specified macro outside every header synopsis region (issue #494).
specgen_add_golden(
    specified_macro_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_specified_macro_diagnostics.hpp"
)

# `\specified` misplaced (issue #209): on a function, beside another marker
# on a namespace, and with description text on a namespace -- each an Error
# naming what the marker accepts, in file order.
specgen_add_golden(
    specified_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_specified_diagnostics.hpp"
)

# Constraints derivation (design §5.1) — a trailing requires-clause
# with a concept-id, two plain traits, and a parenthesized negation,
# derived into an itemize (past the sentence threshold) and stripped from
# the itemdecl.
specgen_add_golden(
    constraints
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_constraints.hpp"
)

# A requires-clause whose last line lands exactly on the column limit kept its
# `;` on a line of its own, and a synopsis's lines ran two columns past the
# limit once indented inside `namespace std {` (issue #157).
specgen_add_golden(
    requires_terminator
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_requires_terminator.hpp"
)

# The subject of a derived "`X` models `C`" conjunct, in Constraints and in
# Mandates, rewritten like any other code: `std::` dropped, an exposition-only
# alias as its exposid, `T const&` as `const T&` (issue #126). The mpark
# rendering shows the subjects as a reader sees them.
specgen_add_golden(
    concept_subject_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_concept_subject.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/concept_subject"
)
specgen_add_golden(
    concept_subject
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/concept_subject/expected.json"
)

# A derived conjunct broken across lines folds onto one, and a break just
# inside a bracket folds to nothing rather than a space (issue #167). The
# mpark rendering shows the folded text.
specgen_add_golden(
    conjunct_fold_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_conjunct_fold.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/conjunct_fold"
)
specgen_add_golden(
    conjunct_fold
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/conjunct_fold/expected.json"
)

# Authored `\item` entries lower into the same Itemize IR as
# derived conjuncts, while an authored `\iref{...}` becomes RefInline.
# The distinct case name leaves `authored_itemize` free for the default
# LaTeX rendering below; both consume one checked-in expected.json.
specgen_add_golden(
    authored_itemize_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_authored_itemize.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/authored_itemize"
)

# Authored two-dimensional tables lower from a real docblock and
# survive generate, JSON round-trip, and validation without findings.
specgen_add_golden(
    table2d_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_table2d.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/table2d"
)

# Authored flat two-column tables (\libtab2, issue #74) on an enumeration's
# meanings -- the shape [fs.enum.file.type] uses -- lower from a real
# docblock and survive generate, JSON round-trip, and validation without
# findings.
specgen_add_golden(
    libtab2_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_libtab2.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/libtab2"
)

# Mandates derivation (design §5.2) — a maximal static_assert prefix
# (one plain trait, then a top-level `&&` split into a trait and a negation)
# derived into an "and"-joined sentence; a later static_assert past a real
# statement is excluded from the prefix.
specgen_add_golden(
    mandates
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_mandates.hpp"
)

# A `\rSec` title clang-format wrapped across two plain `//` lines parses
# whole: the section opens with the joined title and its routed member
# validates. The corpus line is deliberately longer than the format column
# limit, so the formatter itself keeps the wrap this case exists to survive.
specgen_add_golden(
    rsec_wrapped
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_rsec_wrapped.hpp"
)

foreach(backend IN ITEMS latex mpark org)
    specgen_add_golden(
        rsec_wrapped
        MODE render
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/rsec_wrapped/expected.json"
    )
    specgen_add_golden(
        rsec_wrapped_fragments
        MODE split
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/rsec_wrapped/expected.json"
    )
endforeach()

# Private-member elision leaves neither a stray leading `public:` (a
# struct's default access is already public) nor a silent invisible-name
# use: the surviving `using type = raw;` names the elided private alias,
# and the leak is the fixture. NO_VALIDATE for the same reason
# namespace_map takes it; `private_alias_validate` (below the Clang gate)
# pins the finding and its fixit.
specgen_add_golden(
    private_alias
    MODE generate
    NO_VALIDATE
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_private_alias.hpp"
)

# A class defined in an unmarked nested namespace renders as a public name of
# the namespace enclosing it (issue #482), and the class is the fixture.
# NO_VALIDATE for that reason; `implementation_record_validate` (below the
# Clang gate) pins the finding and its fixits.
# `// exposition only` is never split, and goes where the draft puts it when
# it does not fit after the `;` (issue #481).
specgen_add_golden(
    expos_comment_width
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos_comment_width.hpp"
)
specgen_add_golden(
    expos_comment_width_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_comment_width/expected.json"
)

specgen_add_golden(
    implementation_record
    MODE generate
    NO_VALIDATE
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_implementation_record.hpp"
)

# An in-class body is never synopsis content, whether or not it names an
# entity the drop set rewrites — the qualifier edit inside the body used to
# suppress the body splice through the overlap watermark, keeping the
# implementation in the synopsis for exactly the members that mention `std::`.
specgen_add_golden(
    inclass_bodies
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_inclass_bodies.hpp"
)

# A requires-expression in a template-head constraint is an ordinary
# constraint spelling (issue #20): clang anchors doc-comment attachment for a
# templated function at its name and rejects the `;{}#@` a requires-expression
# puts in between, so the docblock lookup must go through the described
# template. Each requires-expression form — in-class member, hidden friend,
# free function — must render exactly as its named-concept twin does. The
# distinct case name leaves `reqexpr` free for the backend renderings below;
# all consume one checked-in expected.json.
specgen_add_golden(
    reqexpr_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_reqexpr.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/reqexpr"
)

# A constructor's mem-initializer list is implementation, never interface
# (issue #21): the in-class-body splice starts at the `:` introducing a
# written ctor-initializer list, so the declaration alone renders in the
# synopsis and the itemdecl — no private spelling, no dropped-qualifier
# rewrite of the list. The distinct case name leaves `meminit` free for the
# backend renderings below; all consume one checked-in expected.json.
specgen_add_golden(
    meminit_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_meminit.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/meminit"
)

# A deduction guide inside a gathered header synopsis (issue #22): clang's
# *implicit* guides — located at the constructor's and class's own tokens —
# are compiler synthesis, never document-tree items, so the class no longer
# replays into the gathered synopsis as raw source. The authored guide
# renders verbatim and unindexed; the `\omit`ed one is absent. The distinct
# case name leaves `deduction_guide` free for the backend renderings below;
# all consume one checked-in expected.json.
specgen_add_golden(
    deduction_guide_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_deduction_guide.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/deduction_guide"
)

# `\expos` on a namespace-scope class template (issue #23): the definition
# renders as a free-standing exposition synopsis under its exposid name —
# `\expos(name)` overriding it — and template-id uses rewrite to the exposid,
# the treatment alias templates already had. The distinct case name leaves
# `expos_class_template` free for the backend renderings below; all consume
# one checked-in expected.json.
specgen_add_golden(
    expos_class_template_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos_class_template.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/expos_class_template"
)

# `\expos` on a plain class, and on using-declarations of non-template types
# (issue #142): every use takes the exposid, with no `detail::` leakage, and a
# forward declaration of a marked class is reproduced (issue #151). The
# mpark rendering shows the names the way a reader sees them.
specgen_add_golden(
    expos_plain_class_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos_plain_class.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/expos_plain_class"
)
specgen_add_golden(
    expos_plain_class
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_plain_class/expected.json"
)

# Bare `\seebelow` on a namespace-scope variable (template) masks the
# declared type as the draft's *unspecified* placeholder and drops the
# initializer — the customization-point-object shape (issue #24) — list-init
# and copy-init alike. The distinct case name leaves `variable_mask` free for
# the backend renderings below; all consume one checked-in expected.json.
specgen_add_golden(
    variable_mask_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_variable_mask.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/variable_mask"
)

# The targeted `\seebelow` forms have no meaning on a variable, so one is an
# Error rather than the silent no-op it used to be.
specgen_add_golden(
    variable_mask_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_variable_mask_diagnostics.hpp"
)

# `\ref` group headers inside a gathered header synopsis (issue #31): one
# written inside a class body is already carried by the class's extraction
# and is not appended again; one written at namespace scope, between
# declarations, still survives as a standalone group header. The distinct
# case name leaves `gathered_refs` free for the backend renderings below;
# all consume one checked-in expected.json.
specgen_add_golden(
    gathered_refs_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_gathered_refs.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gathered_refs"
)

# `\at` on a class *definition*'s own docblock (issue #98, decision
# routed-wording-payload): the class-scope `static_assert` paragraph and the
# class's own description travel together to the section it names, whether the
# class is folded into a gathered `.syn` region or written outside one. The
# unrouted folded-in class beside them is issue #41's behaviour, which the
# route must not disturb.
#
# NO_VALIDATE for the same reason `foreign_include` takes it: one of the six
# classes routes to a section no `\rSec` opens, which is the fixture --
# without the `Routed` roster entry the route earns, design §9 would have
# nothing left to report the typo by. `gathered_class_at_validate` (below the
# Clang gate) pins the finding it draws. The distinct case name leaves
# `gathered_class_at` free for the backend renderings below; all consume one
# checked-in expected.json.
specgen_add_golden(
    gathered_class_at_generate
    MODE generate
    NO_VALIDATE
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_gathered_class_at.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/gathered_class_at"
)

# In-class-member attachment (design §3.3 sub-case, §6) — an
# out-of-line member, an in-class-defined member, and a hidden friend under
# one section, their itemdescrs interleaved in class-body order.
specgen_add_golden(
    inclass
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_inclass.hpp"
)

# In-class-member structural markers (design §4.3) — `\describe`
# forces an itemdecl for a `= default` member, `\merge` drops a defaulted
# twin from the synopsis, and `\at` routes an in-class member's itemdescr to
# an explicit section.
specgen_add_golden(
    inclass_markers
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_inclass_markers.hpp"
)

# A pure virtual member needs no definition, so its declaration carries its
# markup the way a `= default`/`= delete` member's does (issue #140).
specgen_add_golden(
    pure_virtual
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_pure_virtual.hpp"
)

# A documented static data member is an item of its own, routed by its
# class's `\ref` group or an `\at` (issue #148); bare `\seebelow` drops its
# initializer from the itemdecl, not from the synopsis.
specgen_add_golden(
    static_members_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_static_members.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/static_members"
)
specgen_add_golden(
    static_members
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/static_members/expected.json"
)

# An `\expos` static data member, or static data member template, renders as
# exposition-only data in the synopsis and in an extracted body (issue #172).
specgen_add_golden(
    expos_static_members_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos_static_members.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/expos_static_members"
)
specgen_add_golden(
    expos_static_members
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_static_members/expected.json"
)

# Authored descriptions on exposition-only static members become routed items.
specgen_add_golden(
    expos_static_items_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos_static_items.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/expos_static_items"
)
specgen_add_golden(
    expos_static_items
    BACKEND latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_static_items/expected.json"
)
specgen_add_golden(
    expos_static_items
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_static_items/expected.json"
)
specgen_add_golden(
    expos_static_items
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_static_items/expected.json"
)

specgen_add_golden(
    expos_static_missing
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos_static_missing.hpp"
)

# Members declared in a header and defined in a source file named with
# `--source` take their wording from those definitions (issue #149), body
# derivations and synopsis markers included.
specgen_add_golden(
    source_markup_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_source_markup.hpp"
    SOURCE "${PROJECT_SOURCE_DIR}/tests/corpus/spec_source_markup.cc"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/source_markup"
)
specgen_add_golden(
    source_markup
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/source_markup/expected.json"
)

# Source-file markup that produces no wording, each reported against the
# source file, and a declaration's lost copy naming its source definition.
specgen_add_golden(
    source_markup_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_source_markup_diagnostics.hpp"
    SOURCE "${PROJECT_SOURCE_DIR}/tests/corpus/spec_source_markup_diagnostics.cc"
)

# Class-body docblocks that produce no wording: the declaration of a member
# defined elsewhere, or defined nowhere in the header, and a non-static or
# exposition-only data member (issues #125, #140, #148). Each one asking for wording is an Error; marker-only
# ones are silent, and grammar findings are reported either way.
specgen_add_golden(
    declaration_docblocks
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_declaration_docblocks.hpp"
)

# `\merge` on a deleted *function template* (issue #85) must remove the
# whole declaration from the synopsis, not just the declarator: Clang leaves
# a deleted/defaulted function template's own recorded end short of the
# `= delete`/`= default` keyword, and the front end has to find the true end
# itself rather than trust it.
specgen_add_golden(
    merge_deleted_template
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_merge_deleted_template.hpp"
)

# How the `= delete`/`= default` tail is *spelled* must not decide whether
# the declaration goes away whole (issue #99). A macro expanding to the
# keyword raw-lexes to the macro's own identifier, and P2573's
# `= delete("reason")` puts a parenthesized message past the keyword; the
# front end asks the AST whether there is a tail and lexes only how far it
# reaches.
specgen_add_golden(
    deleted_tail_spelling
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_deleted_tail_spelling.hpp"
)

# What a deleted tail *says* (issue #282): `= delete;`, whether the header
# wrote the keyword, P2573's message, or a macro standing for either. Pinned
# at the three places a declaration is printed, in the rendered LaTeX as well
# as the IR: the class synopsis, the item declaration of a `\describe`d
# member (a lone `;` for the macro spelling, before), and a gathered header
# synopsis (no tail and no `;` at all, before).
specgen_add_golden(
    deleted_tail_wording
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_deleted_tail_wording.hpp"
)
specgen_add_golden(
    deleted_tail_wording_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/deleted_tail_wording/expected.json"
)

# An exposition-only member renders under its exposition name wherever it
# appears in an authored code span, by either spelling (issue #286): the
# header's `value_` inside `value_ == 0`, and the paper's `value`. A name the
# wording already uses for something else -- a parameter, another member --
# is not read as an exposition name. The LaTeX render is where the difference
# shows: `\tcode{\exposid{value} == 0}`, not `\tcode{value_ == 0}`.
specgen_add_golden(
    expos_code_spans
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos_code_spans.hpp"
)
specgen_add_golden(
    expos_code_spans_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_code_spans/expected.json"
)

# Three spellings in a code span that look like an exposition-only member's
# exposition name and are not uses of it (issue #432): a name the author
# already wrote as `$name$`, which must not be wrapped again; a name reached
# through `::` or followed by `<`, which is another scope's or a template's;
# and `end()` on a nested iterator, which is the enclosing view's member
# function, not the iterator's `end_`. The LaTeX render shows the `$name$`
# case: one `\exposid`, no dollars.
specgen_add_golden(
    expos_prose_spellings
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos_prose_spellings.hpp"
)
specgen_add_golden(
    expos_prose_spellings_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_prose_spellings/expected.json"
)

# A constructor of an exposition-only class is named the way its class is
# (issue #434): `$iterator$(int handle)` beside `~$iterator$()`, in an
# itemdecl and inside a shown class's synopsis, under an `\expos(name)`
# spelling, and in a namespace-scope class template, whose destructor kept
# its C++ name too.
specgen_add_golden(
    expos_constructors
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos_constructors.hpp"
)
specgen_add_golden(
    expos_constructors_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_constructors/expected.json"
)

# An authored header synopsis (issue #284): a detached `\verbatim-synopsis`
# alone in a `.syn` section is that section's synopsis exactly as written,
# with no second `namespace std {` around it, and `/// END` closes the
# section, so the helper after the fence is at the document root and not in
# the header synopsis's subclause. The IR pins the tree; the LaTeX the text.
specgen_add_golden(
    authored_header_synopsis
    MODE generate
    INPUT
        "${PROJECT_SOURCE_DIR}/tests/corpus/spec_authored_header_synopsis.hpp"
)
specgen_add_golden(
    authored_header_synopsis_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/authored_header_synopsis/expected.json"
)

# A class's leading prose standing for the paragraph its static_asserts derive
# (issue #283): `\covers mandates P` on the class's docblock suppresses the
# derived "is ill-formed unless" paragraph and keeps its conjuncts as drift
# evidence on a Mandates element with no body, which renders nothing. The
# `.validate` sibling is the proof that the claims and the one conjunct the
# validator reads for itself answer every assertion. Rendered through all
# three backends, since "an element with no body writes no label" is each
# backend's own rule.
specgen_add_golden(
    class_prose_covers
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_class_prose_covers.hpp"
)
specgen_add_golden(
    class_prose_covers_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/class_prose_covers/expected.json"
)
foreach(backend mpark org)
    specgen_add_golden(
        class_prose_covers_wording
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/class_prose_covers/expected.json"
    )
endforeach()
# A synopsis drops a requires-clause wherever the item declaration drops it
# (issue #281): stated as *Constraints*, it is in neither; kept by
# `\constraints-in-decl`, it is in both; and a `= default` member with no
# item keeps the clause nothing else would state. Both clause positions, a
# hidden friend, and a namespace-scope function in a header synopsis. The
# LaTeX render puts the synopsis beside the item declarations it must agree
# with.
specgen_add_golden(
    synopsis_constraints
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_synopsis_constraints.hpp"
)
specgen_add_golden(
    synopsis_constraints_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/synopsis_constraints/expected.json"
)

# Synopsis comments (issue #280): a synopsis keeps a `\ref` group header and a
# comment the author marks with `\syn`, printed without the marker, and drops
# every other plain comment as the implementation's -- on a line of its own,
# after a declaration, as `/* */`, and above an `\omit`ted member. A marked
# comment at namespace scope in a gathered header synopsis is kept too. The
# earlier rule, `--keep-synopsis-comments`, is a front-end option the harness
# has no argument for, and is pinned by a unit test over the same header
# (synopsis.test.cpp).
specgen_add_golden(
    synopsis_comments
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_synopsis_comments.hpp"
)
specgen_add_golden(
    synopsis_comments_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/synopsis_comments/expected.json"
)

# A plain comment after a declaration, on its line, does not displace the
# docblock above it (issue #296): Clang prefers a trailing comment to the one
# before the declaration, which lost every marker an in-class declaration
# carries -- `\expos`, `\omit`, `\seebelow`, `\freestanding` -- and a hidden
# friend's description, without a finding. The LaTeX render shows each one
# taking effect.
specgen_add_golden(
    trailing_comment_docblock
    MODE generate
    INPUT
        "${PROJECT_SOURCE_DIR}/tests/corpus/spec_trailing_comment_docblock.hpp"
)
specgen_add_golden(
    trailing_comment_docblock_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/trailing_comment_docblock/expected.json"
)

# A nested class's function members follow the synopsis rules a direct member
# follows (issue #298): the requires-clause its item declaration states as
# *Constraints* is gone, an in-class body is spliced, an `\omit`ted member is
# gone, and a deleted tail reads `= delete;`. At any depth, and for an
# exposition-only nested class shown as a definition.
specgen_add_golden(
    nested_class_members
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_nested_class_members.hpp"
)
specgen_add_golden(
    nested_class_members_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/nested_class_members/expected.json"
)

# `\synopsis-here` (issue #292): the paragraphs of a class's docblock before
# the marker open the subclause ahead of the class synopsis, and the rest
# follows it, which is [expected.un.general]'s shape. With `\at`, where there
# is no synopsis to stand ahead of, the opening prose leads the class's nodes
# in the section they are routed to. Rendered through all three backends: the
# order of nodes is theirs to carry.
specgen_add_golden(
    synopsis_here
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_synopsis_here.hpp"
)
specgen_add_golden(
    synopsis_here_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/synopsis_here/expected.json"
)
foreach(backend mpark org)
    specgen_add_golden(
        synopsis_here_wording
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/synopsis_here/expected.json"
    )
endforeach()
# The marker misplaced: after an element, twice, with text after it, and on a
# function.
specgen_add_golden(
    synopsis_here_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_synopsis_here_diagnostics.hpp"
)

# The claim misplaced: on a class with no static_assert, in a docblock with no
# leading prose, naming Constraints, and on a function without `\asdraft`.
specgen_add_golden(
    class_prose_covers_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT
        "${PROJECT_SOURCE_DIR}/tests/corpus/spec_class_prose_covers_diagnostics.hpp"
)

# `\asdraft` on an exposition-only alias in a class, which is no item: an
# Error. One at namespace scope inherits (inherit_namespace_expos).
specgen_add_golden(
    asdraft_expos_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT
        "${PROJECT_SOURCE_DIR}/tests/corpus/spec_asdraft_expos_diagnostics.hpp"
)

# A `\merge`d twin and its survivor are one specification entity, so the
# survivor's constraint is what the pair shares: the conjunct that only tells
# them apart is cut from the synopsis, from an itemdecl that keeps the clause,
# and from the derived Constraints, with the `requires` keyword when nothing
# is left. A clause that is not a flat `&&` chain is left whole everywhere.
specgen_add_golden(
    merge_twin_constraints
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_merge_twin_constraints.hpp"
)

# A derived Constraints element is not "something to specify" for the
# in-class collection gate (issue #121): a `= delete`d member with no
# authored description element must stay synopsis-only even though
# `derive_constraints` (issue #120's head-clause support) fills its
# `elements` with a derived paragraph. `\describe` and an authored element
# still earn an itemdecl, unaffected.
specgen_add_golden(
    deleted_derived_constraints
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_deleted_derived_constraints.hpp"
)

# Exposition-only members (design §3.5/§4.3) — `\expos` and
# `\expos(name)` data members render with an `\exposid` span (via the §3.6
# sentinel pipeline) and a `// exposition only` comment in the synopsis.
specgen_add_golden(
    expos
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos.hpp"
)

# Omitted private members whose whole-line removals share a begin offset — an
# unnamed struct and its field, two declarators on one line — vanish whole,
# whatever order the sort leaves them in (issue #147).
specgen_add_golden(
    shared_line_omits
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_shared_line_omits.hpp"
)

# `\seebelow` (design §4.3) — a deduced return type renders as a
# `\seebelow` span in both the synopsis and the itemdecl, with a `\remarks`
# stating the deduced type.
specgen_add_golden(
    seebelow
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_seebelow.hpp"
)

# Reference-resolved namespace mapping (design §3.5) — qualifiers
# resolving to `std` or to the header's own namespace are dropped from the
# synopsis and itemdecl; `detail::` is left verbatim for the
# leakage checker.
#
# NO_VALIDATE because "left verbatim" is itself a reported leak,
# and this header keeps the leak on purpose — it is the fixture for a
# qualifier surviving the mapping at all. `namespace_map_validate`, below
# the Clang gate, is where its finding is pinned.
specgen_add_golden(
    namespace_map
    MODE generate
    NO_VALIDATE
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_namespace.hpp"
)

# The qualifier half of the leakage checker sees through includes: the
# `detail::` machinery lives in support/spec_foreign_detail.hpp, not the
# main file, and its surviving qualifier is still recorded as foreign — the
# main-file boundary used to disable the check for exactly this shape. The
# std::ranges stand-in in the same include is the negative control: its
# `ranges::` qualifier renders and stays silent.
#
# NO_VALIDATE for the same reason namespace_map takes it: the leak is the
# fixture, and `foreign_include_validate` (below the Clang gate) pins the
# findings it draws.
specgen_add_golden(
    foreign_include
    MODE generate
    NO_VALIDATE
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_foreign_include.hpp"
)

# The two headers of one paper (issues #109 and #113). The sibling is an ordinary,
# fully clean document; the main header's wording names `blend_policy`,
# which the sibling declares *and documents*, so one run over the main
# header alone reports it as foreign. NO_VALIDATE because that standing
# finding is the fixture — `paper_main_validate` pins its exact text, and
# `paper_union` pins that a run given both documents' IR validates clean:
# the names are specified by the paper, generated or explicitly supplied
# elsewhere, across a header boundary. The pair also pins exposition rewriting
# through a namespace using-declaration in the sibling.
specgen_add_golden(
    paper_sibling
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_paper_sibling.hpp"
)
specgen_add_golden(
    paper_main
    MODE generate
    NO_VALIDATE
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_paper_main.hpp"
)

# What one `generate` over the whole paper reads. Both headers plus the
# support/ header spec_paper_sibling.hpp includes -- which neither names on the
# command line and which no rendered wording mentions, and which is exactly
# the edge a build needs: a docblock in it changes the generated clause, so a
# paper that did not depend on it would go stale silently.
#
# It also pins the deduplication, which is not cosmetic here:
# spec_paper_main.hpp `#include`s spec_paper_sibling.hpp, so the sibling is both
# a header named on the command line and one reached through an include, and
# the two routes spell it differently before normalization.
specgen_add_golden(
    paper_depfile
    MODE depfile
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_paper_main.hpp"
    ALSO_INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_paper_sibling.hpp"
)

# The `.singlepass` invariant for a whole paper: one `generate` over both
# headers must produce the bytes one `render` over both documents' IR does.
# Registered by hand rather than as a sibling because a paper is not one case's
# header -- it is these two together, in this order -- but it is the same gate
# and the same script, so the two routes cannot drift apart for a paper any
# more than they can for a document. The IR on the two-pass side is what
# golden.paper_main and golden.paper_sibling already pin.
add_test(
    NAME golden.paper.singlepass
    COMMAND
        ${CMAKE_COMMAND} "-DSPECGEN=$<TARGET_FILE:specgen>"
        "-DHEADER=${PROJECT_SOURCE_DIR}/tests/corpus/spec_paper_main.hpp|${PROJECT_SOURCE_DIR}/tests/corpus/spec_paper_sibling.hpp"
        "-DIR=${CMAKE_CURRENT_SOURCE_DIR}/paper_main/expected.json|${CMAKE_CURRENT_SOURCE_DIR}/paper_sibling/expected.json"
        "-DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/paper.singlepass" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/run-single-pass.cmake"
)

# The bare-name half asked about a spelling this run declares (issue #93,
# decision shared-spelling-foreign-name): a documented enumerator and a
# generated lookup table in support/spec_shared_spelling_tables.hpp share a
# word, because both are named after the encoding. No NO_VALIDATE and no
# validate sibling — unlike the two cases above, the point of this fixture is
# that it draws *nothing*, so the ordinary `.validate` gate is the assertion.
specgen_add_golden(
    shared_spelling
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_shared_spelling.hpp"
)

# Exposition-only *uses* (design §3.5/§4.1) — an expos member
# referenced inside the class's own fragments renders as `\exposid`: in an
# extracted `*-equiv` body and in backticked prose.
specgen_add_golden(
    expos_uses
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos_uses.hpp"
)

# The design §10 acid test: an optional-shaped header —
# the golden trio (emplace, value_or, a converting constructor) plus
# `\merge`d defaulted twins, exposition-only storage, omitted private
# helpers, a hidden friend, and a `\seebelow` deduced return type.
# The destructor's `\ref` group header is removed when its sole member
# is `\merge`d away, so the ordinary generated-document validation runs.
specgen_add_golden(
    optional
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_optional.hpp"
)

# `\effects-equiv` / `\returns-expr` body extraction (design §4.2) —
# a single-return body whose expression becomes a bare Returns, and a body
# whose maximal static_assert prefix derives into Mandates while the
# remaining statements extract into an Effects "Equivalent to:" block.
specgen_add_golden(
    equiv
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_equiv.hpp"
)

# `\returns-expr` (issue #143): *Returns*: `E` from a body that is one
# `return E;`, past a static_assert run the Mandates derivation consumes, with
# exposition-only members and dropped qualifiers rewritten as in any
# extracted code.
specgen_add_golden(
    returns_expr
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_returns_expr.hpp"
)

# The bodies `\returns-expr` refuses, each an Error pointing at
# `\effects-equiv`, and the marker's old name `\returns-equiv`.
specgen_add_golden(
    returns_expr_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_returns_expr_diagnostics.hpp"
)

# Preprocessing selects one branch before the AST is built. The
# extracted body keeps that active source but no inactive text or orphaned
# conditional directives.
specgen_add_golden(
    conditional_equiv
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_conditional_equiv.hpp"
)

# Include-path leg 1 (the `--` tail): `spec_include.hpp` reaches for a sibling
# header specgen cannot find without an `-I`. It lives under its own
# `consumer/` directory rather than directly beside `specgen_acid/` (see
# `specgen_acid/widget_traits.hpp`'s own comment) — a header reachable via
# a path relative to the *including* file's own directory resolves even
# through a plain angle include, because Clang's recovery for a failed
# `<angle>` search silently retries the same spelling as a `"quoted"`
# search relative to the includer before giving up. With `consumer/` in
# between, the failure is a genuine `fatal error`, and the golden is
# provably load-bearing: the IR generated without the `-I` differs from
# `expected.json` (an unlinked out-of-line definition renders with its
# `gadget::` qualification and an `undocumented` roster entry, rather than
# the clean in-class itemdecl `expected.json` pins), not merely absent.
# A public data member is specification (issue #82): its declaration is what
# specifies it, and its class's own description may name it.  A private one is
# exposition, and `\expos` is what says so.
specgen_add_golden(
    public_data_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_public_data.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/public_data"
)
specgen_add_golden(
    public_data
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/public_data/expected.json"
)

# `\expos` on a nested class (issue #80): a view's iterator, which is private
# and named by every signature the class publishes.  Marked, it renders under
# its exposition name; marked bare `\seebelow` as well, as a declaration --
# the shape [range.transform.view] prints -- and its own members are exposition
# too, so an extracted body that names one says the exposition name.
specgen_add_golden(
    expos_nested_class_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_expos_nested_class.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/expos_nested_class"
)
specgen_add_golden(
    expos_nested_class
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_nested_class/expected.json"
)

# A document that spans the headers it includes (issue #77): the gathered
# `.syn` region names two, and a third included outside it is implementation
# and stays invisible.  The generated IR is where the whole rule is visible at
# once -- one synopsis holding both followed files' declarations in include
# order, each entity once even though one of them is defined out of line, and
# each file's wording routed to the umbrella's clause by its `\ref` group.
specgen_add_golden(
    document_span_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_document_span.hpp"
    EXTRA_ARGS "-I ${PROJECT_SOURCE_DIR}/tests/corpus"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/document_span"
)
specgen_add_golden(
    document_span
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/document_span/expected.json"
)

# And a finding in a followed header names that header: the line is a line of
# the file the markup is in, so reporting it against the umbrella would name a
# line in a file that has no such line. The include is quoted here so the
# fixture needs no `-I`, which diagnose mode does not pass.
specgen_add_golden(
    document_span_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_document_span_diagnostics.hpp"
)

# A header that includes one of Clang's builtin headers, parsed with
# `-nostdlibinc`, so <stddef.h> comes from the resource directory the driver
# carries beside itself (frontend/parse_header.cpp, bundled_resource_dir_args) or from a
# distribution's baked-in fallback, and from nowhere else. The fallback is why
# driver.resource-dir exists too: it checks what Clang was told, which no
# fallback can stand in for.
specgen_add_golden(
    builtin_include
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_builtin_include.hpp"
    EXTRA_ARGS "-nostdlibinc"
)

set(include_path_header
    "${PROJECT_SOURCE_DIR}/tests/corpus/include_path/consumer/spec_include.hpp"
)
set(include_path_i_dir "${PROJECT_SOURCE_DIR}/tests/corpus/include_path")
specgen_add_golden(
    include_path
    MODE generate
    INPUT "${include_path_header}"
    EXTRA_ARGS "-I ${include_path_i_dir}"
)

# Leg 2 (a compile_commands.json): the same header, the same `-I`,
# supplied through a database instead of a `--` tail — generated into the
# build tree, never checked in (decision hermetic-corpus), with one
# entry naming this fixture's exact flags, plus a `-c`/`-o` pair to prove
# those are dropped by the same extraction that keeps the `-I`.
# EXPECTED_DIR points back at leg 1's own `expected.json`, which is the
# strongest form of "these are the same parse": one checked-in IR, two
# ways in, rather than two golden files that merely happen to agree.
set(include_path_db_dir "${CMAKE_CURRENT_BINARY_DIR}/include_path_db")
file(
    GENERATE OUTPUT "${include_path_db_dir}/compile_commands.json"
    CONTENT
        "[
  {
\"directory\": \"${include_path_db_dir}\",
\"file\": \"${include_path_header}\",
\"arguments\": [
  \"c++\",
  \"-I\", \"${include_path_i_dir}\",
  \"-c\",
  \"-o\", \"spec_include.o\",
  \"${include_path_header}\"
]
  }
]
"
)
specgen_add_golden(
    include_path_db
    MODE generate
    INPUT "${include_path_header}"
    COMPILE_COMMANDS_DIR "${include_path_db_dir}"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include_path"
)

# The same fixture, its include deliberately left unsatisfied (no
# EXTRA_ARGS/COMPILE_COMMANDS_DIR this time) — `generate` must fail loudly
# on a header Clang could not fully parse rather than emit the
# plausible-looking wrong IR `golden.include_path`'s own comment describes
# above (the `gadget::`-qualified, "undocumented" itemdecl). EXPECT_EXIT 1
# is the assertion; the pinned stderr carries Clang's own diagnostic, caret
# diagram included, ahead of specgen's own message.
#
# That first line is coupled to the pinned LLVM version (decision
# llvm-toolchain-pin: LLVM 23) — a Clang upgrade that reworded this
# fatal error moves this golden, and
# that is expected, not a regression to chase. It is deliberately not
# filtered out: a user debugging a header wants Clang's own diagnostic,
# and hiding it to keep this golden stable would trade the tool's
# usefulness for the test's convenience.
specgen_add_golden(
    include_path_parse_error
    MODE diagnose
    INPUT "${include_path_header}"
    EXPECT_EXIT 1
)

# The build-time findings themselves, as golden text. Every other
# generate-mode case above compares the IR and lets stderr fall on the
# floor. `spec_diagnostics.hpp` is the one corpus header written to be
# reported on (its own top comment explains each case), so it is the one
# whose stderr is worth pinning.
#
# No EXPECT_EXIT: `diagnose` inherits the default 0, and that default is
# the assertion — the fixture contains an unknown-tag *Error*, and a build
# that stops emitting IR because one docblock has a typo would be worse
# than one that emits it with the finding beside it (the same call
# `render --validate` makes).
specgen_add_golden(
    diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_diagnostics.hpp"
)

# The documented-but-unsupported backstop: a docblock on an entity kind that
# produces no wording is an Error rather than a silent drop (a documented
# enum; a documented function declaration, whose markup belongs at the
# definition), while `\omit` and plain absence of markup stay quiet.
specgen_add_golden(
    unsupported_kinds
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_unsupported_kinds.hpp"
)

# `///` and `/** */` are Doxygen's, and specgen reads neither.
# `spec_doxygen.hpp` puts both at every position a real header does; the
# IR is where the two halves of the gate are visible at once. Nothing
# Doxygen wrote reaches an itemdescr (it is not markup) and nothing
# Doxygen wrote reaches `synopsis.code.text` (it is not draft-form
# either), so the fixture's only wording is what its `//!` blocks say.
#
# Which is `spec_widget.hpp`'s wording, deliberately — the fixture is that
# header's class with Doxygen added, so the gate is not just "the output
# is clean" but "the output is the *same output*, byte for byte modulo the
# names". Compare `widget_skeleton/expected.json` beside this one; the
# only differences are `widget` for `gadget` and `\ref{widget.observers}`
# for `\ref{gadget.observers}`.
specgen_add_golden(
    doxygen
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_doxygen.hpp"
)

# The second Doxygen gate, and a different kind of gate: `spec_doxygen_only.hpp`
# is documented entirely in Doxygen, with no specgen markup anywhere,
# which is how a library that has never heard of specgen is documented.
# The property under test is that pointing the tool at one **works** —
# parses, exits 0, emits IR that reads back and renders — not that the
# wording is any good, because there is no wording. Registering it as a
# generate case is the whole assertion: a crash, a nonzero exit or an
# unreadable IR each fail it, here and at the `.roundtrip` sibling.
#
# NO_VALIDATE, with `doxygen_only_validate` below pinning what
# `--validate` says instead — the convention `spec_namespace.hpp` also
# uses. What it says is one coverage Error per declaration, which is the
# honest answer for a header that describes nothing, and the failure mode
# it rules out is the tool quietly promoting `@brief` prose into an
# Effects paragraph.
specgen_add_golden(
    doxygen_only
    MODE generate
    NO_VALIDATE
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_doxygen_only.hpp"
)

# Exact draft markup in a verbatim itemdecl remains raw code text in
# every backend. The escape hatch supplies draft-form bytes, not semantic spans.
specgen_add_golden(
    verbatim_itemdecl
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/verbatim_itemdecl/expected.json"
)
specgen_add_golden(
    verbatim_itemdecl
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/verbatim_itemdecl/expected.json"
)
specgen_add_golden(
    verbatim_itemdecl
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/verbatim_itemdecl/expected.json"
)

# The authored-itemize IR generated above, through every backend. Registered
# after the Clang gate so wholesale golden regeneration writes expected.json
# before any renderer reads it. LaTeX emits an itemize and \iref; mpark and org
# emit their native list and cross-reference spellings from the identical
# semantic input.
specgen_add_golden(
    authored_itemize
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/authored_itemize/expected.json"
)

# The generated table IR rendered through every backend.
specgen_add_golden(
    table2d
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/table2d/expected.json"
)
specgen_add_golden(
    table2d
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/table2d/expected.json"
)
specgen_add_golden(
    table2d
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/table2d/expected.json"
)

# The generated flat-table (\libtab2) IR rendered through every backend.
specgen_add_golden(
    libtab2
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/libtab2/expected.json"
)
specgen_add_golden(
    libtab2
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/libtab2/expected.json"
)
specgen_add_golden(
    libtab2
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/libtab2/expected.json"
)
specgen_add_golden(
    authored_itemize
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/authored_itemize/expected.json"
)
specgen_add_golden(
    authored_itemize
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/authored_itemize/expected.json"
)

# The undefined-primary IR rendered through every backend: the declaration
# itself as the itemdecl block, the draft's template-head line break kept,
# and no empty code block anywhere.
specgen_add_golden(
    undefined_primary
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/undefined_primary/expected.json"
)
specgen_add_golden(
    undefined_primary
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/undefined_primary/expected.json"
)
specgen_add_golden(
    undefined_primary
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/undefined_primary/expected.json"
)

# The class-description IR rendered through every backend: a class's own
# wording is a description with no itemdecl, so each backend emits its
# description blocks with no code block, itemdecl environment or itemdecl
# drawer around nothing.
specgen_add_golden(
    class_description
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/class_description/expected.json"
)
specgen_add_golden(
    class_description
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/class_description/expected.json"
)
specgen_add_golden(
    class_description
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/class_description/expected.json"
)

# The namespace-entity IR rendered through every backend: aliases, variable
# templates, and concepts as itemdecls, with the draft FormatStyle deciding
# the line shape (short alias and variable templates one-lined, concepts
# broken before `concept`).
specgen_add_golden(
    namespace_entities
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/namespace_entities/expected.json"
)
specgen_add_golden(
    namespace_entities
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/namespace_entities/expected.json"
)
specgen_add_golden(
    namespace_entities
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/namespace_entities/expected.json"
)

# The nested-namespace IR rendered through every backend (issue #209): the
# namespace blocks inside the header synopsis, the `namespace std::proto {`
# enclosure on a class synopsis, and the qualified declarators on itemdecls
# are text in the IR, so every backend shows them the same way.
specgen_add_golden(
    nested_namespace
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/nested_namespace/expected.json"
)
specgen_add_golden(
    nested_namespace
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/nested_namespace/expected.json"
)
specgen_add_golden(
    nested_namespace
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/nested_namespace/expected.json"
)

# The requires-expression IR rendered through every backend: the multi-line
# constraint shape survives the draft FormatStyle in synopsis and itemdecl
# alike, for members, hidden friends, and free functions.
specgen_add_golden(reqexpr INPUT "${CMAKE_CURRENT_SOURCE_DIR}/reqexpr/expected.json")
specgen_add_golden(
    reqexpr
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/reqexpr/expected.json"
)
specgen_add_golden(
    reqexpr
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/reqexpr/expected.json"
)

# The mem-initializer IR rendered through every backend: constructors whose
# in-class definitions carried initializer lists render as bare declarations
# in synopsis and itemdecl alike.
specgen_add_golden(meminit INPUT "${CMAKE_CURRENT_SOURCE_DIR}/meminit/expected.json")
specgen_add_golden(
    meminit
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/meminit/expected.json"
)
specgen_add_golden(
    meminit
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/meminit/expected.json"
)

# The deduction-guide IR rendered through every backend: one gathered
# synopsis holding the class and the authored guide, closed cleanly, with
# the out-of-line wording following it.
specgen_add_golden(deduction_guide INPUT "${CMAKE_CURRENT_SOURCE_DIR}/deduction_guide/expected.json")
specgen_add_golden(
    deduction_guide
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/deduction_guide/expected.json"
)
specgen_add_golden(
    deduction_guide
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/deduction_guide/expected.json"
)

# The exposition-class-template IR rendered through every backend: the
# exposid spans survive in the free-standing synopses and in the itemdecl
# uses alike.
specgen_add_golden(
    expos_class_template
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_class_template/expected.json"
)
specgen_add_golden(
    expos_class_template
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_class_template/expected.json"
)
specgen_add_golden(
    expos_class_template
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_class_template/expected.json"
)

# The variable-mask IR rendered through every backend: the *unspecified*
# placeholder span survives in each itemdecl.
specgen_add_golden(variable_mask INPUT "${CMAKE_CURRENT_SOURCE_DIR}/variable_mask/expected.json")
specgen_add_golden(
    variable_mask
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/variable_mask/expected.json"
)
specgen_add_golden(
    variable_mask
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/variable_mask/expected.json"
)

# The gathered-refs IR rendered through every backend: the in-class group
# header appears once, the namespace-scope one stands alone before its
# declaration.
specgen_add_golden(gathered_refs INPUT "${CMAKE_CURRENT_SOURCE_DIR}/gathered_refs/expected.json")
specgen_add_golden(
    gathered_refs
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/gathered_refs/expected.json"
)
specgen_add_golden(
    gathered_refs
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/gathered_refs/expected.json"
)

# The routed-class IR rendered through every backend: a routed folded-in
# class's paragraph and description stand in the section its `\at` named, in
# that order, and read exactly as the non-folded control's do in its own.
specgen_add_golden(
    gathered_class_at
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/gathered_class_at/expected.json"
)
specgen_add_golden(
    gathered_class_at
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/gathered_class_at/expected.json"
)
specgen_add_golden(
    gathered_class_at
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/gathered_class_at/expected.json"
)

# `spec_namespace.hpp`'s standing finding, read off its *own* generate
# golden. Needs no Clang — the input is the checked-in expected.json — so it
# runs on every lane, which is the point: the leakage rule is Tier A, and the
# corpus is only where the leak happens to live.
#
# Registered after the Clang-gated block on purpose. `make goldens` runs
# GOLDEN_UPDATE_COMMANDS in registration order, and this case reads the file
# `namespace_map` writes; ordered the other way, one regeneration would lag a
# run behind the header it describes.
specgen_add_golden(
    namespace_map_validate
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/namespace_map/expected.json"
)

# `spec_foreign_include.hpp`'s standing findings, read off its own generate
# golden the same way `namespace_map_validate` reads its header's — and
# registered after the Clang-gated block for the same regeneration-ordering
# reason. What the hand-written validate_qualifier sibling cannot pin: that
# the front end records a foreign namespace whose declaration lives in an
# included header at all.
specgen_add_golden(
    foreign_include_validate
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/foreign_include/expected.json"
)

# `spec_paper_main.hpp`'s standing finding, read off its own generate golden
# the same way `foreign_include_validate` reads its header's. This is the
# solo-run half of issue #109's pair: `blend_policy` and the normative
# variable template `alpha_policy`, plus issue #113's `\elsewhere` names, are
# specified by the paper but by a sibling header, so one header's run reports
# them foreign — and the
# diagnostic's fixit list names the remedy that actually applies, rendering
# the paper's documents together.
specgen_add_golden(
    paper_main_validate
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/paper_main/expected.json"
)

# The union half of issues #109 and #113: both documents of the paper in one
# invocation, validating across the union of their documented names — both
# the synopsis-rostered class and ItemDecl-carried variable template are
# clean, where the solo run above errors — and splitting into one directory
# under one manifest. The paired --root entries are load-bearing twice over:
# they pair with the --from-ir occurrences in order, and without them the two
# documents would derive the same root fragment name from their shared
# `paper.` prefix, which the driver reports as a collision rather than letting
# the later document silently overwrite the earlier.
specgen_add_golden(
    paper_union
    MODE split
    VALIDATE
    BACKEND latex
    ROOT paper.mix.syn paper.blend.syn
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/paper_main/expected.json"
    ALSO_INPUT "${CMAKE_CURRENT_SOURCE_DIR}/paper_sibling/expected.json"
)

# The same paper, unsplit: the documents joined in order into one output. This
# is the assembled clause a paper diffs against the draft, and pinning it beside
# `paper_union` is what says the two views are the same wording -- the join is
# the split's own order with the fragment boundaries left out, not a second
# arrangement that could drift from it. No --root: nothing is being named,
# because nothing is being split.
specgen_add_golden(
    paper_whole
    VALIDATE
    BACKEND latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/paper_main/expected.json"
    ALSO_INPUT "${CMAKE_CURRENT_SOURCE_DIR}/paper_sibling/expected.json"
)

# And the relationship between the two cases above, which neither of their
# expected files can state: the whole is the fragments joined, in manifest
# order. Needs no Clang, like the two it stands between.
add_test(
    NAME golden.paper_whole.is_fragments
    COMMAND
        ${CMAKE_COMMAND} "-DSPECGEN=$<TARGET_FILE:specgen>"
        "-DINPUTS=${CMAKE_CURRENT_SOURCE_DIR}/paper_main/expected.json|${CMAKE_CURRENT_SOURCE_DIR}/paper_sibling/expected.json"
        "-DROOTS=paper.mix.syn|paper.blend.syn"
        "-DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/paper_whole.is_fragments" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/run-whole-is-fragments.cmake"
)

# `spec_gathered_class_at.hpp`'s standing finding, read off its own generate
# golden the same way `foreign_include_validate` reads its header's -- and
# registered after the Clang-gated block for the same regeneration-ordering
# reason. A class whose `\at` names a section no `\rSec` opens loses its
# wording to `build_tree`, and the `Routed` roster entry is the only record
# left that the route was asked for; this is what pins that the entry is
# there, that design §9 reads it, and that the finding names the class it is
# about even though the gathered node names none of them (issue #45).
specgen_add_golden(
    gathered_class_at_validate
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/gathered_class_at/expected.json"
)

# `spec_private_alias.hpp`'s standing finding, read off its own generate
# golden the same way `namespace_map_validate` reads its header's — and
# registered after the Clang-gated block for the same regeneration-ordering
# reason: the surviving `using type = raw;` names the elided private alias,
# the synopsis-side hidden-name check's one non-double-reporting case.
specgen_add_golden(
    private_alias_validate
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/private_alias/expected.json"
)

# `spec_implementation_record.hpp`'s standing finding, read off its own
# generate golden the same way, and registered here for the same reason: the
# class `detail::unwrap`, published as `std::unwrap` (issue #482).
specgen_add_golden(
    implementation_record_validate
    MODE validate
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/implementation_record/expected.json"
)

# `spec_optional.hpp`'s standing note, read off its own generate golden
# the same way `namespace_map_validate` reads its header's -- and registered
# after the Clang-gated block for the same regeneration-ordering reason.
#
# The header's default constructor calls the undocumented `hard_reset()`, which
# is the design's own §9 example in the position where it is a note rather than
# an error (the body carries no `\effects-equiv`, so no wording names it). Two
# things are pinned that the hand-written sibling cannot pin: that the front
# end's `body_uses` collection reaches a real header end to end, and -- via
# EXPECT_EXIT 0 -- that a note-only document still renders.
# The empty destructor group is removed before it can become a dangling Ref,
# preserving this case's note-only, still-renders contract.
specgen_add_golden(
    optional_validate
    MODE validate
    EXPECT_EXIT 0
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/optional/expected.json"
)

# What `--validate` says about a header documented entirely in Doxygen,
# read off `doxygen_only`'s own generate golden the way the two cases above
# read theirs -- and registered after the Clang-gated block for the same
# regeneration-ordering reason.
#
# One coverage Error per declaration, and nothing else. Both halves matter.
# The Errors are the tool saying the header carries no wording, which is the
# truth about it and is *why* this case exists: the alternative failure mode
# is silence, and silence here would mean `@brief` prose had been promoted
# into wording somewhere. That nothing else is reported is the second half --
# no leakage finding, no dangling reference, no malformed marker, because a
# Doxygen block reaches none of those channels.
specgen_add_golden(
    doxygen_only_validate
    MODE validate
    EXPECT_EXIT 1
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/doxygen_only/expected.json"
)

# The acid-test header rendered to mpark markdown, read off its own
# generate golden the way the two validate cases above read theirs — so it runs
# on every lane, and is registered after the Clang-gated block for the same
# regeneration-ordering reason.
#
# The two hand-written mpark cases at the top of this file are single items;
# this is the one that exercises a *document*: `\rSec` headings at two depths,
# several class synopses (which take no `::: wording` div), exposition-only
# spans in extracted bodies and prose, and the interleaved wording of a real
# class. It is also the artifact to feed the wg21 pandoc pipeline when checking
# this backend against the framework out of tree (decision hermetic-corpus).
specgen_add_golden(
    optional
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/optional/expected.json"
)

# And the same header through the org backend, for the reason its mpark
# twin above exists -- this is the one org case that exercises a *document*
# rather than an item: headings at two depths carrying stable names, several
# class synopses, `\ref` spans in synopsis group comments (bare, per
# `texcl=true`), and exposition-only spans in both an extracted body and prose,
# where the two render differently on purpose (`@\exposid{value}@` in a
# codeblock, `@@latex:\exposid{value}@@` out in org prose).
specgen_add_golden(
    optional
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/optional/expected.json"
)

# The one golden that exists for this backend alone. Every other backend
# renders a span the same way wherever it lands; org does not, because `@...@`
# is a listings option and is inert outside the environments that set it. So an
# exposition-only member reads `@\exposid{value}@` in a codeblock and
# `@@latex:\exposid{value}@@` out in prose, and `spec_expos_uses.hpp` is the
# corpus header that puts both in one fragment -- an extracted `*-equiv` body
# and a backticked `\remarks`. Read off its own generate golden, after the
# Clang gate, for the regeneration-ordering reason above.
specgen_add_golden(
    expos_uses
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/expos_uses/expected.json"
)

# The fragment-path scheme, over the same acid-test header the three
# whole-document cases above render — read off its own generate golden, and
# registered after the Clang gate for the regeneration-ordering reason those
# share. One case per backend, because the extension is the one part of the
# scheme that is a backend fact; the six stems are identical across all three,
# which is the property that says the split is not a backend's.
#
# What each run pins beyond the paths: the fragments are byte-for-byte what the
# whole-document render produces for those nodes, the manifest carries document
# order (which the directory listing loses), and running twice into one
# directory changes nothing — design §8's "wholesale and idempotent", which is
# what these three cases gate.
#
# The latex case is also, incidentally, the only `.tex` golden over a
# *generated* document: no other generate-mode case renders to
# LaTeX, so the bare `\ref{optional.ctor}` in a synopsis group comment
# — the draft's `texcl=true` exception — is watched here in
# `expected.latex/optional.tex`, and otherwise by a unit test alone.
specgen_add_golden(
    fragments
    MODE split
    BACKEND latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/optional/expected.json"
)
specgen_add_golden(
    fragments
    MODE split
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/optional/expected.json"
)

# The same split with an explicit `--root`, which is the other half of the
# root-fragment rule: `optional.syn.org` here against the derived `optional`
# above, from one input and one code path.
specgen_add_golden(
    fragments
    MODE split
    BACKEND org
    ROOT optional.syn
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/optional/expected.json"
)

# Ordinary END-fence placement through all three split backends: the helper is
# in the derived `demo` root fragment, while each neighboring class remains in
# its own stable-name fragment.
specgen_add_golden(
    section_end_fragments
    MODE split
    BACKEND latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/section_end/expected.json"
)
specgen_add_golden(
    section_end_fragments
    MODE split
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/section_end/expected.json"
)
specgen_add_golden(
    section_end_fragments
    MODE split
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/section_end/expected.json"
)

specgen_add_golden(
    recommended
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_recommended.hpp"
)
specgen_add_golden(recommended BACKEND latex INPUT "${CMAKE_CURRENT_SOURCE_DIR}/recommended/expected.json")
specgen_add_golden(
    recommended
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/recommended/expected.json"
)
specgen_add_golden(
    recommended
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/recommended/expected.json"
)

specgen_add_golden(
    detached_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_detached_diagnostics.hpp"
)

specgen_add_golden(
    resume_description_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_resume_description.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resume_description"
)
specgen_add_golden(
    resume_description
    BACKEND latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/resume_description/expected.json"
)
specgen_add_golden(
    resume_description
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/resume_description/expected.json"
)
specgen_add_golden(
    resume_description
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/resume_description/expected.json"
)

specgen_add_golden(
    leading_description_generate
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_leading_description.hpp"
    EXPECTED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/leading_description"
)
specgen_add_golden(
    leading_description
    BACKEND latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/leading_description/expected.json"
)
specgen_add_golden(
    leading_description
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/leading_description/expected.json"
)
specgen_add_golden(
    leading_description
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/leading_description/expected.json"
)

specgen_add_golden(
    description_blocks
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_description_blocks.hpp"
)
foreach(backend latex mpark org)
    specgen_add_golden(
        description_blocks
        MODE render
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/description_blocks/expected.json"
    )
endforeach()

specgen_add_golden(
    section_prose
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_section_prose.hpp"
)
foreach(backend latex mpark org)
    specgen_add_golden(
        section_prose
        MODE render
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/section_prose/expected.json"
    )
    specgen_add_golden(
        section_prose_fragments
        MODE split
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/section_prose/expected.json"
    )
endforeach()
specgen_add_golden(
    section_prose_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_section_prose_diagnostics.hpp"
)

specgen_add_golden(
    callable_wrapper
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_callable_wrapper.hpp"
)
foreach(backend latex mpark org)
    specgen_add_golden(
        callable_wrapper
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/callable_wrapper/expected.json"
    )
    specgen_add_golden(
        callable_wrapper_fragments
        MODE split
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/callable_wrapper/expected.json"
    )
endforeach()

specgen_add_golden(
    qualified_move
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_qualified_move.hpp"
)

# `std::forward` and `std::move` keep their `std::` in an extracted body, as
# the draft writes them; `std::invoke` and `std::exchange` lose theirs (issue
# #405).
specgen_add_golden(
    forward_move
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_forward_move.hpp"
)
specgen_add_golden(
    forward_move
    MODE render
    BACKEND latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/forward_move/expected.json"
)

# An authored \codeblock's `@\exposid{val}@` is the exposition-only span, so
# mpark writes `$val$` where it used to print the LaTeX escape (issue #406).
specgen_add_golden(
    codeblock_escape
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_codeblock_escape.hpp"
)
specgen_add_golden(
    codeblock_escape
    MODE render
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/codeblock_escape/expected.json"
)

# A leading alias a "Let `U` be `X`." already states is dropped from the
# Equivalent to code, as the consumed static_asserts are (issue #404).
specgen_add_golden(
    let_alias
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_let_alias.hpp"
)
specgen_add_golden(
    let_alias
    MODE render
    BACKEND latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/let_alias/expected.json"
)

# The leading aliases the static_asserts name get one derived "Let" paragraph
# ahead of the Mandates -- "Let `U` be `X`.", "Let `U` be `X` and `V` be `Y`.",
# "Let `U` be `X`, `V` be `Y`, and `W` be `Z`." -- and leave the Equivalent to
# code; an alias only the body uses stays, and one an authored "Let"
# introduces gets no derived paragraph (issue #404, decision
# let-binding-wording).
specgen_add_golden(
    let_derived
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_let_derived.hpp"
)
foreach(backend IN ITEMS latex mpark org)
    specgen_add_golden(
        let_derived
        MODE render
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/let_derived/expected.json"
    )
endforeach()

# An authored "Let `U`" that does not state the alias exactly, in a looser
# phrasing or with a different type, keeps the alias in the Equivalent to
# code; the validator reports the binding stated twice as drift (issue #404,
# decision let-binding-wording). The header carries the finding on purpose,
# so the generate case skips the silence gate and the validate case pins it;
# drift is a warning, so that run exits 0.
specgen_add_golden(
    let_alias_drift
    MODE generate
    NO_VALIDATE
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_let_alias_drift.hpp"
)
specgen_add_golden(
    let_alias_drift_validate
    MODE validate
    EXPECT_EXIT 0
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/let_alias_drift/expected.json"
)

specgen_add_golden(
    routed_overloads
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_routed_overloads.hpp"
)
foreach(backend IN ITEMS latex mpark org)
    specgen_add_golden(
        routed_overloads
        MODE render
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/routed_overloads/expected.json"
    )
endforeach()

# Out-of-line definitions that contribute nothing (issue #433): the members of
# an `\omit`ted class, documented or not, and an undocumented definition with
# no preceding item to join. Each used to come out as a stray item with no
# description, in a fenced header synopsis and in an ordinary section alike.
specgen_add_golden(
    undocumented_definitions
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_undocumented_definitions.hpp"
)
specgen_add_golden(
    undocumented_definitions_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/undocumented_definitions/expected.json"
)

# A namespace-scope function a class also befriends is specified where it is
# declared (issue #441): its synopsis line and item declaration come from the
# namespace-scope declaration, without `friend`, and the friend declaration
# has no line in the class synopsis and no roster entry, with or without
# `\omit`. A hidden friend keeps its friend declaration.
specgen_add_golden(
    friend_redeclaration
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_friend_redeclaration.hpp"
)
specgen_add_golden(
    friend_redeclaration_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/friend_redeclaration/expected.json"
)

# A friend declaration that names a type stays in its class's synopsis as
# written, in a class and in a class template, and `\omit` removes one
# (issue #480). The redeclared-friend test of issue #441 crashed on the first
# of these it met: a friend naming a type has no declaration to ask about.
specgen_add_golden(
    friend_type
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_friend_type.hpp"
)
specgen_add_golden(
    friend_type_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/friend_type/expected.json"
)

# The declaration census (issue #484): one of every kind of declaration a
# class and a namespace can hold. No feature is under test; the cases exist so
# that every kind is one the tool has run over, and so that a change to how a
# kind renders shows up here whatever feature it was made for. The headers say
# which renderings are known to be wrong and pinned as they are.
specgen_add_golden(
    census_members
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_census_members.hpp"
)
specgen_add_golden(
    census_members_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/census_members/expected.json"
)
specgen_add_golden(
    census_namespace
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_census_namespace.hpp"
)
specgen_add_golden(
    census_namespace_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/census_namespace/expected.json"
)
# An attribute written before a namespace-scope declaration is kept, in the
# header synopsis and in the item declaration, in each shape the specifier
# sequence takes (issue #492).
specgen_add_golden(
    namespace_attributes
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_namespace_attributes.hpp"
)
specgen_add_golden(
    namespace_attributes_latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/namespace_attributes/expected.json"
)

# Specifiers spelled through macros are written as they expand (issue #349).
specgen_add_golden(
    macro_specifiers
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_macro_specifiers.hpp"
)
specgen_add_golden(
    macro_specifiers
    MODE render
    BACKEND latex
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/macro_specifiers/expected.json"
)

specgen_add_golden(
    drift_prose
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_drift_prose.hpp"
)
foreach(backend IN ITEMS latex mpark org)
    specgen_add_golden(
        drift_prose
        MODE render
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/drift_prose/expected.json"
    )
endforeach()

specgen_add_golden(
    coverage
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_coverage.hpp"
)
foreach(backend IN ITEMS latex mpark org)
    specgen_add_golden(
        coverage
        MODE render
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/coverage/expected.json"
    )
    specgen_add_golden(
        coverage_fragments
        MODE split
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/coverage/expected.json"
    )
endforeach()

specgen_add_golden(
    inline_code_escaping
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_inline_code_escaping.hpp"
)
foreach(backend IN ITEMS latex mpark org)
    specgen_add_golden(
        inline_code_escaping
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/inline_code_escaping/expected.json"
    )
    specgen_add_golden(
        inline_code_escaping_fragments
        MODE split
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/inline_code_escaping/expected.json"
    )
endforeach()

specgen_add_golden(
    paragraph_breaks
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_paragraph_breaks.hpp"
)
foreach(backend IN ITEMS latex mpark org)
    specgen_add_golden(
        paragraph_breaks
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/paragraph_breaks/expected.json"
    )
    specgen_add_golden(
        paragraph_breaks_fragments
        MODE split
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/paragraph_breaks/expected.json"
    )
endforeach()

specgen_add_golden(
    macro_continuations
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_macro_continuations.hpp"
)
foreach(backend IN ITEMS latex mpark org)
    specgen_add_golden(
        macro_continuations
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/macro_continuations/expected.json"
    )
    specgen_add_golden(
        macro_continuations_fragments
        MODE split
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/macro_continuations/expected.json"
    )
endforeach()

# Declaration-only changes keep their signatures and elide their unchanged
# descriptions, including through the serialized IR and all three backends.
specgen_add_golden(
    diff_gadget_decls
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/diff/gadget.decls.hpp"
    BASELINE "${PROJECT_SOURCE_DIR}/tests/corpus/diff/gadget.before.hpp"
    DIFF_CONTEXT decls
)
foreach(backend latex mpark org)
    specgen_add_golden(
        diff_gadget_decls_wording
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_gadget_decls/expected.json"
    )
endforeach()

# The same context over a pair in the shape of the paper it is for
# (docs/plans/wording-diff.md, diff-context-decls): `constexpr` is added across
# an interface. `size()` and `empty()` change only their declaration, so their
# descriptions collapse to the ellipsis; `front()`'s *Preconditions* changed
# too, so its description renders whole beside them.
specgen_add_golden(
    diff_qualifier_decls
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/diff/qualifier.after.hpp"
    BASELINE "${PROJECT_SOURCE_DIR}/tests/corpus/diff/qualifier.before.hpp"
    DIFF_CONTEXT decls
)
foreach(backend latex mpark org)
    specgen_add_golden(
        diff_qualifier_decls_wording
        BACKEND ${backend}
        INPUT "${CMAKE_CURRENT_SOURCE_DIR}/diff_qualifier_decls/expected.json"
    )
endforeach()

# --section-number's refusals (issue #265): each is reported, never ignored, so
# a number the author believes was written is not silently dropped.
foreach(
    refusal
    "bad-number|--section-number,gadget.observe=x|not a dotted number"
    "other-backend|--backend,mpark,--section-number,gadget.observe=1|applies only to the latex backend"
    "unmatched-name|--section-number,gadget.nope=1.2|not a top-level section"
)
    string(REPLACE "|" ";" refusal_parts "${refusal}")
    list(GET refusal_parts 0 refusal_name)
    list(GET refusal_parts 1 refusal_args)
    string(REPLACE "," ";" refusal_args "${refusal_args}")
    list(GET refusal_parts 2 refusal_message)
    add_test(
        NAME golden.section_number.refuses.${refusal_name}
        COMMAND
            specgen render --from-ir
            "${CMAKE_CURRENT_SOURCE_DIR}/base_level/input.json" ${refusal_args}
    )
    set_tests_properties(
        golden.section_number.refuses.${refusal_name}
        PROPERTIES PASS_REGULAR_EXPRESSION "${refusal_message}"
    )
endforeach()

# --apply-to-draft (issue #343): the paper's changes made in the draft's own
# source. The `\asdraft` header whose change to [func.wrap.move] is
# `constexpr`, applied to the slice it inherits from: the edited file is
# pinned, and differs from the slice in `constexpr` alone. See
# run-apply-to-draft.cmake.
set(apply_to_draft_args
    "-DSPECGEN=$<TARGET_FILE:specgen>"
    "-DHEADER=${PROJECT_SOURCE_DIR}/tests/corpus/diff/func_wrap_move_asdraft.hpp"
    "-DSLICE=${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/func.wrap.move.slice"
    "-DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/apply_to_draft/expected.tex"
    "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/apply_to_draft"
)
add_test(
    NAME golden.apply_to_draft
    COMMAND
        "${CMAKE_COMMAND}" ${apply_to_draft_args} -P
        "${CMAKE_CURRENT_SOURCE_DIR}/run-apply-to-draft.cmake"
)
list(
    APPEND GOLDEN_UPDATE_COMMANDS
    COMMAND
    ${CMAKE_COMMAND}
    ${apply_to_draft_args}
    -DUPDATE_GOLDEN=ON
    -P
    "${CMAKE_CURRENT_SOURCE_DIR}/run-apply-to-draft.cmake"
)

# --section-number at the driver seam (issue #287): one-pass and two-pass
# agreement, the number in every `--split` fragment, numbered wording diffs
# through both baseline routes, a number for a section the diff leaves out,
# and the usage errors. See run-section-number.cmake.
add_test(
    NAME golden.section_number.driver
    COMMAND
        "${CMAKE_COMMAND}" "-DSPECGEN=$<TARGET_FILE:specgen>"
        "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/section_number.driver" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/run-section-number.cmake"
)

# --warnings-as-errors (issue #285): a Warning is what the validator verified,
# so a build may require a run with none, and a Note is what a person has to
# check, so it never fails one. Three inputs that already have validate
# goldens: one whose findings are all Warnings, which now stops the render;
# one whose finding is a Note, which does not; and the derived conjunct with
# no recognized counterpart, a Warning before and a Note now, beside two
# Warnings that still fail. The flag means nothing without --validate.
add_test(
    NAME golden.warnings_as_errors.warning_fails
    COMMAND
        specgen render --from-ir
        "${CMAKE_CURRENT_SOURCE_DIR}/validate_noexcept_throws/input.json"
        --validate --warnings-as-errors
)
set_tests_properties(
    golden.warnings_as_errors.warning_fails
    PROPERTIES WILL_FAIL TRUE
)
add_test(
    NAME golden.warnings_as_errors.note_passes
    COMMAND
        specgen render --from-ir
        "${CMAKE_CURRENT_SOURCE_DIR}/validate_private_data/input.json"
        --validate --warnings-as-errors -o
        "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.note_passes.tex"
)
add_test(
    NAME golden.warnings_as_errors.without_flag_passes
    COMMAND
        specgen render --from-ir
        "${CMAKE_CURRENT_SOURCE_DIR}/validate_noexcept_throws/input.json"
        --validate -o
        "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.without_flag_passes.tex"
)
add_test(
    NAME golden.warnings_as_errors.needs_validate
    COMMAND
        specgen render --from-ir
        "${CMAKE_CURRENT_SOURCE_DIR}/validate_noexcept_throws/input.json"
        --warnings-as-errors
)
set_tests_properties(
    golden.warnings_as_errors.needs_validate
    PROPERTIES PASS_REGULAR_EXPRESSION "applies only with --validate"
)

# A warning from reading the draft fails the run under --warnings-as-errors too
# (issue #372): the importer keeps a macro it has no kind for as raw LaTeX and
# says so, whether the draft is read for `\asdraft`
# (--inherit-draft) or as the baseline (--baseline-draft). The wording is still
# written, as for a header's own finding. Without the flag the run passes.
# The text read is [vector.data] with two macros the draft does not have, so
# the warnings stay whatever the importer learns to read.
set(_vector_data_header
    "${PROJECT_SOURCE_DIR}/tests/corpus/diff/vector_data_asdraft.hpp"
)
set(_vector_data_slice
    "${PROJECT_SOURCE_DIR}/tests/corpus/diff/vector_data_raw.slice"
)
configure_file(
    "${_vector_data_slice}"
    "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.inherit/containers.tex"
    COPYONLY
)
configure_file(
    "${_vector_data_slice}"
    "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.baseline/vector.data.tex"
    COPYONLY
)
add_test(
    NAME golden.warnings_as_errors.inherit_draft_warning_fails
    COMMAND
        specgen generate "${_vector_data_header}" --validate
        --warnings-as-errors --inherit-draft
        "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.inherit"
        --no-compile-commands -o
        "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.inherit_draft.tex"
)
set_tests_properties(
    golden.warnings_as_errors.inherit_draft_warning_fails
    PROPERTIES WILL_FAIL TRUE
)
add_test(
    NAME golden.warnings_as_errors.inherit_draft_warning_says_so
    COMMAND
        specgen generate "${_vector_data_header}" --validate
        --warnings-as-errors --inherit-draft
        "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.inherit"
        --no-compile-commands -o
        "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.inherit_draft.tex"
)
set_tests_properties(
    golden.warnings_as_errors.inherit_draft_warning_says_so
    PROPERTIES
        PASS_REGULAR_EXPRESSION
            "2 warnings from reading the draft fail the run under --warnings-as-errors; the output is written"
)
add_test(
    NAME golden.warnings_as_errors.baseline_draft_warning_fails
    COMMAND
        specgen generate "${_vector_data_header}" --validate
        --warnings-as-errors --baseline-draft
        "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.baseline"
        --no-compile-commands -o
        "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.baseline_draft.tex"
)
set_tests_properties(
    golden.warnings_as_errors.baseline_draft_warning_fails
    PROPERTIES WILL_FAIL TRUE
)
add_test(
    NAME golden.warnings_as_errors.draft_warning_without_flag_passes
    COMMAND
        specgen generate "${_vector_data_header}" --validate --inherit-draft
        "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.inherit"
        --no-compile-commands -o
        "${CMAKE_CURRENT_BINARY_DIR}/warnings_as_errors.draft_without_flag.tex"
)

# `\itemdescr` (docs/plans/round-trip-gaps.md, D1): a docblock of its own that
# is a description with no declaration. Under `--inherit-draft` the second of
# a section's takes the draft's second, the first being worded here; what it
# refuses, and the blank line that makes it its own, are the diagnose case.
specgen_add_golden(
    inherit_itemdescr
    MODE generate
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_itemdescr.hpp"
    INHERIT_DRAFT_SLICE
        "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/bare.itemdescr.slice"
)
specgen_add_golden(
    inherit_itemdescr_wording
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/inherit_itemdescr/expected.json"
)
specgen_add_golden(
    inherit_itemdescr_wording
    BACKEND mpark
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/inherit_itemdescr/expected.json"
)
specgen_add_golden(
    inherit_itemdescr_wording
    BACKEND org
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/inherit_itemdescr/expected.json"
)
# A section with fewer of them than the draft's is warned of: the draft's last
# are in neither.
specgen_add_golden(
    inherit_itemdescr_short
    MODE diagnose
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_itemdescr_short.hpp"
    INHERIT_DRAFT_SLICE
        "${PROJECT_SOURCE_DIR}/tests/corpus/standard-slices/bare.itemdescr.slice"
)
specgen_add_golden(
    itemdescr_diagnostics
    MODE diagnose
    EXPECT_EXIT 1
    INPUT "${PROJECT_SOURCE_DIR}/tests/corpus/spec_itemdescr_diagnostics.hpp"
)

# Regeneration is wholesale and lands in the diff, never silent.
add_custom_target(
    goldens
    ${GOLDEN_UPDATE_COMMANDS}
    DEPENDS specgen
    COMMENT "Regenerating golden files"
    VERBATIM
)

# `pandoc.html` and `pandoc.latex`: every Markdown golden through the tool that
# reads it (docs/building.md, "Output through pandoc"). Skipped, not left out,
# where there is no pandoc.
find_program(PANDOC pandoc)
foreach(format IN ITEMS html latex)
    add_test(
        NAME pandoc.${format}
        COMMAND
            ${CMAKE_COMMAND} "-DPANDOC=$<$<BOOL:${PANDOC}>:${PANDOC}>"
            "-DGOLDEN_DIR=${CMAKE_CURRENT_SOURCE_DIR}" -DTO=${format} -P
            "${CMAKE_CURRENT_SOURCE_DIR}/run-pandoc.cmake"
    )
    set_tests_properties(
        pandoc.${format}
        PROPERTIES SKIP_REGULAR_EXPRESSION "pandoc not found; skipped"
    )
endforeach()
