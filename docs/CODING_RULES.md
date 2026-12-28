<!-- markdownlint-disable MD013 -->

# Coding Rules

Read this before writing code; it binds human and AI authors.

This file says nothing about repository layout, CMake, or the build —
`docs/building.md` governs those, and repeating them here would just give
them a second place to drift out of sync. Where this file
cites a design decision, the record lives under `docs/decisions/`; those
documents win on rationale, this one wins on "is this diff acceptable."

## File prolog and includes

- Every source-like file opens with a repo-relative path comment and an
  Emacs mode line, then SPDX on the next comment-capable line. Any file
  under `include/beman/specgen/foundation/` shows the form.
- Header guards are classical, named from the repo-relative path (for
  example `BEMAN_SPECGEN_FOUNDATION_OVERLOADED_HPP`). Never `#pragma once`.
- Include project headers only by canonical angle-bracket spelling
  (`#include <beman/specgen/foundation/overloaded.hpp>`) — never relative,
  never by leaf name, never relying on a transitive include. Headers are
  self-contained and never contain `using namespace`. The gate for the
  transitive-include rule is `style.include-cleaner`: clang-tidy's
  `misc-include-cleaner`, same scope as `style.no-raw-loops`.
- Declare functions before defining them; define ordinary member and free
  functions out of line, qualified with full namespace and class scope. The
  one exception is a hidden friend for a customization point, kept short and
  clearly marked.

## Baseline and tooling

- C++26 on GCC 16, clang 22 and 23, all with libstdc++
  ([cxx26-baseline](decisions/cxx26-baseline.md)). No fallback paths for older
  standards or other compilers.
- If an API can be meaningfully `constexpr`, make it `constexpr` and pin the
  contract with a compile-time test alongside the runtime ones —
  `foundation/fold_left_short.hpp` and `foundation/monoid.hpp` both do this
  today.
- **Interpolate with `std::format`; print with `std::print`/`std::println` to
  a `FILE*`** ([format-print-output](decisions/format-print-output.md)).
  Never build a message by `+` and `std::to_string`, and
  never thread a `std::ostream&` through a producer so that its leaves can
  `<<` into it — return the text and let the one caller that has a sink write
  it. Streams keep one job: moving bytes that are already built
  (slurping a file or stdin, writing a finished document to an `ofstream`),
  which is why `read_all` in `tools/specgen/driver.cpp` still uses one. A
  format string is a literal; text that merely *is* a string literal, like the
  driver's usage block, is passed as an argument to `"{}"` instead, so a brace
  someone adds to it later is a character and not a parse error.
  The gate is `style.no-stream-formatting` (the
  `algorithms-no-stream-formatting` check): it reports a `<<` of anything but
  text or characters, and a stream that genuinely must format carries the
  marker `// stream formatting: <reason>`.
- Formatter and lint configuration (`.clang-format`, `.markdownlint.yaml`,
  `pre-commit`) is a binding contract.

## Typeclasses: not adopted

specgen takes only the **explicit-parameter tier** of the fold/traverse/monoid
vocabulary `tree_algorithms` and `transpose` each offer in two tiers. Every
vendored or ported verb (`fold_with`, `mconcat`) receives its
operations (`fmap`, `project`, `combine`/`identity`) as explicit arguments,
the way `foundation/monoid.hpp`'s `mconcat(range, monoid{combine, identity})`
already reads.

Do not build a typeclass-object framework on top of this: no CRTP typeclass
bases, no `*_typeclass` variable-template lookup, no `Foldable` /
`Applicative` / `Traversable` specialization hung off `ir::Node`. specgen has
on the order of four functor-shaped types (`NodeF`, `vector`,
`optional`/`expected`, the diagnostics carrier) and on the order of ten call
sites over them — explicit parameters cost less than a lookup framework sized
for a much larger zoo, and both source repos themselves describe that lookup
tier as a temporary stub. Declining it here is itself feedback to the sibling
repos ([no-typeclass-objects](decisions/no-typeclass-objects.md)). Revisit
only once that stub stabilizes upstream; moving an
explicit call site to a lookup later is mechanical, so there is no cost to
waiting.

## Visitation

The decision record is [visitation-rules](decisions/visitation-rules.md).

- `beman::specgen::foundation::overloaded` (the tripwire variant in
  `include/beman/specgen/foundation/overloaded.hpp`) is the visitor builder
  for every `std::visit` over an IR variant. Its `consteval` catch-all turns
  a forgotten alternative into a compile error naming the case, never a
  silent fall-through or default. The gate is `style.no-type-dispatch` (the
  `algorithms-no-type-dispatch` check): it reports a visitor that sorts the
  alternatives with an `if constexpr` chain on their type. One whose last
  branch genuinely takes every other alternative carries the marker
  `// type dispatch: <reason>` above the `if constexpr`.
- `std::visit` may dispatch **one node's own alternatives** inside an
  algebra. It must not drive recursion — recursion belongs to `fold_with`
  ([node-base-functor](decisions/node-base-functor.md),
  [backend-direct-algebra](decisions/backend-direct-algebra.md)). The two
  sanctioned shapes are live in the tree: `backend/latex.cpp`'s `render_node`
  is a `fold_with` algebra over `RenderF`, and `ir_json.cpp`'s `emit_json(Node)`
  does not recurse at all — descriptor tables own the walk. So if a visitor
  of yours wants to call itself, either lift the recursion into a fold or
  move the traversal into a table, and do not reintroduce the shape.
- A fold that resolves an **inherited** attribute on the way down (a depth, a
  section context) uses `backend/render_fold.hpp`'s `RenderF`, seeded with the
  attribute; one that does not uses `ir::NodeF` / `node_project` and does its
  combining on the way back up, as `validate.cpp` does. The rule is stated at
  `RenderF`'s definition; parking a resolved value in a field named for
  something else is exactly the failure it guards against.
- Overloaded-lambda sets for ≤3 stateless cases. Above that, or the moment a
  case needs state, write a named visitor struct instead: a doc comment per
  case (so a case has a name in a diagnostic, not a lambda's line number),
  member state instead of captures. Every backend visitor and the JSON
  descriptor walker are named structs by this rule.

## No raw switch over an enumeration

A `switch` over an **enumeration** is a defect; a `switch` over a scalar
(`char`, `int`) is not. An enumeration is a sum type, and `-Wswitch` is a
warning that a `default:` or a fallback `return` after the `switch` silences:
that is how a missing `Declared` case went unnoticed in `invisibility_reason`,
with `return "visible"` answering in its place.

`beman::specgen::foundation` (`foundation/enumeration.hpp`) is the eliminator:

- state an enumeration's enumerators once, as data, beside the enumeration
  (`foundation::enumerators<E>`);
- `foundation::table<E>(is<E::A>(x), ...)` is a total lookup from enumerator to
  value. This is the form for an enumeration-to-constant function, and there
  is no code path that could fall back;
- `foundation::match(e, when<E::A>(f), ...)` runs the case for `e`.

A case missing from either, or written twice, fails to compile, and the
diagnostic names the enumerator. A case that must leave the enclosing function
returns a value that says so and acts on it after the `match`.

The gate is `style.no-raw-switch`: the `algorithms-no-raw-switch` clang-tidy check,
same scope as `style.no-raw-loops`. The line it draws is the type of the
`switch` condition, so the `char` switches in `json/*.hpp` and
`depfile.cpp` are outside it with no marker. A `switch` over an enumeration
that cannot be a table or a `match` carries `// enumeration eliminator:
<reason>` on its line or in the comment block directly above it. `-Wswitch-default`
is not adopted: it asks for the `default:` that makes such a `switch` unfalsifiable.

CI compiles with `-Wall -Wextra -Werror=switch -Werror=switch-enum` (the
`_gnu-warnings` preset), so an enumeration `switch` that does slip through a
marker still cannot miss an enumerator.

## Compiler warnings

The build has no `-Werror`, but that is not license to let warnings
accumulate: a compiler warning in a file you touched is a defect to fix in the
same change, not noise to build around. "Touched" is the whole file, not only
the lines edited, so warnings cannot pile up between changes; the steady state
is none under `-Wall -Wextra`, and review, not `-Werror`, keeps it. When the
warning is about an aggregate initialised with a trailing member left
unnamed (`-Wmissing-field-initializers`), name the member; do not reorder the
struct or suppress the warning.

## Error taxonomy

The decision record is
[expected-error-taxonomy](decisions/expected-error-taxonomy.md).

Four shapes, four tools. Do not blend them at one call site.

| Shape | Tool | Outlawed |
| --- | --- | --- |
| A single fallible step | `std::expected<T, E>` + `.and_then(...)` | `if (!r.has_value()) return r;` ladders |
| A sequence that must stop on first failure | `fold_left_short` (`foundation/fold_left_short.hpp`) | a hand-rolled loop with a `break` on error |
| A structure to thread the effect through, preserving shape | a `fold_with` over `ir_fold.hpp`'s `NodeF` for the IR tree | a hand-rolled accumulate-and-check loop |
| Multiple diagnostics that must all be reported, not just the first | Validation style — carry `{value, vector<Diagnostic>}` and combine with the diagnostics monoid (`combine` = concatenation, `identity` = empty) | fail-fast `and_then` |

This is an assignment; specgen splits
along it: IR JSON parsing (`ir.cpp`'s `Reader`) and `parse_rsec` are
fail-fast — in a serialization format the first error is definitive, so both
carry `expected` plus a position, not Validation.
`grammar::ParseResult` (`include/beman/specgen/docblock.hpp`) is the
accumulating shape — a `Docblock` plus `vector<Diagnostic>` across three
severities — and `validate/validate.hpp`'s `Diagnostics` monoid, folded over
`NodeF`, is the same shape for the IR tree; the validators are further
algebra cases on it, not new traversals. Driver and frontend orchestration is
an `and_then` pipeline over stages: no accumulation belongs at that layer,
because a broken earlier stage makes every later stage's output meaningless.

One boundary recurs across the tree: a combinator or `expected`
failure **inside** a stage is not automatically the diagnostic a user sees.
`docblock.cpp` parses with combinators and still accumulates its three
severities, converting parse failures to diagnostics at the boundary;
`parse_rsec` reports a malformed marker only once the tag itself is recognized,
because a failure *before* the tag means "not a `\rSec` comment at all".
Choose the row by what the caller must do with the outcome, not by which carrier
the code happens to be holding.

`foundation::monoid<T, Combine>` is the explicit `{combine, identity}` pair
([no-typeclass-objects](decisions/no-typeclass-objects.md)) both
`mconcat`/`mconcat_map` and the Validation diagnostics carrier are
built from. It is a value you construct and pass, not a typeclass instance
looked up by type.

## No raw loops

A `for`/`while` loop outside a substrate generic algorithm is a defect.
Before writing one, name which algorithm it actually is:

- A `for_each` mutating a captured accumulator is a fold
  (`fold_left`/`fold_left_short`/`mconcat`).
- A write **at the current position** is an append: build the result with
  `transform` into a fresh container, not by indexing into one pre-sized to
  match the input.
- **An index is kept only when it is the result or the target of a write.**
  A pairing returns indices, and a scatter writes through them; nothing else
  needs one. In particular:
  - An index whose only use is a subscript is the sequence itself. Two
    sequences walked together are `views::zip`; an index that is wanted
    beside the element is `views::enumerate`. The gate is
    `style.no-index-only-iota` (the `algorithms-no-index-only-iota`
    check): it reports an `iota` fed to a `transform` or `for_each` whose
    callable only reads through the index.
  - An index that counts prefixes names its prefix by the element that ends
    it: `take_while`, or `foundation::after_last` for the last place a
    predicate holds.
  - **A read of a neighbour is a run or a window**, not `xs[i + 1]`:
    `chunk_by` for runs of alike elements, `adjacent`/`pairwise`/`slide` for
    a fixed window. `zip(xs, xs | drop(1))` loses the last element, so it
    fits only a pass that has nothing to do there. A neighbour read that
    reads worse in those terms is a marked loop with its reason. The gate
    is `style.no-neighbour-read` (the `algorithms-no-neighbour-read`
    check): it reports `xs[i ± k]` inside a callable fed from `iota`; a
    read inside a marked loop is the loop's, and its marker covers it.
- **A walk from a node to its parent, or along any `next` link, is
  `foundation::linked(first, next)`**, a range of the nodes, and the
  question asked of the chain is an algorithm over that range. The gate is
  `style.no-raw-link-walk` (the `algorithms-no-raw-link-walk` check): it
  reports a hand-written walk whether or not it is marked, except the loop
  inside `linked` itself, whose marker is `implements linked`.
- **A loop whose whole job is a side effect stays a loop.** If the body
  triggers an effect per element (appending through a callback, recursing
  into a collector, assigning to the element it is iterating) and builds no
  result, `std::ranges::for_each` would replace the `for` keyword with a call
  and change nothing else. This tree declines that trade: it hides the loop
  instead of removing it, and the gate would then be satisfied by a costume.
  **So a `ranges::for_each` whose callable captures by reference and returns
  `void` is held to this rule as a loop:** it is a fold, a transform, or a
  marked effect walk. Keep the loop and mark it. The gate is
  `style.no-raw-for-each` (the `algorithms-no-raw-for-each` check), and it
  takes the same marker as a loop. Filtering such a walk is
  still an improvement and is encouraged — `views::filter(pred)` states up
  front what an `if` at the top of the body buries — so the marked form is
  usually `for (x : range | views::filter(pred))`.
- Only a genuine scatter, or a loop that *implements* one of the primitives
  above rather than calling it, stays a raw loop — and it then carries the
  exact comment `// substrate generic algorithm` plus a one-line reason. This
  is not a rule waiting to be adopted: `foundation/fold_left_short.hpp` and
  `foundation/monoid.hpp` each mark their one internal loop this way today. The marker goes **on the loop line itself, or
  in the contiguous comment block immediately above it**; a comment above the
  enclosing function credits none of the loops inside it, because a reader
  standing at the loop should be able to see why it is allowed to be there.
- **A marker's reason opens with what kind of loop it is**, one of:
  - `implements <name>`: the loop is the body of a named primitive
    (`implements linked`, `implements fold_left_short`);
  - `scatter`: it writes at positions the data computes;
  - `effect walk`: an effect per element, and no result;
  - `tree walk`: a recursion over a structure that is not a chain;
  - `cursor scan`: a hand scanner over text, where the position is the
    state. These wait on the grammar work in #449.

  A sixth kind, `awaiting rewrite`, marked the loops the loop review had
  still to rewrite. Stage 5 rewrote all of them, and `.clang-tidy` no longer
  accepts it: a loop that is a search, a pairing or a neighbour read is
  written as one.

  The marker reads `// substrate generic algorithm: <kind> <reason>`, the
  kind straight after the colon and on the marker's line. What follows the
  kind says why this loop is that kind. "The position is the loop's state"
  describes every loop, and is not a reason.

  The number of `cursor scan` markers in each file may fall and may not
  rise. `tools/tidy/marker-baseline.tsv` records them,
  `style.marker-baseline` checks it, and a change to either count changes
  that file in the same pull request: building the
  `style.marker-baseline.update` target rewrites it.

Every rule in this list is checked: the index, neighbour and `for_each`
checks joined `style` once their findings in this tree were at zero
([loop-expression-review](plans/loop-expression-review.md)). A loop that
stops at the first error is told to use `foundation::fold_left_short`, the
suggestion `.clang-tidy` sets for `algorithms-no-raw-loops`.

**`algorithms-no-raw-loops`** is the check this doctrine runs as: a clang-tidy
plugin (`vendor/algorithms-check/`, a subtree of
[algorithms-check](https://github.com/steve-downey/algorithms-check), loaded
into the pinned LLVM's own `clang-tidy`) that
matches every `for`, range-`for`, `while`, and `do` outside template
instantiations — at the expansion location, so a loop a macro produces is a
site at the macro's use — and reads the marker rule off the raw source
buffer, a marker counting only when its reason opens with a kind. It runs as
build edges, one clang-tidy per TU under the build's own
`-j` with its findings promoted to errors (`algorithms_check_style_gates` in
the top-level `CMakeLists.txt`, target `style.algorithms-no-raw-loops`), and
the ctest case
**`style.no-raw-loops`** (`ctest -R style` selects it) builds that target
serially; when configure found no clang-tidy plugin toolchain (its
`algorithms-check: unavailable` STATUS line), the case fails loudly naming
what is missing rather than going silently green.

Its scope is the compile database itself: every production translation unit
under `src/`, `tools/`, and `examples/`, plus every `FILE_SET` header as its
own verification TU (`CMAKE_VERIFY_INTERFACE_HEADER_SETS` is on in the
`gcc-release` preset, the one the lint runs from). Excluded: `vendor/` (a
subtree; [subtree-consumption](decisions/subtree-consumption.md) forbids
local edits), `tests/` and any `*.test.cpp` (out of this doctrine's
inventory, which covers production code only), and `_deps/` (fetched
third-party sources). Every loop inside that scope must carry the marker, or
the ctest case fails, naming the file and line.

```sh
ctest --test-dir build/gcc-release -R style.no-raw-loops   # the gate (~45 s)
clang-tidy --load build/gcc-release/vendor/algorithms-check/src/smd/algorithms_check/libalgorithms_check.so \
    --checks=-*,algorithms-no-raw-loops -p build/gcc-release/style <file>
```

The one-file form uses the pinned `clang-tidy` (configure prints its path)
and points `-p` at the gate's scrubbed database copy, which exists after the
gate has run once. The check's own probe battery is algorithms-check's; the
design history is `docs/plans/no-raw-loops-tidy-plugin.md`, and the move to
its own project `docs/plans/clang-tidy-extraction.md`.

The live check above is what enforces the doctrine.

## PR closing checklist

Run through this, in order, before calling an increment or PR done:

- [ ] The build and test suite are green. `docs/building.md` has the
      commands.
- [ ] `make goldens` produces an empty
      `git diff --stat tests/golden/`. A non-empty diff is a **finding to
      report**, never an edit to the golden.
- [ ] `make lint` is clean **on its second run** — the first reformats and
      fails by design; `git add -A` the reformatting and run it again, and
      that second result is the one that counts. This covers **markdown** as
      well as C++ and CMake: the markdownlint hook is enabled, excluding the
      `vendor/` and `infra/` subtrees. `markdownlint-cli2 --fix` handles the
      bulk of what it reports, but read the diff before taking it — it can
      silently rewrite a line-wrapped `+` (joining two phrases in a sentence)
      into a `-` list bullet, which changes the prose's meaning.
- [ ] Every loop you touched or added is an algorithm call, or carries
      `// substrate generic algorithm` plus its one-line reason. The marker's
      *presence* is machine-checked (`style.no-raw-loops`); this item is about
      the *reason* being honest, not the marker existing.
- [ ] No `switch` over an enumeration: a `foundation::table` or
      `foundation::match` instead (`style.no-raw-switch`).
- [ ] No compiler warning is left in a file you touched.
- [ ] Every `std::visit` you added goes through `overloaded` and dispatches
      only its own node's alternatives — no recursion inside the visitor.
- [ ] Every fallible step you added is assigned to exactly one row of the
      error taxonomy above, not a blend of two.
- [ ] No golden file was hand-edited to make a diff disappear.
