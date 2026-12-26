<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->
<!-- markdownlint-disable MD013 -->

# Plan: the house clang-tidy checks as a project of their own

**Status.** IN PROGRESS. Stages [1](#stage-1--stand-up), [2](#stage-2--package), [3](#stage-3--specgen-consumes) and [5](#stage-5--second-consumer) are done: [steve-downey/algorithms-check](https://github.com/steve-downey/algorithms-check) builds and tests the checks, is a package, and gates its own sources, and specgen runs its gates from it. [Stage 4](#stage-4--new-checks) has all seven new checks in algorithms-check, and specgen turns them on through the `loop-checks` feature branch, which has yet to merge into `main`. The questions at the end are decided, except two proposals that stage 4 proceeds on: [neighbour-in-marked-loop](#neighbour-in-marked-loop) and [stop-on-first-error-form](#stop-on-first-error-form).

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
`specgen-no-raw-loops` becomes `algorithms-no-raw-loops`, and `specgen-no-raw-switch` becomes `algorithms-no-raw-switch`.
specgen refers to the names in its gate list, its ctest names, its probes' expected output and its documentation.
There are no `NOLINT(specgen-...)` comments to rewrite.

## The new project

**Layout.** The house layout for a tool (the house style's Personal flavour: see [project-home](#project-home)):

- `src/` — the check sources, one file per check, and the module that registers them.
- `cmake/` — the probe, the plugin's build, the gates as build edges, the scope script and the baseline script, as one CMake package: `find_package(algorithms_check)`, or `add_subdirectory` from a subtree.
- `tests/probes/` — one source per rule edge with its expected findings, as now.
- `tests/fixture/` — a small project with marked and unmarked loops, for the strip test and for the package's own end-to-end test: configure it, build its `style` target, and compare the findings.
- `docs/` — the doctrine, rule by rule, with what each check sees and what it cannot.

**The CMake interface.** A consumer writes something like:

```cmake
find_package(algorithms_check REQUIRED) # or add_subdirectory(vendor/algorithms-check)
algorithms_check_style_gates(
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
The defaults are neutral, naming only the standard library, and specgen sets its `foundation::` names in its options file; see [option-defaults](#option-defaults).

## Stages

### Stage 1 — stand-up

Create the repository with the layout above, from the house template.
Extract, with their history ([history](#history)), the two check sources, the probes and the CMake scripts.
Rename the checks to the new prefix, turn the constants into options, and make the messages name what the options say.
CI builds the plugin against LLVM 23 ([llvm-range](#llvm-range)) and runs the probes.
specgen is not touched.

**Status.** DONE (2026-12-13).
The repository carries the 26 specgen commits that touched `tools/tidy/` and `tests/tidy/`, with their `#N` references rewritten to `steve-downey/specgen#N`.
The checks are `algorithms-no-raw-loops`, `algorithms-no-raw-switch` and `algorithms-census`, each its own component under `src/smd/algorithms_check/`.
The loop check takes `Marker`, `Kinds` and `ImplementsKind`, and the switch check `Marker` and `Suggestion`; with the defaults the loop messages read as specgen's did, and the switch message no longer names `foundation::`.
Eighteen tests pass under GCC 16 and Clang 23, locally and in CI: a load test, the probes carried from specgen, and new probes for the options and the census.
The gate scripts under `cmake/` and the strip test are carried unchanged and not wired; they are [stage 2](#stage-2--package).

### Stage 2 — package

Turn `style-gates.cmake`, the probe and the scope script into the CMake package, with the scope as arguments.
Add the fixture project and its end-to-end test.
Write the runtime check that [plugin-runtime](#plugin-runtime) settles on: load the plugin once at configure time and fail with the reason if it does not load.

**Status.** DONE (2026-12-13).
`cmake/algorithms-check.cmake` defines `algorithms_check_style_gates`, `algorithms_check_marker_baseline` and `algorithms_check_strip_test`, and `tests/fixture` tests them from outside, clean and with planted findings.
The load check runs as the first build edge, not at configure time: the plugin does not exist until the build makes it.

### Stage 3 — specgen-consumes

specgen takes the project ([consumption](#consumption)), deletes `tools/tidy/*.cpp`, the probes and the gate scripts, and calls the package.
Its gate names, ctest names and findings must come out the same: the check is that `ctest -R style` reports the same TU count and zero findings, and that stripping markers from `docblock.cpp` still finds what it found.
`docs/CODING_RULES.md`, `docs/building.md` and `AGENTS.md` follow.
This ships nothing new. `vendor/algorithms-check` joins the paths `tools/release/check-version.sh` exempts ([version-exemption](#version-exemption)); the edit to the top-level `CMakeLists.txt` is not exempt, so the stage still takes a patch bump.

**Status.** DONE (2026-12-16), merged as specgen #563.
specgen takes algorithms-check as a squashed subtree at `vendor/algorithms-check` and deletes its own copy in `tools/tidy/` and `tests/tidy/`; `tools/tidy/` keeps only the marker baseline.
The gates cover the same 150 TUs with the same three checks, and every ctest case keeps its name except `style.tidy-plugin-loads`, now `style.plugin-loads`.
A planted raw loop and raw switch gave the same messages as before; `.clang-tidy` sets the switch check's remedy to `foundation::table` or `foundation::match`.
The baseline lost one `cursor scan` marker, the one in the deleted plugin source.
The plugin's own sources left specgen's gates with it; algorithms-check now gates them itself ([self-gating](#self-gating)).

### Stage 4 — new-checks

The checks the loop-expression review ruled for, written in the new project with probes, and turned on in specgen as each reaches zero findings there:

- a `ranges::for_each` whose callable captures by reference and returns `void`, held to the loop rule;
- a `views::iota` whose element is used only as a subscript;
- a subscript at a constant offset from a loop variable or an `iota` element, a neighbour read;
- a walk along a `next` link written as a loop, `for (p = first; p; p = p->next)`, which the rules now say is a chain range (`foundation::linked` in specgen, an option elsewhere).

These replace specgen's [loop-expression-review](loop-expression-review.md) stage 4 for the three index and `for_each` checks, which are written here and not in specgen ([order](#order)); the marker-kind check and its baseline landed in specgen first and move in stage 3.
Three more come from [more-rules](#more-rules): output discipline, visitation, and the stop-on-first-error loop.
Which other rules in `docs/CODING_RULES.md` deserve a check is [more-rules](#more-rules).
The stage opens with [self-gating](#self-gating), and the first new check is the link walk ([check-order](#check-order)).

**Status.** IN PROGRESS.
On 2026-12-18 algorithms-check began gating its own sources (algorithms-check #5), and its census report stopped describing specgen: it now opens with a line naming its target, or with a project's `CENSUS_PREAMBLE` (#6).
`algorithms-no-raw-link-walk` landed the same day (#7).
It reports a loop that tests a pointer against null and assigns it a node reached from itself, marked or not, unless the marker's kind is `implements`.
Over specgen's 150 style TUs it finds nothing: the one chain loop is the body of `foundation::linked`, marked `implements linked`, and the check reports it once that marker is removed.
specgen turns it on when it next pulls the subtree.
That happened in specgen #577 (0.69.4).

#### The rest of stage 4

Six checks remain.
The three that the loop-expression review asked for wait on rewrites in specgen; the three from [more-rules](#more-rules) probably do not.
The census says how many candidate sites each loop check has in specgen: 14 `iota`, 59 neighbour reads, 85 `for_each`.

| Order | Check | Candidates in specgen | What it waits on |
| --- | --- | --- | --- |
| 1 | stop-on-first-error, a second message from `algorithms-no-raw-loops` | none new: it only changes the text of a finding the loop check already makes | nothing |
| 2 | output discipline | measured when written; the decision is already followed by review | any stray stream insertion |
| 3 | visitation | measured when written | any `if constexpr` chain in a `std::visit` |
| 4 | `iota` used only as a subscript | 14 | the position-as-element and prefix-walk rewrites left over from the exemplars |
| 5 | neighbour reads | 59, of which 33 are inside marked hand scanners ([neighbour-in-marked-loop](#neighbour-in-marked-loop)) | the neighbour-read rewrites |
| 6 | capturing `void` `for_each` | 85 | the effect-walk rewrites, the largest stage 5 shape of the loop-expression review |

The checks that wait on nothing go first, so their gates are on while the rewrites for the others are written.
After that the order is smallest first, as [loop-expression-review](loop-expression-review.md) stage 5 orders its rewrites.

For each check, in this order:

1. The check is written in algorithms-check with its probes, and gates algorithms-check's own sources. It goes to algorithms-check's `main` as one pull request: that project publishes nothing, and a check is true on its own.
2. It is run over specgen's style TUs, and its findings are counted.
3. In specgen, the rewrites that bring the count to zero, one pull request per file or per handful of files.
4. In specgen, a pull request that pulls the subtree and turns the gate on.

The specgen pull requests land on one feature branch, `loop-checks`, and not on `main` ([stage-4-landing](#stage-4-landing)).
Each is based on the one before it, and is retargeted to `loop-checks` as the one below it lands.
They are not grouped as a GitHub stack: its asynchronous merge lands a whole stack at once, and a stack based on a branch other than `main` has merged into that branch unnoticed before.
The feature branch merges into `main` once, with one version bump, when the gates it turns on are all green; that is the only release the stage makes.
If it lives longer than a week, `main` is merged into it.

2026-12-25: all six are on algorithms-check's `main` (#9 to #14), each gating that project's own sources.
Over specgen's style TUs the counts came out lower than the candidates above, because the checks report only what the rulings forbid: 0 stream insertions, 1 type dispatch, 0 `iota` used only to read, 2 neighbour reads, and 58 capturing `void` `for_each` calls.
The first `for_each` count was 0, which was wrong: libstdc++'s `ranges::for_each` has a defaulted projection, and the matcher wanted an exact argument count; #12 and #14 fixed that.
specgen cleared them in #583 (type dispatch and neighbour reads) and #584 (`for_each`: 16 rewritten, 42 marked), and turns the five new gates on in the pull request after those, with `.clang-tidy` naming `foundation::fold_left_short` and `foundation::overloaded` as the replacements.

### Stage 5 — second-consumer

Turn the package on in one other project, to find what specgen's layout hid.
The obvious candidates are the repositories derived from `steve-downey/example`, which share a layout, or `transpose`, which shares the doctrine's origins.
A doctrine that one project follows is a style; this stage is what makes it portable.

**Status.** DONE (2026-12-18), with algorithms-check itself as the second project ([second-consumer](#second-consumer)).
Its own sources are in the `src/smd/` layout, not specgen's `include/beman/`, and its gates are the package's own function, called the way a project calls it.

## Questions

### project-home

**Question.** What is the project called, and is it a Beman project or a personal one?
**Status.** DECIDED.
**Decision.** A personal repository, `steve-downey/algorithms-check`, in the Personal flavour. The check prefix is `algorithms`.
**Why.** Named for what the checks do, which is ask for the named algorithm, and not for what they are for. It covers `no-raw-switch` and the checks to come as well as the loops, which `loop-style-check` would not. It is not a Beman project as such.
**Decided by.** The user.
**Log.**

- 2026-12-12: The user offered `loop-style-check` and `algorithms-check`, and chose the second once it was clear the project carries `no-raw-switch` and more.

### consumption

**Question.** How does specgen take the project: as a `git subtree` under `vendor/`, by `FetchContent` at a pinned tag, or as an installed package?
**Status.** DECIDED.
**Decision.** A `git subtree` at `vendor/algorithms-check`, as [subtree-consumption](../decisions/subtree-consumption.md) does for `tree_algorithms`.
**Why.** It works offline, the version is in the tree, and a change to the checks is a reviewed subtree pull. `vendor/` is already outside the gates' scope.
**Decided by.** The user.

### version-exemption

**Question.** Does `vendor/algorithms-check` join the paths `tools/release/check-version.sh` exempts from the version bump, or is a change to it a patch bump?
**Status.** DECIDED.
**Decision.** It is exempt, as `tools/tidy/` was.
**Why.** Taking the checks from a subtree is a change in how the code is organised and should be invisible to specgen's users: the plugin is lint tooling, has no install rule, and nothing a release ships is built from it.
**Decided by.** The user.

### llvm-range

**Question.** Which LLVM versions does the project support?
**Status.** DECIDED.
**Decision.** LLVM 23 only, matching specgen's pin. The `clang-tidy` binary is a required `clang-tidy-23`, named by a Makefile variable so a host can point it elsewhere.
**Why.** Supporting 22 buys little; the version to prepare for is 24, which removes `ClangTidyModuleRegistry.h`. A single version keeps the checks free of `#if`s until that move is made deliberately, as specgen's own LLVM pin is.
**Decided by.** The user.

### plugin-runtime

**Question.** How does a consumer avoid, or at least understand, a plugin that will not load because its C++ runtime is newer than the `clang-tidy` that loads it?
**Status.** DECIDED.
**Decision.** Both: the package loads the plugin once at configure time, `clang-tidy --load <plugin> --list-checks`, and on failure reports the loader's message and the fix; and it sets the runtime library path on the gate edges, so nobody exports `LD_LIBRARY_PATH` by hand.
**Why.** A plugin built with GCC 16 needs a newer `libstdc++` than the system `clang-tidy-23` brings. Failing at configure time with the reason beats a failure at the first gate edge, and setting the path in the package removes the step every contributor now has to know.
**Decided by.** The user.

### option-defaults

**Question.** Are the defaults specgen's values, or neutral ones?
**Status.** DECIDED.
**Decision.** Neutral defaults that name only the standard library. `// substrate generic algorithm` stays the default marker, as the doctrine's own term. specgen sets its `foundation::` names in its options file.
**Why.** A project that adopts the checks should not see `foundation::` in its messages.
**Decided by.** The user.

### history

**Question.** Does the new repository carry the history of `tools/tidy/` and `tests/tidy/`?
**Status.** DECIDED.
**Decision.** Carry it: `git filter-repo --path tools/tidy --path tests/tidy` into the new repository, then move the paths to the new layout in a commit there.
**Why.** `git blame` on a check then gives the reason a line was written, which a copy throws away.
**Decided by.** The user.

### more-rules

**Question.** Which of the rules in `docs/CODING_RULES.md` beyond loops and switches should become checks?
**Status.** DECIDED.
**Decision.** Three become checks in [stage 4](#stage-4--new-checks): output discipline, a stream insertion of anything but bytes already built ([format-print-output](../decisions/format-print-output.md)); visitation, `std::visit` with a lambda that is an `if constexpr` chain over the alternatives, where `overloaded` makes a missing alternative a compile error; and the stop-on-first-error loop, whose finding names `fold_left_short` (an option, as the other suggestions are) in place of the general loop message.
**Why.** Each is a rule the code already follows by review alone. The header discipline, one header, one facility, one test file, stays out: it is a layout rule and fits `beman-tidy` better than clang-tidy.
**Decided by.** The user.

### order

**Question.** Does the marker-kind work now on the `marker-reasons` branch land in specgen first, or wait for the new project?
**Status.** DECIDED.
**Decision.** The marker-kind check and its baseline landed in specgen first (#560) and move with the rest in [stage 3](#stage-3--specgen-consumes). The three remaining loop checks, a capturing `void` `for_each`, an `iota` used only as a subscript, and a neighbour subscript, are written once, in the new project.
**Why.** Nothing is written twice, and specgen's stage 5 rewrites can go ahead meanwhile, so each check meets a tree already at zero findings.
**Decided by.** The user.

### self-gating

**Question.** What comes first in [stage 4](#stage-4--new-checks): the new checks, or algorithms-check holding its own sources to the checks it ships?
**Status.** DECIDED.
**Decision.** Self-gating first. When algorithms-check is the top-level project it calls its own style gates over the plugin's sources, with every check it ships and `misc-include-cleaner`; a project that takes the package leaves those sources out of its own scope.
**Why.** Since [stage 3](#stage-3--specgen-consumes) nothing checked the plugin's sources, and every new check would otherwise land in a tree its own rules had never read.
**Decided by.** The user.

### check-order

**Question.** Which of the [stage 4](#stage-4--new-checks) checks is written first?
**Status.** DECIDED.
**Decision.** The walk along a `next` link, `algorithms-no-raw-link-walk`.
**Why.** specgen's exemplars had already rewritten its chain walks to `foundation::linked`, so the check could meet a tree at zero findings and be turned on at once; the index and `for_each` checks wait on rewrites.
**Decided by.** The user.

### stage-4-landing

**Question.** Do the specgen pull requests of [stage 4](#stage-4--new-checks) and the loop-expression rewrites go straight to `main`, as [loop-expression-review](loop-expression-review.md) stage 5 planned, or through a feature branch?
**Status.** DECIDED.
**Decision.** Through one feature branch, `loop-checks`, as stacked pull requests, merged into `main` once.
**Why.** Every push to `main` is a release, and every release is published to PyPI; a release per rewrite would publish a dozen versions that differ only inside.
**Decided by.** The user, 2026-12-24.

### neighbour-in-marked-loop

**Question.** Is a neighbour read inside a loop that already carries the marker a finding of its own?
**Status.** PROPOSED; the work proceeds on it until the user rules.
**Decision.** No. The loop's marker covers the reads in its body, as it covers the loop: a hand scanner reads at a cursor and its neighbours, and its kind, `cursor scan`, says so and is ratcheted.
**Why.** 33 of the 59 candidate sites are in hand scanners that wait on the grammar work in #449; counting them would hold the check back until that work is done, and would ask for a second marker on lines the first already explains. A neighbour read in a lambda fed from `iota`, or in an unmarked loop, is still a finding.

### stop-on-first-error-form

**Question.** Is the stop-on-first-error loop a check of its own, or a second message from `algorithms-no-raw-loops`?
**Status.** PROPOSED; the work proceeds on it until the user rules.
**Decision.** A second message: an unmarked loop whose body returns an error value, `std::unexpected` or a type the project names in an option, is reported with the short-circuiting suggestion (`foundation::fold_left_short` in specgen) in place of the general one.
**Why.** The loop check already reports every such loop, so a separate check would report the same line twice. What [more-rules](#more-rules) asked for is the better advice.

### second-consumer

**Question.** Which project is the second to take the package in [stage 5](#stage-5--second-consumer)?
**Status.** DECIDED.
**Decision.** algorithms-check itself, through [self-gating](#self-gating).
**Why.** It is the cheapest, and its layout differs from specgen's. It is also the weakest test, being the package's own repository, so a further project can still follow.
**Decided by.** The user.
