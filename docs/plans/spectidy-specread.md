<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->
<!-- markdownlint-disable MD013 -->

# Plan: `specgen header`, a header into synopsis form and the draft into a header

**Status:** ACCEPTED in outline, 2026-12-23. Nothing here is implemented. The questions at the end were put to
the project owner that day and each records its ruling. The work began as two tools provisionally named
`spectidy` and `specread`; they are now the commands of one group, `specgen header`, and the file keeps its
name. The first section pushes back on the request as it was made, and is kept as the reasoning.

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

One command group in the one executable (ruling `executables`), on a component that is not Clang's and that
everything else rests on.

### 1. A docblock writer

`ir::ItemDescr` to `//!` text, the inverse of the docblock grammar (design §4), with one law: reading what was
written gives the IR that was written, compared through `without_typesetting`. It is the piece `conform` and
`expand` rest on and the one whose cost is not known. The draft-import log already names what a docblock
cannot say: a list nested in an item, a note that opens a numbered paragraph of its own, a `RawInline`, and the
tie. Each is either added to the grammar or reported as a finding by the writer; none is dropped.

The first deliverable is a census, not a feature (ruling `first-step`): over the library clauses of one draft
revision, the number of descriptions that survive import, write, read, and the reasons the others do not.
That number says how much of the rest is a month and how much a week, and which grammar gaps come first
(issue #449 asks whether the reader and the importer should share one block grammar; this is the measurement
that answers it).

#### The census

Measured on 2026-12-23 with `docblock_census` (`tools/docblock_census/`, built with the tools and not
installed) over the seventeen library clause files of the draft, `support.tex` to `exec.tex`, at
cplusplus/draft commit 65890fab. The importer reads 6,989 descriptions out of them. Each was written with
`docblock_writer::write_description`, read back with the docblock grammar and the lowering, and compared with
what was imported by the wording diff: a description survives when `diff::compare` marks nothing.

| | descriptions | share |
| --- | ---: | ---: |
| read back as the same wording | 4,880 | 69.8% |
| of those, with no exposition-only name left to the front end | 3,759 | 53.8% |
| imported with no raw LaTeX | 5,305 | |
| of those, read back as the same wording | 4,880 | 92.0% |

The first row counts an exposition-only name in a code inline as the front end's: a docblock writes
`val.reset()` and the front end marks `val` from the class the docblock is in (design §4.1), so the mark is not
the markup's to carry. 1,510 descriptions have one, and `conform` has to see that the class declares it.

No description failed without the writer naming a reason, so the count below is the whole of the difference.
A description is in every row it has a construct of.

| what the writer found | descriptions | commonest forms (occurrences) |
| --- | ---: | --- |
| raw LaTeX the importer has no kind for | 1,684 | `\range` 614, a table or other environment 277, `\keyword` 239, `\grammarterm` 234, `\bigoh` 138, `\fmtgrammarterm` 116, `\libheader` and its kin 231, `\defnadj` and `\defnx` 145, `\crange` 67, `\Cpp` 65 |
| a span in a code inline, other than an exposition-only name | 780 | a mathematics variable 2,216, a placeholder 520, a subscript 431, a concept 238, an ordinal 123 |
| mathematics | 477 | `$N$`, `$i$` and the like; always with a span above |
| a paragraph that continues a paragraph | 197 | prose after prose with no paragraph number between |
| a backslash in prose | 143 | the `\\` of a table row the importer kept |
| a list item that holds a block other than code or a list | 128 | a paragraph 118, a note 68, an example 8 |
| a footnote | 93 | |
| a backtick in prose | 59 | the draft's ` ``quoted'' ` words |
| a list item with no text | 5 | |

What closing each would recover, taking them in this order, each row adding to the ones above it:

| gap closed | descriptions recovered | surviving | share |
| --- | ---: | ---: | ---: |
| (none) | | 4,880 | 69.8% |
| raw LaTeX | 810 | 5,690 | 81.4% |
| spans and mathematics in a code inline | 638 | 6,328 | 90.5% |
| a block in a list item | 112 | 6,440 | 92.1% |
| a footnote | 75 | 6,515 | 93.2% |
| a paragraph that continues a paragraph | 123 | 6,638 | 95.0% |
| a backtick in prose | 44 | 6,682 | 95.6% |

What the numbers say about the rest of this plan:

- **The importer's gaps are larger than the grammar's.** A quarter of the descriptions hold LaTeX the importer
  keeps raw, and a dozen macros are most of it. Each needs an inline kind, a docblock spelling and three
  backends, which is draft-import work (docs/plans/draft-import.md) and benefits `--baseline-draft` as much as
  this plan. `\range`, `\crange` and `\countedrange` alone are 697 occurrences.
- **One addition to the grammar covers the second row.** A `\codeblock` already reads the draft's `@...@`
  escapes as spans (issue #406). A code inline that reads them too would carry a placeholder, a concept name
  and the mathematics variables, and would also let a docblock write an exposition-only name outright where
  the class does not declare it.
- **The structural gaps are small and separate**: 112, 75, 123 and 44 descriptions. They are the ones issue
  #449 asks about, and none is urgent.
- **`conform` does not wait for any of this.** It writes `\asdraft` (ruling `transcribe-or-inherit`), which
  needs no writer. It is `expand` that the writer serves, and 70% of descriptions, 92% where the importer reads
  the whole description, is enough to ship it with a finding for the rest.

The clauses differ: `ranges.tex` 626 of 740 (85%) and `time.tex` 491 of 543 (90%), against `meta.tex` 85 of
266 (32%), `algorithms.tex` 105 of 236 and `numerics.tex` 275 of 621 (both 44%), where the mathematics is.

Since the census, by what was closed:

| closed | read back the same | share | with raw LaTeX |
| --- | ---: | ---: | ---: |
| (the census) | 4,880 | 69.8% | 1,684 |
| `\keyword`, a `Keyword` span kind | 4,969 | 71.1% | 1,580 |
| the range macros, a `RangeInline` | 5,125 | 73.3% | 1,343 |
| grammar terms and the other definitions, roles of `TermInline` | 5,224 | 74.7% | 1,207 |
| mathematics in prose and `\bigoh`, a `MathInline` | 5,555 | 79.5% | 841 |
| `\libheader` and its kin, a `HeaderInline` | 5,618 | 80.4% | 762 |
| the `@...@` escapes in a code inline | 5,821 | 83.3% | 762 |
| mathematics in an escape, `@$i$@` | 6,014 | 86.0% | 762 |
| `\exposconcept` in code, an `ExposConcept` span kind | 6,061 | 86.7% | 707 |
| `\Cpp{}`, `\xrefc` and `\supercite`, three more of `PhraseInline` | 6,136 | 87.8% | 605 |
| `\ctype`, `\required`, `\default`, `\returntype`, `\implimits`, `\templalias`, element kinds | 6,186 | 88.5% | 552 |
| `\textit` in prose, an italic role of `TermInline` | 6,198 | 88.7% | 533 |
| the `formula` environment and `\eqref`, a `Formula` block and an `equation` reference | 6,240 | 89.3% | 489 |
| the draft's table environments, a `Table` block (of 6,866, see below) | 6,276 | 91.4% | 325 |

The last row is of 6,866 descriptions, where the others are of 6,989. The importer ended the prose a table is
in at each index entry among the table's rows, so one table outside an `itemdescr` was up to dozens of
descriptions, each with a few raw rows. It takes a table whole now, and the 123 pieces are gone from the count.

With the escapes, the exposition-only names are the markup's to carry and no longer the front end's: 5,818 of
the 5,821 have none left to it, where 3,759 of 4,880 had. Of the 6,227 descriptions the importer keeps no raw
LaTeX in, 5,821 read back the same, 93.5%. A span in a code inline then still failed in 261 descriptions:
mathematics inside code, a variable (602 occurrences), a subscript (205), an ellipsis, which the writer writes
as the draft's listings do, `@$i$@`, and the listing reader took only macros in an escape. It reads
mathematics there now, as the spans it is in a `\tcode`, which is also how `specgen import` now reads the
draft's own listings that have it. With that, 6,014 read back the same, 96.6% of those with no raw LaTeX, and a
span in a code inline fails in 5.

The raw-LaTeX round trip (fifth round, 2026-12-27). `docblock_census --details` now also tallies the
descriptions that do not read back by all the raw LaTeX in each, which is what says what closing one form
recovers. The largest was a `\tcode` holding `\exposconcept`, which the importer read in prose and not in
code: it is an `ExposConcept` span now, in a `\tcode` and in a listing's escape, written back `\exposconcept`
by the draft backend and as an `exposid` by the others. The front end still marks an exposition-only concept
it finds in a header as an `exposid`, so the two differ in a `--baseline-draft` diff where both name one; to
be ruled. What is left, by descriptions that hold only that: a table's rows (`\rowsep`, 89), `\begin{formula}`
with `\eqref` (43), `\xrefc` (39), a `\tcode` with a line break, `\reflexpr` or a character escape (39),
`\supercite` (33), `\Cpp{}` (27), `\ctype` (18), `\textit` (16). Each but the escapes needs an inline kind
and a docblock spelling, which are to be ruled before they are built.

Two things the census does not measure. It compares as the wording diff does, which reads mathematics and code
of one spelling as the same words, so a lost `$N$` shows as a finding and not as a difference. And it reads
item descriptions only: a class's own description and a subclause's free paragraphs are not in the count.

### 2. `specgen header split`

`split_inline`, unchanged, under its new name.

### 3. `specgen header tidy`

`split` and two passes more, with `split_inline`'s contract: the output compiles under the header's flags, is a
fixed point, and `specgen generate` renders the same wording from it. It takes no draft.

- **Split.** As now.
- **Order the definition region.** Every out-of-line member definition, moved or not, goes under the `\rSec`
  section its `\ref` group names, in class-body order. Free functions keep their place relative to their
  section.
- **Order the groups.** The `\ref` groups of a class body, and the sections that follow them, into the
  stereotype order of *Background*. A group moves whole; the members inside it keep the author's order.
  Non-static data members never change order among themselves, since that is initialization order and layout.
  A group whose title the stereotype does not know stays where it is relative to its neighbours.

The order is one table, read by the rewriter and by a `--validate` Note that names a group out of order
(ruling `reorder-without-draft`), so that the two cannot disagree and a change of mind is one edit. The same
refusals as `split_inline` (macros, an `#if` the class is not inside), and one new oracle: the set of
declarations and each record's layout are the same before and after.

### 4. `specgen header conform`

`specgen header conform <header> --draft <dir> [--section <stable>...] [-- <clang args>]`: pairs the draft's
items and synopsis lines with the header's declarations as the differ pairs them (entity names, then how alike
the signatures read; issue #452 asks for that pairing to be exported, and this is the second consumer) and then
writes, in passes that can each be run alone:

- **Scaffold.** The `\ref` groups, the `\rSec` sections, and `//! \asdraft` on each paired declaration that has
  no docblock (ruling `transcribe-or-inherit`). A docblock that is already there is never rewritten.
- **Report.** A draft item with no declaration; a declaration with no draft item, which is the paper's addition
  or the implementation's own and wants `\omit` or `\expos`.
- **Insert**, with `--insert`. A missing declaration is written into the class at the draft's position, and
  its definition after the class under its section, with the body `{ std::unreachable(); }` (ruling
  `stub-body`): every stub compiles, and none can be taken for an implementation. A declaration whose text is
  not C++ (`see below`, *unspecified*, a placeholder) is a `\verbatim-itemdecl` and a finding.
- **Reorder**, with `--reorder`. The class body into the draft synopsis's order, members within a group
  included, which the stereotype cannot give. The same limit on data members as `tidy`; a member moved across
  an access specifier takes its access with it; a move that would put a use ahead of its declaration is
  refused.

Its oracle is the one the request asks for: after `conform`, `generate --baseline-draft` marks only what the
report named, and `--apply-to-draft` writes no edit.

### 5. `specgen header new`

`specgen header new --draft <dir> --section <stable>... -o <header>`: the skeleton of a header that does not
exist yet (rulings `skeleton-items`, `skeleton-how`). It writes the class from the draft's synopsis, parses
that with Clang, and inserts the definitions as `conform --insert` does, so that the template heads and
qualifiers are Clang's and not a second parser's. There is no Clang-free header backend. What the draft's
synopsis needs before it parses (the exposition-only names, the declarations it leaves to other headers) is
this command's own problem and the least known part after the census.

Done, as a first cut. The command writes each class with no member function, in the namespace asked for,
and fills it with the scaffold of part 4: `conform --insert` over a class that has nothing, which takes the
draft's members from the top. What the synopsis needed before it parsed turned out to be three things.

- **The library's names.** The draft is inside `std` and names `nullopt_t` bare. The header is parsed with
  `std` open in its namespace and the standard headers of every name the synopses spell, and each name
  Clang resolved into `std` is then written `std::`; the open `std` is taken out and the headers Clang's
  table of the library gives for the names used are included. No list of names is kept.
- **The class's own types.** The alias declarations of the public parts are written with the class, as
  the members name them. One the draft leaves to the implementation is reported and not written.
- **What is C++ and still does not parse here.** A member that names such a type, or another member that
  was not written (`noexcept(noexcept(x.swap(y)))` where `swap` is `noexcept(see below)`). Clang decides:
  the declarations are written one a line, each line it finds an error on is left out of the next try,
  and what is left out is treated as what is not C++ is, a detached item where the draft describes it and
  a report where it does not.

Measured by hand over the draft at 65890fa: `unexpected`, `optional`, `expected` and `basic_string_view`
are each written and parse; `generate --inherit-draft` on the skeleton of `unexpected` gives the draft's
descriptions of its constructors. Limits: a class whose head is not C++ is not written (`function_ref`); a
name of another class of the draft's that the header does not define is the library's, and is written
`std::`; a synopsis that has no group heading for a member gives it no stub, as in part 4; the include
guard is the file's name; the standard headers tried are those of the names Clang's table knows, so a
name newer than the table fails the parse and nothing is written.

Rulings, 2026-12-26. **Namespace:** `--namespace` is required, with no default (recommended and decided).
**Standard names:** qualified with `std::` by Clang's lookup (recommended and decided; the alternatives
were a `using namespace std;` left in the skeleton, and a report with no parse). **`see below` in a
member:** the rule of `--insert` is kept, a detached item and not a declaration (recommended and decided;
the alternatives were to drop the clause, or to write a placeholder such as `noexcept(/* see below */
false)`). **A class head that is not C++:** reported, and the class not written (recommended and
decided).

Rulings, 2026-12-26, second round. **Report words:** the draft's `see below` is printed, and not the
importer's stand-in for it, in this command's reports and `conform`'s (recommended and decided).
**Include guard:** the namespace's names and then the file's, `BEMAN_EXPECTED_UNEXPECTED_HPP`
(recommended and decided). **A name of another class of the draft's:** written without `std::` (decided
against the recommendation, which was to keep `std::` and report). Which names those are is read as: the
names of the standard header of a class written here, since a header that writes `expected` is written
in place of `<expected>`. That header is not included, each such name is reported, and the header is
checked with all of it qualified, as it does not parse otherwise. **Next:** the acid test.

Rulings, 2026-12-26, third round. **Which names are left bare:** those of the same standard header, but
not the library's tags, an empty class that is no template or an object of one (`nullopt_t`, `nullopt`,
`unexpect_t`, `unexpect`), which stay `std::` so that the header's class is called with the library's
(decided over leaving every name of the header bare, and over only classes that have a synopsis). **The
report of one:** names the header and the class written of it (recommended and decided). **A skeleton
that does not compile for them:** written, with status 1 (recommended and decided). **The acid test's
headers:** the corpus's `optional`, beman.optional, and a round trip of `header new`; not `expected`,
which is unfinished.

Rulings, 2026-12-26, fourth round, after the acid test's first pass.

**One header for one item of the draft's.** The ruling "one header per item per draft item" was first read
as one docblock item of the header's for one item of the draft's, and built as that (step 8, `join_items`);
the user kept that. What was meant is files: `header new` writes one header file for each class template,
with its specializations and the tag types of the same synopsis in that file. For [expected] that is a
file for `unexpected` and one for `expected`; for [optional], one file.

- **How the files are given:** with more than one class, `-o` names a directory and each file is
  `<class>.hpp`; with one class `-o <file>` is as before; `-o -` stays one stream.
- **A class that is not one asked for** (`bad_expected_access` and its specialization in [expected]): a
  file for each class a `--section` names, and everything else the subclauses hold in the first file.
- **A class of another file's:** the headers form a directed acyclic graph (the user, in a message of his
  own: "The headers should form a DAG, potentially each being a module exported through a larger
  module"). Read with the answer given just before it, which was a forward declaration and a report: a
  file includes the file of a class it uses where that makes no cycle, and where it would, the class is
  declared forward and the cycle reported. This reading is to be confirmed; a module for each header is
  not built.

Done, as read here and to be confirmed with the two readings above. Each `--section` is a header: it
holds the classes of its subclause that no narrower `--section` has, a specialization going where its
class template is, and is named for the class its stable name ends in, or its first. So
`--section expected.unexpected --section expected` writes `unexpected.hpp` and `expected.hpp`, the
second with `bad_expected_access`, which is "everything else in the header of the synopsis's tags" read
as the header of the section that holds it, and not as the first file given. Each header is first written
with the other headers' class templates declared above it, so that it parses alone; then a declaration
becomes an `#include` of the sibling where the header names the class, in the order given, unless the
sibling already reaches this header, when the declaration stays and the pair is reported. The headers
are parsed once more as they stand in the directory. Both headers of [expected] generate the draft's
wording with no error. Not built then: a class derived from a class of another header, which does not
parse with a declaration alone; an include prefix (`<beman/expected/unexpected.hpp>`); modules. The
first two are built since, by the fifth round's rulings below.

Rulings, 2026-12-27, fifth round, after the stack was merged and `main` brought in.

- **Which header a class is in:** the narrowest section's, as built (decided).
- **The headers are a DAG, and modules now:** separate modules, re-exported (`export module
  beman.expected.unexpected;`, and `beman.expected` with `export import` of each); a unit wraps its
  header, included in the global module fragment, with `export using` of what it declares; written
  with `--modules` only; two headers that would include each other are one unit, reported. Built:
  a unit is the file `<module>.cppm` in the directory, `beman.expected.unexpected.cppm`, so that the
  one for the namespace, `beman.expected.cppm`, cannot have a header's unit's name; it imports the
  units of the headers its header includes, and exports each class by a using-declaration in an
  exported namespace block. Clang parses each without its imports; the units of a made-up pair, and
  a file that imports the namespace's module, were compiled with GCC 16 (`-fmodules`) once, by hand.
  Signed off in the sixth round, but for the name of a unit of several headers.
- **How a sibling is included:** by its path under the namespace's names,
  `<beman/expected/unexpected.hpp>`, an option overriding it. Built: `--include-prefix <dir>`, and an
  empty one for the quoted file name. The files stay in the one directory, so the last parse of each
  finds the others through a directory made for it and removed, which holds the output directory
  under that path.
- **A base class in another header:** its header is always included, never the class declared. Built:
  the headers are written base classes' first, and one derived from another's class is parsed with
  that header included (`-include`), as a declaration is not enough to derive from.
- **`\impdefx` in a report:** said as the draft prints it. Built: a declaration with
  `@\impdefx{...}@` in it "holds `implementation-defined` in the draft, so it is not written", and is
  not tried in the class.
- **`expand` and the hints for line breaks:** dropped without a report, as now (decided).
- **`basic_mask` run** (2026-12-27): `header new --section simd.mask.class` first wrote nothing, for
  a reason that is not the mixed item: `size_t` in a template head was found in the global
  namespace, where a header of the C library's declares it, so it was not given `std::` and did not
  parse once `std` was closed. A name the C library declares globally and `std` has is now `std`'s
  here, with its header. The header is then written (115 lines), `generate --inherit-draft` has no
  error over it, and the unary operators are one detached item of four declarations, `operator!`
  declared in the class with no stub.
- **Before `main`:** the base class across headers (done), `basic_mask`'s mixed item run (done), and
  `conform --reorder` across access specifiers (done: `move_to_access` runs before the ordering, and
  takes a member to the end of the first part of the class with the draft's access; no part is
  written for it, so a member whose access the class has no part of is reported and stays; the
  sixth round has the part written). **The version:** minor, 0.70.0, when it lands.
  **Meanwhile:** the raw-LaTeX round trip.

Rulings, 2026-12-27, sixth round, with the landing proposed (#635, a draft) and not to be merged until
the commands have been tried.

- **A part the class lacks is written** (against what was built, which reported the member and left
  it): `conform --reorder` writes the `protected:` or other part where the draft's synopsis has it,
  under the first part of the nearest access before it there that the class has, or above them all;
  members with no specifier over them then get the one that says what they were. Built.
- **Module units:** the file names stand, `<module>.cppm`. A unit of headers that name each other's
  classes is named for each of them, `beman.cyc.a_b` (against what was built, the first's name); the
  line that reports it stands. Built.
- **An exposition-only concept:** the front end marks a use of one in a header as the importer now
  does, an `ExposConcept` span, so that the draft backend writes `\exposconcept`.
- **Raw LaTeX, all of it, a docblock writing each as the draft's own macro:** `\xrefc`, `\supercite`
  and `\Cpp{}`; `\textit` and `\ctype`; formulas; tables.
- **The landing waits** for the commands to be tried; work goes on on `header-commands`.

**Other rulings of the round.** A specialization is named with its template arguments in every line of
`conform`'s report (`function_ref<R(ArgTypes...)>:`; decided as built). An enclosing section's header is
written once and not before each class's sections (decided against what was built; it changes `conform`
on a header of several classes too). `split_inline`, the executable, is removed on `header-commands`
and not a release later (this replaces the ruling under *executables*). The report words of `header new`
(a class head with a placeholder), `header expand` (one line an item) and `header conform` ("is in no
group of the draft") are signed off as printed. An item of the draft's with one declaration in C++ and
another not is one detached item: all its declarations in one `\verbatim-itemdecl`, the ones in C++
still declared in the class and given no stub (recommended and decided). **The version, and `main`:**
not decided; the branch is prepared as if to land, and is not landed until the user has tried the
commands. **Order:** the files, the section header once, `split_inline` removed, then the proposal for
`main`.

Rulings, 2026-12-27, seventh round.

- **Tables:** one general table block in the IR: the environment name, the caption, the label and the column
  spec, kept as written, a header row, and rows of cells. Every table environment reads into it, the clause
  summary tables (`libsumtab`) included.
- **Table rows in a docblock:** the existing `\column`, `\row` and `\cell` tags, extended to any number of
  columns. `\table{environment}{caption}{label}` opens the table and `\endtable` closes it.
- **Element order:** the order of [structure.specifications] is left as it is. The six other labels follow
  *Recommended practice*, in the order *Type*, *Alias template*, *Implementation limits*, *Required behavior*,
  *Return type*, *Default behavior*.
- **A citation:** `\supercite{key}` prints as `[key]` in Markdown and in org's HTML, as built.
- **A formula in a docblock:** `\formula{label}`, the TeX on the following lines, then `\endformula`, as
  built.
- **Working method:** the cycle of edit, test and confirm is dispatched to an agent on a smaller model.
  Planning stays in the main session.

### 6. `specgen header expand`

`specgen header expand <header> --draft <dir> <stable-or-name>...` replaces an `\asdraft` with the description
it stood for, through part 1, for the items a paper is about to change.

Done, as a first cut. The front end records where it read each item's docblock (`SpecItem::descr_origin`);
the command resolves the marked items against the draft as `generate --inherit-draft` does, with what the
header derives set aside so that the description is the draft's alone, and writes it over the `\asdraft` line.
On the scaffolded `function_ref`, `generate` on the expanded header and `generate --inherit-draft` on the
scaffold give the same wording but for the typesetting a docblock cannot say, which is reported: an
exposition-only name the header does not declare, and a placeholder inside inline code (30 losses over six
items). That is the census's largest remaining row, a backticked span that cannot read the draft's `@...@`
escapes, and closing it is what makes `expand` exact. Limits: a docblock with markup of its own is left; the
class's own description and `\asdraft-synopsis` are not expanded.

Done since: a backticked span reads the draft's `@...@` escapes and the writer writes a span in one. The six
items of the scaffolded `function_ref` then expand with nothing reported, `generate` on the result differs
from `generate --inherit-draft` on the scaffold only in the draft's line-break hints, and every description of
the eight corpus slices reads back the same (14 of 14 in [func.wrap.ref], from 6). The census over the library
clauses, rerun, is in part 1: 83.3%, from 80.4%.

Ruled 2026-12-26: one report line an item, listing what was lost; an item that cannot be written exactly is
written as the nearest thing and reported; a docblock with markup of its own stays left; and the inline-code
escapes are next, before `header new`.

### 7. Later: bodies from the wording

Not at first (project owner, 2026-12-23), but to be designed for: where the Standard says enough, an inserted
definition can have a body and not `std::unreachable()`. Two elements say enough by themselves. *Effects:
Equivalent to* is code by definition ([structure.specifications]/4), and a *Returns* that is one expression and
a full stop is `return E;`. Roughly, with a regular expression over the library clauses at 65890fab and not
the importer: of 5,527 descriptions, 1,214 have an *Equivalent to* and 1,112 a single-expression *Returns*, and
about 1,950 give the whole body one way or the other, a third of the library.

This is the inverse of two derivations specgen already has. `\effects-equiv` and `\returns-expr` read a body
into those elements, so the law is a round trip again: the body written from the draft's element, read back by
the marker, gives the element. Where that holds, the inserted definition can carry `\effects-equiv` in place of
`\asdraft` for that element, and the wording is then derived from code that came from the wording, which is the
state a paper wants to start from. The draft-import plan found the round trip fails on phrasing more often
than it holds (`std::move` against `move`, one code block against *Effects* then *Returns*), so the marker is
switched only where the comparison passes, and `\asdraft` stays otherwise; the body is useful either way.

What stops a body being written, each a refusal that leaves the stub:

- a name the code does not have: a *Let* binding (`VT`), a placeholder, *see below*, mathematics;
- an exposition-only name with no member of the header to stand for it. This makes the mapping from the
  draft's exposition names to the header's identifiers a question to answer before this part, not after it;
- a *Returns* in prose, or beside an *Effects* that is prose;
- per [structure.specifications]/4, a *Returns* beside an *Equivalent to* replaces the code's own `return`,
  and a *Throws*, *Postconditions* or *Complexity* supersedes the code's; the first is a rewrite of the body,
  the others leave it alone and stay wording;
- a body that does not compile. `conform` re-parses what it writes, as `split_inline` does, and a definition
  whose body adds an error goes back to the stub with a finding that says which.

*Constraints* and *Mandates* are not written as `requires` and `static_assert` here. The drift validator
already compares them with the code in both directions, and writing them from prose is the heuristic this
plan declined in its first section. The project owner agreed on 2026-12-23: it is not a mechanical tool's job,
and a tool would do it well enough to be dangerous.

That is also where this part stops. A body the Standard gives in prose is written by the author, with an agent
if they like, and the tool's share is to leave that work well set up: the stub compiles, `header expand` puts
the description above it as text, and `--validate` afterwards compares what was written with the wording. The
stub's `std::unreachable()` is the list of what is left.

## Steps

Each is a PR that ends green. A command's first ship is a minor version.

1. The docblock writer as a component, its round-trip property test over `tests/corpus/standard-slices/`, and
   the census over the library clauses recorded in this plan.
2. The gaps the census ranks first (*The census*, in part 1): the importer's raw macros, then the draft's
   escapes in a code inline. The structural ones follow when something needs them.
3. `tools/specgen/main.cpp` takes a second level of command (issue #450). `specgen header split` is
   `split_inline`'s planner under it; the `split_inline` executable stays for one release.
   Done: the driver is a table of commands with a file each, `header` is a row whose command has a table
   of its own, and `split_inline::run_command` is the one function both executables call. The command's
   options are one table (`foundation/option_table.hpp`) that the scan and the usage text both read; the
   later `header` commands declare theirs the same way, and `generate`'s chain is left to #450.
4. `header tidy`: the definition-region pass, the group table, the `--validate` Note, cases beside
   `tests/split_inline/`, the layout oracle.
   Done so far: the table and the Note (`synopsis_order`), and `tidy` ordering the groups of a class body
   (`split_inline/group_order`). A group runs to the next heading, so what follows the last group of a run
   (a nested class, the data members) travels with it. And the definition region
   (`split_inline/definition_order`): each run of out-of-line member definitions in the order of their
   declarations, a section header or anything else ending a run. And the sections
   (`split_inline/section_order`): a definition under another section than the one its `\ref` group names
   goes to its own, which is written after the last when the class has sections and none for that group,
   and the sections go into the order of the class's groups, a
   section no group names travelling with the one above it. And the oracle (`split_inline/shape`): the classes
   of the header with their bases and data members in order, and its functions with their types, are the
   same before and after, or nothing is written. A class with no section at all gets none: `split --move-comments` is what
   starts them. That is the whole of this step.

   The Note's wording and the three group behaviours (a group runs to the next heading, a group of an
   unknown title travels with the one above it, no group crosses an access specifier) were signed off on
   2026-12-25.
5. `header conform` scaffold and report; then `--insert`; then `--reorder`. One PR each.
   Done so far: the report, on its own and ahead of the scaffold (`tools/specgen/conform.cpp`). The front
   end already extracts a class's synopsis from its declarations, with no markup, and `synopsis_check`
   already compares a synopsis with one: the report is those two with the draft's synopsis of the class of
   the same name between them. It pairs members only; a draft item with no declaration that is not a class
   member (a free function, a deduction guide outside the synopsis's block) is not reported yet. Its
   wording was signed off as printed on 2026-12-25. Issue #452 is settled ahead of it: one pairing
   component, one code tokenizer, one claimer.

   Two rulings for the scaffold, of the same day. Where a header's members of one of the draft's groups
   are not together, the heading goes above the first run of them, and a member of the group found
   elsewhere is reported and left where it is: moving members is `--reorder`. And `//! \asdraft` goes on
   a member's out-of-line definition, under its `\rSec` section; a member with none is reported as
   wanting `header split` or `--insert` first, and nothing is written inside the class.

   Done of the scaffold: the group headings (`split_inline/group_headings`), written with `-o` or
   `--in-place`. A class's member functions are read from its own text as the synopsis check reads a
   synopsis, paired with the draft's, and headed by the draft's groups under the first ruling. And
   `//! \asdraft` (`split_inline/draft_marks`) under the second: a member is described when the draft's
   declaration it pairs with pairs in turn with an item of the subclauses the synopsis's groups name. The
   `\rSec` sections are not written by `conform`: `header tidy` places a definition under the section of its
   group once the headings are there, and writes the section when the class has others. A class with no
   section at all gets none from either command yet.

   Rulings of 2026-12-26. Anything reported makes the exit status 1, though the header is written. A
   heading the class has is the author's, and its members are taken to be under it. The three-way rule for
   where `--insert` writes is right as built. A member defaulted or deleted in the class takes `//! \asdraft`
   on its declaration there, the one exception to writing nothing in a class, and is not reported. The
   report of a declaration that is not C++ names what it holds. The report wording is signed off with those
   two changes. And a class with no section is to get its sections from `tidy`; see the finding below.

   A finding against that last ruling: `generate --inherit-draft` pairs an `\asdraft` item inside the
   baseline's section of the same stable name, found from the document's top down, so a marker works only
   under `\rSec` headers nested as the draft's are, the enclosing subclause included
   (`\rSec3[func.wrap.ref]` over `\rSec4[func.wrap.ref.ctor]`). `tidy` has no draft to take the nesting
   from. Open again.

   Ruled the same day: `conform` writes the sections. After the class, the enclosing subclause's header
   and one `// \rSecN[stable]{Title}` for each of the draft's groups, at the draft's depths, with each
   marked definition under its section; `tidy` keeps ordering them. And a stub that `--insert` writes goes
   at the end of the section of its member's group, with `//! \asdraft`.

   Ruled 2026-12-26: a member the header declares and the draft lacks is reported and never marked `\omit`;
   the sections report's wording stands as printed; a definition of the author's whose body is exactly the
   stub's may move out with the stubs; next is `\verbatim-itemdecl` for the declarations that are not C++.

   Ruled 2026-12-26: the detached item's report names the section the header lacks, and the reorder report
   the data member; among reordered members a blank line stands between groups and nowhere else; PRs into
   `header-commands` are merged when their CI is green; next is `header expand`.

   Done, as a first cut: `--reorder` (`split_inline/member_order`). The member functions between two access
   specifiers into the draft synopsis's order, each with its comment; the class's own members with the one
   above; headings above the first of each group. A member across an access specifier came later
   (fifth round). A use put
   ahead of its declaration is caught only by the result not parsing, which writes nothing.

   Done: the detached items. A described declaration that is not C++ (`cv T*`, `noexcept(noex)`) is
   written in its group's section, at its place in the draft's order, as `//! \asdraft` over `//! \verbatim-itemdecl` and the
   declaration of the draft's item (`verbatim_items`, `place_undeclared`), and no longer reported; one whose
   group has no section is. Left: `--reorder`.

   Done: the stubs. `--insert` writes a described member into the class as a definition with the stub's
   body under `//! \asdraft`, and the split rewrite (`Options::only_body`) then moves those and nothing of
   the author's out, each under its group's section. A member the draft declares and does not describe is
   written as a declaration only. `#include <utility>` goes in where the header lacks it.

   Done: the sections (`split_inline/draft_sections`), for a class with none of them. A scaffolded header
   then goes through `generate --inherit-draft`, checked by hand on [func.wrap.ref]. What still fails there
   is the header's own: a member the draft lacks, undocumented after a marked one, joins that one's item.

   Done of `--insert`: the declarations (`split_inline/insert_members`), the draft's public member functions
   a class lacks, at the draft's place and formatted as `split` formats what it writes. To come: the stub
   definitions after the class (ruling `stub-body`), and `\verbatim-itemdecl` for a declaration that is not
   C++, which is only reported for now.
6. `header expand`; then `header new`.
7. Bodies from the wording (part 7), after the exposition-name mapping is settled. Not scheduled.
8. The acid test (docs/acid-test.md) rerun with the commands in place of its hand stages, as the acceptance
   test. `split_inline` is removed.

   First pass, 2026-12-26, over the corpus's `spec_optional.hpp`, beman.optional at 1023211, and a round
   trip of `header new` for `optional` (`new`, `tidy`, `conform`, `expand --all`, `generate
   --inherit-draft`). What it found:

   - **An item of the draft's with several declarations.** The draft describes `operator->() const` and
     `operator->()` once, and `generate --inherit-draft` pairs item with item, so two definitions marked
     apart are two items and the second pairs with nothing, or with another's: twelve errors in the
     skeleton of `optional`. Ruled 2026-12-26: the scaffold writes one item of the header's for one of
     the draft's (over `generate` joining the items that pair with one). Done: the definitions of one
     item's declarations go together, in the item's order, under one marker (`join_items`); the
     declarations of one item that are not C++ are one detached item; and `tidy` moves a definition with
     nothing above it with the documented one it follows. The round trip of `optional` then has no error,
     before `tidy` and after. Not done: an item with one declaration written as a stub and another
     detached is still two items; none was met. Done since, by the fourth round's ruling: such an item
     is detached whole, its C++ declarations in the class with neither stub nor marker, and the marking
     pass does not ask a definition of them where the header has a detached item. A search of the draft's
     items by their text finds 25 such, nearly all of free functions (the mathematical special functions,
     `visit`, the comparisons of `basic_string`); the one of a class's members is the unary operators of
     `basic_mask` ([simd.mask.unary]). That class has not been run, so a unit test and a class made up
     for the purpose are what the rule has been run on: the skeleton of that class generates the draft's
     wording with no error.
   - **`conform` pairs a class with a synopsis by name.** beman.optional defines `optional<T>` and
     `optional<T&>`, both compared with the one synopsis the draft was asked for; about half of the 59
     lines of its report are of that. Done: a class is the draft's of the same name and the same template
     arguments in its head, in the report and in every pass of the scaffold, and the report names a
     specialization with them (`optional<T&>`). A head of the draft's that holds a placeholder
     (`function_ref<R(ArgTypes...) cv noexcept(noex)>`) is of each specialization of the name that has no
     synopsis of its own. The report of beman.optional is 26 lines.
   - **A deduction guide is paired as a member.** `template<class T> optional(T) -> optional<T>` is
     reported as differing in `constexpr`, `= default` and `= delete`. Done: the synopsis check pairs a
     guide with a guide alone, so the one the header lacks is reported as that.
   - **`header new` over the whole of [expected]** wrote nothing: `bad_expected_access<void>` is an
     explicit specialization, and the primary template names it as its base. Done, and what stood behind
     it: a class goes after the classes written here that it derives from, and a name with a
     specialization is declared first; a class whose synopsis has no groups has the subclause it is in
     as its one section, written once its stubs are out of the class; a section a definition is moved
     into ends at the next class, so a class's stubs stay above the class after it; and the importer
     names a specialization's constructor and destructor by the class (`\indexlibraryctor{expected<void>}`
     is `expected`), as a header's declarations are named, so that they pair. The round trip of the
     whole of [expected] then has no error, before `tidy` and after.
   - Done, by the fourth round's ruling: a subclause that encloses several classes' subclauses is headed
     once, above the first class's sections, and not before each (`\rSec1[expected]` stood four times in
     the skeleton of [expected]). No stored case moved: none had two classes under a subclause it was
     asked for whole, which a unit test now has.
   - As designed: `split` and `tidy` refuse one definition of beman.optional's partial specialization and
     move the rest; `conform --insert` writes nothing into the corpus header, which declares its own
     stand-ins inside `std`; `expand` has nothing to expand in a header with no `\asdraft`.

   **Run again as acceptance, 2026-12-27**, after the fourth round's work (the executable removed, the
   enclosing section headed once, mixed items detached whole, a header for each section):

   - `header new` for [optional.optional], the whole of [expected] and [string.view.template], then
     `generate --inherit-draft`, `tidy` and `generate --inherit-draft` once more: no error in any of the
     six generations. `tidy` changes the skeleton of `optional` and leaves the other two as they are.
   - `--section expected.unexpected --section expected -o <dir>` writes `unexpected.hpp` and
     `expected.hpp`, the second including the first; each generates with no error.
   - `split`, `tidy` and `conform` over the corpus's `spec_optional.hpp` and over beman.optional's
     `optional.hpp` report what they reported before: 44 lines of `conform` for the corpus header, 26 for
     beman.optional, 28 with `-o`, and the one definition of the partial specialization refused.
   - `expand --all` over the skeleton of `optional` reports nothing, and the header generates with no
     error. Its wording differs from the inherited wording in four lines, each a hint to the typesetter
     about where a line may break (`\-` in `op\-erator*()`, `\brk{}` in `std::forward<Args>(args\brk{})...`),
     which a docblock does not say and `expand` drops without a report. Not fixed: whether such a hint is
     a loss to report is the owner's to say.
   - Seen and not fixed: a report of `header new` for `basic_string_view` quotes the draft's markup,
     `` `using const_iterator = @\impdefx{type of \tcode{basic_string_view::const_iterator}}@` ``, where the
     others say `implementation-defined`.

Issues [#566](https://github.com/steve-downey/specgen/issues/566) (*Constant When*) and
[#565](https://github.com/steve-downey/specgen/issues/565) (the editors' checks) are independent of these steps.
The first should land before step 1's census, which would otherwise count its seven descriptions as failures.

## Questions and rulings

Each was asked with the recommendation shown and decided on 2026-12-23 by the project owner.

### tool-boundary

Whether the line between the commands is by input or by action. **Recommended and decided: by input.** `tidy`
needs no draft and promises that it changes no meaning; `conform`, `new` and `expand` are told what the
Standard says.

### executables

How the rewriters are invoked. Raised by the user, 2026-12-23: one process that both reads a header's markup
and rewrites the header is the wrong mental model, whatever its options; a tool that behaves by the name it
was run under is worse; perhaps `specgen [options] command [subcommand] [command-options]`.

**Recommendation: one executable, with the rewriters under one command group.**

```text
specgen generate | render | import | dump-decls      as now: these never write a header
specgen header split   <header>                      split_inline, unchanged
specgen header tidy    <header>                      definition region and groups (spectidy's passes)
specgen header conform <header> --draft <dir>        scaffold, report, --insert, --reorder (specread)
specgen header expand  <header> --draft <dir> <name> an \asdraft into its text
specgen header new     --draft <dir> --section <s>   a skeleton header from the draft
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

**Status:** decided as recommended, with `tidy` for the command first written `order`. `split_inline` stays as
its own executable for one release.

### transcribe-or-inherit

Whether the scaffold writes `\asdraft` or the full description. **Recommended and decided: `\asdraft`, with
`expand` for the items being changed.** The draft-import plan's argument holds: a transcription is a second
copy that has to follow the draft, whoever typed it.

### reorder-without-draft

Whether `tidy` reorders a class body with no draft to copy. Recommended: a validator Note first and the
rewriter after it had been tried. **Decided: the Note and the rewriter together**, groups only. The first draft
of this plan recommended against any reordering, and was wrong; the measurement in *Background* says the order
exists.

### modifiers-observers

Which of modifiers and observers comes first when no draft decides. Recommended: leave the pair alone.
**Decided: modifiers first, provisionally**, as [structure.specifications]/2 says. The project owner has put
the question of the ordering to the draft's editors; the answer may change this row of the table, and nothing
else depends on it.

### group-table

What `tidy`'s one table holds (asked 2026-12-24, with a trial of a first cut against the draft's own 114
class synopses that have two or more `\ref` groups). **Decided:** ten ranks, in this order, each matched by a
short list of the titles the draft uses for it.

| rank | titles |
| --- | --- |
| 1 | constructors, constructor, construct/copy/destroy, construct/copy, constructors and destructor, constructor and destructor, constructor/destructor, construction and destruction, constructors with allocators |
| 2 | destructor |
| 3 | assignment, assignment and swap |
| 4 | swap |
| 5 | iterators, iterator support |
| 6 | capacity |
| 7 | element access, data access |
| 8 | modifiers |
| 9 | observers, observer |
| 10 | comparisons, comparison, equality operators, relational operators |

- **Comparisons last**, as the synopses have them (`expected`, `indirect`, `stacktrace_entry`), and not after
  assignment as [structure.specifications]/2 says. Recommended and decided.
- **Swap after assignment**, as `optional` and `expected`, and not after the modifiers as `variant`,
  `indirect`, `polymorphic` and `basic_regex`. Recommended and decided.
- **Modifiers before observers stays**, with the consequence shown: the synopses of `optional`, `expected`,
  `unique_ptr` and four more are then out of order by this table, and a header that follows them is noted and
  rewritten. Still provisional on the editors' answer (ruling `modifiers-observers`).
- **Known titles only.** A group whose title is in no row (`members`, `member functions`, `monadic
  operations`, `invocation`: about half of the draft's groups) keeps its place relative to its neighbours.
  Recommended and decided.

Against the draft's synopses the table as decided reorders 14 of 114 classes; five of those are the
modifiers and observers pair alone.

### mirror-the-checks

Whether specgen's validator should report what `check-source.sh` would, on the wording it generates.
**Decided: yes**, as [#565](https://github.com/steve-downey/specgen/issues/565). Two of that issue's own
questions were decided with it: a finding is a **Warning** (recommended: a Note), and the LaTeX backend's layout
is tested by a pinned copy of the editors' scripts in the tree, run over the LaTeX goldens.

### skeleton-items, skeleton-how

How a skeleton writes a draft item. Recommended: a detached `\verbatim-itemdecl`, from a Clang-free backend.
**Decided: definitions**, which need the class's template head and qualifier and so need Clang; hence
`specgen header new`, a Clang command over the draft's synopsis, and no header backend.

### stub-body

What the body of an inserted definition is. Recommended: no definition where a declaration can carry the
marker. **Decided: `{ std::unreachable(); }`.**

### first-step

Where the work starts. **Recommended and decided: the census** of step 1. It is the only step whose size is
unknown.

### mathematics

How mathematics in prose is read, written and printed; the importer keeps it as raw LaTeX today. **Decided:**

- A `MathInline` holding the draft's LaTeX, for what is raw today. A lone variable, a subscript and an ordinal
  stay the code with mathematics spans they already are, so no golden of theirs moves.
- LaTeX writes it as written. mpark writes pandoc mathematics, `$...$`, and org `\(...\)`.
- `\bigoh{...}` is mathematics too. LaTeX writes the macro; mpark and org expand it to `\mathcal{O}(...)`.
- The draft's own macros inside a formula are rewritten for mpark and org from a short list (`\tcode{x}` to
  `\mathtt{x}`, `\bigoh`, `\placeholder`). A formula holding a macro outside the list stays raw, with the
  warning.
- A docblock writes `$...$`, as the draft does, and a literal dollar sign is `\$`. The corpus and the examples
  are checked for a bare one before the reading is switched on.

### header-names

How `\libheader{x}` and its kin are read; raw today. **Decided:** code, `<x>`, with a span that says which
macro it was, so LaTeX writes the macro back. For the forms that link to the header's synopsis
(`\libheaderref`, `\libheaderrefx`), mpark and org print the code followed by the reference a `\iref` to that
synopsis gives, as the draft prints a section number after the name.

### macro-order

**Decided:** the `\constantwhen` corpus header, then mathematics, then the header names; step 3 after them.
