# Building and verifying

How to configure, build, test, and lint `beman.specgen`, and how to regenerate the
artifacts the tests compare against. Rationale for the toolchain choices lives under
`docs/decisions/`.

## Prerequisites

- **GCC 16.** The language floor is C++26 (see
  [decisions/cxx26-baseline.md](decisions/cxx26-baseline.md)), and configuring with an
  older GCC fails rather than going ahead. If the default `g++` is older, point the
  build at a newer one: the Makefile lane resolves `make TOOLCHAIN=gcc-16` to
  `cmake/gcc-16-toolchain.cmake`, and a preset takes the same file as
  `-DCMAKE_TOOLCHAIN_FILE=cmake/gcc-16-toolchain.cmake`, in a fresh build directory.
- **LLVM/Clang development packages.** The Clang front end is required:
  `find_package(Clang REQUIRED)` is unconditional, and there is no Clang-free
  configuration.
- **`uv`.** The project wraps CMake in `uv`, which also supplies the Python-side
  tooling (pre-commit and friends) from `pyproject.toml`.

## The LLVM version pin

`find_package(Clang)` is version-pinned by the cache variable
`BEMAN_SPECGEN_LLVM_VERSION` (default `23.1`). CMake's config search globs
`lib/cmake/clang*`, so an unversioned `find_package(Clang)` on a box with several
LLVMs installed side by side silently takes the newest — and a newer LLVM can rename
an API the front end calls, breaking the build the day it lands. Pass
`-DClang_DIR=<prefix>/lib/cmake/clang` for an LLVM off the default search path; a
`Clang_DIR` whose version does not match the request is **rejected** rather than
used, so moving to a new LLVM is one deliberate flag
(`-DBEMAN_SPECGEN_LLVM_VERSION=<version>`) and never an accident of what happens to
be installed. The pin is per build tree: it is a cache variable, so a tree
configured before the default moved keeps the old value and the old `find_*`
answers with it. After the pin moves, start a fresh build directory rather than
reconfiguring the old one (the Makefile refuses to, see below).
See [decisions/llvm-toolchain-pin.md](decisions/llvm-toolchain-pin.md).

### Linking Clang

`BEMAN_SPECGEN_LLVM_LINK` picks how the front end links Clang: `shared` (the
distribution's `clang-cpp` and `LLVM`), `static` (the Clang component archives,
with `--gc-sections`), or `auto` (the default: `shared` when the LLVM has a
`clang-cpp`, `static` when it does not). How LLVM itself is linked follows from
the Clang package rather than from this option: Debian's static Clang archives
name the shared `libLLVM`, so `static` against apt.llvm.org's LLVM still loads
`libLLVM.so`, while against the official release tarball (or an LLVM built
without `LLVM_LINK_LLVM_DYLIB`) the driver loads no LLVM library at all. The
second is the portable release binary
([plans/manylinux-release-binary.md](plans/manylinux-release-binary.md)).

```sh
uv run cmake --preset gcc-release -B build/static-tarball \
  -DClang_DIR=<LLVM-23.1.x-Linux-X64>/lib/cmake/clang -DBEMAN_SPECGEN_LLVM_LINK=static
```

Without `clang-tidy` beside that LLVM, `style.no-raw-loops` fails rather than
passing silently; that is the gate working, not the build breaking.

### How many links run at once

Every link runs in a Ninja job pool, `beman_specgen_link`, sized by
`BEMAN_SPECGEN_LINK_JOBS`.
The default is 1; set the variable at configure time to raise it.
Compiles still run at the build's `-j`.
The build is heavy, so give it about a third of the cores, as in `cmake --build <dir> -j $(($(nproc) / 3))`.

The pool exists because a cold build ends with nearly every remaining edge a
link, all ready at once. An Asan link of a test executable against `libclang-cpp`
and `libLLVM` holds about 2.3 GB, and Ninja's default `-j` of cores + 2 started
22 of them together, which exhausted a 48 GB WSL VM with no swap and took it
down. A parent project that sets `CMAKE_JOB_POOL_LINK` keeps its own pool, and
generators other than Ninja ignore job pools.

## The preset lane

One preset, one configuration:

```sh
uv run cmake --preset gcc-release
uv run cmake --build --preset gcc-release
uv run ctest --preset gcc-release
```

ctest reports how many tests it ran. No document records that number, so adding
a case needs no edit outside the test suite.

The full preset list is `{gcc, llvm, appleclang, msvc}` × `{debug, release}`;
`gcc-release` is the one used day to day and the one CI reproduces. A box whose
`/usr/bin` carries a versioned `clang-<N>` but neither `clang++` nor `llvm-config`
needs a compiler hint before the `llvm-*` presets will configure.

A preset writes its build tree under `build/<preset>/` with
`CMAKE_INSTALL_PREFIX=/usr/local`, so installing from a preset build needs an
explicit `--prefix` and is not the documented install path (see below).

## The Makefile lane

The Makefile drives the same CMake project through Ninja Multi-Config (configuration
types `RelWithDebInfo;Debug;Tsan;Asan;Gcov`) into `.build/build-system` (or
`.build/build-<toolchain>` under `make TOOLCHAIN=<name>`; extra cache variables go
in `_cmake_args=`). It needs no `LD_LIBRARY_PATH` shim, because
`cmake/gcc-flags.cmake` embeds an rpath to the compiler's own libstdc++, and it
runs the same tests the preset lane does.

The `gcc-multi-config` preset uses the same generator, and is what CI's *GCC 16
Multi-Config* lane runs: a multi-config build puts the driver in a per-configuration
directory, one level deeper than a preset build does, and anything placed relative
to it has to follow. `cmake --workflow --preset gcc-multi-config` reproduces that
lane locally.

- `CONFIG` defaults to **`Asan`**, so a bare `make` or `make test` builds and tests
  under AddressSanitizer.
- `make ctest` runs the tests without building, but it regenerates first
  (`make regenerate`, a no-op when nothing is stale), so a test whose command line
  moved in a `CMakeLists.txt` runs as now registered rather than as last generated.
  It still runs against whatever was last built; `make test` builds first.
- A build tree is configured against one LLVM and **cannot change it in place**:
  `find_package` and `find_program` keep their cached answers, so reconfiguring
  with a new `Clang_DIR` would mix two toolchains. Every building or testing
  target first checks the tree's cached `Clang_DIR` against the `CLANG_DIR` the
  Makefile would pass, and stops naming the fix when they differ: `make realclean`
  (with the same `TOOLCHAIN=`, if any), then build again.
- `make release` builds `RelWithDebInfo` and `make install-release` installs it;
  `RELEASE_CONFIG` overrides the configuration. A sanitizer build is the wrong thing
  to install: the sanitizer writes to stderr, which corrupts byte-compared captured
  output, and a sanitized static library imposes Asan on every consumer that links
  it.
- `make install` places the driver at **`.install/bin/specgen`** (`PREFIX`
  selects another prefix), always as a RelWithDebInfo build regardless of the
  ambient `CONFIG`. That is the well-known location the examples and the live
  example document assume; every script honours a `$SPECGEN` override, so a preset
  build (`build/gcc-release/tools/specgen/specgen`) works without installing.
- The install components are `specgen_Runtime` and `specgen_Development`. Beware
  that `cmake --install` treats an unknown component as an empty one and exits 0, so
  an install that names a component no rule creates is silent.

## Lint

`make lint` runs everything pre-commit is configured with (clang-format, gersemi,
markdownlint, and the rest).

The "No raw loops" and "No raw switch over an enumeration" doctrines
(`docs/CODING_RULES.md`) are enforced separately, by the clang-tidy plugin
checks `algorithms-no-raw-loops`, `algorithms-no-raw-switch`,
`algorithms-no-raw-link-walk`, `algorithms-no-raw-for-each`,
`algorithms-no-index-only-iota`, `algorithms-no-neighbour-read`,
`algorithms-no-type-dispatch` and `algorithms-no-stream-formatting` (from the
`vendor/algorithms-check` subtree), and the rule against relying on a
transitive include by `misc-include-cleaner`. They are **build edges**
(`algorithms_check_style_gates`, called last in the top-level
`CMakeLists.txt`): one clang-tidy process per TU running every check, which
keeps what it printed and writes a stamp, scheduled by the build tool under its
own `-j` exactly like the compiler; a TU is parsed once however many checks
there are (#605). Each check's target, `style.<check>`, reads every TU's output
and reports that check's findings, each once. The targets are `style.<check>`
and `style`, which
the build presets build beside `all` and `make test` builds before it runs
ctest (`make style` builds them alone). A clang-tidy depfile tracks the headers
each TU includes, so an edit reruns only the TUs it can affect. Nothing in
the gates fans out on its own: an earlier version ran `run-clang-tidy` from
inside a ctest case, one process per CPU per gate, and three gates under a
parallel ctest took a 20-core machine down.

The ctest cases `style.no-raw-loops`, `style.no-raw-switch`,
`style.no-raw-link-walk`, `style.no-raw-for-each`, `style.no-index-only-iota`,
`style.no-neighbour-read`, `style.no-type-dispatch`,
`style.no-stream-formatting` and `style.include-cleaner` build their check's target with `--parallel 1`: a serial
run of any stale edges, then a read of the outputs for that check, so a finding
is reported beside every other test result. They share
a resource lock, because two builds in one build tree at once are not safe.

The scope is every production TU under `src/`, `tools/` and `examples/` plus
every `FILE_SET` header as its own verification TU, listed at configure time
from the targets and checked against the compile database at build time (a TU
the two disagree on fails the build). It needs the pinned LLVM's `clang-tidy`
and the clang-tools-extra headers; configure's `algorithms-check:` STATUS
lines say whether it found them, and without them the ctest cases fail naming
the missing piece rather than going silently green. Before any edge runs the
plugin is loaded once (`style.plugin-loads` is the same as a test), and a
plugin that does not load stops the build with the reason. The C++ runtime the
plugin needs is put on the loader's path by the edges themselves. The edges re-parse with clang against a
scrubbed copy of the compile database: instrumentation flags, `-Werror`, and
the GCC module-scanning flags are removed, and a multi-config database (the
Makefile lane) is reduced to one entry per file, so the gates give one answer
per lane and parse each TU once. The checks' own probe battery runs in
algorithms-check; `tidy.no-raw-loops.strip-markers` here breaks every marker in
`docblock.cpp` and requires a finding for each. The checks' options, such as
the remedy the switch check names, are in `.clang-tidy`.

### The loop-expression census

`cmake --build --preset gcc-release --target census` rewrites `docs/plans/loop-expression-census.md`.
It is not a gate, and neither `style` nor `make test` builds it.
It runs the report-only plugin check `algorithms-census` over the same TUs as the gates, as the same kind of edge.
Each edge keeps what clang-tidy printed.
`vendor/algorithms-check/tools/census-report.py` reads those files and writes the census.
The check lists every `views::iota`, every `for_each`, every subscript at a literal offset, and every loop with
its marker's reason.
Each site's shape comes from `docs/plans/loop-expression-shapes.tsv` where a person has read the site, and is
the generator's guess otherwise; the census says which.
The plan it serves is [plans/loop-expression-review.md](plans/loop-expression-review.md).
The target exists only where configure finds a Python 3 interpreter.

Two pre-commit gotchas:

- It **reformats and then fails on its first run** — that is the auto-fix landing.
  `git add -A` and run it again; the second result is the one that counts.
- Corpus headers (`tests/corpus/*.hpp`) are clang-format-controlled, and their
  formatting is part of the extracted output. If lint reformats one, **regenerate
  the generate-mode goldens** (`make goldens`) and re-verify.

## Coverage

`make coverage` builds the `Gcov` configuration and processes the results;
`make view-coverage` opens the HTML report. CI runs coverage as its own job and
publishes the report as an artifact; nothing uploads to an external service.

gcovr is not part of the environment an ordinary `uv run` installs. It is the
`coverage` dependency group in `pyproject.toml`, which `make coverage` asks for
by name (`uv run --group coverage`). The release binary's build runs through
`uv run` too, and has no use for a coverage tool or for lxml, the compiled
package gcovr brings with it.

## MemorySanitizer

MSan reports a false positive for any memory written by code it did not instrument.
The distribution's libLLVM, clang-cpp and libstdc++ are all such code, so an MSan build needs its own libc++ and LLVM/Clang.
It is a local check; no CI lane runs it.

`tools/msan/build-toolchain.sh` builds both from an llvm-project checkout into a work directory, which takes about 9 GB.
Check out the commit the installed Clang 23 packages were built from, so that `clang++-23` and the libraries agree.

```sh
tools/msan/build-toolchain.sh <llvm-project> <work dir>

BEMAN_SPECGEN_MSAN_ROOT=<work dir> cmake -G Ninja -S . -B build/clang-23-msan \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/clang-23-msan-toolchain.cmake \
    -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES=$PWD/infra/cmake/use-fetch-content.cmake
cmake --build build/clang-23-msan -j $(($(nproc) / 3))
tools/msan/run-tests.sh build/clang-23-msan
```

Run the tests through `run-tests.sh`, or set `MSAN_OPTIONS=fast_unwind_on_fatal=1` yourself.
MSan's default unwinder is the instrumented `libunwind`, which it recurses into while writing a report, until the stack overflows and the report is lost.

Two things differ from the other builds:

- The `style.*` gates cannot run, because the instrumented LLVM has no `clang-tidy`, and `run-tests.sh` leaves them out.
- libc++ 23 has neither `std::generator` nor `std::ranges::views::cartesian_product`.
  Stand-ins under `tools/msan/`, which only this build sees, supply them, so MSan does not check the real facilities.

## Examples and documentation exports

- `make examples-md` and `make examples-html` export `docs/examples.org`;
  `make examples-live-html` exports the live document, executing its blocks against
  the installed binary (it takes `install-release` as an order-only prerequisite).
  All of these need Emacs (`EMACS` selects which one).
- Captured example output under `examples/cli/output/` is checked in and compared by
  `ctest -R examples.`. After changing anything a captured file depends on, re-run
  `examples/cli/run-all.sh` from a **non-sanitizer** build (`make install-release`,
  not the Asan default) and commit the result — the captures compare stderr byte for
  byte, and a sanitizer has standing permission to write there.
- `docs/examples.md` is the checked-in GFM export of `docs/examples.org`, and it embeds
  those captures. Re-export it with `make examples-md` whenever a capture changes, and
  commit it with them: `ctest -R examples.export` fails when the export does not embed the
  current text of every file the document transcludes. That check needs no Emacs; the
  export does, with the `org-transclusion` and `ox-gfm` packages, which `.emacs.d/init.el`
  installs on first use and so needs network access once per checkout.
- The `Pages` workflow (`.github/workflows/pages.yml`) publishes `docs/` as a site, with
  each org document beside its HTML export (`docs/index.org` is the front page). It runs
  after the release workflow has published a push to `main`, exporting with the
  Makefile's `docs/%.html` rule and running the live document with that release's
  binary. The typeset pages under `docs/optional-ref-monadic/rendered/` and
  `docs/let-paragraph/rendered/` are published as committed.
  The repository's Pages source must be set to "GitHub Actions" once.

## Output through pandoc

`ctest -R pandoc` converts every Markdown golden under `tests/golden` with
pandoc, to HTML (`pandoc.html`, with `--mathjax`) and to LaTeX
(`pandoc.latex`), and fails when pandoc exits non-zero or writes anything to
standard error. Where configure finds no pandoc (`find_program(PANDOC pandoc)`)
the two are reported as skipped; CI and the build container have none. It was
written against pandoc 3.1.3. It needs no build, so a machine with pandoc and
CMake can run either alone:

```sh
cmake -DPANDOC="$(command -v pandoc)" -DGOLDEN_DIR="$PWD/tests/golden" -DTO=html \
  -P tests/golden/run-pandoc.cmake
```

The goldens are small. Before trusting a change to the mpark backend on the
draft's own wording, render a clause and convert that by hand:

```sh
specgen import draft/source/numerics.tex --section numerics -o numerics.json
specgen render --from-ir numerics.json --backend mpark > numerics.md
pandoc -f markdown -t html --mathjax numerics.md -o numerics.html
pandoc -f markdown -t latex numerics.md -o numerics.latex
```

Pandoc should print nothing. In the HTML, outside code and mathematics, look
for backslashes, `@@`, `$`, `**` and `{=latex}` left as text, and for an
`href="#x"` with no `id="x"`; a reference to a table of another clause has none.
Plain pandoc does not read the `@...@` and `$...$` that the mpark/wg21 filter
reads inside code.

## Release binary

Every push to `main` publishes a GitHub Release carrying a portable driver,
`specgen-manylinux_2_34_x86_64.tar.xz`, built by
`.github/workflows/release-binary.yml`
([decisions/portable-release-binary.md](decisions/portable-release-binary.md);
the plan and its measurements are
[plans/manylinux-release-binary.md](plans/manylinux-release-binary.md)). Pull
requests that touch the release files run everything but the publishing.

Since each landing is a release, every pull request into `main` that changes
anything a release ships bumps `PROJECT_VERSION` in `CMakeLists.txt`, patch or
minor as the change deserves, and the same version in `pyproject.toml`,
`vcpkg.json` and the user guide's `specgen --version` example. A pull request
that touches only documentation and repository configuration (`docs/`, the
top-level Markdown, `.gitignore`, `.pre-commit-config.yaml`, `.github/` and
`.emacs.d/`, the Emacs setup the documentation is exported with) ships nothing
new and does not bump. Neither does one that touches the lint tooling:
`vendor/algorithms-check/`, the clang-tidy plugin and its gates, which has no
install rule and which the release image cannot even build, `tools/tidy/` and
`.clang-tidy`, which configure it, and
`tools/release/check-version.sh` itself. Such a change does not bump; it lands as a GitHub Release of the version already
out, and PyPI, which has that version, skips it. `.github/` is
on that list so that Dependabot's pull requests, which move an action's pin
and cannot move a version, pass the check; a hand edit to
`release-binary.yml` that changes the binary bumps anyway, on the author's
judgement. The *Version bump* check
(`.github/workflows/version-bump.yml`) runs `tools/release/check-version.sh`
against the branch's base and fails without one; run it locally as
`tools/release/check-version.sh origin/main`. Branch protection requires the
check and an up-to-date branch, so after another pull request lands, rebase and
bump again.

It is built inside the `specgen-toolchain` image, whose two layers
`packaging/release/{base,llvm}.Dockerfile` describe and
`.github/workflows/toolchain-image.yml` publishes to
`ghcr.io/steve-downey/specgen-toolchain`: AlmaLinux 9 with glibc 2.34, GCC 16
from `gcc-toolset-16`, and the official LLVM 23.1 release's static archives in
`/opt/llvm`. The release workflow takes the image by the digest in
`packaging/release/images.env`; after a change to the Dockerfiles, copy the new
`llvm` digest from the toolchain workflow's summary into that file.

The `manylinux-release` preset is the build, and only works inside the image:
`Clang_DIR=/opt/llvm/lib/cmake/clang`, `BEMAN_SPECGEN_LLVM_LINK=static`, and
the image's own `cc`/`c++`. Scripts in `tools/release/` do the rest, and the
workflow runs them the same way a local build does:

- `stage.sh <build> <out>` installs the `specgen_Runtime` component (the
  driver), adds `LICENSE` and the archive's README
  (`packaging/release/README.md`), splits out and compresses each
  executable's debug information, strips the executables, and writes the
  archives and their checksums. Every file in an archive carries the
  commit's time, or `SOURCE_DATE_EPOCH` when that is set, so staging one build
  twice gives the same bytes.
- `check-portable.sh <staged dir> [<commit> [<clang argument>...]]` fails
  unless the driver needs only libraries `manylinux_2_34` allows, references no
  symbol version newer than `GLIBC_2.34`, `GLIBCXX_3.4.29` and `CXXABI_1.3.13`,
  needs no instruction set beyond x86-64-v2, and passes `smoke.sh`.
- `smoke.sh <specgen> [<commit> [<clang argument>...]]` runs the driver from an
  empty directory: `--version`, `generate` on `tools/release/smoke/smoke.hpp`
  (which includes the host's `<cstddef>` and `<optional>`), and the
  `--emit-ir` / `render --from-ir` round trip.
- `consumers.sh <staged dir> [<clang argument>...]` runs `specgen generate` and
  `specgen header split` over the headers specgen's consumers write, snapshotted under
  `tools/release/consumers/<consumer>/` with a `consumer.txt` naming the commit,
  the Clang arguments and the headers (issue #534). Only a signal fails it; a
  finding or an exit of 1 is reported and is the consumer's business. It runs
  in the build image only, since the headers need a C++26 standard library.
  `consumers/refresh.sh <consumer> <checkout> <commit>` retakes a snapshot: the
  include closure of its headers at that commit, as `$CXX -M` finds it, with any
  generated file the commit lacks kept. The snapshots are fixtures of the
  release check, not of the test suite, which stays hermetic (decision
  `hermetic-corpus`).
- `build-wheel.sh <staged dir> <out>` packages the staged tree as the
  `beman-specgen` wheel (`packaging/pypi/`, built with scikit-build-core; it
  compiles nothing) and has `auditwheel repair` tag it `manylinux_2_34_x86_64`,
  failing if auditwheel will not.
- `check-wheel.sh <wheel> [<commit> [<clang argument>...]]` installs the wheel
  into a fresh virtual environment and runs `smoke.sh` on its `specgen`
  command.

To reproduce the release build locally, mount the checkout read-only and keep
the build and the virtual environment out of it:

```sh
image=$(sed -n 's/^SPECGEN_TOOLCHAIN_IMAGE=//p' packaging/release/images.env)
docker run --rm -v "$PWD":/src:ro -e UV_PROJECT_ENVIRONMENT=/tmp/venv \
  -e SOURCE_DATE_EPOCH="$(git log -1 --format=%ct)" -w /src "$image" sh -c '
  uv run cmake --preset manylinux-release -B /tmp/build &&
  uv run cmake --build /tmp/build &&
  uv run ctest --test-dir /tmp/build -E "^style\." &&
  uv run tools/release/stage.sh /tmp/build /tmp/dist &&
  tools/release/check-portable.sh /tmp/dist/specgen-*-manylinux_2_34_x86_64 "" \
    --gcc-install-dir="$(dirname "$(g++ -print-libgcc-file-name)")"'
```

The `style.` tests are excluded because the image has no `clang-tidy`; lint is
a pull-request check. `--gcc-install-dir` is there because the image's only
C++ standard library is gcc-toolset's, under `/opt/rh`, where Clang's GCC
detection does not look. Mounting a git worktree rather than a clone also needs
its git directory mounted at the path the worktree's `.git` file names, or
`--version` reports `git unknown` and the commit check fails, which is why the
command above passes an empty commit. For the same reason it reads the
commit's time on the host and passes it as `SOURCE_DATE_EPOCH`, since
`stage.sh` could not read it from such a worktree either.

auditwheel's instruction-set check is the one part of the policy
`build-wheel.sh` turns off. Everything linked on EL9 needs x86-64-v2 (its
compilers default to `-march=x86-64-v2`, and its `crt1.o` carries the marking),
while a `manylinux_2_34_x86_64` tag means baseline x86-64 and has no way to say
v2. The requirement is documented instead, and `check-portable.sh` fails if
anything ever needs more than v2.

### Publishing the wheel

The wheel is built as `beman-specgen`. As checked on 2026-11-08, the repository
variable `PYPI_PUBLISH` is `testpypi`; GitHub has environments `testpypi` and
`PYPI_PUBLISH`, and no `pypi` environment. The production project endpoint
returns 404. Production publication remains pending, tracked by
[#161](https://github.com/steve-downey/specgen/issues/161).

The [cutover checklist](plans/pypi-cutover.md) ties publication to the tested,
merged fixes and verification of the trusted publisher. Once published,
`uv tool install beman-specgen` will install the `specgen` command.

The release workflow builds and checks the wheel on every run and uploads it
as the `beman-specgen-wheel` artifact. It publishes only when the repository
variable `PYPI_PUBLISH` is `testpypi` or `pypi`, from a push to `main`, and
only a `PROJECT_VERSION` that index does not already have: versions on an index
are immutable, so bumping the CMake version is what publishes. It uses PyPI's
trusted publishing, so no token is stored. To turn it on for an index:

1. On the index (`test.pypi.org` or `pypi.org`), under *Your projects →
   Publishing*, add a pending publisher: project `beman-specgen`, owner
   `steve-downey`, repository `specgen`, workflow `release-binary.yml`, and
   environment `testpypi` or `pypi` to match.
2. Create the GitHub environment named by that publisher, including any
   required protection rules. Then, in *Settings → Secrets and variables →
   Actions → Variables*, set `PYPI_PUBLISH` to the environment's name.
   The variable changes where the next eligible `main` run publishes, so
   complete the release gates before changing it.
3. Push to `main`, or open the latest `main` run of the release workflow and
   re-run only its *Publish the wheel* job. Do not re-run all jobs: *Publish
   the release* would create the run's tag a second time, and fail. The
   single job reads `PYPI_PUBLISH` afresh and reuses the run's wheel
   artifact.

## Dependency updates

What the repository pins, and who moves each pin:

| Pinned | Where | Moved by |
|---|---|---|
| LLVM release | `BEMAN_SPECGEN_LLVM_VERSION`, `llvm.Dockerfile` | hand, reviewed (decision `llvm-toolchain-pin`) |
| Toolchain image | `packaging/release/images.env`, by digest | hand, with the LLVM pin |
| Actions | `.github/workflows/` and `.github/actions/`, by commit | Dependabot |
| CMake, clang-format | `pyproject.toml`, `==` | Dependabot |
| pre-commit, gcovr | `pyproject.toml`, `>=` | uv, resolved afresh; `uv.lock` is not committed |
| The wheel's build backend | `packaging/pypi/pyproject.toml`, `==` | Dependabot |
| pre-commit hooks | `.pre-commit-config.yaml` | the weekly pre-commit autoupdate workflow |

**Nothing younger than a week.** A release uploaded yesterday is one nobody has
examined, and one that an organization mirroring the index on a delay cannot
install yet. So `.github/dependabot.yml` sets a seven-day `cooldown` on every
entry, and the release build resolves with `UV_EXCLUDE_NEWER: "7 days"`
(`release-binary.yml`). The cooldown does not hold back a security update,
which Dependabot proposes as soon as there is an advisory. To take a younger
release on purpose, pin it in `pyproject.toml` and say why in the commit.

Use the same lag on the dev box: `UV_EXCLUDE_NEWER="7 days" uv sync`. An age
needs a recent uv (0.12 takes it; 0.8 wants a date), which is why it is not set
in `pyproject.toml`, where an older uv would stop on it.

A Dependabot pull request for an action changes only `.github/` and needs no
version bump. One for CMake or clang-format changes `pyproject.toml`, so the
*Version bump* check fails on it until a bump is pushed onto its branch.

The *Dependency Review* check (`dependency-review.yml`) fails a pull request
that brings in a version with a known vulnerability.

## End-to-end smoke test

The fastest way to eyeball a change:

```sh
specgen generate <header.hpp>
```

That is the single pass: front end and backends in one process, with the IR never
serialized. To see the IR itself, or to render on a machine without Clang, split it
in two:

```sh
specgen generate --emit-ir <header.hpp> | specgen render --from-ir -
```

Every generate-mode golden must also round-trip: `specgen render --from-ir
<expected.json>` exits 0. Each one additionally has a `.singlepass` sibling
requiring the one-command form above to print exactly what the two-command form
does. `make goldens` regenerates the golden files wholesale; a non-empty
`git diff --stat tests/golden/` afterwards is a finding to report, never an edit
to the golden.

Each generate-mode golden also has a `.quiet` sibling requiring the run to report
**nothing** on stderr: the corpus is meant to be well-formed markup, and only a
`MODE diagnose` case ever looks at findings, so without this a typo in an ordinary
header warned on every run and nothing noticed. There is no opt-out — a header
whose finding is the point gets a `MODE diagnose` case, which pins the exact text.
