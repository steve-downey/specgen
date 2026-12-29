<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->
<!-- markdownlint-disable MD013 -->

# Plan: review of how loops are expressed under the no-raw-loops gate

**Status.** DONE (2026-12-28). [Stage 1](#stage-1--census) has produced the census and a first classification; two thirds of its rows are still the generator's guess, and nothing waits on them. [Stage 2](#stage-2--one-exemplar-per-shape) has its seven exemplars signed off and merged, and [stage 3](#stage-3--rulings) has its rulings in `docs/CODING_RULES.md`. [Stage 4](#stage-4--the-gate) is done: all four checks are in `style` (0.69.5). [Stage 5](#stage-5--rewrites) is done: all 29 `awaiting rewrite` markers are rewritten, the pairing loops by one pairing the differ, inheritance and the draft edit share ([pairing-component](#pairing-component)), and the `loop-rewrites` branch reached `main` as #639 (0.69.6), after which the kind was retired ([marker-gate](#marker-gate)). The `cursor scan` markers wait on #449. The questions at the end are ruled on; [prior-art-for-positions](#prior-art-for-positions) has its notes and waits on the user's reading.

## Question

`style.no-raw-loops` gates the `for`, `while` and `do` statements.
The doctrine in `docs/CODING_RULES.md` ("No raw loops") asks for more than that: name the algorithm the loop is.
Is the tree meeting the doctrine, or only the gate?

The suspicion that started this is `views::iota` and `views::iota | views::reverse`: an index range fed to an algorithm, with subscripts inside the lambda, is the same position arithmetic a `for (i = 0; ...)` does.
The survey below says the suspicion is right and that `iota` is the smallest of three ways around the rule.

## What the tree looks like today

Measured on `main` at `013df12` with `grep` over `src/`, `tools/` and `examples/`.
These are text counts, good for sizing the work and not for citing as findings; [Stage 1](#stage-1--census) replaces them with an AST census.

| What | Count |
| --- | --- |
| `views::iota` sites | 25, in 11 files |
| `ranges::for_each` calls | 86, of which 53 take a `[&]` lambda |
| Loops carrying `// substrate generic algorithm` | 360 |
| The same count when the gate landed (2026-09-12, per [no-raw-loops-tidy-plugin](no-raw-loops-tidy-plugin.md)) | 133 |
| Marked loops whose reason is a cursor or position scan over text | roughly 90 |
| `std::vector<bool> claimed(n)` style claim tables | 10, in 5 files |

Three routes around the doctrine, in increasing size:

1. **An index range in place of the sequence.** 25 sites. Passes the gate unmarked.
2. **`ranges::for_each` with a mutating lambda.** The doctrine already rules on this: "it hides the loop instead of removing it, and the gate would then be satisfied by a costume."
   The gate cannot see it, because it matches statements.
   `split_inline/rewrite.cpp` has 19, `diff.cpp` 12, `frontend/macro_spellings.cpp` 7.
   Three of the `iota` sites are both at once: `for_each(iota(0, n), [&](size_t k) { ... script[k + 1] ... })`.
3. **The marker as a toll.** The marker was written for "a genuine scatter, or a loop that implements one of the primitives".
   Marked loops have nearly tripled in three months, and the commonest reason by far is one sentence repeated about forty times: "a cursor scan over the text; the position is the loop's state."
   `draft_import.cpp` has 57 marked loops, `synopsis_check.cpp` 41, `backend/draft_edit.cpp` 36.
   Each is honest about what it is. Together they are a hand-written scanner, which [parser-combinators](../decisions/parser-combinators.md) says this tree does not write.

The review covers all three, because fixing only the first moves code from route 1 to route 2.

### What the census measured

[loop-expression-census](loop-expression-census.md) replaces the counts above with what the AST says, over the gate's own scope.

| What | Count |
| --- | --- |
| Sites in all | 574 |
| Loop statements, every one marked | 395 |
| `for_each` calls, every one taking a lambda that returns `void` | 91 |
| Subscripts at a literal offset from an index | 62 |
| `views::iota` uses | 26 |
| Markers with no reason after them | 13 |

The text count of loops was low because it did not look under `include/`.
Three things the text counts could not show:

- **Thirteen loops carry the bare marker.** The doctrine asks for the marker "plus a one-line reason", and the gate checks only the marker. Eight of them are the substrate itself (`fold_left_short`, `mconcat`, the parser primitives), where the reason is the function's name; five are not.
- **Of the 91 `for_each` calls, 18 append to exactly one captured variable**, which is a `transform` or `filter` into a container spelled as a loop. Another 20 write one to three captured variables without being a plain append, and 5 only call captured callables.
- **Nineteen of the 141 loops read so far name, in their own reason, the algorithm they are**: "a filter-map", "a flat-map", "a fold with two accumulators", "a short-circuiting transform", "a sum". The marker was written for a loop that has no name.

By shape, text-cursor is 240 of the 574 sites, effect-walk 196, and the four index shapes this review started from (position-as-element, neighbour-read, prefix-walk, pairing-claims) 72 together.
Those totals are firm only for the 192 rows read so far; the census's own Read column says how many of each that is.

## The shapes

Every site the census finds is classified as one of these, or as `primitive` (the loop implements a substrate algorithm) or `not-a-finding` (the check's pattern matched and nothing is wrong).
Each shape has a slug, is named for what the loop is doing, and has one ruling to reach: what it should be written as, and where that algorithm comes from.
The sites listed are the ones read so far, as exemplars, not the full membership.

### position-as-element

The index is used only as `xs[i]`, perhaps alongside `ys[i]`.

- `frontend/constraints.cpp:244`, `tools/specgen/main.cpp:1127`: `zip(xs, iota(0))` is `views::enumerate`.
- `tools/specgen/main.cpp:1952`: `fold_left_short` over `iota(0, headers.size())` reading `headers[index]` and `source_files_for(index)` is a zip of two sequences.
  It is also a `traverse`: a vector of fallible builds collected into an `expected<vector>`. See [what typeclass offers](#what-typeclass-offers).
- `frontend/draft_format.cpp:115`: positions of `;` in a line, as `iota | filter(live[at] == ';')` inside `for_each` inside `for_each`, pushing into a captured vector.

The doctrine already says "Two sequences walked together is `views::zip`, not `iota` plus two subscripts."
These are plain violations and need no new ruling, only fixing.

### neighbour-read

The body reads `xs[i - 1]` or `xs[i + 1]` behind a bounds test.

- `diff.cpp:272`, `:508`, `:564`: "a removal directly followed by an addition is a replacement", written three times as `k + 1 < script.size() && script[k + 1].op == Op::Insert`.
- `frontend/merged_twins.cpp:153`: a cut conjunct takes the `&&` on its left or its right, by `leaves[i - 1]` and `leaves[i + 1]`.
- About twenty more `[i ± 1]` reads inside marked loops in `draft_edit.cpp`, `synopsis_check.cpp`, `draft_import.cpp`.

The doctrine calls a read at another position "ordinary random access and is fine".
That is the clause being leaned on, and the review should decide whether it stays.
Candidates: `views::pairwise` (which drops the last element's view of "nothing follows", so the three `diff.cpp` sites want an element-with-optional-successor adaptor); `views::chunk_by` where the real unit is the run (a removed-then-added pair is a group, and so is "a leading run of cut conjuncts").

### prefix-walk

The index is a length: the body takes `span.first(count)`.

- `frontend/directive_sets.cpp:481` and `:485`: the longest dropped prefix of a namespace chain, then the first non-inline unspecified one after it. Two `iota`s, three `prefix_path(n)` calls, and one `iota(first, n).end()` built a second time to compare against.
- `frontend/draft_format.cpp:180`: `iota(0, index) | reverse | take_while(...)` followed by `ranges::min` of the result, to find how far back a declaration starts. This is the `iota | reverse` case: a backward scan for a boundary, expressed as the minimum of a reversed, truncated list of integers.
- `docblock.cpp:1074`: the deepest open list item a code block is indented past, as `find_last_if` over depths.

Candidates: a prefixes (`inits`) view over the chain itself; `find_last_if` over the elements with `enumerate`; for the backward scan, `find_if` on `subrange(begin, at) | reverse` with `.base()`.

### pairing-claims

A `std::vector<bool> claimed(n)` or `pair_a(n, unpaired)` is written at an index chosen by a search over the other side.

- `inherit.cpp:85`, `:137`, `:211`; `backend/draft_edit.cpp:791`, `:936`, `:944`, `:1020`; `diff.cpp:995`, `:1082`; `synopsis_check.cpp:407`.

By the letter these are the doctrine's scatter, and the index is real.
By the spirit they are one algorithm written ten times: assign each left item its best unclaimed right item, best-first or in document order.
Issue #452 found the same thing from the other direction (the threshold `0.5` written three times, and two different pairing orders that could disagree).
The ruling here is not a range adaptor; it is whether pairing becomes one named function from two sequences and a score to a list of pairs, with the claim table inside it and marked once.

### scatter

A write at a position the data chooses, which is not a claim on a partner: edits applied to a text in descending order under a watermark, members distributed into buckets keyed by their section.

- `frontend/synopsis_extraction.cpp:1025`, `frontend/itemdecl.cpp:208`, `frontend/attach.cpp:309`, `frontend/constraints.cpp:159`: the same descending-offset edit applier, four times.
- `document_build.cpp:358`, `frontend/expos_spellings.cpp:59`: a scatter into a map keyed by data.

Added on 2026-12-06 from the census: the first classification filed these under pairing-claims because their reasons say "scatter", and they are a different thing.
This is the doctrine's own exception and mostly stays a loop.
The ruling to reach is narrower: whether the edit applier is one function.

### text-cursor

`while (pos < text.size())` with `text[pos]`, `find`, `substr`.
Roughly 90 marked loops and most of the 381 `find`/`substr` calls.

This is where `iota` is least used and the doctrine is most stretched.
`validate/validate.cpp:1588` is the one `iota` example: the matching `)` found by `find_if` over indices into a precomputed depth table.

The review does not re-decide [parser-combinators](../decisions/parser-combinators.md).
It measures the gap between that record and the tree, per file, and classifies each scanner as: a token-level lexer (one exists twice, #452), a balanced-delimiter reader (`read_braced` and its relatives), a line-oriented block reader (#449), or a one-off search that `std::ranges::search` or a `parse::` primitive already covers.
Issue #457 (seven identifier-character predicates) falls out of the same inventory.

### effect-walk

`ranges::for_each(xs, [&](...) { out.push_back(...); total += ...; })`.

Split by what the lambda writes:

- Appends one thing per element to one captured container: `transform | to<vector>`.
- Appends zero or more: `transform | join`, or `fold_map` with the vector monoid.
- Updates a captured scalar or struct: a fold. Where the state is a small state machine (`frontend/draft_format.cpp:108` carries `line_begin`; `draft_edit.cpp:258` carries two cursors `a` and `b` through `push`), the question is whether a fold with a named state type reads better than the loop, or whether this is the side-effect case the doctrine says to keep as a marked `for`.
- Really is an effect per element with no result: by the doctrine, a marked range-`for`, not `for_each`.

`draft_edit.cpp:265`, `for_each(iota(0, count), [&](size_t i) { push(op, i == 0); })`, is a counted repeat with a first-time flag: the element is not used at all.

### tree-walk

Marked loops whose reason is a recursive descent, a walk up a parent chain, or a `RecursiveASTVisitor` drive (about 25).

For the IR, [node-base-functor](../decisions/node-base-functor.md) already supplies `fold_with`; the review lists the IR recursions that do not go through it.
For Clang declarations there is no base functor, and #483 (classify a member once, as a sum type) is the precondition for one; the review records which walks would become algebras if #483 went ahead, and takes no position on #483 itself.
A parent-chain walk is an unfold (`namespace_chain` already materializes one); whether that deserves a named primitive is a small ruling.

## What typeclass offers

Read against the three libraries in `steve-downey/typeclass` at `939e69f`.
[no-typeclass-objects](../decisions/no-typeclass-objects.md) stands: explicit operation parameters, no lookup tier.
Everything below is available in that tier or is a few lines in `foundation/`.

| Need | Shape | Facility |
| --- | --- | --- |
| Collect fallible results, stop at the first failure | position-as-element, effect-walk | `transpose::traverse` over `expected`; today spelled `fold_left_short` with a hand-built vector accumulator |
| Accumulate through a monoid | effect-walk | `tree_algorithms::fold_map` (vendored); `transpose` monoids (`any`, `all`, `first`, vector, `induced_monoid`) as a reference for which monoids to name in `foundation/monoid.hpp` |
| Two sequences in step, differing lengths | position-as-element | `transpose::zip_list` as the applicative reading; `views::zip` in practice |
| Recursion over the IR | tree-walk | `fold_with`, `unfold_with`, `refold` (vendored); a paramorphism is not there and the IR walks that need the original subtree should say so in `foundation/DIVERGENCES.md` |
| Offset to line, running depth, "how many `;` precede this" | text-cursor, prefix-walk | A monoidal measure. `fingertree` is that idea as a data structure; specgen's documents are small, so the likely answer is a `partial_sum`-style scan and `ranges::upper_bound`, and the review should say so and not vendor a tree |
| Element with its successor, prefixes of a sequence | neighbour-read, prefix-walk | Not in typeclass. `views::pairwise`, `views::slide`, `views::chunk_by` from the standard; a prefixes view would be new in `foundation/` |

Per [subtree-consumption](../decisions/subtree-consumption.md), every place where a typeclass verb nearly fits and does not is an entry in `foundation/DIVERGENCES.md`.
That is a product of this review in its own right: specgen is those libraries' largest real consumer.

## Overlap with the open design questions

The review feeds these; it does not settle them.
Each gets a comment with the relevant slice of the census when [Stage 1](#stage-1--census) is done.

| Issue | What the census adds |
| --- | --- |
| #449 one block grammar for docblock and draft import | The text-cursor inventory for `docblock.cpp` and `draft_import.cpp`, by scanner kind |
| #452 export pairing, the code tokenizer, listing normalization | The ten pairing-claims sites side by side, with which order each uses; the two tokenizers' loops |
| #457 seven identifier-character predicates | Nothing: closed before the census ran, by `foundation/identifier.hpp` |
| #483 classify a class member once | The tree-walk loops over `clang::Decl` whose body is a `dyn_cast` ladder |
| #448 the cost of a new inline kind | Nothing: the census has no measure of dispatch by kind, and found no loop over inlines that bears on the question |
| #450 where the generate pipeline lives | The eleven folds in `tools/specgen/main.cpp`, most of them option or pipeline state threaded by hand |

## Stages

Cross-references are by slug; the numbers are reading order only.

### Stage 1 — census

**Status.** The census exists and regenerates; the reading is a third done.

The inventory is mechanical, from the AST, so it can be regenerated.
Its carrier is the existing plugin in `tools/tidy/`: one report-only check, `specgen-census`, that no gate names (`tools/tidy/specgen_census_check.cpp`).
It reports:

- every `views::iota`, with how each integer lambda parameter the range reaches is used: mentions, subscripts, subscripts at an offset;
- every `for_each`, with what its lambda writes through the variables it captures, through its own parameter, and through `this`;
- every subscript `xs[i ± n]` for a literal `n`, with what kind of variable `i` is and whether the element is a character;
- every loop statement with its marker's reason.

`cmake --build --preset gcc-release --target census` runs it as build edges over the gates' TUs and writes [loop-expression-census](loop-expression-census.md) (`docs/building.md`, "The loop-expression census").
A site's shape comes from `docs/plans/loop-expression-shapes.tsv` where a person has read it, and is otherwise a guess from the marker's reason or from what the check saw; every row says which.
The shapes file names a site by kind, file, function and ordinal, not by line, so it survives edits elsewhere in the file.

What is left of this stage:

- Read the 382 guessed rows. The 170 guessed text-cursor loops are best read per function, and that reading is the inventory [text-cursor-scope](#text-cursor-scope) hands to #449.
- Post #449 the scanners by kind, once that reading is done. The first slices went to #449, #450, #452 and #483 on 2026-12-07.

What the check cannot see, so that nobody reads the census as more than it is:

- An expression in a template that nothing instantiates. A dependent call is not yet a call of `iota` or `for_each`, so the expression kinds are matched in instantiations and reported once.
- A write through a callable the lambda calls. `for_each(xs, [&](x) { push(x); })` is reported as calling `push`, not as what `push` writes.
- A non-const accessor (`back`, `begin`) counts as a write.

**Log.**
2026-12-06: census built and run at `013df12` plus this branch. 563 sites; 190 read. Shape `scatter` added. Thirteen bare markers found, which [marker-gate](#marker-gate) now has to cover.
2026-12-07: `main` merged at `124b16a` (0.69.0, 19 merges on from the first run) and the census run again. 574 sites, 11 more: eight `for_each` (four in `NamespaceRuns` in `frontend/header_synopsis.cpp`, three in `split_inline/rewrite.cpp`) and three loops. Five sites were renamed or reworded, which orphaned one row of the shapes file; no read shape moved to a different site, checked by comparing the two censuses row by row. The shape totals moved by a handful and the proportions did not. Nothing the stack added is unmarked or an `iota`. A guess rule that read "exposition" as "position" is fixed.
2026-12-07: slices posted to #449, #450, #452 and #483. #457 had closed and #448 had nothing to receive. The branch is rebased onto `main` and is pull request #552.

### Stage 2 — one exemplar per shape

For each shape, rewrite the clearest site two or three ways on a scratch branch and compare: does it say the algorithm, is it shorter, do the goldens hold, does it compile on GCC 16 and Clang 23.
Proposed exemplars:

- position-as-element: `tools/specgen/main.cpp:1952`.
- neighbour-read: the three `diff.cpp` replacement tests, as one helper.
- prefix-walk: `frontend/directive_sets.cpp:481`, and `frontend/draft_format.cpp:180` for the reversed case.
- pairing-claims: `inherit.cpp:85` against `draft_edit.cpp:944`.
- text-cursor: `validate/validate.cpp:1588`, and one whole small scanner from `synopsis_check.cpp`.
- effect-walk: `frontend/draft_format.cpp:108` and `backend/draft_edit.cpp:258`.
- tree-walk: one IR recursion not through `fold_with`.

Per the house rule on taste-sensitive output, these are shown for sign-off and not merged.

**Status.** All seven are signed off.

Five paths they rewrite had no test, since breaking each on purpose failed none, and now have one: the `inline` of a rendered namespace, where the declaration under an `// exposition only` comment starts, which of an item's signatures pair in the draft editor, the order of the namespace that owns an imported declaration, and the enclosing class templates whose name, in a nested class's return type, `split_inline` writes trailing. A sixth, skipping a line comment when `semicolons` counts, breaks nothing because it cannot: both counts it is used for see the same comments.

**Log.**
2026-12-08: the four are written, one version each, on `loop-exemplars`, and the user signed them off.
prefix-walk: an index counted prefixes, and a prefix is named by the namespace that ends it; the search backwards is `after_last`.
position-as-element: `zip` and `traverse`.
pairing-claims: `best_first_matching`, for the two sites that pair best-first. `inherit.cpp` keeps its claim table, because it reads on from the node it claimed. #452 has a say in where the matching lives.
neighbour-read: an edit script is hunks of what was kept, then removed, then added. Its loop still asks whether a token is the last of its part, which is a position test; [prior-art-for-positions](#prior-art-for-positions) is the place to look for better.
2026-12-10: the last three are written, one version each.
tree-walk: the census's tree-walk rows are mostly one shape, a walk up a chain of parents, and five of their markers say no range adaptor expresses it. `foundation::linked(first, next)`, a `std::generator`, does; six walks use it, and one of them, an effect per enclosing class, stays a marked loop over it. It is the tree's first `std::generator`. The exemplar the plan proposed, an IR recursion not through `fold_with`, is not written.
effect-walk: `semicolons` loses its running offset, since a line split from the text knows where it is; `code_script`'s two cursor loops are one `chunk_by` over runs of kept and changed declarations.
text-cursor: `skip_space` is `find_first_not_of`, `folded` is `chunk_by` and `join_with`, and `read_noexcept` zips the characters with their depths. `past_close` stays a marked loop: a depth scan that stops early, and the standard library has no lazy scan view. `validate.cpp` has the same scan, materialized; that duplicate is #449's.
Breaking each rewritten path on purpose, eight of eleven failed a test. Three did not, and need a test before these land: the order of a declaration's namespace qualifier (`qualifiers.cpp`), the enclosing records `split_inline` sees, and a `;` inside a line comment in `semicolons`.
2026-12-10: the user signed off the last three. Two of the three paths have tests that fail when the path is broken. The third is equivalent: an exposition-only comment is placed by comparing counts of `;`s taken before and after layout, and both counts include the same comments, so skipping them changes nothing. A test pins the result.

### Stage 3 — rulings

One ruling per shape, written into `docs/CODING_RULES.md` beside the existing bullets, each in the doctrine's form: what the loop is, what to write.
Expected additions, subject to stage 2:

- An index range whose element is only a subscript is the sequence itself, or `enumerate` where the index is also needed.
- A neighbour read is `pairwise`, `slide`, `chunk_by` or the named successor adaptor. The "read at another position is fine" clause narrows to non-adjacent, data-dependent positions.
- `ranges::for_each` with a capturing `void` lambda is a loop and is held to the loop rule.
- A marker's reason names what the loop implements. "The position is the loop's state" describes every loop and stops being accepted as a reason.

Substrate additions to `foundation/` (each with its one marked loop, tests, and a `DIVERGENCES.md` entry where typeclass nearly had it) are listed here and built in stage 5.

**Status.** The rulings are in `docs/CODING_RULES.md`, signed off by the user on 2026-12-12. They differ from the expected list above in three ways: an index is kept only as a result or a write target, as [random-access-clause](#random-access-clause) ruled; a chain of `next` links is `foundation::linked`, from the tree-walk exemplar; and the vocabulary is written out, with `implements <name>` as the form of a named primitive. The substrate additions were built during stage 2 (`after_last`, `traverse`, `linked`, `best_first_matching`, `hunks`).

### Stage 4 — the gate

Four checks join `style`, as ruled in [gate-extent](#gate-extent) and [marker-gate](#marker-gate):

- `ranges::for_each` whose callable captures by reference and returns `void` is held to the loop rule.
- `views::iota(0, xs.size())` whose element is used only as a subscript of `xs` is a finding.
- A subscript `xs[i ± constant]`, with `i` a loop variable or a lambda parameter fed from `iota`, is a finding.
- A marker has a reason, and the reason opens with one of a closed set of kinds, and the count of `cursor scan` markers per file is a checked-in baseline that may fall and may not rise without the baseline changing in the same pull request.

Each of the first three takes the substrate marker as its escape, exactly as a loop statement does.
Each lands with zero findings, so after the rewrites for its shape; the fourth lands first, since rewording 360 reasons into the vocabulary is mechanical and the ratchet starts from whatever the count then is.
The vocabulary itself is settled in stage 3 from what the census finds; the expected kinds are scatter, implements a named primitive, effect walk, tree walk, and cursor scan.

**Status (2026-12-12).** The marker-kind check is in `specgen-no-raw-loops`: a marker counts only when its reason opens with a kind, and probe `marker_kinds` pins the message for one that does not.
Every marker was reworded from its census shape, with the overrides read by hand: 201 `cursor scan`, 111 `effect walk`, 29 `awaiting rewrite`, 19 `implements <name>`, 19 `tree walk`, 13 `scatter`.
The ratchet is `style.marker-baseline`, a ctest over `tools/tidy/marker-baseline.tsv` that counts `cursor scan` and `awaiting rewrite` per file; a count that moves either way fails until the baseline is regenerated in the same pull request, so a fall is recorded and a rise is reviewed.
The sixth kind, `awaiting rewrite`, is the [marker-gate](#marker-gate) log entry of this date.

### Stage 5 — rewrites

Outside this review; listed so its size is known.
One pull request per shape, smallest first: position-as-element, prefix-walk, neighbour-read, effect-walk, then pairing-claims (with #452) and text-cursor (with #449), which are design work and not cleanups.
Each changes `src/` and so bumps the version; none should move a golden, and one that does has found a bug.
They land on one feature branch, `loop-rewrites`, as stacked pull requests merged as their CI passes, and reach `main` once ([stage-5-landing](#stage-5-landing)).
The `cursor scan` markers are not part of it: they wait on the grammar work in #449 ([cursor-scans-in-stage-5](#cursor-scans-in-stage-5)).
The first pull request on the branch adds the tests #585 asks for, four conditions the stage 4 rewrites kept but nothing tested.

**Log.**
2026-12-24: the user ruled that these rewrites land with the stage 4 checks on one feature branch, `loop-checks`, and reach `main` once, so that PyPI gets one release and not one per rewrite ([stage-4-landing](clang-tidy-extraction.md#stage-4-landing)).
The checks themselves are now written in algorithms-check ([order](clang-tidy-extraction.md#order)), and the order the rewrites follow is the order of those checks.

## Questions

All decided by the user on 2026-12-06, in an interview against this plan's recommendations.

### deliverable-form

**Question.** Is the review's product a point-in-time document like [header-discipline-review](header-discipline-review.md), or a census file that is regenerated plus rulings in `CODING_RULES.md`?
**Status.** DECIDED.
**Decision.** A regenerable census and rulings in `CODING_RULES.md`. No point-in-time review document.
**Why.** A list of 470 sites is stale in a week; a census that a command reproduces is not.
**Decided by.** The user.

### gate-extent

**Question.** Which of the rulings should `style` enforce, and which stay review-only?
**Status.** DECIDED.
**Decision.** All four candidates are gated: `for_each` with a capturing `void` lambda, `iota` used only as a subscript, neighbour reads, and marker reason text.
**Why.** The plan recommended the first two and leaving the others to review, for fear of a further costume. The ruling is that a rule nothing checks is the situation this review was opened to fix.
**Decided by.** The user, against the recommendation on the last two.
**Log.**
2026-12-06: how the marker check works is its own question, [marker-gate](#marker-gate); what happens when a neighbour read reads better indexed is [neighbour-read-escape](#neighbour-read-escape).

### marker-gate

**Question.** About 90 cursor-scan loops carry one boilerplate reason and cannot be rewritten before #449 settles the grammar. How does a gate on marker reasons work meanwhile?
**Status.** DECIDED.
**Decision.** Both mechanisms: a closed vocabulary of reason kinds that every marker opens with, and a per-file ratchet on the `cursor scan` kind so that it only shrinks.
**Why.** The vocabulary turns the boilerplate into an explicit, greppable category; the ratchet makes a new hand scanner a reviewed change to a baseline and not one more marker.
**Decided by.** The user.
**Log.**

- 2026-12-12: About 35 markers fit none of the five kinds: the prefix-walk searches, the pairing loops tangled with #452, and a few position and neighbour walks, all due for stage 5. The user chose a sixth kind, `awaiting rewrite`, ratcheted per file like `cursor scan`, over rewriting them first or forcing them into the nearest kind. After the hand reading, 29 remain.
- 2026-12-28: stage 5 rewrote all 29, and #639 took them to `main` (0.69.6). The kind is retired: specgen's `.clang-tidy` sets the loop and `for_each` checks' `Kinds` without it, so a new `awaiting rewrite` marker is a finding. The ratchet still counts the kind, at zero in every file, because dropping it edits the top-level `CMakeLists.txt` and so would need a release of its own; it goes with the next change there.
- 2026-12-28: the ratchet no longer counts it: the header commands' release, which changes the top-level `CMakeLists.txt` anyway, drops it from the baseline's `KINDS`.

### neighbour-read-escape

**Question.** Neighbour reads are gated, and [random-access-clause](#random-access-clause) is decided only after an exemplar. If the adaptor form reads worse at some site, what gives?
**Status.** DECIDED.
**Decision.** The check lands regardless. A site where the indexed read is clearer carries the substrate marker and a reason, as any loop does.
**Decided by.** The user.

### random-access-clause

**Question.** Does "a read at another position is ordinary random access and is fine" stay as written?
**Status.** DECIDED, for now: [prior-art-for-positions](#prior-art-for-positions) may reopen it.
**Decision.** An index is allowed when it is the result, as in a pairing, or the target of a write. It is not allowed when it only reaches a neighbour.
**Decided by.** The user.
**Log.**
2026-12-06: the user deferred this to the exemplar. Since [gate-extent](#gate-extent) gates neighbour reads either way, what remains open is the doctrine's wording, not whether the check exists.
2026-12-08: ruled after the exemplars. The user sees the target of a write as an iterator or a lens, and a different class of problem from a raw loop.

### prior-art-for-positions

**Question.** How do other traditions express a neighbour read and an indexed write, and is any of it better than what the exemplars use?
**Status.** NOTES WRITTEN (2026-12-27); the leads below wait on the user's reading. Nothing waits on it.
**Form.** Notes in this section: what each tradition does for neighbours, scans and positions, and which of it suggests a substrate primitive. Ruled by the user, 2026-12-26.
**Sources.** Written from what these traditions are known to offer, not from a fresh survey; each claim is one a reader can check against the language's reference.

**Neighbours.**

- APL's n-wise reduction (`2 -/ xs`, the differences of neighbours) and J's infix adverb (`2 f\ xs`, `f` applied to each window of two; a negative width gives windows that do not overlap) are `views::adjacent<N>`, `views::slide(n)` and `views::chunk(n)`. The tree already uses `adjacent<3>` for a stated type relation ([stage 5](#stage-5--rewrites)).
- Dyalog's stencil operator (`⌺`) hands the function each neighbourhood padded at the edges, with the amount of padding as an argument. The edge is something the function is told, not an element that drops out. That is the answer to the problem with `zip(xs, xs | drop(1))`, where the last element has no partner.
- GPU stencils do the same with halo cells and an explicit boundary condition.
- The three neighbour reads in `diff.cpp` turned out not to need it: the stage 5 rewrites pair what is in step with `zip` and write what is left over past it with `drop`. A neighbourhood view with explicit edges, yielding the previous and next element as optional, is a lead for the next site that has to treat its ends specially, and not a primitive to write now.

**Scans.**

- APL's scan (`f\ xs`) and J's prefix adverb are running folds. The standard library has `partial_sum` and no lazy scan view; one has been proposed as `views::scan`.
- On a GPU the prefix sum is the workhorse: an exclusive scan of a predicate gives each kept element its output position, which is how a filter is done in parallel. A segmented scan, restarted at each segment's head flag, is a scan per run.
- Here, the bracket-depth scanners that wait on #449 are scans whose state is the depth, and `chunk_by` already gives the runs a segmented scan would restart on.
- This is the strongest lead: a lazy `scan` view, in `foundation` until the standard has one, is the primitive the cursor scans want, and it belongs with the grammar work in #449 ([cursor-scans-in-stage-5](#cursor-scans-in-stage-5)).

**Positions and indexed writes.**

- In APL a position is an ordinary value. Iota (`⍳`) makes them, where (`⍸`) gives the positions at which a mask is true, and indexing is a function of an array and positions. An indexed write is Dyalog's at operator (`new@positions ⊢ xs`), which returns a new array. A write is a function, not a statement.
- On a GPU, gather (a read at computed positions) parallelizes freely; scatter (a write at computed positions) needs a rule for two writes to one place, by atomics or by sorting first.
- The claim tables here were scatters whose rule is "the first claim wins". `best_first_matching` is the sort-then-scatter form, and since [pairing-component](#pairing-component) every pairing in the tree goes through it. That covers the ruling in [random-access-clause](#random-access-clause) that an index is fine as a result: the matching's pairs are positions as values, as APL treats them.
- Lenses make the target of a write a value: a getter and a setter together. In C++ a `transform` whose function returns a reference is a writable projection, which is enough for the one place that wanted it: `main.cpp` now puts the resolved documents back with `ranges::move` into such a view. No lens type is needed.

**What this suggests.** One primitive, a lazy `scan`, when #449 rewrites the cursor scans. A neighbourhood view with explicit edges waits for a site that needs it. Positions as values, best-first scatter, and writable projections are already how the tree does it.

**Log.**
2026-12-08: asked for by the user, when ruling on [random-access-clause](#random-access-clause).
2026-12-27: notes written, after the stage 5 rewrites, so they could be read against what the rewrites found.

### stage-5-landing

**Question.** Do the stage 5 rewrites go to `main` one shape at a time, or through a feature branch?
**Status.** DECIDED.
**Decision.** Through one feature branch, `loop-rewrites`, as stage 4 went through `loop-checks`; its pull requests merge as their CI passes, and the branch reaches `main` once, with one version bump.
**Why.** Every push to `main` is a PyPI release, and a release per shape publishes versions that differ only inside.
**Decided by.** The user, 2026-12-26.
**Log.**

- 2026-12-28: the branch reached `main` as #639 (0.69.6), after one merge of `main` to take Dependabot's Actions bumps; it closed #585.

### cursor-scans-in-stage-5

**Question.** Does stage 5 rewrite any of the 201 `cursor scan` markers, where a scanner is a plain search in disguise?
**Status.** DECIDED.
**Decision.** No. They are left to the grammar work in #449; the marker baseline already holds their number, and it can only fall.
**Why.** Rewriting a hand scanner as a parser is design work, not cleanup, and done one at a time it would be done twice.
**Decided by.** The user, 2026-12-26.

### pairing-component

**Question.** Of the 29 `awaiting rewrite` markers, 13 are the pairing loops #452 asks about: the differ pairs best first over every candidate, while inheritance and the draft edit take nodes in document order, each claiming its best remaining match, with the threshold written three times. Does stage 5 answer #452, rewrite each site in place, or leave them to #452?
**Status.** DECIDED.
**Decision.** Answer it: one function, `diff::pair_nodes`, from two node lists to the pairs, best first stage by stage, with the threshold in `diff::Options` alone. The differ, inheritance and the draft edit all call it.
**Why.** Three pairings could disagree about what pairs with what for one ambiguous overload set, so the marks a paper shows, the description it inherits and the edit it makes to the draft could each name a different baseline node.
**Decided by.** The user, 2026-12-27.

**Log.**
2026-12-27: the stages are the differ's, which #452 found the best factored, with what the other two knew and it did not: a synopsis pairs by the class it is of, a description with no declaration pairs only with another, and an item that names nothing pairs only by reading alike. No golden moved. Inheritance pairs what asks to inherit first, then what only takes its typesetting, from what is left, as it did.

### inherit-claim-tables

**Question.** Inheritance had four more loops that write a claim table as they go: spans taking their typesetting form, the paragraphs gathered after a declaration, the synopsis of a class, and the walk over the nodes. Rewrite them, or relabel their markers?
**Status.** DECIDED.
**Decision.** Rewrite where it reads better, and mark what is left by its kind. The spans are `best_first_matching`, the synopsis is `pair_nodes`, the gather is `take_while` over the nodes after the declaration, and the walk is an effect walk.
**Decided by.** The user, 2026-12-27.

### text-cursor-scope

**Question.** Does this review rule on the hand scanners, or hand its inventory to #449 and stop?
**Status.** DECIDED.
**Decision.** Inventory and hand over: each scanner classified by kind, posted to #449, #452 and #457. The grammar stays with those issues.
**Decided by.** The user.

### typeclass-tier

**Question.** Does anything found here reopen [no-typeclass-objects](../decisions/no-typeclass-objects.md)?
**Status.** DECIDED.
**Decision.** No. `traverse` for `expected` is ported into `foundation/` at the explicit-parameter tier, as `fold_left_short` was, with a `DIVERGENCES.md` entry.
**Decided by.** The user.
**Log.**
2026-12-08: `foundation/traverse.hpp` had existed and was deleted for want of a caller (#189), which this ruling was made without knowing. The position-as-element exemplar is a caller, and the user confirmed that it comes back.

### test-scope

**Question.** Are `tests/` in the census?
**Status.** DECIDED.
**Decision.** No. The census and the new checks keep the existing gate's scope: `src/`, `tools/`, `examples/` and the header TUs.
**Decided by.** The user.
