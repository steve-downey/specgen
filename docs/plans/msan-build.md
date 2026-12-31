# Fixing what the ASan and MSan runs found

**ASan** (`Asan` config: ASan, UBSan, LSan; GCC 16.2.1): 2504 of 2504 passed, no warnings or reports. Nothing to fix.

**MSan** (Clang 23, instrumented libc++ and LLVM/Clang): no MSan reports. 2488 of 2492 passed, with the `style.*` gates left out.
MSan was checked against a planted uninitialized read, and `specgen` loads the instrumented libc++.
To get there, a header only the MSan build sees stands in for what libc++ 23 lacks, so MSan did not check the real `std::generator` or `cartesian_product`.
The toolchain is built by `tools/msan/build-toolchain.sh` from LLVM commit `f0b172f3201d` (`release/23.x`), and the suite is run by `tools/msan/run-tests.sh`.

## Fixes, in order

- **file-findings:** open issues for the three problems below.
- **clang-test-stdlib:** the four `function_ref` failures. `CMakeLists.txt` passes `--gcc-install-dir` to header-command tests only for GNU builds.
  A Clang build therefore parses with Ubuntu's GCC 16.0.1 prerelease headers, where `constant_wrapper` differs from 16.2.1.
  Fix: for Clang builds, pass the GCC install directory Clang was told to use (a new cache variable), and set it in the MSan toolchain.
  All four pass when the 16.2.1 directory is passed by hand. I have not checked whether the `llvm-*` presets fail the same way here.
- **missing-functional-include:** add `#include <functional>` to `tests/beman/specgen/vendor/recursion_schemes.test.cpp`.
- **libcxx-portability:** decide whether specgen should build with libc++.
  Recommended: no source change; keep the stand-in header, since nothing shipped uses libc++.
  Alternative: replace `std::generator` in `foundation/linked.hpp` and `views::cartesian_product` in `pairing`, at the cost of worse code for a tool-only lane.

## Landing the MSan setup

- Add an MSan section to `docs/building.md`, including why it unwinds by frame pointer: the instrumented `libunwind` recurses and loses the report.
- Version bump: `cmake/` and `tools/msan/` are not on the exempt list. Patch or minor?
- No CI lane for now: the instrumented LLVM build is too slow without a prebuilt image. Say if you want one.

## Verify

- Rebuild and run MSan: expect all non-style tests to pass.
- Run `gcc-release` and `make lint` before the pull request.
