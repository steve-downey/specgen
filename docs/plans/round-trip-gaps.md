# Round-trip gaps, and the loose ends of the header commands

Status: planned 2026-12-28. Continues `docs/plans/spectidy-specread.md` (part 6,
`specgen header expand`) on the `header-commands` feature branch. Each step
below is one pull request into that branch, done by an agent from this plan
and reviewed before it merges; planning and review stay with the session that
wrote this.

## Background

`specgen header expand` writes the draft's description of an item into a
header as a docblock. What a docblock cannot say is lost and reported, so the
measure of `expand` is the census: every item description of 17 library
clauses is imported, written as a docblock, read back and compared.

After the general table block: **6,276 of 6,866 descriptions (91.4%) read back
as written.** The 590 that do not have one or more of these reasons:

| Reason | Descriptions | Step |
|---|---|---|
| Raw LaTeX the importer kept | 325 | A5 to A9 |
| A list item holds a block the writer cannot place | 128 | A2 |
| A footnote | 101 | A1 |
| A paragraph continues a paragraph | 91 | A3 |
| A backtick in prose | 56 | A4 |
| A backslash in prose | 12 | A4 |
| A span in inline code | 5 (45 occurrences) | A6 |

The raw LaTeX left, by the descriptions each form is in: `\tcode` 72,
`\begin{ncbnf}` 56, `\begin{itemdescr}` 26 (with `\mandates`, `\effects`,
`\returns`, `\expects` and the rest, about 20 each), `\state` 25, `\unicode`
17, `\begin{tailnote}` 17, `\verb` 16, `\defnoldconcept` 15, `\logop` 13,
`\ucode` 12, `\indextext` 12, `\newoldconcept` 11, `\regrammarterm` 10,
`\begin{outputblock}` 10, `\exposconceptx` 10, `\begin{footnote}` 10, `\mbox`
9, `\locgrammarterm` 8, `\begin{ncrebnf}` 7, and a tail of five or six each.

Two rules hold for every step:

- **A docblock writes a thing as the draft's own macro** where the draft has
  one (`\keyword{}`, `\range{}{}`, `\Cpp{}`, `\formula{}`), and otherwise in
  the reader's existing style. A new spelling is a first cut for the owner's
  sign-off, listed in the pull request.
- **Whole or raw.** A construct either round-trips or stays raw LaTeX with
  its finding; it is never half-read.

## Part A: round-trip gaps

Ordered by descriptions gained for the work, the self-contained ones first.

### A1. Footnotes

`ir::FootnoteInline` exists and every backend writes it; the docblock writer
reports it and flattens it. Give a docblock the draft's own form,
`\footnote{...}` inline, with balanced braces and the inlines a paragraph may
hold inside it. The importer keeps `\begin{footnote}...\end{footnote}` (the
environment form, 10 descriptions) raw: read it as the same inline.
Acceptance: the `footnote` finding is gone from the census and
`\begin{footnote}` from its raw list.

### A2. Blocks under a list item

A code block, a formula or a list indented past an `\item` is already that
item's. The writer cannot place the rest: a further paragraph (118
occurrences), a note (68), an example (8), a table, an equivalent-to. Extend
the same rule to every block kind: indented past the `\item`, it is the
item's. That is the grammar's `ItemBlock`, the reader's indentation rule, the
writer's `ItemBlockWriter`, and lowering. A paragraph under an item needs a
way to say it is a second paragraph and not the item's own text running on:
decide it together with A3's form, since it is the same question.
Acceptance: `list item holds a block` is gone from the census; a table in a
list item (which the table step left raw for this reason) reads as a table.

### A3. A paragraph that continues a paragraph

The draft breaks a numbered paragraph into several without a new `\pnum`;
the IR has it (`BodyParagraph::continuation`), and a docblock has no way to
write the second one. First cut: a tag line `\par` on its own between the
two, which is the draft's own macro for it. One blank decorated line keeps
its present meaning. Acceptance: the finding is gone from the census.

### A4. Text a docblock takes for markup

- A backtick in prose is the draft's quotation marks, ` ``time of day'' `.
  Read the pair as a quoted inline (or keep the characters and give the
  docblock an escape, `` \` ``, as it has `\$`): choose by what the backends
  need, and say which.
- A backslash in prose is a macro the importer let through as text: `\\` (a
  forced line break, dropped silently as the other break hints are by the
  ruling of the fifth round), `\[ ... \]` (displayed mathematics: a
  `Formula` without a label), `\@` (spacing, dropped).

Acceptance: both findings are gone from the census but for cases listed in
the report.

### A5. Small inline forms

Each as the draft's own macro, with the kind it already resembles:

- Fixed-form inlines: `\state{e}{i}`, `\logop{and}`, `\unicode{1f921}{clown
  face}`, `\ucode{4dc0}`, `\mname{...}`, `\textbf{...}`, `\ldots`,
  `\mbox{...}`, `\verb|...|`.
- Names with an index form: `\defnx`, `\defnadjx`, `\exposconceptx`, which
  are the terms and concepts the importer reads, with a second argument for
  the index.
- Old concepts and grammar terms: `\defnoldconcept`, `\newoldconcept`,
  `\oldconceptname`, `\regrammarterm`, `\locgrammarterm`.
- Index and spacing lines inside prose (`\indextext`, `\indexlibraryglobal`,
  `\vspace`, `\par`): index entries go where the importer already keeps an
  item's; spacing is dropped.

Two pull requests if it is large: the fixed forms, then the names.
Acceptance: none of these is in the census's raw list.

### A6. Inline code the importer or the writer gives up on

Two halves of one thing. The importer leaves some `\tcode{...}` raw (72
descriptions): find out which shapes (nested macros it has no span for,
unbalanced braces, a line break inside) and read the common ones. The writer
cannot write inline code that holds a span (`code-subscript` 23,
`math-variable` 22, exposition-only names 6): write such code as the draft's
`\tcode{...}` with its inner macros, and have the reader parse that with the
importer's own code parser, as it does a `\codeblock`'s escapes.
Acceptance: `span in inline code` is gone; raw `\tcode` is down to a listed
remainder.

### A7. Grammar and output blocks

`ncbnf` and `ncrebnf` (63 descriptions) and `outputblock` (10) are blocks
whose text is LaTeX of its own kind. One block kind for an environment kept
as written, as `Formula` is for mathematics: the environment's name and its
text. In a docblock, `\bnf{ncbnf}` ... `\endbnf` and `\outputblock` ...
`\endoutputblock`. LaTeX writes it back; Markdown and org write it
preformatted with the grammar macros (`\opt{}`, `\terminal{}`, `\br`,
`\fmtnontermdef{}`, `\locnontermdef{}`) rewritten to text, a first cut.
Acceptance: neither is in the raw list.

### A8. Descriptions the importer does not pair, and stray element macros

The investigation (2026-12-28, from the draft's sources and the importer's
code, nothing run) found this step's first premise wrong: descriptions are
not nested in descriptions. One item in the 17 clauses is nested at all,
`emplace-deref` in [range.nonprop.cache], inside a list item.

The raw `\begin{itemdescr}` are descriptions the importer does not pair with
a declaration, because something other than blank lines stands between them:

| Cause | Count |
|---|---|
| An index line between `\end{itemdecl}` and `\begin{itemdescr}` ([bit.rotate], [bit.count], [istream.cons], [ostream.cons]) | 10 |
| No declaration: "The expression `m.lock()` ... has the following semantics:" (the mutex requirements) | 10 |
| Follows a `codeblock` that gives the declaration as a synopsis | 3 |
| No declaration: "The following element applies to all functions in ..." | 2 |
| Follows a list | 1 |
| A second description straight after another | 1 |

Beside the first row, read from the code and not run: the index line
attaches to the *next* declaration, so `rotl` has no description and `rotr`
has `rotl`'s index entry, and so on down the run.

The stray element macros, about 122 occurrences, none from nesting; the
importer reads an element only where its macro is the first line after
`\pnum`:

| Cause | Count |
|---|---|
| In a requirement-table cell | 52 |
| Starts a line with no `\pnum` (19 in running prose, 18 in list items) | 37 |
| An index line between `\pnum` and the macro | 19 |
| A mention in a sentence ("the `\returns` element") | 14 |

The step, by the eighth round's rulings below:

1. An index line between a declaration and its description is skipped and
   its entry stays on that item.
2. The element lookahead skips index and comment lines.
3. An element macro at the start of a line, with no `\pnum`, starts an
   element inside a description. The nested `emplace-deref` stays lifted out
   as an item of its own, with its elements read; no block holds an item.
4. A description with no declaration is an item with an empty declaration,
   and a header carries it as a detached docblock item.
5. An element's name in running text or in a table cell is an inline, one
   kind for both, written in a docblock as the draft's own macro.
   `\returns` is a tag only at the start of a docblock line; anywhere else
   on a line, or in a `\cell`, it is the element's name, and the writer
   never lets one fall at the start of a line.

### A9. What the table step left raw

After A2 a table in a list item is done. Left: a cell holding a code block or
a list (six tables), `\multicolumn` and `\cline` (two), several heading
groups (one), the multi-column float (one), and a `tailnote` in a cell (17
descriptions), which is a note with a tail. Take the tailnote and the
block-in-a-cell; leave the rest raw and listed.

## Part B: loose ends

### B1. `\eqref` in Markdown and org

A formula gets an anchor from its label, and `\eqref{label}` links to it and
prints the label in parentheses; today it links as a subclause reference
would, to nowhere. In pandoc Markdown an anchor span before the `$$`; in org
a target (`<<...>>`) and an internal link.

Done: the id is `eq:` and the label, the draft's own label for the equation.
Markdown has a span before the `$$` and a link. Org does not use a target and an
internal link: its HTML export gives a target an id of its own choosing and no
Emacs was at hand to check one, so the reference is written per export, the
draft's `\eqref{label}` for LaTeX and an HTML link to an anchor in the
formula's HTML block. A reference to a formula the rendered document does not
hold is written as before.

### B2. Small defects recorded in merged pull requests

- The wording diff of a lone formula replacing a lone formula shows only the
  new one; it has no test. Show removed and added, and test it.
- The docblock writer does not guard a formula (or, after A7, a grammar
  block) whose text holds a line reading as its own end tag: report it as a
  finding and leave the block raw.

A7 did both, for formulas too: a lone formula or environment block replaced by
a different one is removed and added, and the writer leaves out a block holding
its own end tag and reports it.

### B3. `conform --reorder`

Its report is of the header as given, so private members that `--reorder`
then places are still listed as declared by the draft and missing. Report
the header as written. What `--reorder` leaves behind is not re-aligned: say
so in the user guide, with clang-format as the remedy, unless the fix is
small.

Done: with `--insert` or `--reorder` the report leaves out the differences the
text written no longer has; with neither, and when nothing is written, it is of
the header as given. The user guide says to run clang-format; what moved keeps its bytes.

### B4. Output through the real toolchains

Nothing generated for formulas or the general table has been compiled or
converted. Find what the build container can run (pandoc for the mpark
output; Emacs with the wg21org exporter for org, which `make examples-md`
already uses; a TeX installation is not expected) and add a test for each
that is available, over a fixture with a formula, an `\eqref`, and tables of
several environments. Report what could not be run, and anything the
converters reject.

Run, 2026-12-28: the 17 library clauses, each imported whole and rendered by
the mpark backend, converted by pandoc 3.1.3 to HTML and to LaTeX. Pandoc
printed nothing for any. The captions count the tables that came out, grid
tables among them; the grammars came out as line blocks; the 45 references to a
formula in [numerics] and [utilities] reach their anchors.

Found and fixed in mpark: a term holding italics opened bold (`**Cpp17X* into
`X`*`), so it takes `_` outside; `$ 2^{w-1} $` is no mathematics to pandoc, so
the spaces inside the dollars go; raw LaTeX of several lines was a code span,
which a blank line ends and a `%` then comments out, so it is a raw block.

Found and left: the raw LaTeX the importer keeps prints as text in part where
it took a macro without its arguments (`\newcommand` in [text], `\hspace*` in a
table of [meta]); a reference to a table kept raw, or to one of another clause,
has no anchor to reach. Org writes raw LaTeX of several lines as an
`@@latex:...@@` snippet, which a blank line breaks.

Not run: there is no Emacs, so no org output was exported, and no TeX engine,
so neither the LaTeX backend's output nor pandoc's was compiled. The
mpark/wg21 framework is not installed, so what its filter does, the `@...@`
and `$...$` inside code and the paragraph numbers, is unchecked. No ctest was
added: no test here is skipped for a missing tool, and CI has no pandoc.
[building.md](../building.md) has the commands.

## Part C: changes the owner asked for

Eighth round, 2026-12-28. After A8 and A9, before part B.

### C1. An index line in running text is kept

Step A5 dropped it. It is an inline holding the macro as written: LaTeX
writes it back, Markdown and org print nothing, and a docblock writes the
draft's macro.

### C2. `\caret` and `\reflexpr` keep their macros

Step A6 read them as their characters. They are span kinds, `\reflexpr`
around its argument, so LaTeX written from an import says what the draft
says.

### C3. Grammars are typeset in Markdown and org

Step A7 wrote a preformatted block. Nonterminals are italic, terminals in
code font, `opt` a subscript, one line for each alternative.

Done: `ir::grammar_lines` reads a grammar into lines of pieces for both
backends. Markdown is a pandoc line block, which pandoc carries to HTML and
LaTeX with its lines and indentation. A grammar it cannot read, of which the 17
clauses have none, stays preformatted. Org's form is C4's.

### C4. org writes a grammar or output block twice

As it does a formula: the draft's environment for the LaTeX export, the
other form for HTML.

Done: both forms are export blocks. A verse or example block cannot be confined
to one export, so the HTML form is HTML: a paragraph with `<br>` for a grammar,
a `<pre class="example">` for output. A line opening as a headline does is
prefixed with `{}` or `@@` in the LaTeX block, which print nothing there.

### C5. `\logop` and `\uname` in small capitals

Where the format can: a span in HTML; Markdown falls back to capitals.

Done: Markdown can, with pandoc's `[and]{.smallcaps}`, and org's HTML export
has a `font-variant` span. `\ntbs` and `\ntmbs`, small capitals in the draft
too, were not asked about and stay capitals.

## Rulings: eighth round, 2026-12-28

On step A8:

- A description with no declaration: *item with an empty declaration*.
- An element's name in running text or a cell: *the draft's macro, by
  position*.
- In a requirement-table cell: *the same inline as a mention*, not an
  element block.
- The one nested item: *lift it*.

First cuts signed off as built:

- Tables: stacked heading rows merged in Markdown and org; the diff compares
  cells only; `\br` in a cell is for LaTeX only.
- List items: `\par`; a block indented past an `\item` is the item's; an
  equivalent-to under an item is `\par`, "Equivalent to:", then the code.
- Quotation marks are straight in Markdown and org's HTML; display
  mathematics in a paragraph is `$$...$$` in Markdown.
- A block that holds its own end tag is left out of the docblock and
  reported.
- Italic words in inline code print as a placeholder does; a `\tcode{...}`
  typed in a docblock is code.
- The small inline forms of step A5, but for C5.

First cuts changed: C1 to C5 above. Asked where they go in the order of
work: *after A8 and A9, before part B*.

## Part D: gaps left by the steps above

### D1. A header cannot say a description with no declaration

Step A8 reads the draft's `itemdescr` with no `itemdecl` as an item with an
empty declaration, on the import side only. They are requirements on an
expression (the mutex requirements: "The expression `m.lock()` is well-formed
and has the following semantics:"), wording for a whole subclause
([indirect.ctor], [polymorphic.ctor]: "The following element applies to all
functions in ..."), and a few whose declaration is given by a code block or a
list: 21 in the 17 clauses. A header has no form for one: a detached docblock
with elements is an error, a detached `\asdraft` takes only running prose,
and `\verbatim-itemdecl` needs a declaration's text. So `header new` and
`conform --insert` leave them out, and `header new` of `indirect` meets one.

By the ninth round's rulings:

- A detached docblock that begins `//! \itemdescr` is an item with an empty
  declaration. Its prose and elements follow, or `//! \asdraft`.
- Where a section has several, an `\itemdescr` with `\asdraft` takes the
  draft's by order within the section, the first the first.
- `header new` and `conform --insert` write them; `header expand` writes the
  draft's description over the `\asdraft`; `generate --inherit-draft` pairs
  them by the same order.
- Tests pin what each of the three backends writes for such an item, imported
  and from a header. LaTeX from an import is `\begin{itemdescr}` with no
  `itemdecl` and is tested; what Markdown and org write has not been looked
  at.

Built: the `//! \itemdescr` docblock, `docblock_writer::write_item`,
`generate --inherit-draft` and `--baseline-draft` pairing by order,
`header expand`, `header new` and `conform --insert`, and tests of the three
backends. A blank line under the docblock makes it its own; directly on a
declaration it is an error.

Not built: `header new` and `conform --insert` write no running prose, so the
sentence before such a description ("The following element applies to all
functions in [indirect.ctor]:") reaches the output only where the header adds
a detached `//! \asdraft` for the section's prose. A description in a
subclause that no class's synopsis names is not written either.

### D2. An unmatched `\end{itemize}` is kept, not dropped

Step A8 drops any list end with no list open. Only the one after the lifted
`emplace-deref` in [range.nonprop.cache] is dropped; any other stays raw
LaTeX, so that the census shows it.

Built: the importer counts the lists open at an `itemdecl` and drops that many
later `\end{itemize}`, within the same run of a subclause's lines. The census
did not move, so the 17 clauses hold no other unmatched list end.

### D3. An index line heads the paragraph it precedes

Step C1 puts an index line that stands between two blocks, or before a
`\pnum`, on the end of the preceding paragraph, so LaTeX written from an
import has it before the `\pnum`. It heads the following paragraph, as in
the draft.

Built: such an entry heads the paragraph that follows, and the LaTeX backend
writes the entries that head an element's first paragraph above its macro.
Where a block follows (a code block, a list, a note, "Equivalent to:") or the
description ends, it ends the paragraph before, as C1 had it. Measured over
the 17 clauses, import to LaTeX: index lines written directly before a `\pnum`
fell from 7 to 5, each as the draft has it (four on the line after their
paragraph's text, one before a note), and index lines written below an
element's macro from 31 to none. Still moved: 19 `\indexlibrary...` lines
after the `\pnum` of a subclause's prose are read as the next `itemdecl`'s
index entries, and are written above it.

### D4. A `\reflexpr` whose argument holds a span

Step C2 keeps 6 of the 17 `\reflexpr`; the other 11 hold mathematics or a
placeholder, which a span cannot hold, and are read as characters. A span
that holds spans, so that all 17 come back. A change to the IR's spans.

Built, not as a span holding spans: a `\reflexpr` around plain characters is
the `Reflexpr` span as before, and one whose argument holds a span or a macro
is the characters `^^` and the argument's own code between two hints,
`reflexpr` and `reflexpr-end`, in `CodeText::hints`. Everything that reads code
as characters and spans is unchanged, the mpark and org backends and the diff
among them, and so is the JSON of a document with no such argument. All 17 of
the 17 clauses (all in [meta]) come back from an import as written. Left: in a
listing's `@...@` escape a `\reflexpr` around spans stays the author's escape
(the draft has none); code the wording diff rebuilds from tokens has no hints,
so a changed `\reflexpr` around spans is written as `^^` and its argument; a
docblock writes the characters.

### D5. The tail form of a note in a docblock

A `\note` under a list item or in a cell does not record that the draft
wrote `tailnote` (or `tailexample`), so LaTeX from a header says `note`. A
docblock records it.

Built: `\tailnote` / `\endtailnote` and `\tailexample` / `\endtailexample`,
read and written wherever a note or an example is, so the tail form survives a
header. No existing docblock or golden moves.

### D6. `\ntbs` and `\ntmbs` in small capitals

As step C5 did for `\logop` and `\uname`.

Built: both are in small capitals in Markdown and in org's HTML, the draft's
macro in LaTeX and org's LaTeX snippet. They are all of the `\NTS` family the
draft defines: `\ntwcs` and its kin are commented out in `macros.tex`.

### D7. `conform` after a move to `private`

A member `conform --reorder` moves to `private` is reported as missing by
the next plain `conform`, because the synopsis extracted from the header
drops private members. `conform` sees it.

Built: `conform` reads the header a second time with its private members in
the synopses (`ParseOptions::keep_private_members`), and compares a
declaration the draft has in a private part with what is there
(`synopsis_check::compare`). `generate` is unchanged. A private member the
draft has in a public or protected part is still reported as missing, and a
private member the draft does not declare is still not reported; one compared
now may be reported for a specifier that differs. `access_written`'s report
of `check()` goes, and `access_written_again` runs plain `conform` on what it
writes.

### D8. `header new` and `conform --insert` write a section's running prose

Step D1's run over the real [indirect] found it: the *Throws* element of
[indirect.ctor] comes through, and the sentence before it, "The following
element applies to all functions in [indirect.ctor]:", does not, because it
is the section's running prose and neither command writes that. A header can
already say it, with a detached `//! \asdraft` in the section. By the
eleventh round's ruling the two commands write one for each run of running
prose in a section they write, at its place in the draft's order.

Built: both write them, in the sections of the class's groups and in those that
enclose them, at their places among the `\itemdescr` items and definitions. A
section has a run when it has that many detached prose docblocks, `\asdraft`
or the header's own words. `--insert` reports, once a section, prose whose
section the header lacks. Left: prose of a subsection of a group's subclause
that the commands write no section for is not written and not reported.

### D9. An `\itemdescr` with nothing after it is an error

Step D1 accepts it and renders an empty description. It says nothing and is
a mistake; the message is a first cut for the owner.

Built: an Error, `\itemdescr with nothing after it describes nothing; follow it
with \asdraft or the description`. Left: the docblock writer still writes a lone
`\itemdescr` for an item whose description is empty, which now reads back as this
error.

### D10. A detached `\verbatim-itemdecl` item goes at its place in the draft's order

`conform --insert` and `header new` put it at its section's end; an
`\itemdescr` item already goes where the draft has it. The same rule for
both.

Built: one pass places both (`split_inline::place_undeclared`). `generate` also
keeps a detached `\verbatim-itemdecl` item where it is written: before, one with
in-class order around it came after every member, so the header's new order did
not reach the wording.

### D11. `header new` writes a description with no declaration whatever names its section

Step D1 writes one only in a section a class's synopsis leads to, so the
mutex requirements' are neither written nor reported. `header new --section
<s>` writes every such description in the sections asked for, as an
`\itemdescr` item under its `\rSec`, class or not.

Built: `split_inline::place_sections`, run by `header new` after the classes are
written. On [thread.mutex.requirements.mutex] the three descriptions of the
general subclause and the sentence introducing each reach the LaTeX in order.
Left: `header conform --insert` writes none of these sections (it still writes
only into sections the header has); a section with running prose and no
description, and no class, is not written; a class is written where `header new`
writes it, so its synopsis renders under whatever section the header has open
there, as before.

### D12. Formulas are numbered

Step B1 prints a formula's label as the text of a reference to it,
`(x.sum)`. The draft's PDF prints a number. Markdown and org count the
formulas of the rendered document, print `(1)`, `(2)` beside each, and
print that number in each reference. The numbers are the document's own:
they differ from the Standard's wherever the document is part of a clause.

Built: `\tag{n}` at the end of the mathematics in Markdown and in org's HTML
block, and `(n)` as each reference's text; LaTeX and org's LaTeX snippets are
unchanged. A formula with an empty label is numbered, as the draft's
`equation` numbers it, and has no anchor; one the wording diff removes is not
numbered. Each `--split` fragment and each document of a paper written whole
starts at 1, and a reference across them keeps the label, as before. Left:
pandoc's HTML with no mathematics option drops the tag.

### D13. A dry run of `conform` reports as if written

Step B3 reports the header as given when nothing is written. Without `-o`
or `--in-place`, `--reorder` and `--insert` report what would remain after
the rewrite, so that a dry run tells the real run's report and exit status.

Built: the two "give -o <file> or --in-place" usage errors are gone; without an
output the rewrite is computed and reported, and not written. Left: nothing.

### D14. An index line comes back as the draft laid it out

Step C1 writes every kept index line with a `%` and on a line of its own.
Whether it had the `%`, and whether it stood in the middle of a line, are
recorded, so that LaTeX written from an import is the draft's there.

Built: `ir::IndexInline` records what departs from the common layout (a line of
its own, ended with `%`, above an element's macro): `own_line`, `after_text`,
`before_text`, `no_percent`, `space_after` and `below_label`, each a JSON key
omitted when unset, so a document without them renders as before. Measured over
the 17 clauses, import to LaTeX, of 686 kept entries: 65 differed from the
source in `%` or in where they stood on their line and 9 more had moved from
below their element's macro to above it; now 1 is counted, `\indexlibraryglobal{locale}`
in [re.regex.locale], which is the measure pairing an item's entry and not a
kept one, and none has moved across a macro. A docblock says none of the
flags: an item read back from one is in the common layout. Left: a comment
after an entry's `%` is dropped; entries in a table cell or an `\mbox` argument
have the common layout.

### D15. Raw LaTeX of several lines shows in every output of the Markdown

Step B4 writes it as a pandoc raw block, which reaches LaTeX and is absent
from HTML. It is a fenced `latex` code block, so that every output shows
the source.

Built: so. Raw LaTeX of one line is still a raw inline. Left: in LaTeX output
the environment's source is now printed and no longer typeset; org's snippet
for raw LaTeX is as before.

### D16. The pandoc run is a test where pandoc is found

Step B4's run is commands in `docs/building.md`. A ctest renders the
corpus's Markdown goldens through pandoc and fails on a warning; it is
skipped where pandoc is absent.

Built: `pandoc.html` and `pandoc.latex`, one test per output format over all
the Markdown goldens (`tests/golden/run-pandoc.cmake`), skipped by CTest's
`SKIP_REGULAR_EXPRESSION`. All convert silently with pandoc 3.1.3. Left: no
pandoc in the build image or CI, so both are skipped there; no golden holds a
formula or raw LaTeX of several lines, which only the unit tests cover.

### D17. Fewer `\itemdescr` items than the draft is reported

Under `generate --inherit-draft` a section with more of them than the draft
has a diagnostic and one with fewer has none. A Warning names the section
and how many of the draft's the header lacks; its wording is a first cut
for the owner.

Built: a Warning for a section the header inherits something of, naming it and
how many are left. Left: it carries no file or line, as no finding of
inheritance does; a section of which nothing asks to inherit is not looked at.

## Rulings: ninth round, 2026-12-28

- The marker for a detached description with no declaration: `//! \itemdescr`,
  *fine*.
- Which of several in a section an `\asdraft` takes: *by order within the
  section*.
- The gap from a header is added to the gaps to be closed: D1.

## Rulings: tenth round, 2026-12-28

First cuts signed off as built:

- A table with a block in a cell: a pandoc grid table in Markdown; in org a
  caption line and a list, an item a row.
- An element's name in text or a cell prints as the element's label with its
  colon.
- An element with no paragraph number is a `\par` line before its tag, and a
  continuing paragraph that begins with an element's name is on the `\par`
  line.
- A `codeblock` straight after a description with no declaration is a
  synopsis.
- org's HTML for grammars, output blocks and `\eqref` is written directly,
  per export.
- A docblock writes code holding `\caret` or `\reflexpr` in plain backticks.
- The table block's JSON name, `general-table`.

First cuts changed: D2 to D7 above.

## Rulings: eleventh round, 2026-12-28

- Should `header new` and `conform --insert` write a section's running prose
  as a detached `//! \asdraft`: *yes*. Step D8.

## Rulings: twelfth round, 2026-12-28

Signed off as built, of step D1: the three `\itemdescr` messages and the
report line for a header with no section to write one in; a blank line under
an `\itemdescr` block detaches it, and one on a declaration is an error;
`conform --insert` places one in the draft's order and tells one already
there by counting; the sentence in `conform --help` on `--reorder` and
access.

Changed: D9 (*an empty one is an error*), D10 (*also place
`\verbatim-itemdecl` in order*), D11 (*write them*).

## Rulings: thirteenth round, 2026-12-28

Signed off as built: the typeset grammar of step C3 (a pandoc line block,
nonterminals italic, terminals code, `opt` an italic subscript, lines ended
only by `\br` or a blank line).

Changed: D12 (*number the formulas*), D13 (*dry run reports as if
written*), D14 (*exact LaTeX layout*).

## Rulings: fourteenth round, 2026-12-28

Changed: D15 (*show it in HTML too*), D16 (*a ctest that runs when pandoc
is found*), D17 (*report fewer than the draft*).

Left as they are: the message for a detached description with no
declaration, which does not name `\itemdescr`; and the 1,660 of the
draft's 8,145 library index macros that stand outside running text (before
a synopsis, before an `itemdecl`, among a table's rows, around headings)
and are lost on import (*not now*).

## Not work: awaiting the owner

Landing `header-commands` on `main`.

## Not verified

The org output has not been exported by Emacs, and no generated LaTeX has
been compiled: the machine the steps ran on has neither. The Markdown of the
17 library clauses has been through pandoc 3.1.3 (step B4), before steps D12
and D15; the goldens have been through it since (step D16).

## Census

Descriptions that read back as written, of the 17 library clauses.

| After | Read back | Of | Percent | Raw LaTeX left in |
|---|---|---|---|---|
| The general table block (baseline) | 6,276 | 6,866 | 91.4% | 325 |
| A1 footnotes | 6,355 | 6,866 | 92.6% | 325 |
| A3 continuation paragraphs | 6,393 | 6,866 | 93.1% | 325 |
| A2 blocks under a list item | 6,487 | 6,866 | 94.5% | 328 |
| A4 quotation marks and macros left in prose | 6,540 | 6,866 | 95.3% | 324 |
| A5 small inline forms | 6,604 | 6,821 | 96.8% | 216 |
| A6 inline code | 6,624 | 6,821 | 97.1% | 194 |
| A7 grammar and output blocks | 6,638 | 6,821 | 97.3% | 180 |
| A9 blocks in a table cell, the tailnote among them | 6,647 | 6,821 | 97.4% | 171 |
| A8 unpaired descriptions and element names | 6,761 | 6,842 | 98.8% | 78 |
| C1 index lines in running text | 6,761 | 6,842 | 98.8% | 78 |
| C2 `\caret` and `\reflexpr` | 6,761 | 6,842 | 98.8% | 78 |
| C3 to C5 typeset grammars and small capitals | 6,761 | 6,842 | 98.8% | 78 |
| B1 `\eqref` links | 6,761 | 6,842 | 98.8% | 78 |
| B3 the report of `conform --reorder` | 6,761 | 6,842 | 98.8% | 78 |
| B4 output through pandoc | 6,761 | 6,842 | 98.8% | 78 |
| D1 a header's `\itemdescr` | 6,761 | 6,842 | 98.8% | 78 |
| D2, D3 and D5 to D7 | 6,761 | 6,842 | 98.8% | 78 |
| D8 to D11, D13 and D17 | 6,761 | 6,842 | 98.8% | 78 |
| D4 and D14 reflections and index layout | 6,761 | 6,842 | 98.8% | 78 |

A2's three more descriptions with raw LaTeX are not new: it was in a note or a
paragraph under a list item, which the writer had not been writing.

A4 keeps the draft's quotation marks as characters: a docblock writes them as
the draft does, and the mpark and org backends write `"`. One description, in
[class.gslice.overview], still has a backslash in prose (`\{`, in a sentence
before a `tabbing` environment the importer keeps raw). The two `list item
without text` left are index lines between an `\item` and its text, where the
importer ends the description (A5).

A5 imports 45 fewer descriptions: an index line inside running text no longer
cuts it into two, so those are one description each. It also closes A4's two
`list item without text` cases. An index entry inside running text, `\vspace`
and an empty `\mbox{}` are dropped, so LaTeX written from the import lacks
them. Left raw of A5's forms: an `\mbox` around a reference, `\state` inside
mathematics, and `\locgrammarterm{x}{s}`, the plural.

A6 reads `\caret`, `\reflexpr`, `\textit` of plain words and a `\tcode` inside
a `\tcode`, and writes code an `@...@` escape cannot hold as `\tcode{...}`. Raw
`\tcode` is in 21 places: `\placeholdernc{GENERALIZED_...}` with line breaks,
`\phantom` or `\ldots` in it (6), `\unspec` (2), other `\ldots` (2), `\:`
spacing (2), a `\\` line break (2), and one each of `\libconceptx`,
`\defexposconcept`, `\textit{\impldef{...}}`, `\range`, `\opt` of a grammar
term, `\supercite` and `\textmu`.

A7 keeps `bnf`, `ncbnf`, `ncrebnf`, `ncsimplebnf` and `outputblock` as
`ir::EnvironmentBlock`: none is left raw in the 17 clauses. `codeblocktu`, which
takes a title and holds code, is not one of them.

A9 makes a cell what a list item is, so a `tailnote`, a `tailexample`, a code
block and a list in a cell are its blocks. A docblock's `\note` in a cell does
not say the tail form. Left raw: the `multicolfloattable` of the headers table,
`rand.eng.philox.f` (`\multicolumn` and `\cline`), `filebuf.open.modes`
(`\multicolumn`), `fs.enum.copy.opts` (several heading groups) and the
`LibEffTab` of `basic.ios.copyfmt`, whose arguments are of another shape.

A8 imports 21 more descriptions: each `itemdescr` with no `itemdecl` is one. No
`\begin{itemdescr}` and no element macro is left raw. An element that no
`\pnum` numbers is one whose first paragraph is a continuation, which a
docblock says with `\par` before its tag. A header cannot yet carry a
description with no declaration and labelled elements: a detached docblock
block with elements is an error, and a detached `\asdraft` takes a section's
running prose only.

C1 keeps an index macro in running text as `ir::IndexInline`; none inside an
`itemdescr` is lost. An entry between two blocks ends the paragraph before it,
or heads the next where there is none; one that stood mid-line is written back
on a line of its own, and one without its `%` gains it. Not kept, being no
running text: the lines before a synopsis or a heading, the item-level ones the
importer has no kind for, and those among the rows of a table.

C2 keeps `\caret` and `\reflexpr{x}` as the span kinds `Caret` and `Reflexpr`,
which are not wording. Of the 17 `\reflexpr` in the 17 clauses, 6 are plain and
keep the macro; 11 hold mathematics or a placeholder, which a span cannot, and
are still read as `^^` and the argument. A docblock does not say either span.
