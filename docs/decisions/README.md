# Architecture decision records

This directory holds one record per settled structural or stylistic decision in
`beman.specgen`: the decision itself, the context that forces the choice, and the
consequences that follow from it. Each record is written in the present tense —
it describes the project as it stands — and records marked *Accepted (amended)*
carry a note narrowing the original scope. Records cite each other by file name
and cite the design document as `docs/architecture.md` §N.

## Contents

| Record | Summary |
| --- | --- |
| [tool-not-library](tool-not-library.md) | An executable, not a consumable library |
| [ir-boundary](ir-boundary.md) | `ir::Document` is the front-end/backend contract |
| [clang-free-render-mode](clang-free-render-mode.md) | `render --from-ir` invokes no Clang at run time |
| [component-recipe](component-recipe.md) | Seven mechanical steps to add a component |
| [golden-test-harness](golden-test-harness.md) | Byte-exact goldens; regeneration is reviewed |
| [hermetic-corpus](hermetic-corpus.md) | Curated corpus; no submodules, no vendored draft |
| [llvm-toolchain-pin](llvm-toolchain-pin.md) | `BEMAN_SPECGEN_LLVM_VERSION` pins the LLVM |
| [portable-release-binary](portable-release-binary.md) | `manylinux_2_34_x86_64`; static Clang, host libstdc++ |
| [subtree-consumption](subtree-consumption.md) | Git subtree or ported, provenance-tracked code |
| [node-base-functor](node-base-functor.md) | `NodeF<A>` + `fold_with`; `ir.hpp` untouched |
| [backend-direct-algebra](backend-direct-algebra.md) | A backend is a fold algebra straight to output |
| [ordered-description-bodies](ordered-description-bodies.md) | Ordered semantic bodies; legacy IR migration and visible old-reader rejection |
| [json-single-schema](json-single-schema.md) | One descriptor table drives JSON emit and parse |
| [parser-combinators](parser-combinators.md) | Combinators replace the hand scanners |
| [expected-error-taxonomy](expected-error-taxonomy.md) | Expected-based errors; diagnostics as a monoid |
| [visitation-rules](visitation-rules.md) | Tripwire `overloaded`; named structs when stateful |
| [marker-registry](marker-registry.md) | One `constexpr` marker table |
| [document-build-stages](document-build-stages.md) | Classify → build-tree → group pipeline |
| [document-extent](document-extent.md) | A document is the main file and the includes inside its `.syn` region |
| [routed-wording-payload](routed-wording-payload.md) | A routed item is an `ir::Node`; `\at` routes a class's wording |
| [shared-spelling-foreign-name](shared-spelling-foreign-name.md) | A name this run declares is never a foreign one |
| [paper-visible-names](paper-visible-names.md) | Explicit names supplied outside generated sibling wording |
| [paper-is-the-invocation](paper-is-the-invocation.md) | Several headers or IRs are one paper; the whole and the pieces |
| [depfile-emission](depfile-emission.md) | `--depfile` writes what the run read and wrote |
| [no-typeclass-objects](no-typeclass-objects.md) | Explicit operation parameters; no lookup tier |
| [cxx26-baseline](cxx26-baseline.md) | C++26 floor; GCC 16, Clang 22–23, libstdc++ |
| [format-print-output](format-print-output.md) | `std::format`/`std::print`; streams move built bytes |
| [construct-recognition](construct-recognition.md) | The AST says what a construct is; the lexer, how far it reaches |
| [wording-base-level](wording-base-level.md) | Where a section starts is one option per unit |
| [returns-extraction](returns-extraction.md) | `\returns-expr` renders *Returns*: `E` from one `return E;` |
| [let-binding-wording](let-binding-wording.md) | A derived "Let" binds every asserted alias in one paragraph, ahead of authored prose |
| [let-binding-wording](let-binding-wording.md) | A derived "Let" binds every asserted alias in one paragraph, ahead of authored prose |
| [nested-namespace-rendering](nested-namespace-rendering.md) | A nested namespace is dropped, `\specified`, or foreign; specified ones render as the draft writes them |
| [explicit-constraint-coverage](explicit-constraint-coverage.md) | Element-scoped checked coverage claims; visible old-reader rejection |
| [ir-level-diff](ir-level-diff.md) | The wording diff is a diff of the IR, carried as marks in the IR |
| [split-inline-in-place-namespace](split-inline-in-place-namespace.md) | `split_inline`, now `specgen header split`, was its own executable; definitions stay in the class's namespace block, hidden friends in the class |
