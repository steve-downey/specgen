<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->
<!-- markdownlint-disable MD013 -->

# Plan: `spectidy` and `specread`, a header into synopsis form and the draft into a header

**Status:** PROPOSED, 2026-12-23. Nothing here is implemented. The names are provisional. The first section
pushes back on the request as it was made; the questions at the end are the calls the user owns, each with the
recommendation it is asked with.

The request, as made:

- **spectidy** tidies a header into Standard synopsis form: reorders declarations and moves definitions out of
  line where possible.
- **specread** takes a standard synopsis and its itemdecls and marks up a header from them, inserting anything
  missing, so that the header reproduces the draft's subclause as closely as possible and is the basis for a
  diff of the wording. It bootstraps writing wording.

## Where the request and the tree disagree

Most of what the two tools need is already here, and three of the ideas in the request point somewhere the tree
has already been.

**The reading is done.** `specgen import` reads a subclause of the draft into `ir::Document`
([draft-import](draft-import.md), steps 1 to 3), and `--baseline-draft`, `--inherit-draft`, `\asdraft`,
`\asdraft-synopsis` and `--apply-to-draft` already make the draft the basis of a diff without a line of it being
retyped. Run on `tests/corpus/standard-slices/optional.assign.slice` with 0.69.3, the import gives items with
their signatures, index entries, entity names, and typed description bodies, the table included. `specread` is
therefore not a reader. What is missing is the two things an author still does by hand before `\asdraft` can be
written at all, and one thing `\asdraft` cannot do:

1. the scaffold: the `// \ref{...}` groups in the class body, the `// \rSec` sections in the definition region,
   and a marker on each declaration the draft describes;
2. finding what the header lacks and the draft has, and the reverse;
3. turning an inherited description into text in the header, so that the paragraph a paper changes can be
   edited where it stands. `\asdraft` replaces whole elements; a paper that rewords half an *Effects* retypes
   the other half.

**"Standard synopsis form" has no order without a synopsis to copy.** The order of a class synopsis in the
draft is editorial and differs by clause. For an existing facility the draft's synopsis is the order. For a new
one the author's order is the synopsis, and a tool that reorders it is imposing a taste. So a reordering that
needs no reference is small: the definition region follows the class body (design §1, "mirroring the structure
and order of the clauses"), which is well defined and which `split_inline` already does for the definitions it
moves but not for the ones that were out of line before. Every other reordering needs the draft, and belongs
with the tool that reads it. The line between the two tools is better drawn by *input* than by action:
`spectidy` takes a header and nothing else and changes no meaning; `specread` takes a header and a draft and
makes the one conform to the other.

**The IR should not learn to generate C++.** The IR is a wording ontology: code is text and a span table, and
design §2's rule is that the AST is never printed and all code text is the author's tokens. A declaration the
draft writes is already C++ text when its span table is empty or holds only exposition names, and that is the
case that matters for inserting a missing declaration. One that holds `see below`, *unspecified*, a placeholder
or an `\opt` is not C++ and no lowering makes it so; it goes into the header as a `\verbatim-itemdecl` and a
finding. Going further, from *Constraints* prose to a `requires`-clause, is what `smdstl` does with a table of
regular expressions over standardese, and the drift validator (design §9, check 4) already checks the
conformance in the direction that can be checked.

**The combinators are already here.** `parse/{cursor,parser}.hpp` is `compile-time-scheme`'s parser made a
runtime one (decision parser-combinators), and the importer is built on it. There is nothing further to take.

**`smdstl` overlaps in its input, not its purpose.** It reads the draft with `pylatexenc` and emits a
compilable stub library, 10,900 lines of emitter for 66 headers. `specread` shares only the LaTeX reading, which
specgen has in C++ against the IR. Nothing is ported. If the two are to meet, it is by `smdstl` reading
specgen's IR JSON in place of its own lexer, which is that project's decision.

## Design

Four parts. The first two are Clang-free and each is useful without the rest.

### 1. A docblock writer

`ir::ItemDescr` to `//!` text, the inverse of the docblock grammar (design §4), with one law: reading what was
written gives the IR that was written, compared through `without_typesetting`. It is the piece everything in
`specread` rests on and the one whose cost is not known. The draft-import log already names what a docblock
cannot say: a list nested in an item, a note that opens a numbered paragraph of its own, a `RawInline`, and the
tie. Each is either added to the grammar or reported as a finding by the writer; none is dropped.

The first deliverable is a census, not a feature: over the library clauses of one draft revision, the number of
descriptions that survive import, write, read, and the reasons the others do not. That number says whether the
rest of `specread` is a month or a week, and which grammar gaps come first (issue #449 asks whether the reader
and the importer should share one block grammar; this is the measurement that answers it).

### 2. A header backend

`specgen render --from-ir <import>.json --backend header` writes the skeleton an author would have typed: the
class from the draft's synopsis with its group comments as `// \ref{...}` lines, a `// \rSec` line for each
subclause, and for each item its docblock from part 1 above its declaration. It is a fourth serializer and
obeys the backends' rule (design §8) in reverse: it writes only what the front end reads.

It does not promise a header that compiles. A skeleton has no bodies, and its exposition-only members are the
draft's names. Its test is the round trip that needs no compiler for the comparison: `generate` on the skeleton
with `--baseline-draft` shows no marks. Whether items are written as definitions with empty bodies or as
detached `\verbatim-itemdecl` blocks is the open question `skeleton-items`.

### 3. `spectidy`

`split_inline` grown by one pass, with its contract unchanged: the output compiles under the header's flags, is
a fixed point, and `specgen generate` renders the same wording from it.

- **Split.** As now.
- **Order the definition region.** Every out-of-line member definition, moved or not, goes under the `\rSec`
  section its `\ref` group names, in class-body order. Free functions keep their place relative to their
  section.
- **Nothing in the class body moves.** That is `specread`'s, where there is an order to move to.

The same refusals as `split_inline` (macros, an `#if` the class is not inside), and one new oracle: the set of
declarations and each record's layout are the same before and after.

### 4. `specread`

`specread <header> --draft <dir> [--section <stable>...] [-- <clang args>]`: a Clang rewriter on the front end
and on `split_inline`'s edit list, which pairs the draft's items and synopsis lines with the header's
declarations as the differ pairs them (entity names, then how alike the signatures read; issue #452 asks for
that pairing to be exported, and this is the second consumer) and then writes, in passes that can each be run
alone:

- **Scaffold.** The `\ref` groups, the `\rSec` sections, and `//! \asdraft` on each paired declaration that has
  no docblock. A docblock that is already there is never rewritten.
- **Report.** A draft item with no declaration; a declaration with no draft item, which is the paper's addition
  or the implementation's own and wants `\omit` or `\expos`. With `--insert`, a missing declaration is written
  into the class at the draft's position when its text is C++, and as a `\verbatim-itemdecl` when it is not.
- **Reorder.** The class body into the draft synopsis's order. Non-static data members never change order
  among themselves, since that is initialization order and layout; a member moved across an access specifier
  takes its access with it; a move that would put a use ahead of its declaration is refused.
- **Materialize.** `--expand <stable-or-name>` replaces an `\asdraft` with the description it stood for, through
  part 1, for the items a paper is about to change.

Its oracle is the one the request asks for: after `specread`, `generate --baseline-draft` marks only what the
report named, and `--apply-to-draft` writes no edit.

## Steps

Each is a PR that ends green. Parts 1 and 2 are a `specgen` minor version each; an executable's first ship is a
minor version.

1. The docblock writer as a component, its round-trip property test over `tests/corpus/standard-slices/`, and
   the census over the library clauses recorded in this plan.
2. The grammar gaps the census ranks first.
3. `--backend header`, with goldens over the slices and the no-marks round trip.
4. `spectidy`: the definition-region pass on `split_inline`'s planner, cases under `tests/split_inline/`, the
   layout oracle.
5. `specread` scaffold and report; then insert; then reorder; then expand. One PR each.
6. The acid test (docs/acid-test.md) rerun with the two tools in place of its hand stages, as the acceptance
   test for both.

## Open questions

### tool-boundary

Whether the line between the tools is by input, as above, or by action, as asked. **Recommendation: by input.**
`spectidy` then needs no draft and can promise that it changes no meaning; every step that has to be told what
the Standard says is in one place.

### executables

How many Clang-linked executables ship. Each is static against Clang and about the size of the others (the
`split_inline` decision notes the archive doubled). **Recommendation: `spectidy` replaces `split_inline`,** with
`split_inline` kept as a name for one release, and `specread` is a second. One rewriter with two commands is
smaller, and is the answer if the archive's size matters more than the names.

### transcribe-or-inherit

Whether the scaffold writes `\asdraft` or the full description. **Recommendation: `\asdraft`, with `--expand` for
the items being changed.** The draft-import plan's argument still holds: a transcription is a second copy that
has to follow the draft, whoever typed it. The request reads as wanting the full text, so this is the question
most likely to be answered the other way; a `--transcribe` that expands everything costs nothing once part 1
exists.

### reorder-without-draft

Whether `spectidy` reorders a class body with no draft to copy, into a house order (types, constructors,
destructor, assignment, swap, observers, modifiers). **Recommendation: no**, for the reason in the first section.
Grouping without reordering, writing `\ref` comments over runs the author already has, is the most it should do.

### skeleton-items

In the header backend, whether an item is a definition with an empty body or a detached `\verbatim-itemdecl`.
**Recommendation: `\verbatim-itemdecl`**, which is exact and needs no parse of the declaration. A definition
needs the class's template head and qualifier, which is Clang's knowledge and `specread --insert`'s job.

### first-step

Whether to start with the census (step 1) or with `spectidy` (step 4), which is independent of it and smaller.
**Recommendation: the census.** It is the only step whose size is unknown, and it decides how much of
`specread` is worth building.
