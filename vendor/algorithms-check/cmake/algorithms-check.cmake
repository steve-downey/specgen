# cmake/algorithms-check.cmake                                   -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# The package: what a project calls to run the checks over its own tree.
# Included by algorithms-check's top-level CMakeLists.txt, so a project that
# takes it with add_subdirectory has these functions once that returns.
#
#   algorithms_check_style_gates(...)     the checks as build edges
#   algorithms_check_marker_baseline(...) the ratchet on marker kinds
#   algorithms_check_strip_test(...)      every marker in a file is needed
#
# Every edge and test that runs clang-tidy with the plugin puts the plugin's
# C++ runtime first on the loader's path (ALGORITHMS_CHECK_RUNTIME_DIR), so
# nobody exports LD_LIBRARY_PATH by hand.

include_guard(GLOBAL)

set_property(
    GLOBAL
    PROPERTY ALGORITHMS_CHECK_SCRIPTS "${CMAKE_CURRENT_LIST_DIR}"
)

# The command prefix that runs a program with the plugin's runtime first on
# the loader's path, or nothing when no directory is needed.
function(_algorithms_check_env out)
    get_property(_runtime GLOBAL PROPERTY ALGORITHMS_CHECK_RUNTIME_DIR)
    if(_runtime)
        set(${out}
            ${CMAKE_COMMAND}
            -E
            env
            --modify
            "LD_LIBRARY_PATH=path_list_prepend:${_runtime}"
            --
            PARENT_SCOPE
        )
    else()
        set(${out} "" PARENT_SCOPE)
    endif()
endfunction()

# The style gates as build edges. One custom command per translation unit,
# each running a single clang-tidy process with every check and touching a
# stamp, so the build tool schedules them exactly as it schedules the
# compiler: under its own -j, never more than one process per job slot. Each
# check's target, <TARGET>.<check>, then reports that check's findings from
# what the edges printed.
# Nothing here fans out on its own. (An earlier form ran run-clang-tidy from
# a ctest case; it starts one process per CPU, so every gate hid a machine's
# worth of clang-tidy inside one ctest slot, and three gates under a parallel
# ctest took a 20-core box down.)
#
# Call it after every target in scope is defined, usually last in the
# top-level CMakeLists.txt.
#
#   algorithms_check_style_gates(
#     [TARGET <name>]            aggregate target, default `style`
#     [CHECKS <check>...]        default algorithms-no-raw-loops and
#                                algorithms-no-raw-switch; any check the
#                                clang-tidy knows may be named. Spell one
#                                <short>=<check> to name its test <short>.
#     [ROOT <dir>]               default PROJECT_SOURCE_DIR
#     [EXCLUDE <regex>...]       paths relative to ROOT left out of scope,
#                                default ^(tests|vendor)/ and \.test\.cpp$
#     [HEADER_FILTER <regex>]    clang-tidy's, default ^<ROOT>/(include|src)/
#     [DEPENDS <target>...]      built first: whatever generates headers
#     [TESTS]                    a ctest case <TARGET>.<short> per check,
#                                and <TARGET>.plugin-loads
#     [CENSUS_TARGET <name>      the report-only census, built by name:
#      CENSUS_OUT <file>         the Markdown it writes
#      CENSUS_SHAPES <file>      the shapes a person has read
#      [CENSUS_PREAMBLE <file>]) Markdown the report opens with, in place
#                                of a line naming CENSUS_TARGET
#   )
#
# The scope is every compiled source of every target under ROOT, and for a
# target that verifies its interface header sets, the verification TU CMake
# generates for each header: every public header is checked as its own TU.
# A scope script checks that list against the compile database at build
# time, so a TU the two disagree on fails the build instead of going
# unchecked; the project must set CMAKE_EXPORT_COMPILE_COMMANDS.
#
# The checks read their options from the project's .clang-tidy, which
# clang-tidy finds beside the sources as it always does.
function(algorithms_check_style_gates)
    cmake_parse_arguments(
        PARSE_ARGV 0
        arg
        "TESTS"
        "TARGET;ROOT;HEADER_FILTER;CENSUS_TARGET;CENSUS_OUT;CENSUS_SHAPES;CENSUS_PREAMBLE"
        "CHECKS;EXCLUDE;DEPENDS"
    )
    if(arg_UNPARSED_ARGUMENTS)
        message(
            FATAL_ERROR
            "algorithms_check_style_gates: unknown arguments ${arg_UNPARSED_ARGUMENTS}"
        )
    endif()
    if(NOT arg_TARGET)
        set(arg_TARGET style)
    endif()
    if(NOT arg_CHECKS)
        set(arg_CHECKS algorithms-no-raw-loops algorithms-no-raw-switch)
    endif()
    if(NOT arg_ROOT)
        set(arg_ROOT "${PROJECT_SOURCE_DIR}")
    endif()
    if(NOT DEFINED arg_EXCLUDE)
        set(arg_EXCLUDE "^(tests|vendor)/" "\\.test\\.cpp$")
    endif()
    if(NOT arg_HEADER_FILTER)
        set(arg_HEADER_FILTER "^${arg_ROOT}/(include|src)/")
    endif()

    get_property(_scripts GLOBAL PROPERTY ALGORITHMS_CHECK_SCRIPTS)
    get_property(_available GLOBAL PROPERTY ALGORITHMS_CHECK_AVAILABLE)
    get_property(_tidy GLOBAL PROPERTY ALGORITHMS_CHECK_CLANG_TIDY)
    get_property(_home GLOBAL PROPERTY ALGORITHMS_CHECK_SOURCE_DIR)
    get_property(
        _plugin_sources
        GLOBAL
        PROPERTY ALGORITHMS_CHECK_PLUGIN_SOURCES
    )
    get_property(_runtime GLOBAL PROPERTY ALGORITHMS_CHECK_RUNTIME_DIR)
    _algorithms_check_env(_env)

    set(_names "")
    set(_checks "")
    foreach(_spelled IN LISTS arg_CHECKS)
        if(_spelled MATCHES "^([^=]+)=(.+)$")
            list(APPEND _names "${CMAKE_MATCH_1}")
            list(APPEND _checks "${CMAKE_MATCH_2}")
        else()
            list(APPEND _names "${_spelled}")
            list(APPEND _checks "${_spelled}")
        endif()
    endforeach()

    add_custom_target(${arg_TARGET})

    if(NOT _available)
        # The targets exist so a build naming them still configures; the
        # tests fail loudly naming what is missing, never a silent green.
        foreach(_check IN LISTS _checks)
            add_custom_target(${arg_TARGET}.${_check})
            add_dependencies(${arg_TARGET} ${arg_TARGET}.${_check})
        endforeach()
        if(arg_TESTS)
            foreach(_name IN LISTS _names ITEMS plugin-loads)
                add_test(
                    NAME ${arg_TARGET}.${_name}
                    COMMAND ${CMAKE_COMMAND} -P "${_scripts}/unavailable.cmake"
                )
            endforeach()
        endif()
        return()
    endif()

    _algorithms_check_scope(
        "${arg_ROOT}" "${_plugin_sources}" "${arg_EXCLUDE}" _tus
    )
    list(LENGTH _tus _count)
    if(_count EQUAL 0)
        message(
            FATAL_ERROR
            "algorithms-check: ${arg_TARGET} found no TUs in scope under ${arg_ROOT}"
        )
    endif()
    message(STATUS "algorithms-check: ${arg_TARGET} over ${_count} TUs")

    set(_dir "${CMAKE_BINARY_DIR}/${arg_TARGET}")
    _algorithms_check_write("${_dir}/expected-scope.txt" "${_tus}")
    _algorithms_check_write("${_dir}/exclude.txt" "${arg_EXCLUDE}")

    # The scrubbed database the edges parse with (see scope.cmake for what
    # is scrubbed and why). Rewritten only when its content moves, so a
    # reconfigure that changes no compile command reruns nothing.
    set(_db "${_dir}/compile_commands.json")
    add_custom_command(
        OUTPUT "${_db}"
        COMMAND
            ${CMAKE_COMMAND}
            "-DCOMPILE_DB=${CMAKE_BINARY_DIR}/compile_commands.json"
            "-DROOT=${arg_ROOT}" "-DSKIP=${_plugin_sources}"
            "-DEXCLUDE_FILE=${_dir}/exclude.txt" "-DOUT=${_dir}/scope.txt"
            "-DDB_OUT=${_db}" "-DEXPECTED=${_dir}/expected-scope.txt" -P
            "${_scripts}/scope.cmake"
        DEPENDS
            "${CMAKE_BINARY_DIR}/compile_commands.json"
            "${_dir}/expected-scope.txt"
            "${_dir}/exclude.txt"
            "${_scripts}/scope.cmake"
        COMMENT "Scoping ${arg_TARGET}"
        VERBATIM
    )

    # The plugin loads, once, before any edge uses it: a plugin the
    # clang-tidy cannot load fails here with the loader's reason and what to
    # do about it, not once per TU with a stack of identical errors.
    set(_loads "${_dir}/plugin-loads.stamp")
    add_custom_command(
        OUTPUT "${_loads}"
        COMMAND
            ${CMAKE_COMMAND} "-DCLANG_TIDY=${_tidy}"
            "-DPLUGIN=$<TARGET_FILE:algorithms_check>"
            "-DRUNTIME_DIR=${_runtime}" -P "${_scripts}/load-check.cmake"
        COMMAND ${CMAKE_COMMAND} -E touch "${_loads}"
        DEPENDS "$<TARGET_FILE:algorithms_check>" "${_scripts}/load-check.cmake"
        COMMENT "Loading the algorithms-check plugin into ${_tidy}"
        VERBATIM
    )

    # The parse uses exactly the standard library the build uses,
    # independent of clang's own GCC-installation detection.
    set(_extra --extra-arg=-nostdinc --extra-arg=-nostdinc++)
    foreach(_implicit IN LISTS CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES)
        list(APPEND _extra "--extra-arg=-isystem${_implicit}")
    endforeach()

    # One edge per TU runs every check in one clang-tidy process, so a TU is
    # parsed once however many gates there are: the parse is nearly all of
    # an edge's cost. The edge keeps what clang-tidy printed and fails only
    # when clang-tidy cannot check the TU (tidy-run.cmake); each gate's
    # target then reads the logs for its own check (tidy-scan.cmake).
    list(JOIN _checks "," _check_list)
    set(_stamps "")
    set(_logs "")
    foreach(_tu IN LISTS _tus)
        string(MAKE_C_IDENTIFIER "${_tu}" _id)
        set(_stamp "${_dir}/$<CONFIG>/tidy/${_id}.stamp")
        set(_log "${_dir}/$<CONFIG>/tidy/${_id}.log")
        set(_depfile "${_dir}/$<CONFIG>/tidy/${_id}.d")
        cmake_path(
            RELATIVE_PATH _tu
            BASE_DIRECTORY "${arg_ROOT}"
            OUTPUT_VARIABLE _shown
        )
        set(_command
            ${_env}
            "${_tidy}"
            -p
            "${_dir}"
            --quiet
            "--load=$<TARGET_FILE:algorithms_check>"
            "--checks=-*,${_check_list}"
            "--warnings-as-errors=${_check_list}"
            "--header-filter=${arg_HEADER_FILTER}"
            ${_extra}
            "--extra-arg=-Wp,-MMD,${_depfile}"
            "--extra-arg=-Wp,-MT,${_stamp}"
            "${_tu}"
        )
        list(JOIN _command "$<SEMICOLON>" _command)
        add_custom_command(
            OUTPUT "${_stamp}"
            BYPRODUCTS "${_log}"
            COMMAND
                ${CMAKE_COMMAND} "-DLOG=${_log}" "-DSTAMP=${_stamp}"
                "-DCOMMAND=${_command}" -P "${_scripts}/tidy-run.cmake"
            DEPENDS "${_tu}" "${_db}" "${_loads}" "${_scripts}/tidy-run.cmake"
            DEPFILE "${_depfile}"
            COMMENT "clang-tidy ${_shown}"
            VERBATIM
        )
        list(APPEND _stamps "${_stamp}")
        list(APPEND _logs "${_log}")
    endforeach()
    list(JOIN _logs "\n" _logs)
    file(GENERATE OUTPUT "${_dir}/tidy-logs-$<CONFIG>.txt" CONTENT "${_logs}\n")
    # One target owns the edges, so a generator that copies a custom command
    # into every target depending on its output never runs one twice.
    add_custom_target(${arg_TARGET}.clang-tidy DEPENDS ${_stamps})
    _algorithms_check_order(${arg_TARGET}.clang-tidy ${arg_DEPENDS})

    foreach(_check IN LISTS _checks)
        add_custom_target(
            ${arg_TARGET}.${_check}
            COMMAND
                ${CMAKE_COMMAND} "-DCHECK=${_check}"
                "-DLOGS=${_dir}/tidy-logs-$<CONFIG>.txt" -P
                "${_scripts}/tidy-scan.cmake"
            COMMENT "Gate ${_check}"
            VERBATIM
        )
        add_dependencies(${arg_TARGET}.${_check} ${arg_TARGET}.clang-tidy)
        add_dependencies(${arg_TARGET} ${arg_TARGET}.${_check})
    endforeach()

    if(arg_TESTS)
        # Each case builds its check's target with -j 1: a no-op when the
        # build already ran the edges, a serial rerun of the stale ones
        # otherwise, never a fan-out hidden inside one ctest slot. The cases
        # share a lock because two builds in one build tree at once are not
        # safe.
        foreach(_name _check IN ZIP_LISTS _names _checks)
            add_test(
                NAME ${arg_TARGET}.${_name}
                COMMAND
                    ${CMAKE_COMMAND} --build "${CMAKE_BINARY_DIR}" --config
                    $<CONFIG> --target ${arg_TARGET}.${_check} --parallel 1
            )
            set_tests_properties(
                ${arg_TARGET}.${_name}
                PROPERTIES RESOURCE_LOCK "${CMAKE_BINARY_DIR}"
            )
        endforeach()
        add_test(
            NAME ${arg_TARGET}.plugin-loads
            COMMAND
                ${CMAKE_COMMAND} "-DCLANG_TIDY=${_tidy}"
                "-DPLUGIN=$<TARGET_FILE:algorithms_check>"
                "-DRUNTIME_DIR=${_runtime}" -P "${_scripts}/load-check.cmake"
        )
    endif()

    if(NOT arg_CENSUS_TARGET)
        return()
    endif()
    if(NOT arg_CENSUS_OUT OR NOT arg_CENSUS_SHAPES)
        message(
            FATAL_ERROR
            "algorithms_check_style_gates: CENSUS_TARGET needs CENSUS_OUT and CENSUS_SHAPES"
        )
    endif()
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(_preamble "")
    set(_preamble_depends "")
    if(arg_CENSUS_PREAMBLE)
        cmake_path(
            ABSOLUTE_PATH arg_CENSUS_PREAMBLE
            BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        )
        set(_preamble --preamble "${arg_CENSUS_PREAMBLE}")
        set(_preamble_depends "${arg_CENSUS_PREAMBLE}")
    endif()

    # The report-only census over the same TUs, as the same kind of edge,
    # each keeping what clang-tidy printed. Not a gate: the census target is
    # built by name, and its last edge writes CENSUS_OUT from the per-TU
    # reports.
    set(_reports "")
    foreach(_tu IN LISTS _tus)
        string(MAKE_C_IDENTIFIER "${_tu}" _id)
        set(_report "${_dir}/$<CONFIG>/algorithms-census/${_id}.txt")
        set(_depfile "${_dir}/$<CONFIG>/algorithms-census/${_id}.d")
        cmake_path(
            RELATIVE_PATH _tu
            BASE_DIRECTORY "${arg_ROOT}"
            OUTPUT_VARIABLE _shown
        )
        add_custom_command(
            OUTPUT "${_report}"
            COMMAND
                ${CMAKE_COMMAND} "-DOUT=${_report}" -P
                "${_scripts}/census-run.cmake" -- ${_env} "${_tidy}" -p
                "${_dir}" --quiet "--load=$<TARGET_FILE:algorithms_check>"
                "--checks=-*,algorithms-census"
                "--header-filter=${arg_HEADER_FILTER}" ${_extra}
                "--extra-arg=-Wp,-MMD,${_depfile}"
                "--extra-arg=-Wp,-MT,${_report}" "${_tu}"
            DEPENDS "${_tu}" "${_db}" "${_loads}" "${_scripts}/census-run.cmake"
            DEPFILE "${_depfile}"
            COMMENT "clang-tidy algorithms-census ${_shown}"
            VERBATIM
        )
        list(APPEND _reports "${_report}")
    endforeach()
    add_custom_target(
        ${arg_CENSUS_TARGET}
        COMMAND
            Python3::Interpreter "${_home}/tools/census-report.py" --root
            "${arg_ROOT}" --reports "${_dir}/$<CONFIG>/algorithms-census"
            --shapes "${arg_CENSUS_SHAPES}" --out "${arg_CENSUS_OUT}" --target
            "${arg_CENSUS_TARGET}" ${_preamble}
        DEPENDS ${_reports} ${_preamble_depends}
        COMMENT "Writing ${arg_CENSUS_OUT}"
        VERBATIM
    )
    _algorithms_check_order(${arg_CENSUS_TARGET} ${arg_DEPENDS})
endfunction()

# The ratchet on marker kinds: how many markers in each file name each of
# KINDS, against a checked-in baseline. A count may fall and may not rise,
# and either change goes into the baseline in the same change, so a new
# marker of a ratcheted kind is a reviewed edit to that file.
#
#   algorithms_check_marker_baseline(
#     NAME <test>               the ctest case; <test>.update rewrites
#     BASELINE <file>           the checked-in counts
#     KINDS <kind>...           the ratcheted kinds
#     GLOBS <glob>...           files counted, relative to ROOT
#     [ROOT <dir>]              default PROJECT_SOURCE_DIR
#     [MARKER <text>]           default `substrate generic algorithm`
#   )
#
# Plain CMake over the sources: it needs neither the plugin nor clang-tidy.
function(algorithms_check_marker_baseline)
    cmake_parse_arguments(
        PARSE_ARGV 0
        arg
        ""
        "NAME;BASELINE;ROOT;MARKER"
        "KINDS;GLOBS"
    )
    foreach(_required NAME BASELINE KINDS GLOBS)
        if(NOT arg_${_required})
            message(
                FATAL_ERROR
                "algorithms_check_marker_baseline: ${_required} is required"
            )
        endif()
    endforeach()
    if(NOT arg_ROOT)
        set(arg_ROOT "${PROJECT_SOURCE_DIR}")
    endif()
    if(NOT arg_MARKER)
        set(arg_MARKER "substrate generic algorithm")
    endif()
    get_property(_scripts GLOBAL PROPERTY ALGORITHMS_CHECK_SCRIPTS)
    # A |-joined list survives the command line; the script splits it back.
    list(JOIN arg_KINDS "|" _kinds)
    list(JOIN arg_GLOBS "|" _globs)
    set(_command
        ${CMAKE_COMMAND}
        "-DROOT=${arg_ROOT}"
        "-DBASELINE=${arg_BASELINE}"
        "-DMARKER=${arg_MARKER}"
        "-DKINDS=${_kinds}"
        "-DGLOBS=${_globs}"
        "-DUPDATE_TARGET=${arg_NAME}.update"
    )
    add_test(
        NAME ${arg_NAME}
        COMMAND ${_command} -P "${_scripts}/marker-baseline.cmake"
    )
    add_custom_target(
        ${arg_NAME}.update
        COMMAND ${_command} -DUPDATE=ON -P "${_scripts}/marker-baseline.cmake"
        COMMENT "Rewriting ${arg_BASELINE}"
        VERBATIM
    )
endfunction()

# The negative test: break every marker in a copy of a source file and
# require one finding per broken marker, since each marked loop carries its
# own marker and none is redundant.
#
#   algorithms_check_strip_test(
#     NAME <test>
#     SOURCE <file>
#     [INCLUDE_DIRS <dir>...]   what the file's includes need
#     [STANDARD <std>]          default c++23
#     [MARKER <text>]           default `substrate generic algorithm`
#   )
#
# The copy is parsed on its own command line, outside the project, so its
# check runs under the default options: MARKER must be the default marker
# or the one the project's .clang-tidy sets.
function(algorithms_check_strip_test)
    cmake_parse_arguments(
        PARSE_ARGV 0
        arg
        ""
        "NAME;SOURCE;STANDARD;MARKER"
        "INCLUDE_DIRS"
    )
    foreach(_required NAME SOURCE)
        if(NOT arg_${_required})
            message(
                FATAL_ERROR
                "algorithms_check_strip_test: ${_required} is required"
            )
        endif()
    endforeach()
    if(NOT arg_STANDARD)
        set(arg_STANDARD c++23)
    endif()
    if(NOT arg_MARKER)
        set(arg_MARKER "substrate generic algorithm")
    endif()
    get_property(_scripts GLOBAL PROPERTY ALGORITHMS_CHECK_SCRIPTS)
    get_property(_available GLOBAL PROPERTY ALGORITHMS_CHECK_AVAILABLE)
    if(NOT _available)
        add_test(
            NAME ${arg_NAME}
            COMMAND ${CMAKE_COMMAND} -P "${_scripts}/unavailable.cmake"
        )
        return()
    endif()
    get_property(_tidy GLOBAL PROPERTY ALGORITHMS_CHECK_CLANG_TIDY)
    get_property(_runtime GLOBAL PROPERTY ALGORITHMS_CHECK_RUNTIME_DIR)
    cmake_path(
        ABSOLUTE_PATH arg_SOURCE
        BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    cmake_path(GET arg_SOURCE FILENAME _leaf)
    # ;-lists would split the test's command line; the script splits these
    # back on the |.
    list(JOIN arg_INCLUDE_DIRS "|" _includes)
    list(JOIN CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES "|" _implicit)
    add_test(
        NAME ${arg_NAME}
        COMMAND
            ${CMAKE_COMMAND} "-DCLANG_TIDY=${_tidy}"
            "-DPLUGIN=$<TARGET_FILE:algorithms_check>"
            "-DRUNTIME_DIR=${_runtime}" "-DSOURCE=${arg_SOURCE}"
            "-DMARKER=${arg_MARKER}" "-DSTANDARD=${arg_STANDARD}"
            "-DINCLUDE_DIRS=${_includes}" "-DIMPLICIT_DIRS=${_implicit}"
            "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/${arg_NAME}/${_leaf}" -P
            "${_scripts}/strip-markers.cmake"
    )
endfunction()

# The targets under dir, recursively.
function(_algorithms_check_targets dir out)
    get_property(_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    foreach(_sub IN LISTS _subdirs)
        _algorithms_check_targets("${_sub}" _sub_targets)
        list(APPEND _targets ${_sub_targets})
    endforeach()
    set(${out} ${_targets} PARENT_SCOPE)
endfunction()

# Whether path is in scope: under root, not the plugin's own sources, not
# fetched, and matching none of the exclusions. scope.cmake applies the same
# rule to the compile database.
function(
    _algorithms_check_in_scope
    path
    root
    skip
    exclude
    out
)
    cmake_path(IS_PREFIX root "${path}" NORMALIZE _under_root)
    set(_skipped FALSE)
    if(skip)
        cmake_path(IS_PREFIX skip "${path}" NORMALIZE _skipped)
    endif()
    set(${out} FALSE PARENT_SCOPE)
    if(NOT _under_root OR _skipped OR path MATCHES "/_deps/")
        return()
    endif()
    cmake_path(RELATIVE_PATH path BASE_DIRECTORY "${root}" OUTPUT_VARIABLE _rel)
    foreach(_regex IN LISTS exclude)
        if(_rel MATCHES "${_regex}")
            return()
        endif()
    endforeach()
    set(${out} TRUE PARENT_SCOPE)
endfunction()

# The TUs in scope, from the targets themselves, so the edges can be
# written at configure time.
function(_algorithms_check_scope root skip exclude out)
    _algorithms_check_targets("${root}" _targets)
    set(_tus "")
    foreach(_target IN LISTS _targets)
        get_target_property(_type ${_target} TYPE)
        if(_type STREQUAL "UTILITY" OR _type STREQUAL "GLOBAL_TARGET")
            continue()
        endif()
        get_target_property(_source_dir ${_target} SOURCE_DIR)
        get_target_property(_binary_dir ${_target} BINARY_DIR)
        if(NOT _type STREQUAL "INTERFACE_LIBRARY")
            get_target_property(_sources ${_target} SOURCES)
            foreach(_source IN LISTS _sources)
                if(
                    _source MATCHES "^\\$<"
                    OR NOT _source MATCHES "\\.(cpp|cxx|cc)$"
                )
                    continue()
                endif()
                cmake_path(
                    ABSOLUTE_PATH _source
                    BASE_DIRECTORY "${_source_dir}"
                    NORMALIZE
                )
                _algorithms_check_in_scope(
                    "${_source}" "${root}" "${skip}" "${exclude}" _keep
                )
                if(_keep)
                    list(APPEND _tus "${_source}")
                endif()
            endforeach()
        endif()
        get_target_property(_verify ${_target} VERIFY_INTERFACE_HEADER_SETS)
        if(NOT _verify)
            continue()
        endif()
        get_target_property(_sets ${_target} INTERFACE_HEADER_SETS)
        foreach(_set IN LISTS _sets)
            get_target_property(_headers ${_target} HEADER_SET_${_set})
            get_target_property(_base_dirs ${_target} HEADER_DIRS_${_set})
            foreach(_header IN LISTS _headers)
                cmake_path(
                    ABSOLUTE_PATH _header
                    BASE_DIRECTORY "${_source_dir}"
                    NORMALIZE
                )
                _algorithms_check_in_scope(
                    "${_header}" "${root}" "${skip}" "${exclude}" _keep
                )
                if(NOT _keep)
                    continue()
                endif()
                foreach(_base IN LISTS _base_dirs)
                    cmake_path(IS_PREFIX _base "${_header}" NORMALIZE _under)
                    if(_under)
                        cmake_path(
                            RELATIVE_PATH _header
                            BASE_DIRECTORY "${_base}"
                            OUTPUT_VARIABLE _rel
                        )
                        list(
                            APPEND _tus
                            "${_binary_dir}/${_target}_verify_interface_header_sets/${_rel}.cxx"
                        )
                        break()
                    endif()
                endforeach()
            endforeach()
        endforeach()
    endforeach()
    list(REMOVE_DUPLICATES _tus)
    list(SORT _tus)
    set(${out} ${_tus} PARENT_SCOPE)
endfunction()

# Writes the list one item per line, touching the file only when its content
# changes, so the edges that depend on it rerun only then.
function(_algorithms_check_write path items)
    list(JOIN items "\n" _joined)
    file(WRITE "${path}.tmp" "${_joined}\n")
    file(COPY_FILE "${path}.tmp" "${path}" ONLY_IF_DIFFERENT)
    file(REMOVE "${path}.tmp")
endfunction()

# Order only: the plugin and whatever the project generates (headers under
# a binary include directory) exist before a TU naming them is parsed.
function(_algorithms_check_order target)
    get_target_property(_imported algorithms_check IMPORTED)
    if(NOT _imported)
        add_dependencies(${target} algorithms_check)
    endif()
    if(ARGN)
        add_dependencies(${target} ${ARGN})
    endif()
endfunction()
