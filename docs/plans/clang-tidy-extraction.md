<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->
<!-- markdownlint-disable MD013 -->

# Plan: the house clang-tidy checks as a project of their own

**Status.** PROPOSED (2026-12-12). Nothing is moved yet. The questions at the end are open, each with a recommendation.

## Goal

Move specgen's clang-tidy checks and the machinery that runs them into a repository of their own, so that other projects can take the same doctrine.
The doctrine is in `docs/CODING_RULES.md`: no raw loops, a marker's reason that opens with its kind, no raw switch over an enumeration.
The new project then also becomes the home of the checks for the patterns the loop-expression review ruled on ([loop-expression-review](loop-expression-review.md), stage 4), so that those checks are written once and every project can use them.

specgen becomes the first consumer.
Its gates, its results and its build time do not change; only where the check code lives does.

## What there is to move

Everything lives under `tools/tidy/` and `tests/tidy/`, plus the toolchain probe in the top-level `CMakeLists.txt`.

| Piece | Today | General, or specgen's |
| --- | --- | --- |
| `specgen-no-raw-loops` | `tools/tidy/specgen_tidy_module.cpp` | General. The marker text and the kind vocabulary are constants, and become options. |
| `specgen-no-raw-switch` | the same file | General. Its marker text becomes an option. Its message names `foundation::table` and `foundation::match`, which are specgen's. |
| `specgen-census` | `tools/tidy/specgen_census_check.cpp` | General as a report. Its guess rules, in `census-report.py`, are tuned to specgen's marker wording. |
| The marker search | `marker_line` in the module | General, and shared by every marker check. |
| The plugin's build | `tools/tidy/CMakeLists.txt` | General: a `MODULE` library, no `libclangTidy` link, RTTI to match LLVM, no sanitizers. |
| The toolchain probe | top-level `CMakeLists.txt` | General: find the pinned `clang-tidy` and the `clang-tidy/` headers, or say which is missing. |
| The gates as build edges | `tools/tidy/style-gates.cmake` | General in its mechanism. The scope rules (`src/`, `tools/`, `examples/`, header-set TUs, excluding `tests/` and `vendor/`) are specgen's. |
| The scrubbed compile database | `tools/tidy/no-raw-loops-scope.cmake` | General. |
| The marker baseline | `tools/tidy/marker-baseline.cmake` | General. The `.tsv` it reads is specgen's. |
| The probes | `tests/tidy/probes/`, `run-check.cmake`, `run-scope.cmake` | General. |
| The strip test | `tests/tidy/run-strip.cmake` | General in method. It strips markers from `src/beman/specgen/docblock.cpp`, which is specgen's, so the new project needs a fixture of its own. specgen can keep the test as its own check that the plugin it loads still sees its markers. |
| The census report and shapes | `census-report.py`, `docs/plans/loop-expression-*` | The report script moves; the census and the shapes file stay with specgen. |
| The doctrine | `docs/CODING_RULES.md` | Split: the general rules go into the new project's documentation, and specgen's section keeps its own substrate names (`foundation::linked`, `after_last`) and links to the rest. |

Nothing outside the lint path depends on any of this.
The plugin is not part of the shipped binary, the release build or the vcpkg port.

## What is hard about it

**The plugin is tied to one clang-tidy.**
A plugin is loaded into the `clang-tidy` binary that it was built against, and to no other; its symbols resolve against that binary at load time ([no-raw-loops-tidy-plugin](no-raw-loops-tidy-plugin.md), "The `--load` mechanism").
specgen pins LLVM 23.1.
Another project may use its distribution's clang-tidy, or none.
So the project ships source and a CMake package that builds the plugin against whatever `clang-tidy` the consumer finds, never a binary.
Its CI builds and tests against each LLVM major it supports: see [llvm-range](#llvm-range).

**The C++ runtime has to match.**
On this machine the plugin, built with GCC 16, needs `GLIBCXX_3.4.36`, which the system `clang-tidy-23` cannot provide; every build sets `LD_LIBRARY_PATH` to GCC 16's `lib64` to load it.
A consumer who meets this without the explanation will think the plugin is broken.
The project must either detect it, by loading the plugin once at configure time and reporting why it failed, or avoid it by building the plugin with the compiler that built `clang-tidy`: see [plugin-runtime](#plugin-runtime).

**The messages name specgen's substrate.**
"Use `foundation::table` or `foundation::match`" helps nobody whose tree has neither.
Every name a message suggests becomes a check option, with a neutral default that names only the standard library.

**The check names change.**
`specgen-no-raw-loops` becomes `<prefix>-no-raw-loops`.
specgen refers to the names in its gate list, its ctest names, its probes' expected output and its documentation.
There are no `NOLINT(specgen-...)` comments to rewrite.

## The new project

**Layout.** The house layout for a tool (the house style's Beman flavour or its Personal one: see [project-home](#project-home)):

- `src/` — the check sources, one file per check, and the module that registers them.
- `cmake/` — the probe, the plugin's build, the gates as build edges, the scope script and the baseline script, as one CMake package: `find_package(<name>)`, or `add_subdirectory` from a subtree.
- `tests/probes/` — one source per rule edge with its expected findings, as now.
- `tests/fixture/` — a small project with marked and unmarked loops, for the strip test and for the package's own end-to-end test: configure it, build its `style` target, and compare the findings.
- `docs/` — the doctrine, rule by rule, with what each check sees and what it cannot.

**The CMake interface.** A consumer writes something like:

```cmake
find_package(<name> REQUIRED)            # or add_subdirectory(vendor/<name>)
<name>_style_gates(
    CHECKS   no-raw-loops no-raw-switch misc-include-cleaner
    SCOPE    src tools examples          # directories whose TUs are checked
    EXCLUDE  tests vendor "\\.test\\.cpp$"
    HEADER_SETS ON                       # each FILE_SET header as its own TU
    CONFIG   ${PROJECT_SOURCE_DIR}/.clang-tidy-gates)   # check options
```

It gets the `style` and `style.<check>` targets and the ctest cases it does today.
The options file carries the marker text, the kinds, the suggested names and the baseline path.

**Check options.** For `no-raw-loops`: `Marker`, `Kinds` (empty means a marker needs no kind), `ImplementsKind`.
For `no-raw-switch`: `Marker`, `Suggestion`.
For the baseline: the kinds it counts and the file it reads.
The defaults are specgen's present values, so specgen's own configuration is short; see [option-defaults](#option-defaults).

## Stages

### Stage 1 — stand-up

Create the repository with the layout above, from the house template.
Copy, with history if the user wants it ([history](#history)), the two check sources, the probes and the CMake scripts.
Rename the checks to the new prefix, turn the constants into options, and make the messages name what the options say.
CI builds the plugin against each supported LLVM and runs the probes.
specgen is not touched.

### Stage 2 — package

Turn `style-gates.cmake`, the probe and the scope script into the CMake package, with the scope as arguments.
Add the fixture project and its end-to-end test.
Write the runtime check that [plugin-runtime](#plugin-runtime) settles on: load the plugin once at configure time and fail with the reason if it does not load.

### Stage 3 — specgen-consumes

specgen takes the project ([consumption](#consumption)), deletes `tools/tidy/*.cpp`, the probes and the gate scripts, and calls the package.
Its gate names, ctest names and findings must come out the same: the check is that `ctest -R style` reports the same TU count and zero findings, and that stripping markers from `docblock.cpp` still finds what it found.
`docs/CODING_RULES.md`, `docs/building.md` and `AGENTS.md` follow.
This ships nothing new, but it edits the top-level `CMakeLists.txt` and adds `vendor/<name>`, which `tools/release/check-version.sh` does not exempt, so as the script stands it needs a patch bump. Adding the subtree's path to the exemption list is the alternative, and is the user's call.

### Stage 4 — new-checks

The checks the loop-expression review ruled for, written in the new project with probes, and turned on in specgen as each reaches zero findings there:

- a `ranges::for_each` whose callable captures by reference and returns `void`, held to the loop rule;
- a `views::iota` whose element is used only as a subscript;
- a subscript at a constant offset from a loop variable or an `iota` element, a neighbour read;
- a walk along a `next` link written as a loop, `for (p = first; p; p = p->next)`, which the rules now say is a chain range (`foundation::linked` in specgen, an option elsewhere).

These replace specgen's [loop-expression-review](loop-expression-review.md) stage 4 for the three index and `for_each` checks; the marker-kind check and its baseline land in specgen first, as they are doing now, and move in stage 3.
Which other rules in `docs/CODING_RULES.md` deserve a check is [more-rules](#more-rules).

### Stage 5 — second-consumer

Turn the package on in one other project, to find what specgen's layout hid.
The obvious candidates are the repositories derived from `steve-downey/example`, which share a layout, or `transpose`, which shares the doctrine's origins.
A doctrine that one project follows is a style; this stage is what makes it portable.

## Questions

### project-home

**Question.** What is the project called, and is it a Beman project or a personal one?
**Status.** OPEN.
**Recommendation.** A personal repository under `steve-downey`, in the Personal flavour, named for the job, not the first check: something like `doctrine-tidy` or `house-tidy`. `beman-tidy` is taken, by Beman's repository-layout linter, and the checks encode one author's doctrine, not a Beman standard. Move it to Beman later if Beman adopts the doctrine.

### consumption

**Question.** How does specgen take the project: as a `git subtree` under `vendor/`, by `FetchContent` at a pinned tag, or as an installed package?
**Status.** OPEN.
**Recommendation.** A subtree, as [subtree-consumption](../decisions/subtree-consumption.md) already does for `tree_algorithms`. It works offline, the version is in the tree, and a change to the checks is a reviewed subtree pull. `vendor/` is already outside the gates' scope. `FetchContent` would download at configure time for a lint-only dependency, and an installed package would make every contributor install it.

### llvm-range

**Question.** Which LLVM versions does the project support?
**Status.** OPEN.
**Recommendation.** The current and the previous major, 22 and 23, tested in CI, with the minimum enforced at configure time. The clang-tidy module interface moves a little in each release (`ClangTidyModuleRegistry.h` was deprecated in 22 and goes in 24), so a wide range costs `#if`s in every check.

### plugin-runtime

**Question.** How does a consumer avoid, or at least understand, a plugin that will not load because its C++ runtime is newer than the `clang-tidy` that loads it?
**Status.** OPEN.
**Recommendation.** Both. The package loads the plugin once at configure time, `clang-tidy --load <plugin> --list-checks`, as `style.tidy-plugin-loads` does after the build today, and on failure reports the loader's message and the fix. specgen keeps building with GCC 16 and sets the runtime path for the gate edges in the package, so nobody has to export `LD_LIBRARY_PATH` by hand.

### option-defaults

**Question.** Are the defaults specgen's values, or neutral ones?
**Status.** OPEN.
**Recommendation.** Neutral defaults that name only the standard library, `// substrate generic algorithm` kept as the default marker since it is the doctrine's own term. specgen sets its substrate names in its options file. A project that adopts the checks should not inherit `foundation::` in its messages.

### history

**Question.** Does the new repository carry the history of `tools/tidy/` and `tests/tidy/`?
**Status.** OPEN.
**Recommendation.** Yes, with `git filter-repo --path tools/tidy --path tests/tidy` into the new repository, and the paths moved there. `git blame` on a check then gives the reason a line was written, which a copy throws away.

### more-rules

**Question.** Which of the rules in `docs/CODING_RULES.md` beyond loops and switches should become checks?
**Status.** OPEN.
**Leads.** Not yet weighed:

- Output discipline ([format-print-output](../decisions/format-print-output.md)): a stream insertion of anything but bytes already built.
- Visitation: `std::visit` with a lambda that has `if constexpr` chains, where `overloaded` makes a missing alternative a compile error.
- Error taxonomy: a loop that stops on the first error, which `fold_left_short` replaces. The loop rule catches the loop already; the check would only improve the message.
- The header discipline, "one header, one facility, one test file", which is a layout rule and fits `beman-tidy` better than clang-tidy.

### order

**Question.** Does the marker-kind work now on the `marker-reasons` branch land in specgen first, or wait for the new project?
**Status.** OPEN.
**Recommendation.** Land it in specgen first. It is nearly done, it gives the loop-expression review its first gate, and it moves with everything else in stage 3. Waiting would hold a finished change on a repository that does not exist yet.
