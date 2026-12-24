<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->
<!-- markdownlint-disable MD013 -->

# algorithms-check

clang-tidy checks that ask for the named algorithm instead of the raw loop or the raw `switch`.

A raw loop says how, and leaves the reader to work out what.
A named algorithm says what.
These checks make every loop either a named algorithm or a loop that says, in a marker comment, why it is not one.

The checks come from [steve-downey/specgen](https://github.com/steve-downey/specgen), where they gate the tree, and were moved here with their history so that other projects can use them.
The plan for the move is specgen's `docs/plans/clang-tidy-extraction.md`.

## The checks

**`algorithms-no-raw-loops`.**
Every `for`, range-`for`, `while` and `do` is a finding unless a marker comment is on the loop's line or in the comment block directly above it:

```cpp
for (std::size_t begin = line_begin; begin > 0;) { // substrate generic algorithm: cursor scan over the lines above
```

The marker's reason opens with the kind of loop it is: `implements <name>` (the loop is the body of a named algorithm), `scatter`, `effect walk`, `tree walk`, `cursor scan` or `awaiting rewrite`.
A loop in a template is reported once, where it is written, and a loop a macro produces is reported at the macro's use.

**`algorithms-no-raw-switch`.**
A `switch` whose condition is an enumeration is a finding unless it carries the marker `// enumeration eliminator: <reason>`.
An exhaustive table or match over the enumerators makes a missing enumerator a compile error; `-Wswitch` makes it a warning that a `default:` silences.
A `switch` over an integer or a character is not an enumeration's and is not reported.

**`algorithms-no-raw-link-walk`.**
A loop that follows a link from node to node until it reaches null is a finding, marked or not, unless its marker's kind is `implements`:

```cpp
for (const Decl* d = first; d != nullptr; d = d->getParent()) // a finding
```

The loop's condition tests a pointer against null, alone or under `&&`, and the loop assigns that pointer a node reached from itself: `p->next`, `p->getParent()`, `parent(p)`, `std::invoke(next, p)`, or one of those through a cast.
The chain is a range of its nodes, written once as a primitive whose own loop is marked `implements <name>`, and each walk asks its question with a named algorithm over that range.
Stepping by arithmetic or through another standard-library call is a cursor, and is left to `algorithms-no-raw-loops`.

**`algorithms-census`.**
Not a gate: a report of every loop with its marker's reason, every `std::views::iota`, every `for_each` and the variables its lambda writes, and every subscript at a constant offset from an index.
`tools/census-report.py` turns what it prints into a table.

## Options

| Check | Option | Default |
| --- | --- | --- |
| `algorithms-no-raw-loops` | `Marker` | `substrate generic algorithm` |
| | `Kinds` | `implements;scatter;effect walk;tree walk;cursor scan;awaiting rewrite`; empty means a marker needs no kind |
| | `ImplementsKind` | `implements`, the kind that must name what the loop implements |
| `algorithms-no-raw-switch` | `Marker` | `enumeration eliminator` |
| | `Suggestion` | `use an exhaustive table or match over the enumerators so that a missing enumerator is a compile error` |
| `algorithms-no-raw-link-walk` | `Marker` | `substrate generic algorithm` |
| | `ImplementsKind` | `implements`, the kind that exempts the primitive's own loop |
| | `Suggestion` | `make the chain a range of its nodes, written once, and ask the question with a named algorithm over that range` |
| `algorithms-census` | `Marker` | `substrate generic algorithm` |

A project sets them in its `.clang-tidy`:

```yaml
CheckOptions:
  algorithms-no-raw-switch.Suggestion: 'use foundation::table or foundation::match so that a missing enumerator is a compile error'
```

## Building

The checks are a clang-tidy plugin, and a plugin loads only into the clang-tidy of the LLVM it was built against.
They are built against LLVM 23.1, and need its CMake package and the clang-tidy headers from clang-tools-extra.

```sh
make                                  # configure, build, check, run the tests
make style                            # the checks over the plugin's own sources
make TOOLCHAIN=clang-23               # the same, built by Clang 23
make CLANG_TIDY=/opt/llvm23/bin/clang-tidy
```

`TOOLCHAIN` names a file in `etc/`; `CLANG_TIDY` names the clang-tidy that loads the plugin, by default `clang-tidy-23`, and configure fails if its major is not the plugin's.
A plugin built by a newer GCC than the one that built clang-tidy needs that GCC's `libstdc++` at load time; the tests put it on the loader's path themselves.

To run a check by hand:

```sh
clang-tidy --load .build/build-gcc-16/src/smd/algorithms_check/libalgorithms_check.so \
  '--checks=-*,algorithms-no-raw-loops' file.cpp -- -std=c++23
```

## Using it in a project

Take the repository as a subdirectory (a git subtree under `vendor/` works well) and call the package's functions once every target in scope is defined:

```cmake
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_VERIFY_INTERFACE_HEADER_SETS ON) # every public header checked as its own TU

add_subdirectory(vendor/algorithms-check)
# ... the project's own targets ...

algorithms_check_style_gates(TESTS)
algorithms_check_marker_baseline(
  NAME style.marker-baseline
  BASELINE ${PROJECT_SOURCE_DIR}/marker-baseline.tsv
  KINDS "cursor scan" "awaiting rewrite"
  GLOBS "src/*.cpp" "src/*.hpp"
)
```

`algorithms_check_style_gates` makes each check a build edge per translation unit: one clang-tidy process and a stamp, scheduled by the build tool under its own `-j` like a compile, and rerun only when the TU or a header it includes changes.
`cmake --build <dir> --target style` runs them all.
The scope is every compiled source of every target under the project root, and the verification TU of every public header, less what `EXCLUDE` names (by default `tests/`, `vendor/` and `*.test.cpp`).
At build time the scope is checked against the compile database, so a TU that compiles but is not checked fails the build.
With `TESTS`, each check is also a ctest case, `style.<check>`, that builds its target serially, and `style.plugin-loads` checks the load.
The function's comment in `cmake/algorithms-check.cmake` lists every argument; the census target and the order-only `DEPENDS` are there.

The checks read their options from the project's `.clang-tidy`, as clang-tidy always does.

`algorithms_check_marker_baseline` is the ratchet on marker kinds: per file, how many markers name each of `KINDS`, against a checked-in file.
A count may fall and may not rise; either way the baseline changes in the same commit, and building `<NAME>.update` rewrites it.

`algorithms_check_strip_test(NAME <test> SOURCE <file> INCLUDE_DIRS <dirs>)` breaks every marker in a copy of the file and requires one finding for each, so no marker in it is redundant.

Before any edge runs, the plugin is loaded once.
If it does not load, the build stops there with clang-tidy's own message and which mismatch it is: a newer C++ runtime than clang-tidy's, a different LLVM, or a plugin linked with libclangTidy.
The runtime the plugin needs (`ALGORITHMS_CHECK_RUNTIME_DIR`, by default the directory of the compiler's `libstdc++.so`) is put first on the loader's path for every edge and test.

Two cache variables change how it is taken:

| Variable | Default | Effect |
| --- | --- | --- |
| `ALGORITHMS_CHECK_REQUIRED` | `ON` | Off: a missing toolchain configures anyway, and the gates become failing tests that name what is missing. |
| `ALGORITHMS_CHECK_PLUGIN` | empty | A plugin already built, used instead of building one. |

## Tests

Each probe under `tests/probes/` is a freestanding source with the findings it must produce beside it, compared byte for byte; a probe with a `.config` runs under the options that file sets.
`algorithms-check.loads` proves the plugin loads and registers.
`style.no-raw-loops`, `style.no-raw-switch`, `style.no-raw-link-walk` and `style.include-cleaner` hold the plugin's own sources to the checks, through the same gates a project calls; a project that takes the package leaves those sources out of its own scope.
`algorithms-check.fixture` takes `tests/fixture/` the way a project would: the gates must pass on it clean, and fail on exactly the findings planted in `dirty.cpp` when it is configured with `FIXTURE_DIRTY`.

## Status

The checks build and pass their probes, and the package runs them over a project.
specgen takes it as a subtree at `vendor/algorithms-check`, and the plugin checks its own sources.
The census report's text still describes specgen's loop-expression review.
