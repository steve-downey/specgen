# Fixing what the ASan and MSan runs found

**ASan** (`Asan` config: ASan, UBSan, LSan; GCC 16.2.1): 2504 of 2504 passed, no warnings or reports. Nothing to fix.

**MSan** (Clang 23, instrumented libc++ and LLVM/Clang): no MSan reports, and 2492 of 2492 passed, with the `style.*` gates left out.
MSan was checked against a planted uninitialized read, and `specgen` loads the instrumented libc++.
The first run had four `function_ref` failures, from a test fixture that #680 has since fixed.
To get there, a header only the MSan build sees stands in for what libc++ 23 lacks, so MSan did not check the real `std::generator` or `cartesian_product`.
The toolchain is built by `tools/msan/build-toolchain.sh` from LLVM commit `f0b172f3201d` (`release/23.x`), and the suite is run by `tools/msan/run-tests.sh`.

## What was done

- The three problems found were filed as #681, #682 and #683.
- #681, the `function_ref` failures, needed nothing more after #680 and is closed.
- #682: `recursion_schemes.test.cpp` includes `<functional>`.
- #683, libc++ portability: no source change, since nothing shipped uses libc++.
  The stand-ins under `tools/msan/` stay until libc++ has both facilities.
- `docs/building.md` has a MemorySanitizer section.
- No CI lane: the instrumented LLVM build is too slow without a prebuilt image.
