# tests/CMakeLists.txt                                             -*-cmake-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# The checks' own tests: one freestanding probe source per rule edge, each
# pinned against an expected-diagnostics file, and the plugin's load into
# clang-tidy.

set(_runtime "")
if(ALGORITHMS_CHECK_RUNTIME_DIR)
    set(_runtime
        "LD_LIBRARY_PATH=path_list_prepend:${ALGORITHMS_CHECK_RUNTIME_DIR}"
    )
endif()

# The load: clang-tidy dlopens the plugin and lists its checks, which proves
# registration reached the registry the binary reads -- the exact seam a
# mismatched toolchain breaks.
add_test(
    NAME algorithms-check.loads
    COMMAND
        ${ALGORITHMS_CHECK_CLANG_TIDY} --load $<TARGET_FILE:algorithms_check>
        --list-checks --checks=-*,algorithms-*
)
set_tests_properties(
    algorithms-check.loads
    PROPERTIES
        PASS_REGULAR_EXPRESSION "algorithms-no-raw-loops"
        ENVIRONMENT_MODIFICATION "${_runtime}"
)

# One test per probe: <check>.<probe>. A probe with a <probe>.config beside
# it runs under the options that file sets; the rest run under the defaults.
set(loop_probes
    marked_trailing
    marked_block
    marker_kinds
    unmarked_forms
    marker_above_function
    marker_separated
    paren_next_line
    macro_loop
    template_twice
    loop_options
    loop_no_kinds
    stop_on_error
    stop_on_error_options
)
set(switch_probes enum_switch marked_switch scalar_switch switch_options)
set(census_probes census)
set(link_walk_probes link_walk link_walk_options)
set(stream_formatting_probes stream_formatting)
set(type_dispatch_probes type_dispatch type_dispatch_options)
set(index_only_iota_probes index_only_iota)
set(neighbour_read_probes neighbour_read)
set(raw_for_each_probes raw_for_each)

function(add_probe check probe)
    set(config "")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/probes/${probe}.config")
        set(config "${CMAKE_CURRENT_SOURCE_DIR}/probes/${probe}.config")
    endif()
    add_test(
        NAME ${check}.${probe}
        COMMAND
            ${CMAKE_COMMAND} "-DCHECK=${check}"
            "-DCLANG_TIDY=${ALGORITHMS_CHECK_CLANG_TIDY}"
            "-DPLUGIN=$<TARGET_FILE:algorithms_check>" "-DCONFIG_FILE=${config}"
            "-DSOURCE=${CMAKE_CURRENT_SOURCE_DIR}/probes/${probe}.hpp"
            "-DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/probes/${probe}.expected"
            "-DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/${probe}.out" -P
            "${CMAKE_CURRENT_SOURCE_DIR}/run-check.cmake"
    )
    set_tests_properties(
        ${check}.${probe}
        PROPERTIES ENVIRONMENT_MODIFICATION "${_runtime}"
    )
endfunction()

foreach(probe IN LISTS loop_probes)
    add_probe(algorithms-no-raw-loops ${probe})
endforeach()
foreach(probe IN LISTS switch_probes)
    add_probe(algorithms-no-raw-switch ${probe})
endforeach()
foreach(probe IN LISTS link_walk_probes)
    add_probe(algorithms-no-raw-link-walk ${probe})
endforeach()
foreach(probe IN LISTS stream_formatting_probes)
    add_probe(algorithms-no-stream-formatting ${probe})
endforeach()
foreach(probe IN LISTS type_dispatch_probes)
    add_probe(algorithms-no-type-dispatch ${probe})
endforeach()
foreach(probe IN LISTS index_only_iota_probes)
    add_probe(algorithms-no-index-only-iota ${probe})
endforeach()
foreach(probe IN LISTS neighbour_read_probes)
    add_probe(algorithms-no-neighbour-read ${probe})
endforeach()
foreach(probe IN LISTS raw_for_each_probes)
    add_probe(algorithms-no-raw-for-each ${probe})
endforeach()
foreach(probe IN LISTS census_probes)
    add_probe(algorithms-census ${probe})
endforeach()

# The scope script's own test: plain CMake over a fixture database.
add_test(
    NAME algorithms-check.scope-multi-config
    COMMAND
        ${CMAKE_COMMAND}
        "-DSCOPE_SCRIPT=${PROJECT_SOURCE_DIR}/cmake/scope.cmake"
        "-DREPO_ROOT=${PROJECT_SOURCE_DIR}"
        "-DSCRATCH=${CMAKE_CURRENT_BINARY_DIR}/scope-multi-config" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/run-scope.cmake"
)

# The package from outside: tests/fixture takes algorithms-check as a
# consumer does, with this build's plugin, and run-fixture.cmake checks the
# gates pass on it clean and fail on exactly the planted findings dirty.
add_test(
    NAME algorithms-check.fixture
    COMMAND
        ${CMAKE_COMMAND} "-DFIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/fixture"
        "-DHOME=${PROJECT_SOURCE_DIR}"
        "-DBINARY=${CMAKE_CURRENT_BINARY_DIR}/fixture"
        "-DPLUGIN=$<TARGET_FILE:algorithms_check>"
        "-DCLANG_TIDY=${ALGORITHMS_CHECK_CLANG_TIDY}" "-DCLANG_DIR=${Clang_DIR}"
        "-DGENERATOR=${CMAKE_GENERATOR}" "-DMAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
        "-DC_COMPILER=${CMAKE_C_COMPILER}"
        "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DTOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}"
        "-DBUILD_TYPE=${CMAKE_BUILD_TYPE}"
        "-DRUNTIME_DIR=${ALGORITHMS_CHECK_RUNTIME_DIR}" -P
        "${CMAKE_CURRENT_SOURCE_DIR}/run-fixture.cmake"
)
