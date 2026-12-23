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

**"Standard synopsis form" is a stereotype, written down twice, and the two disagree.** The first draft of
this plan said the order was editorial and had no reference; the draft says otherwise (see *Background*).
[structure.specifications]/2 gives an order for the descriptions of member functions, the wiki's style
guidelines list the good subclause headings, and the class synopses follow one order 96% of the time. So a
header can be put in that order with no draft to copy, and can be checked against it. Two limits remain. The
stereotype orders *groups*, not the members inside one, so within a group the author's order stands unless a
draft synopsis says otherwise. And the one pair the stereotype does not settle is the commonest, modifiers and
observers. The line between the tools is still better drawn by *input* than by action: `spectidy` takes a
header and nothing else and changes no meaning; `specread` takes a header and a draft and makes the one conform
to the other.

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

## Background: how library wording is written and checked

Read at `steve-downey/draft` 65890fab (2026-11-17, level with upstream `main`) and the upstream wiki, so that the
two tools aim at what the editors check and not at a recollection of it.

**What the Standard says of itself** (`lib-intro.tex`, [description]):

- [structure.specifications]/2 orders the descriptions of a class's member functions: constructors and
  destructor; copying, moving and assignment; comparison operators; modifiers; observers; operators and other
  non-member functions.
- [structure.specifications]/3 defines the elements, in order: *Constraints*, *Mandates*, *Constant When*,
  *Preconditions*, *Hardened preconditions*, *Effects*, *Synchronization*, *Postconditions*, *Result*, *Returns*,
  *Throws*, *Complexity*, *Remarks*, *Error conditions*. Paragraph 4 gives *Equivalent to* its meaning.
  **`\constantwhen` is new and specgen has no kind for it:** `ir::ElementKind` has fourteen kinds and this is
  not one, and `specgen import` 0.69.3 on [bit.cast] warns "`\constantwhen` has no IR kind and is kept as raw
  LaTeX". Seven uses in the library clauses. It wants an issue of its own, ahead of anything here.
- [expos.only.entity], [functions.within.classes] and [objects.within.classes]: exposition-only declarations
  carry `// exposition only`; special members with the defaulted meaning are not described; private members
  are shown only for exposition.

**What the editors' guidelines add** (wiki, *Specification Style Guidelines*):

- Subclause headings and labels: Constructors [*.cons], Assignment [*.assign], Operations [*.ops], Member
  functions [*.members], Observers [*.obs], Modifiers [*.mod], Comparison [*.cmp]; no part of a parent heading
  repeated; no run of subclauses of one function each.
- A synopsis shows declarations only, except typedefs, `= default` and `= delete`, delegating constructors,
  and hidden friends; implicitly generated special members are listed `= default` and not described.
- *decl-specifier* order: `friend`/`typedef`/storage class/`virtual`, `inline`, `constexpr`, `explicit`, then
  the type. `// exposition only` and `// freestanding` on the synopsis declaration only, never an itemdecl.
- A *Let* paragraph goes ahead of the elements, never in *Remarks*. "Equivalent to:" with a colon before a
  statement or block, "Equivalent to `e`." for a `void` expression. No *Requires*.
- An itemdecl need not copy the synopsis line's layout; alignment never spans itemdecls.

**What is checked mechanically** (`tools/check-source.sh`, `element-order.awk`, `check-output.sh`):

- element order per `itemdescr` (the awk script knows eleven elements, and not *Constant When*, *Hardened
  preconditions*, *Result* or *Recommended practice*); an element introducer alone on its line, after a `\pnum`;
- in library declarations: `template<` with no space, not `explicit constexpr`, not `constexpr static`, no
  `using ... = typename`, `) const &` spaced, no parameter name in a deleted special member;
- a class definition under a "Class" heading inside `namespace std`; `\expos` and not the words; code comments
  at a column that is a multiple of four; labels in `[a-z.0-9]`;
- structure: no hanging paragraph, no subclause without a sibling, no reference to its own subclause, no
  "shall", "should" or "may" in a note;
- after the build: no undefined reference or overfull box, every concept name in code marked up, every header,
  concept and grammar term defined.

Nothing checks the order of a class synopsis or of its subclauses.

**What the synopses do.** Over the library clauses at that revision, the `// \ref{...}, title` group comments of
the 115 class synopses that have two or more: among the 22 commonest titles, two titles that occur in one class
occur in the same order 289 times of 302 (95.7%). The order is constructors, destructor, assignment, swap, then
capacity, iterators and element access where a container has them, then observers and modifiers. Seven of the
thirteen exceptions are one pair: modifiers come before observers in 9 classes and after in 7. The Standard's
own paragraph says modifiers first; the wiki lists observers first.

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

`split_inline` grown by two passes, with its contract unchanged: the output compiles under the header's flags, is
a fixed point, and `specgen generate` renders the same wording from it.

- **Split.** As now.
- **Order the definition region.** Every out-of-line member definition, moved or not, goes under the `\rSec`
  section its `\ref` group names, in class-body order. Free functions keep their place relative to their
  section.
- **Order the groups.** The `\ref` groups of a class body, and the sections that follow them, into the
  stereotype order of *Background*. A group moves whole; the members inside it keep the author's order.
  Non-static data members never change order among themselves, since that is initialization order and layout.
  A group whose title the stereotype does not know stays where it is relative to its neighbours.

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
- **Reorder.** The class body into the draft synopsis's order, members within a group included, which the
  stereotype cannot give. The same limit on data members as `spectidy`; a member moved across an access
  specifier takes its access with it; a move that would put a use ahead of its declaration is refused.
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

How the rewriters are invoked. Raised by the user, 2026-12-23: one process that both reads a header's markup
and rewrites the header is the wrong mental model, whatever its options; a tool that behaves by the name it
was run under is worse; perhaps `specgen [options] command [subcommand] [command-options]`.

**Recommendation: one executable, with the rewriters under one command group.**

```text
specgen generate | render | import | dump-decls      as now: these never write a header
specgen header split   <header>                      split_inline, unchanged
specgen header order   <header>                      definition region and groups (spectidy's passes)
specgen header conform <header> --draft <dir>        scaffold, report, --insert, --reorder (specread)
specgen header expand  <header> --draft <dir> <name> an \asdraft into its text
```

What the `split_inline` ruling protected was not the second binary but a property: a run either reads markup
and writes wording, or rewrites source, and the author can tell which from the command line and from every
diagnostic. A command group keeps that if three things hold, and they are the contract of the change. Only a
`header` command writes a header, and no other command ever does. A `header` command builds no IR from
markup and renders nothing; `conform` and `expand` read the *draft's* IR and the header's declarations. And a
diagnostic names its command, `specgen header split: file:line: ...`, so there is no question whose reading of
a comment is meant.

What it buys: one Clang-linked binary in the archive and the wheel where this plan would otherwise make three;
one compile-argument precedence, one LLVM pin and one version stated once. What it costs: the decision record
[split-inline-in-place-namespace](../decisions/split-inline-in-place-namespace.md) is superseded in part and
says so; `split_inline` stays as its own executable for one release and then goes, and is not replaced by a
link or a shim that looks at its name. The existing commands keep their spelling, so no consumer's makefile
and no capture under `examples/cli/` moves; there is no `wording` group for symmetry. The global options are
few (`--version`, `--help`, perhaps a diagnostic format), since `render` and `import` are Clang-free and the
Clang tail belongs to the commands that parse. `tools/specgen/main.cpp` parses its arguments by hand in 2,400
lines; a second level of command is the moment to answer issue #450, and that refactoring is a PR of its own
before the first `header` command lands.

The names `spectidy` and `specread` then name nothing, and go.

### transcribe-or-inherit

Whether the scaffold writes `\asdraft` or the full description. **Recommendation: `\asdraft`, with `--expand` for
the items being changed.** The draft-import plan's argument still holds: a transcription is a second copy that
has to follow the draft, whoever typed it. The request reads as wanting the full text, so this is the question
most likely to be answered the other way; a `--transcribe` that expands everything costs nothing once part 1
exists.

### reorder-without-draft

Whether `spectidy` reorders a class body with no draft to copy. **Recommendation: groups only, in the
stereotype order, and a validator note before a rewriter.** The measurement in *Background* says the order
exists; the first draft of this plan recommended against, and was wrong. The cheap first form is a `--validate`
note, "group *modifiers* precedes *assignment*", which costs no rewriting and shows on the corpus and the acid
test how often the stereotype and a real header disagree. The rewriter follows if the note proves right.

### modifiers-observers

Which of modifiers and observers comes first when no draft decides. [structure.specifications]/2 says
modifiers; the wiki's list and the commoner habit of recent clauses (`optional`, `expected`) say observers; the
draft is 9 to 7. **Recommendation: neither is a finding and neither is moved.** It is the one pair where the
tool would be choosing for the author.

### mirror-the-checks

Whether specgen's validator should report what `check-source.sh` would, on the wording it generates, before
the editors' CI does: *decl-specifier* order, `template<`, the parameter name in a deleted special member,
a subclause without a sibling, a self-reference, "shall" in a note.

**Status:** decided, 2026-12-23. **Decided by:** the project owner. Yes: it is
[#565](https://github.com/steve-downey/specgen/issues/565), independent of both tools.

### skeleton-items

In the header backend, whether an item is a definition with an empty body or a detached `\verbatim-itemdecl`.
**Recommendation: `\verbatim-itemdecl`**, which is exact and needs no parse of the declaration. A definition
needs the class's template head and qualifier, which is Clang's knowledge and `specread --insert`'s job.

### first-step

Whether to start with the census (step 1) or with `spectidy` (step 4), which is independent of it and smaller.
**Recommendation: the census.** It is the only step whose size is unknown, and it decides how much of
`specread` is worth building.
