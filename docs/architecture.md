# beman.specgen — architecture

`beman.specgen` is a Clang-based tool that, given a structured C++26 header, produces
standard-library **description wording** per [description]/[structure.specifications] in the
working draft, targeting three backends: draft LaTeX, mpark/wg21 pandoc markdown, and org-mode
(for the external `wg21org` exporter). It is a tool that generates wording, not a library
consumed by arbitrary toolchains ([tool-not-library](decisions/tool-not-library.md)).
Reference inputs are the Beman project's `optional.hpp` and `unexpected.hpp` headers.

This document describes what specgen **is**: the input contract, the pipeline, the wording
ontology, and the invariants each subsystem maintains. Usage is covered by
[user-guide.md](user-guide.md); the rationale behind individual structural choices lives in the
decision records under [docs/decisions/](decisions/), linked inline below.

**Section numbering is frozen.** Source comments throughout the codebase cite the sections of
this document as `design §N` / `design §N.N` (for example `design §5.1` for Constraints
derivation, `design §9` for the coverage invariant). §1–§10 and their subsection numbers are
therefore stable identifiers: content may grow, but a given number always covers the same
subject. Sections after §10 are appendix material and are not cited from source.

---

## 1. Input contract (the header conventions)

The tool assumes headers written in the Beman style:

- **Out-of-line definitions**, mirroring the structure and order of the clauses.
  The class body is declaration-only and *is* the synopsis; definitions follow,
  grouped under `// \rSec3[stable.name]{Title}` section comments.
- **Section/group comments in draft form** already present:
  `// \ref{optional.ctor}, constructors` inside the class body,
  `// \rSec3[...]{...}` headers in the definition region, trailing
  `// see~\ref{...}` comments preserved verbatim.
- **In-class definitions are permitted** in two cases: hidden friends (by nature),
  and members forced in-class by compiler bugs (dependent return types); the latter
  carry annotation.
- **Leading static_asserts**: zero or more body-local aliases may precede the
  first static_asserts in a body. Several separate asserts are semantically
  ANDed; separation exists only for diagnostic quality.
- Full C++26 (`-std=c++2c`). C++26 is also the tool's own language baseline
  ([cxx26-baseline](decisions/cxx26-baseline.md)).

Comment lines in a header are one of **three** things:

- `//!` and `/*! … */` are **specgen markup**; the docblock grammar (§4) reads them.
- `///` and `/** … */` are **Doxygen's**; specgen reads neither, and a synopsis drops them,
  because the draft does not print implementation documentation. `///` is *not* a second
  spelling of `//!`: a member documented only in Doxygen is an undocumented member as far as
  the coverage invariant (§9) is concerned.
- A plain `//` or `/* … */` is an **ordinary comment**. An extracted body keeps it verbatim.
  A synopsis keeps the ones it recognizes or the author marks (§3.4): a `\ref` group
  header, and a comment that starts `\syn`, printed without the marker. The rest are the
  implementation's and are dropped (issue #280). `\rSec` and `END` lines are structure and
  never text.

A header documented entirely in Doxygen still has to *work* (parse, exit 0, and emit IR that
reads back and renders) even though the wording it produces is empty and the validator reports
one coverage Error per declaration. The bar is robustness, and the failure mode being excluded
is silence, which would mean `@brief` prose had been promoted into wording.
Note that Doxygen accepts four comment forms and specgen has claimed two of them, so a header
that writes its Doxygen as `//!` or `/*!` is ambiguous by construction; no classification can
help it.

## 2. Architecture overview

```text
header ──▶ Clang front end ──▶ semantic IR ──▶ serializers ──▶ fragments
           (structure from AST,   (wording        (draft LaTeX,
            text from tokens,      ontology)       mpark/wg21,
            markup from comments)                  org)
```

Core principle: **AST for structure, token stream for rendering.** The AST is never
pretty-printed into output; it attaches markup, links declarations to definitions,
resolves references, and validates. All rendered code text originates from the
author's tokens, transformed subtractively.

The serialized IR is the boundary between the two halves of the codebase
([ir-boundary](decisions/ir-boundary.md)). The front end (§3) requires Clang and produces IR;
everything downstream of the IR (the grammar's lowering, the backends, the fragment split, the
validators) is Clang-free, so `render --from-ir` consumes a saved IR document without invoking
Clang at all ([clang-free-render-mode](decisions/clang-free-render-mode.md)). The front end
itself is staged: collection produces a stream of typed document events (structure markers,
declarations, docblocks, diagnostics) which later stages consume to build the document
([document-build-stages](decisions/document-build-stages.md)).

The driver (`specgen`) exposes the pipeline directly: `generate <header>` runs the front end
and the backends in one pass, with the IR never leaving the process; `generate --emit-ir`
stops at the IR and serializes it; `render --from-ir - --backend {latex,mpark,org}` picks that
serialized document back up. `--backend`, `--validate` (§9), `--paper` and
`--split <dir> [--root <name>]` (§8) mean the same thing on both rendering commands, which
share one back half, so single-pass wording equals two-pass wording byte for byte;
`--baseline-ir` (and, on `generate`, `--baseline-header` and `--baseline-rev`) with
`--diff-context` turn either render into the wording diff of §7, one baseline per document in
order, or one git revision for the whole paper;
`dump-decls` is a front-end debugging aid. The end-to-end smoke test is
`specgen generate --emit-ir <header> | specgen render --from-ir -`.
`specgen --version` reports both the project version and the exact Git commit
recorded from the source tree when CMake configured the binary.

### 2.1 A paper is the unit of an invocation

The unit either rendering command takes is a *paper*, not a document: `generate` accepts
several headers and `render` several `--from-ir` inputs, one document each, in clause order
([paper-is-the-invocation](decisions/paper-is-the-invocation.md)). Validation then runs across
the union of their documented names, so a name specified by a sibling document is not foreign,
and an error in any one aborts the render of all of them — the thing that has to be internally
consistent is the paper.

A paper's wording comes out in either or both of two views. `-o` writes the whole: the
documents rendered in order and joined by a blank line, which is the assembled clause a paper
diffs against the working draft. `--split` writes the pieces, one file per top-level section
across every document, under one manifest. Asking for both is one parse, and the whole is by
construction the pieces in manifest order with the fragment boundaries left out
(`golden.paper_whole.is_fragments` pins it) — so a paper that `\input`s fragments and one that
includes the assembled clause cannot disagree.

`--depfile <path>` then writes a Makefile dependency fragment
([depfile-emission](decisions/depfile-emission.md)) naming what the run produced and every
non-system file its parses read, so a build can rebuild wording when a header moves rather
than leaving a paper silently stale.

## 3. Front end (Clang)

### 3.1 Tool setup

- `ClangTool` over a compilation database or fixed args:
  `-std=c++2c -fparse-all-comments -fsyntax-only`. `--no-compile-commands` forces the
  fixed-args path.
- Process only decls whose location is in the main file, and only *authored* ones: an
  implicit decl is compiler synthesis reporting some other entity's location — an implicit
  deduction guide sits on the constructor's or class's own tokens, and collecting one plants a
  phantom top-level decl in the middle of a class body (issue #22).
- One pre-pass reaches past that boundary: the `\expos` set also collects marked
  declarations from included headers, skipping system headers whole (issue #36). Where an
  exposition-only helper is declared is not a property of the wording — a `detail::` concept
  named by a requires-clause in the header being specified renders `$const-iterable$` whether
  it was written here or in `detail/range_traits.hpp`. Only its *uses* are reached: document
  structure stays main-file-only, so the marked declaration still contributes no node, and an
  author who wants it shown writes it in the header being specified.
- Comments retrieved via the raw comment list; markup attachment via
  `getRawCommentForDeclNoCache`, looked up through the *described template* when the decl
  has one. Clang anchors comment search for a template decl at its `template` keyword but
  for the templated decl at its name, and rejects any comment separated from the anchor by
  one of `;{}#@` — which a requires-expression in a template-head constraint places between
  the header and the name, so a lookup through the templated decl would silently lose the
  docblock (issue #20).
- **A trailing plain comment does not displace a docblock** (issue #296). Clang's search
  looks behind a declaration before it looks ahead of it, and under `-fparse-all-comments` an
  ordinary comment that follows code on its line is a trailing comment, so
  `int size_ = 0; // a note` made the note the member's comment and the `//! \expos` above it
  was never read: every marker an in-class declaration carries, and a hidden friend's whole
  description, lost without a finding. `attached_raw_comment` takes Clang's answer except
  there: a trailing comment that carries no markup gives way to a docblock directly before
  the declaration, found by Clang's own rule for that half of the search (the last comment
  ending before the declaration, with none of `;{}#@` between). A trailing comment that *is*
  markup is still the declaration's.
- The preprocessor's **skipped ranges are recorded** during the parse, so extraction (§4.2)
  can resolve conditional compilation down to the branch Clang selected.

The Clang dependency is mandatory and unconditional (`find_package(Clang REQUIRED)`), and it
is **version-pinned** ([llvm-toolchain-pin](decisions/llvm-toolchain-pin.md)). The cache
variable `BEMAN_SPECGEN_LLVM_VERSION` (default `23.1`) is the version request: CMake's config
search globs `lib/cmake/clang*`, and an unversioned `find_package(Clang)` on a box with several
LLVMs installed side by side silently takes the newest, which is how an incompatible new LLVM
breaks the build the day it lands — LLVM 23 renamed `ASTContext::getRawCommentForDeclNoCache`
out from under `frontend.cpp`, and the pin is what made moving to it a one-identifier change.
A `Clang_DIR` whose version does not match the request is *rejected* rather than used, so
moving to a new LLVM is one deliberate flag (`-DBEMAN_SPECGEN_LLVM_VERSION=24.1`) and never an
accident of what is installed. The pin is a floor as well as a ceiling: the front end is
written against exactly one LLVM, not a range. There is no Clang-free configuration.

### 3.2 Document tree

- Collect top-level decls and raw comments; sort by source offset; interleave.
- Comments matching `\rSec` / `\ref` group patterns become **structure nodes**
  (sections, synopsis group headers) instead of documentation on a decl.
- Synopsis order is source order; itemdescr order is out-of-line definition order.
  Both mirror clause order by the input contract.
- Comment classification follows the three-way vocabulary of §1: only `//!`/`/*!` chunks reach
  the docblock grammar; Doxygen chunks are collected so synopsis extraction can drop them;
  plain chunks are collected so it can keep the ones a synopsis keeps (§3.4).
- **Every physical `\rSec` line is a structure event**, even when Clang coalesces adjacent
  line comments into one raw comment. Collection splits comment chunks only around recognized
  section-marker lines, retaining their absolute offsets; other multi-line chunks, including
  docblocks, remain intact. A marker whose `{title}` a formatter wrapped continues on the
  immediately following plain `//` lines — never a `///`/`//!` line or another `\rSec` — and
  the wrapped lines join back into one title with single spaces; an unclosed title is still a
  malformed-marker Warning.
  Title braces balance through nested macros and ignore escaped literal braces.
  Draft titles retain authored markup; mpark and org render `\tcode{...}` in
  their native inline-code syntax, alongside the existing backtick spelling.
- An **unrecognized draft-style section heading reports a Warning**. A draft-form line such as
  `// 22.5.3.3 Destructor[optional.dtor]` cannot open a section (it carries no `\rSec` depth),
  but it is reported instead of silently filing every following declaration into the
  previous section. The recognizer is narrower than "any bracketed dotted name":
  it requires a numbered draft-form heading ending in the stable name, so prose citations and
  Doxygen `END [optional.syn]` fence lines stay silent.
- An exact Doxygen fence `/// END [stable]` closes the currently open ordinary `\rSec`
  section when its stable name matches. Following declarations return to its parent frame —
  the document root for a top-level section — which is how helpers written between sibling
  clauses stay out of the preceding clause's fragment. A mismatched fence or one with no
  section open reports a Warning and leaves the tree unchanged. A `.syn` fence is instead
  consumed by the bounded header-synopsis gatherer below; it does not produce a second close
  event or diagnostic. The one `.syn` fence that does close its section is an authored
  region's (§3.4, issue #284), which is not gathered at all.

### 3.3 Redeclaration-chain attachment

- In-class declaration ↔ out-of-line definition linked via `redecls()` /
  `getDefinition()`.
- **Itemdecl text renders from the in-class declaration** (the out-of-line form
  carries `inline`, `optional<T>::` qualification, and stacked template heads the
  draft never shows).
- **Markup attaches to the out-of-line definition**, which sits in clause order.
  A docblock on the in-class declaration is reported as an Error naming the
  definition, or saying there is none in the translation unit, unless it holds only
  markers that act on the declaration (`\omit`, `\merge`, `\elsewhere`, `\expos`,
  `\seebelow`, `\freestanding`). A pure virtual member with no definition is the
  exception: like a `= default`/`= delete` member, its declaration is the only place
  its markup can be, so it attaches there (issue #140).
- **A definition in a source file** named with `--source` is attached in that
  source file's own parse, which includes the header and so holds the in-class
  declaration: `attach_function` builds the whole item there, body derivations
  included. The item crosses to the header's parse keyed by the in-class
  declaration's file and byte offset, which both parses read identically, and
  is placed there as a hidden friend's is. Its markers join the header's
  `\omit`, `\seebelow` and `\freestanding` pre-pass sets, and the roster reads
  its directives. A namespace-scope function declared in the header is keyed
  the same way and placed at its *declaration's* position in the `\rSec`
  stream, as if defined there (issue #175). A documented definition of
  anything else is an Error against the source file (issue #149).
- In-class-defined members (hidden friends, compiler-bug workarounds): markup
  attaches to the in-class definition. Their itemdescr position is inferred from
  class-body order within their `\ref` section, relative to out-of-line siblings;
  an explicit anchor (`\at`) overrides.
- **Documented namespace-scope function definitions are ordinary items.** They must carry
  specgen markup and have both semantic and lexical file contexts; the second condition keeps
  hidden friends on the in-class path, and the markup condition keeps unannotated helpers out.
  The first declaration supplies the signature; the definition supplies wording and placement.
  A class's friend declaration of the function does not count as its first declaration: a
  class that befriends a factory to reach a private constructor is not the factory's home. The
  namespace-scope declaration supplies the signature and the synopsis line, without `friend`,
  and the friend declaration has no synopsis line and no roster entry (issue #441). The same
  holds in a class template, whose friend declarations Clang leaves off the function's
  redeclaration chain; there the friend is matched to the namespace-scope declaration by name
  and type (issue #489). A hidden friend, declared nowhere else, keeps its friend declaration.
- **Marked in-class function templates follow the ordinary member path.** A template with an
  authored description attaches to its routed section, and `\merge`/`\omit` removes a template
  declaration from the synopsis just as it does a non-template member. This also holds when
  Clang coalesces a preceding Doxygen block with the `//!` marker: directive parsing begins at
  the markup line, skipping the Doxygen prefix.

### 3.4 Synopsis extraction (subtractive)

From each decl's `CharSourceRange` via `Lexer::getSourceText`, then:

- A class template's deduction guides declared right after it, before any other declaration
  or structure comment, follow the class in its synopsis, as the draft writes them (issue
  #384); `\omit` leaves one out. A gathered header synopsis writes its guides as its own
  declarations, and an authored synopsis is left as written.

- Splice out bodies (body range → `;`), keeping `= default` / `= delete`. **The splice starts
  at the `:` of a written ctor-initializer list** when the definition is a constructor's: a
  mem-initializer list is implementation, never interface, and leaving it in place also leaked
  the private member's spelling and the dropped-qualifier rewrite into the synopsis and the
  itemdecl (issue #21). If the `:` is not found directly before the first written initializer
  across whitespace only, the splice falls back to the body brace. **A
  Clang-synthesized body is not mistaken for source**: an explicitly defaulted special member
  can gain a synthetic `CompoundStmt` after ODR-use, with a source range covering only the
  final `t` in `default`, so extraction tests `isDefaulted()`/`isDeleted()` before splicing a
  reported body (otherwise `= default;` becomes `= defaul;;`). **No edit is emitted inside a
  removed or spliced range**: the qualifier/expos/comment edit sources all filter against
  those spans, because the descending-offset apply loop would otherwise apply the inner edit
  first and its overlap watermark would suppress the removal — which is how a body naming a
  droppable qualifier once survived into the synopsis while its unqualified twin spliced
  cleanly.
- **A deleted tail reads `= delete;` however the header spells it** (issue #282): P2573's
  `= delete("reason")` loses its message, the implementation's diagnostic and no part of the
  interface, and a macro standing for the keyword
  (`= BEMAN_EXPECTED_DELETE_MSG("...")`, so that a pre-C++26 build still compiles) is the
  implementation's spelling of it. The AST says the function is deleted and the lexer only
  measures the tail, as for where it ends: it starts after the last `=` outside a bracket
  before the terminating `;`, earlier ones being `operator=` and a template head's default
  arguments. One helper (`deleted_tail`) serves the three places a declaration is printed:
  the class synopsis, the item declaration of a `\describe`d member, and a gathered header
  synopsis, where a deleted namespace-scope function is also read through its `;` rather
  than to the end of its parameter list.
- Strip docblocks/markup comments and Doxygen comments.
- **A synopsis keeps the plain comments it recognizes or the author marks, and drops the
  rest** (issue #280). Every plain comment in a class body used to be synopsis text, which
  made a class in an annotated header a place an implementation comment could not be
  written: the ways out were `///`, which hands Doxygen an implementation note as the next
  declaration's documentation, or moving the comment away from what it explains. The
  draft's own synopses do carry comments, but about five in six are forms specgen reads as
  structure or writes from a marker (`// \ref{x}, title`, `// exposition only`,
  `// freestanding`); the free text is the remaining sixth. So: a `\ref` group header is
  kept; a comment whose text starts `\syn` is kept without its marker
  (`synopsis_comment_marker`), on a line of its own, after a declaration, or as `/* */`,
  and stays an ordinary comment to the compiler, Doxygen and clang-format, in the manner of
  `// \ref` and `// \rSec`; every other plain comment is removed, a whole line with its
  newline, a trailing one with the spaces before it. That includes the comment above an
  `\omit`ted or `\merge`d member, which used to survive without its declaration. Clang
  merges a run of `//` lines into one raw comment, so the run is taken a line at a time: a
  `\ref` header and an implementation note commonly share one. `--keep-synopsis-comments`
  (`ParseOptions::keep_synopsis_comments`) is the earlier rule, under which every plain
  comment stays; a marked comment loses its marker under either, so a header can be marked
  before the option is dropped. The option is the front end's, so it applies to `--emit-ir`
  too. An extracted `\effects-equiv` body is exposed deliberately and keeps its comments
  (§4.2).
- **An empty class-scope `\ref` group is not printed.** A group header is retained only when
  at least one direct declaration in its run (before the next group header) survives the
  ordinary synopsis filters. If every declaration is merged, omitted, or otherwise removed,
  exactly that physical header line is deleted, even when Clang merged it with a following
  `//! \merge`. A nested class owns its own group headers. The liveness test is AST-based, so
  a group containing only declarations in an inactive preprocessor branch is out of scope for
  this rule.
- **A nested class's function members follow the per-function rules** (issue #298). A named
  nested class that stays in the synopsis as a definition is not flattened, and its text
  used to be carried as written: a nested member kept its body, its `\omit`ted declaration,
  its deleted tail's message, and the requires-clause its own item declaration states as
  *Constraints* (§5.1). The rules that are about one function and nothing around it now
  apply at any depth, by the same edits the member walk makes: `\omit`/`\merge`/`\elsewhere`
  removes the declaration, a clause in `build_constraints_stated` is removed, a body is
  spliced to `;`, a deleted tail reads `= delete;`. An exposition-only nested class shown as
  a definition is on the same path. Access labels, `\ref` groups and the private-member
  rule stay the enclosing class's alone: a nested class owns its own group headers and has
  no roster of its own, so an unmarked private member of one is still printed.
- **Direct class-scope `static_assert`s are general wording.** They are removed from the
  class synopsis regardless of access; their conditions become an adjacent paragraph per §5.2.
  Assertions in a nested class belong to that nested class.
- **Anonymous structs/unions are transparent for exposition-only fields.** The author marks
  the real nested field `\expos`; specgen ignores Clang's implicit injected projections, keeps
  the anonymous wrapper, rewrites the field and its uses, removes unmarked alternatives, and
  records only exposed nested fields in the coverage roster. Named nested classes are not
  flattened.
- **A header synopsis is an explicitly bounded ordinary synopsis.** A `\rSec` section whose
  stable name ends in `.syn` gathers the declarations and draft `\ref` headers up to an exact
  matching Doxygen fence line `/// END [same.stable]` into one anonymous synopsis child.
  **It gathers the files `#include`d inside it too** (issue #77), so a document is the main
  file plus the headers it names there: the region is the author's statement of which
  includes are the specification surface, and an include outside it — `detail/`, or anything
  else — stays invisible exactly as it was when a document was one file. A followed file's
  declarations sort where its `#include` sits, each entity appears once (an out-of-line
  definition folded in adds no second synopsis entry for a member its class already
  declares), and its wording routes to a clause by `\at` or by a `\ref` group header — the
  class's own for an out-of-line member definition, the standing namespace-scope one
  otherwise. Only
  a `\ref` header *between* declarations is gathered as a standalone group header: one inside
  a class body is already carried by that class's extraction, so a consumed-range watermark
  skips comments a preceding declaration covers rather than appending them twice (issue #31).
  Doxygen, markup, and namespace scaffolding are dropped, and so is a plain comment that is
  neither a `\ref` header nor marked `\syn` (issue #280, the class-body rule; a marked one is
  kept without its marker); declaration, Ref, exposition, and
  index spans retain their semantics; a terminal `\verbatim-synopsis` payload is appended
  byte-for-byte. A folded-in class keeps everything of its own that the gathered node cannot
  hold: its routed in-class members ride the gathered event to the `\rSec` each `\ref` names
  (issue #34), and its class-general paragraph and own description travel with them when an
  `\at` on the class routes them (§6, issue #98), else as their own event, since the gathered
  node has one slot for each and a region may hold several classes (issue #41). That event
  carries no code, and `build_tree` pushes no node for a synopsis that has none. Its coverage roster
  rides the gathered event, so a class folded into a region is coverage-checked like any
  other (issue #45); each entry names the class that declared it, since the node names none
  of them. `\omit` and `\merge` also suppress
  declarations inside the gathered interval; the filter reads the declaration's directive
  instead of treating every ignored collection event as suppressed, because ordinary unmarked
  helpers use that same event alternative and must still be gathered. A folded-in *namespace
  entity* keeps its wording the same way (issue #69): the region takes its declaration, and
  its description — when it has one — travels to the section `\at` names, else to the one the
  standing `\ref` group header names, else out beside the synopsis as a class's own
  description does. A declaration carrying no description contributes only its declaration,
  which is the customization-point-object shape and the common case. A routed one also earns
  a `Routed` roster entry naming no class, so §9's dangling-route rule reads it: `build_tree`
  drops a pending item whose section no `\rSec` opens, and the entry is the only record that
  the route was asked for — without it a typo loses the wording as silently as not routing it
  at all did, and a namespace entity has no other roster entry to be caught by. A missing or mismatched
  fence warns and does not consume later sections.
- **An authored header synopsis is not a gathered one** (issue #284). A `.syn` region that
  holds a detached `\verbatim-synopsis` and gathers nothing -- no declaration, no `\ref`
  header -- is the section it would be under any other name: the block is the section's
  synopsis exactly as written, its own namespace included, and the fence closes the section,
  so a helper after it returns to the enclosing frame. The name alone used to turn the
  gatherer on, which wrapped the block in a second `namespace std {` and left the section
  open across its fence. A gathered region cannot stand in for this: it folds a class's
  whole synopsis into the header synopsis, where [expected.syn] has a forward declaration
  and the class synopsis is in the class's subclause. Beside gathered declarations a
  `\verbatim-synopsis` payload is still appended to their code inside the one enclosure,
  and a gathered region's fence still only bounds the gather: headers nest their class
  subclauses beneath a gathered `.syn` section, and closing it would lift them out.
- The `\freestanding` / `\freestanding-deleted` markers (§4.3) emit their literal comment
  suffix on the **in-class declaration** even when the marker lives on the out-of-line
  definition. Neither status enters the IR as metadata; after extraction it is ordinary
  synopsis code.
- Apply token rewrites (§3.5), then normalization (§3.6).

### 3.5 Token rewriting (reference-resolved)

All rewrites act on identifier tokens **whose AST referent is known**: never text
match (exception: dependent member uses of the class's own expos members may fall
back to name match within the class's fragments only):

- Namespace mapping: `beman::optional` → `std`; drop `std::` qualifiers inside
  the synopsis/itemdecls (names are unqualified within `namespace std`). The drop set is
  built from **prefix-minimal** paths, so a nested namespace written out in full
  (`demo::detail::storage`) renders the same as the abbreviated spelling instead of losing
  its qualifier. The exception is the draft's own: a reference to `std::forward` or
  `std::move` keeps its `std::`, in code as in prose (issue #405). The test is on the
  declaration the reference resolves to, not on its spelling.
- **A nested namespace is dropped, specified, or foreign** (issue #209, decision
  `nested-namespace-rendering`). Below the dropped prefix, a namespace is *specified* when
  some redeclaration of it, anywhere in the translation unit, carries `//! \specified` as
  its docblock, or when its path is rooted in `std` (`std::ranges`, the standard's own
  vocabulary). A declaration's **rendered namespace** is the longest prefix of its path past
  the dropped one every component of which is specified: `beman::transcoding::views::x`
  renders in `views`, `beman::transcoding::whatwg::detail::y` in `whatwg`, and an unmarked
  `detail` flattens into whatever encloses it, exactly as it always flattened into `std`.
  Nothing in the AST distinguishes `views` from `detail`, so the author says; the marker is
  read across the whole translation unit so a project writes it once, in a header every
  other header includes (the same reach `\expos` has, issue #36). Opt-in, because the
  opposite default would silently withdraw §9's leakage Error from every existing `detail::`.
  Three consequences, all text, so the IR does not change and `generate` and
  `render --from-ir` agree by construction:
  - a gathered header synopsis (§3.4) opens a `namespace views { ... }` block for a run of
    declarations in one rendered namespace and closes it when source order leaves it, the
    shape of [ranges.syn] and of [time.syn]'s re-opened `chrono` blocks; a `\ref` group
    header between declarations goes into the block it was written in, so one written
    above `namespace views {` heads the block from outside it, as [range.all]'s does in
    [ranges.syn], and one written as the block's first line is inside it, as most of the
    draft's are (issue #494); a rendered path of
    several components writes one `namespace a::b {` block, an inline namespace keeps its
    `inline`;
  - a class synopsis in a rendered namespace encloses as `namespace std::whatwg {`, the
    shape of [fs.class.path]; the enclosure is otherwise the one every synopsis gets;
  - a namespace-scope **function's or variable's** itemdecl qualifies its declarator-id with
    the rendered namespace, `proto::decode`, the way the draft writes `ranges::copy` and
    `filesystem::absolute`; a type's (a concept, an alias, an enumeration, a class) stays
    bare, as the grammar requires and the draft writes them, and so does a member of a class
    in such a namespace, whose class synopsis already names it. A declarator that writes its
    own qualifier takes no second one.
  A written `views::x` is not in the drop set and survives; written in full,
  `beman::transcoding::views::x` loses its dropped prefix through the ordinary prefix walk
  and renders the same way. `collect_foreign_namespaces` skips a specified namespace as it
  skips a `std`-rooted one, so §9 never sees `views` as foreign while an unmarked
  `detail::` reports exactly as before. `\specified` off a namespace is an Error, and so is
  anything beside it in a namespace's docblock, a namespace having no wording of its own; a
  docblock on a namespace that does not carry the marker is not the namespace's (a detached
  `\verbatim-itemdecl` block above a `namespace` line is attached to it by Clang) and is
  left to classify.
- **Every synopsis is enclosed in its namespace.** The draft writes a synopsis at namespace
  scope inside its namespace, body indented two spaces, and the mapping above has already made
  that namespace `std`, or `std::whatwg` for a class in a specified nested namespace. The
  front end adds the enclosure as the last step before the tree is
  built, so a gathered header region is enclosed once, as a whole, and spans move with the
  text they cover. A class's attached `\verbatim-synopsis` stands in for the extracted text and
  is enclosed like it; a standalone `\verbatim-synopsis` is the author's whole synopsis,
  namespace included, and is left exactly as written. Formatting (§3.6) already takes the
  indentation the text receives afterwards, so a declaration inside a nested block is
  formatted two levels narrower.
- **Qualifier removal follows declaration ownership through a using-declaration.** A
  qualifier written as an implementation namespace is dropped for a use only when the
  referenced declaration is owned by a namespace already in the drop set, such as `std`. The
  implementation namespace itself is never added to the drop set; declarations it genuinely
  owns stay qualified (and then trip the leakage checker, §9, which is the point).
- Expos renaming: referents in the expos set → an ExposId sentinel, rendered as
  `@\exposid{kebab-name}@` in code contexts and `\exposid{kebab-name}` in prose.
  Namespace-scope concepts, variable templates, ordinary variables, enumerations, aliases,
  alias templates, classes, and class templates can enter that set (a plain class's uses are
  TagTypeLocs, issue #142), and so can a **nested class and its own members**
  (issue #80) -- a view's iterator is one, private and named by every signature its class
  publishes; with bare `\seebelow` the nested class renders as a declaration rather than a
  definition, which is [range.transform.view]'s shape; their resolved uses — expression and type uses alike — are
  rewritten inside extracted bodies as well as synopses, itemdecls, and derived conjuncts. `\expos` also applies to **member
  function templates**: the helper survives private-member filtering, its declared name is
  rewritten as an exposid in the class synopsis and its routed itemdecl, and extracted bodies
  rewrite calls to it through the same exposition-use path.
- A namespace `using`-declaration carrying `\expos` marks both its Clang
  shadow declaration and its underlying target. It produces no declaration of
  its own, but uses of the introduced name take the ordinary exposid rewrite,
  including from a sibling header that includes it (issue #113, decision
  `paper-visible-names`). A use of a non-template type written through it is a
  `UsingTypeLoc` naming the shadow, which nothing beneath is traversed for; the
  rewrite and the foreign-declaration collector both hook it (issue #142). A
  template's use never needed to: its TemplateName looks through the shadow.
- Extracted-body (`*-equiv`) exposition rewriting is **reference-resolved first**: a resolved
  use of a namespace-scope expos entity loses only its own qualifier and becomes an exposid
  span; a same-named local is untouched; uses inside inactive conditional branches, consumed
  assertions, comments, or other deleted ranges produce no replacement. The class-local name
  fallback remains only for dependent member uses that Clang cannot resolve.
- `\seebelow`, `\placeholder` substitutions per markup.

### 3.6 Normalization pipeline

1. Token-rewrite with **valid-C++ sentinel identifiers** (`__SEE_BELOW__`,
   `__EXPOSID_val__`), resized to the exact width of the text that replaces them so
   line-breaking stays honest. That resize happens once, just before formatting, because
   it is the only point holding the whole fragment — which is what makes "this identifier
   occurs nowhere else" checkable rather than assumed. Without it clang-format decided
   breaks and continuation alignment at the sentinel's width, and a continuation under an
   opening `<` lined up with nothing (issue #67). The width matched is the *display* text's:
   a backend's own wrapper (`$…$`, `\exposid{…}`) is added later and differs per backend, so
   the front end aligns for what the reader sees rather than for any one fragment spelling.
2. `clang::format::reformat()` with a `FormatStyle` derived from `getLLVMStyle()`
   (`draft_format_style()` in `frontend/draft_format.cpp`), tuned to draft conventions:
   `RequiresClausePosition: OwnLine`, `IndentRequiresClause`,
   `BreakBeforeConceptDeclarations`, and penalties keeping return type and name
   together. Item declarations set `BreakTemplateDeclarations: Yes`; synopses
   use `MultiLine`. Column limits depend on that context, as below. Tuned via
   golden-file diff, not a priori.
   Two of the options are about **spelling** rather than layout, and both say the same
   thing — the draft's spelling wins over the library's: `PointerAlignment: Left` attaches
   `&`/`*` to the type, and `QualifierAlignment: Left` writes `const T&` however the header
   wrote it (issue #39). The second needs `QualifierOrder` set alongside it, because
   clang-format derives that list from the enum only while parsing YAML, so a style built in
   code gets the enum, an empty order, and a fixer that silently does nothing.
   Expression text — a derived conjunct, an *Equivalent to:* body — is taken from source
   verbatim and never reflowed, so it goes through the same style with `ColumnLimit: 0`:
   the qualifier fixer runs, the layout does not move.
   Item declarations always break template heads and indent the declaration beneath
   its head by two spaces. Item declarations and synopses share one 97-column limit
   for the *final* text, which is the draft's own: the draft states no line length, but
   its page holds 97 columns of a `codeblock` and 99 of an `itemdecl`, its build fails on
   an overfull box, and no line of code in it is wider. Wording meant for the draft
   breaks its lines where the draft would. mpark/wg21 sets code a size larger on the
   same page, 89 columns between the margins, so the mpark backend asks for the draft's
   size around a fragment that needs it (issue #446, §8). A synopsis is indented two
   columns inside `namespace std {` after it is formatted, so it formats at 95, and so
   does the declaration under a template head. When the last line of a declaration
   lands exactly on the limit, clang-format puts the `;` on a line of its own instead
   of breaking the line earlier, so such a fragment is reformatted a column narrower
   until the `;` ends the line again. A lone `;` that survives every retry is an empty
   statement, and keeps the first layout (issue #157).
3. Parse sentinels into a **span table** (byte range → semantic kind); store
   `{text, spans}` in the IR. Backends substitute escapes per target.

Every generate-mode golden has an `.eastconst` sibling holding the property this buys: the
same header run through clang-format with the *opposite* qualifier order must produce the
checked-in IR byte for byte. The east-const twin is generated at test time rather than
checked in — corpus headers are clang-format-controlled, so a committed one would be
rewritten west by the next `make lint` and the case would quietly stop testing anything.

## 4. Markup grammar (docblock comments)

Sparse, unordered, canonicalized by the generator. `//!` line comments (or the `/*! … */`
block form) attached to the definition; these are the only comment spellings the grammar
reads (§1). The parser is combinator-built over the raw text of one docblock
([parser-combinators](decisions/parser-combinators.md)) and performs no reference resolution:
inline spans carry raw names for the front end to resolve later.

The grammar produces its own diagnostics at three severities (the element-ordering Note, the
duplicate-element Warning, the **unknown-tag Error**), and `generate` prints them to stderr as
`<header>:<line>: <severity>: <message>`. Two consequences: markup written out of
[structure.specifications] order is reported even though the output is canonicalized either
way, and a misspelled tag reports as an Error while the IR is still emitted; `generate` writes
its output and then exits 1, so a build that gates on the exit status fails on it
(issue #350).

Only element tags, registered markers, and block keywords change docblock
structure. Other line-leading commands with braced or optional arguments,
starred commands, and control symbols continue as prose, including inside
lists, tables, notes, and examples. Unknown bare commands still report an
Error to catch misspelled tags, but their complete line is kept as prose.
Code and terminal verbatim payloads retain their exact-text rules.

Detached specgen docblocks are parsed too (issues #216, #217). A block consumed
by a declaration reports through that declaration exactly once; otherwise its
parser findings retain the block's physical file and line. Detached labelled
descriptions require a declaration, a verbatim item declaration or `\itemdescr`.
Detached prose-only docblocks become signatureless `SpecItem` nodes in the open
section, at the block's source position (issue #217). An item is keyed by its
class-body position, which is ahead of the section an out-of-line definition
sits in, so prose takes the key of the item written after it, or leads the
section when no item precedes it (issue #383). A detached `\verbatim-itemdecl`
item takes the key of the item written after it too, and with none keeps its
own offset, after the in-class members. Outside a section they
report an Error. Labelled descriptions still require a declaration. Inside a
bounded header synopsis, detached prose follows the assembled code, alongside
class wording, preserving source order among wording nodes. Prose retains
inline references and participates in reference and leakage validation.

### 4.1 Description elements

Tags mirror the std macros: `\constraints`, `\mandates`, `\constantwhen`, `\expects`,
`\hardexpects`, `\effects`, `\sync`, `\ensures`, `\result`, `\returns`, `\throws`, `\complexity`,
`\remarks`, `\errors`, `\recommended`.

- `\constantwhen` is the draft's *Constant When*: the conditions under which a call is a
  constant subexpression. It is serialized as `constantwhen`, sits between *Mandates* and
  *Preconditions* as [structure.specifications] lists it, and nothing is derived for it
  (issue #566).

- `\hardexpects` is **not** `\expects`: it is a distinct description element, serialized as
  `hardexpects`, emitted as the draft's `\hardexpects` macro, and labelled
  "Hardened preconditions" by the mpark and org backends.
- Only present elements are written; only present elements are emitted.
- Canonical [structure.specifications] order is enforced on output regardless of
  authored order (the ordering lint of §9 notes deviations).
- `\pnum` and numbering are backend concerns; authors do not write them.
  An element whose first paragraph is a continuation (`ir::is_continuation`)
  takes no number, in every backend; a docblock says it with a `\par` line
  before the tag.
- Multi-paragraph: blank `//!` line separates paragraphs; next `\tag` ends the
  element. Each is a numbered paragraph of its own. A `\par` line says the
  paragraph after it continues the numbered paragraph before it
  (`ir::BodyParagraph::continuation`).
- Inside backticks, an `@...@` escape of the draft's listings is the span it stands for
  (`draft_import::parse_listing`, as in a `\codeblock`), so a description of the draft's is written
  back as it was read (`docblock_writer`), names the header does not declare included.
- Backticks → `\tcode`, and backticked spans are reference-resolved: expos names
  render as `\exposid`, the leakage checker runs inside prose. **Every use in a span is
  renamed, not only a span that is exactly the name** (issue #286): `` `*p_ == value_` ``
  renders `*\exposid{ptr} == \exposid{value}`, the form extracted code takes, where it used
  to keep the implementation's spelling without a finding. A use is a whole identifier, and
  the contents of a string or character literal are text. Either spelling names the member,
  the written C++ one or the exposition name (`value`, `has-value`), so wording transcribed
  from a paper renders the same as wording written against the header. This is §3.5's
  name-match exception, confined as there to the class's own fragments; and since an
  exposition name is text with nothing behind it to resolve, one the wording already uses
  for something else (`taken_names`: the class, its other members, the described function's
  parameters) is never read as an exposition name. A kebab-case name is matched between
  boundaries that exclude `-`, which keeps `has-value` out of `not-has-value`.
- `\item` starts an authored item on the current element or leading unlabelled
  body (including detached section prose); nonblank following
  lines continue it, and its punctuation is preserved. A blank ends the item.
  Another `\item` after the blank continues that list; prose after the blank
  resumes the same numbered paragraph. A later `\item` starts another list.
  An `\item` indented past the one before it opens a list inside that item
  (issue #390). Every other block goes to the deepest item its tag is indented
  past (issue #367): a `\codeblock`, a `\formula`, a `\bnf`, an
  `\outputblock`, a `\note`, an `\example`, a
  table, and a `\par` with its paragraph; the grammar's `ListItem::blocks` is a
  body that holds them in order. A note or an example under an item reads its
  lists apart from the ones around it, and is the one place where one may stand
  inside another: under an item of a list in a note.
  Two consecutive blank decorated lines after the list start a new numbered
  paragraph when prose follows. A further blank in resumed prose also starts
  a new numbered paragraph.
- `\iref{stable.name}` outside backticks is a prose cross-reference. Its target
  can be a standard subclause outside the generated document, which is why the
  dangling-local-section check does not verify it.
- The draft's other prose macros with an inline kind are read outside backticks
  as well: `\ref{x}` (the bare reference), `\tref{t}`, `\libconcept{c}`,
  `\exposconcept{c}`, `\placeholder{p}`, `\cv{}`, `\cvqual{p}`,
  `\oldconcept{X}`, `\keyword{k}` (code that is one `Keyword` span, which
  the LaTeX backend writes back as the macro), and the range macros
  `\range{a}{b}`, `\crange`, `\brange`, `\orange` and `\countedrange{p}{n}`
  (an `ir::RangeInline`, whose two bounds are read as the draft reads a
  `\tcode`'s argument, so `$N$` in one is a mathematics span). The term
  macros are `\term{x}`, `\defn{x}`, `\Fundescx{X}`, `\grammarterm{x}`,
  `\fmtgrammarterm{x}`, `\defnx{words}{index}` and `\defnadj{adjective}{noun}`,
  each a role of `ir::TermInline`. Mathematics is `$...$`, read as the
  importer reads it: code that says `mathematics` for a variable and its
  subscripts, and otherwise an `ir::MathInline` of LaTeX every backend can
  set (`ir::unportable_math_macro`); `\bigoh{x}` is one too. A library
  header is the draft's macro for one, `\libheader{x}` and its kin, an
  `ir::HeaderInline`. The small forms are the draft's macros too:
  `\textbf{x}`, `\mbox{x}`, `\regrammarterm{x}`, `\locgrammarterm{x}` and
  `\defnadjx{adjective}{noun}{index}` are term roles or their form;
  `\state{e}{i}`, `\logop{x}`, `\ucode{x}`, `\uname{x}`, `\unicode{x}{name}`,
  `\ldots{}`, `\IsoFloatUndated{}` and `\textregistered{}` are fixed phrases
  (`ir::Phrase`); `\mname{x}` and `\verb|x|` are code of one span (`Mname`,
  `Verbatim`); `\exposconceptx{c}{index}` is a concept, and `\defnoldconcept{X}`,
  `\oldconceptname{X}`, `\newoldconcept{X}` and `\defnnewoldconcept{X}` are
  forms of a named requirement (`ir::OldConceptForm`). `\tcode{x}` is code
  read as the importer reads the draft's (`draft_import::parse_code_argument`),
  with `\textit{words}` a span of its own (`Italic`), `\caret` a span over the
  character `^` (`Caret`), `\reflexpr{x}` a span over `^^x` (`Reflexpr`; where
  the argument holds a span or a macro of its own, `\reflexpr{$T$}`, the
  characters `^^` and that code between a pair of hints, `LayoutHintKind::Reflexpr`
  and `ReflexprEnd`) -- neither is wording (`ir::is_wording`,
  `ir::without_typesetting`) -- and a `\tcode` inside it its own argument. An element's
  macro away from the start of a docblock line, `\returns` in a sentence, in a
  `\item` or in a `\cell`, is that element's name (`ir::ElementNameInline`):
  LaTeX writes the macro, and the mpark and org backends the element's label
  and a colon. An index macro, `\indextext{x}` and its family, is an entry kept
  as written (`ir::IndexInline`, `ir::index_macro_length`): LaTeX writes it on
  a line of its own with its `%` (above the element's macro where it heads an
  element's first paragraph) unless the importer recorded that the source laid
  it out otherwise -- mid-line, ahead of text on its line, with no `%`, or
  below the element's macro (the flags of `ir::IndexInline`, JSON keys omitted
  when unset; typesetting, which `ir::without_typesetting` strips and a
  docblock does not say) -- mpark and org write nothing
  (`ir::without_index`), and the wording diff compares without it, keeping
  the current revision's entries. A dollar sign
  that is text is `\$`. Displayed mathematics is `\[ ... \]`, an
  `ir::MathInline` that is `bare` and holds its brackets (`ir::display_math`).
  Two backticks are the draft's opening quotation mark and text, not an empty
  code span; one backtick that is text is ``\` ``. The LaTeX backend writes
  quotation marks as they are and the other two write `"`
  (`backend::quotation_marks`). A footnote is the draft's `\footnote{...}`, an
  `ir::FootnoteInline` whose words are read as a paragraph's are, less a
  table reference and another footnote; its closing brace is the one that
  balances, braces in a code span, in `$...$` and escaped ones not counted
  (`grammar::footnote_close`, which the docblock writer checks itself against).
  They are the ones the draft importer reads, into the same
  kinds, so authored and inherited text of one sentence are one IR. A macro not
  in that list stays text.
- `\lib2dtab2[stable.name]{caption}` starts a two-dimensional table on the
  current element. Exactly two `\column` entries precede one or more `\row`
  entries, and each row has exactly two `\cell` entries before
  `\endlib2dtab2`. Non-tag lines continue the active caption, header, or cell.
  After the explicit terminator, prose resumes the element in its authored
  position without another paragraph number. Several tables may occur in one
  element. Two consecutive blank decorated lines after the terminator start
  a new numbered paragraph when prose follows; one blank preserves the
  continuation. Blanks inside a table do not separate paragraphs.
  Table prose participates in expos rewriting, leakage, drift, and
  *Throws:* validation like every other authored paragraph.
- `\libtab2[stable.name]{caption}` starts a *flat* two-column table on the
  current element (issue #74) -- the shape [fs.enum.file.type] and its
  neighbours use for an enumeration's meanings, one row per enumerator, with
  no row-heading column. `\lib2dtab2` is a cross-product table (a row-heading
  column plus two data columns) and cannot represent this without a wasted
  third column or a row heading pressed into service as the constant.
  `\libtab2` shares `\column`/`\row`/`\cell` with `\lib2dtab2`: exactly two
  `\column` entries precede one or more `\row` entries, but each row has
  exactly *one* `\cell` entry (the `\row` tag's own trailing text is the
  row's first column) before `\endlibtab2`. It follows the same ordering and
  prose continuation rules as `\lib2dtab2`.
- `\table{environment}[option]{caption}{label}{layout}` / `\endtable` is any
  other table of the draft, `ir::Table`: an environment of tables.tex with any
  number of columns, its arguments and rules kept as written. What each
  environment takes and supplies is one table in the code
  (`ir::table_environment`), which the importer, this grammar, the validator
  and the backends all read. A row is a `\row` line and a `\cell` for each
  column; `\topline`, `\rowsep`, `\capsep` and `\hline` are the draft's rules.
  A cell is what a list item is (`ir::TableCell`): its text, and the blocks
  written after it, a docblock's indented past the `\cell` line.
  The importer reads a table whole or keeps it as raw LaTeX: one with a cell
  across several columns, or with several groups of headings, is still raw.
  The wording diff pairs two of one environment, label and shape cell by cell,
  and otherwise removes the one and adds the other; it does not look at the
  layout or the rules.

`\recommended` renders *Recommended practice*, after `\errors` in canonical
order. It is accepted on a class description as well as an item description.

Six elements the draft writes are not in [structure.specifications]' list:
`\ctype`, `\templalias`, `\implimits`, `\required`, `\returntype` and
`\default`. Each is an `ElementKind`, ranked after `\recommended`, in the
order given here; the order of the elements [structure.specifications] lists
is left as it is.

All three backends render authored itemizations, prose references, and tables.

An item description may begin with unlabelled paragraphs, or contain only
those paragraphs (issue #211). They precede the labelled elements, receive
normal paragraph numbers, and have no fabricated label. This applies to a
class's own description and a standalone verbatim item declaration too.
Prose-only descriptions request wording when grouping, routing, and coverage
are decided; an empty description and explicit `\also` retain their grouping
meaning. An item with an empty description and nothing before it to join is
left out, as an unannotated entity is (§6), and so is every member of an
`\omit`ted class, documented or not (issue #433). Leading prose undergoes the same reference, span, and leakage checks
as other authored wording.

Notes (`\note` / `\endnote`) and examples (`\example` /
`\endexample`) contain informative prose, lists, tables, and authored code.
`\tailnote` / `\endtailnote` and `\tailexample` / `\endtailexample` are the
draft's forms with no paragraph break after them (`ir::Note::tail`).
They cannot nest each other. `\codeblock` / `\endcodeblock` preserves its
decorated payload verbatim; embedded commands and blank lines are not markup.
Missing, mismatched, and nested delimiters report positioned findings.
Informative bodies use a closed, nonrecursive leaf-block vocabulary, traversed
by leaf visitors. Their paragraphs never advance the enclosing normative count.
Authored code is distinct from AST-extracted `EquivalentTo` code and receives
no semantic introduction. Its explicit backend escapes remain source-authored,
as in the verbatim item declaration contract.

`\formula{label}` / `\endformula` is the draft's `formula` environment, read
as a code block is and lowered to `ir::Formula`: a leaf block of both body
vocabularies holding the label and the mathematics as written. It is one
piece to the wording diff, which shows a formula that differs as the old one
removed and the new one added. `\eqref{label}` is an `ir::RefInline` whose
`equation` is set. Mpark and org number the formulas of a rendered document and
print that number in each reference to one (`backend/equation_refs.hpp`): a
formula writes a mark where its number goes, and the rendered text is gone over
once, so a `--split` fragment numbers its own from 1. The LaTeX backend's
environment numbers itself.

`\bnf{environment}` / `\endbnf` (the draft's grammar environments) and
`\outputblock` / `\endoutputblock` are lowered to `ir::EnvironmentBlock`, a
leaf block of both body vocabularies holding the environment's name and its
lines as written; the wording diff takes it as one piece, as it does a formula.
The LaTeX backend writes the environment back. Mpark and org typeset a grammar
from `ir::grammar_lines`, its lines of nonterminal, terminal and prose pieces,
and write output, and a grammar that reads as none, preformatted from
`ir::preformatted_text`. Org writes two export blocks, as for a formula: the
environment for LaTeX and the typeset or preformatted form as HTML. The
writer leaves out a formula or an environment holding a line that reads as its
end tag, and reports it.

### 4.2 Extraction elements

- `\effects-equiv` — *Effects: Equivalent to:* with the definition body extracted
  verbatim (rewritten, formatted), **excluding** the consumed static_assert run (§5.2).
  Conditional compilation is resolved first: inactive source ranges (recorded per §3.1) and
  the remaining conditional-directive lines are omitted, leaving only the branch Clang
  selected and no orphan `#elif`, `#else`, or `#endif`, while ordinary active comments and
  statements remain source-authored.
- `\returns-expr` — *Returns*: `E` from a body that is exactly one `return E;` after the
  consumed static_assert run, `E` rewritten like extracted code. Any other body is an Error
  pointing at `\effects-equiv`, and the old spelling `\returns-equiv` is an Error naming this
  one (decision [returns-extraction](decisions/returns-extraction.md)).

Extracted bodies use the same three-way comment vocabulary as everything else (§1): specgen
markup and Doxygen comments are removed from `\effects-equiv` code; plain draft-form comments
survive. A standalone removed comment takes its newline so it leaves no blank artifact, while
a trailing removed comment keeps the statement and its newline. Comment-like bytes inside
string and raw-string literals are not comments and remain verbatim.

### 4.3 Structural markers

The markers are enumerated in a single registry shared by the grammar and the front end
([marker-registry](decisions/marker-registry.md)):

- `\merge` — defaulted-twin declarations (triviality-propagation pairs) collapse
  into one specification entity; the marked twin is dropped from synopsis and
  itemdecl. On a namespace-scope record or class-template definition, suppress
  the complete record event instead; this lets separately authored wording
  replace an implementation definition without leaking a second synopsis.
  **The survivor's constraint is what the pair shares.** A conditionally trivial special
  member is a defaulted twin constrained to where `T`'s member is trivial and a
  user-provided survivor constrained to everywhere else; the conjunct that tells them apart
  is how the implementation picks a declaration, not part of the contract, and the draft
  does not write it (`constexpr optional(const optional&);`). So a survivor conjunct that is
  the logical negation of a conjunct of a `\merge`d twin -- a sibling with the same name,
  parameter types and object qualifiers -- is cut from the synopsis, from an itemdecl that
  keeps the clause (`\constraints-in-decl`), and from the derived Constraints, with the
  `requires` keyword when nothing is left. The conjuncts are compared as expressions, not
  as text. The cut is made only on a trailing clause that is a flat `&&` chain written in
  the file; any other shape is left whole everywhere, so the three never disagree.
- `\omit` — exclude a decl. A namespace-scope record or class-template
  definition is suppressed before synopsis extraction, roster construction, or
  class-head Mandates derivation.
- `\elsewhere` — suppress a declaration which the paper supplies by hand
  outside generated wording. It behaves like `\omit` for generation, but adds
  the declaration's semantic name to the paper-wide validation set. It is
  mutually exclusive with `\omit`, `\merge`, and `\expos` (issue #113,
  decision `paper-visible-names`).
- `\describe` — force an itemdecl for `= default` / `= delete` entities.
- `\also` (or an empty markup block) — overload joins the preceding itemdescr;
  the generator accumulates itemdecls until it reaches a described one.
  `\group id` names a primary and `\also id` joins that preceding primary when
  source-order adjacency cannot express the draft grouping. **Named groups are frame-local
  and source-ordered**: resolution happens left-to-right within one open `\rSec` frame before
  placement-key sorting, so a target must precede its follower and cannot cross a section
  boundary, even when other primaries intervene. Duplicate IDs and unresolved targets are
  Errors, but the affected item is retained. Routed members use the same
  grouping operation within their class and target-section cohort, before
  placement sorting. This covers in-class functions, hidden friends, aliases,
  static members, and members harvested from a source file. Separate classes
  and target changes are grouping boundaries; the ordinary out-of-line event
  stream retains its independent push-order grouping. Bare `\also` and an empty docblock keep their
  adjacent push-order behavior; group IDs are transient front-end metadata and never appear
  in IR or JSON.
- `\expos` / `\expos(name)` — exposition-only; name derived by stripping trailing
  underscores then `_` → `-` kebab conversion; `\expos(name)` overrides. Rendered
  in synopsis with italic name + `// exposition only`. **On a defined class, class
  template, or specialization it changes the naming and nothing else**: the class is extracted
  like any other (§3.4) — bodies spliced, `\omit`/`\merge` honored, docblock and Doxygen
  comments dropped, members' wording collected, the coverage rule applied — with its
  declared name as an exposid, no library index for it or its members, and the
  `// exposition only` tail. Blank lines directly before a class's closing brace are
  dropped before formatting, because clang-format keeps an empty last line in a block
  whose `};` carries a trailing comment. It used to be copied through as a
  free-standing declaration, which kept all of that in the synopsis. A forward
  declaration of a marked class is a declaration of the same entity, so it renders as a
  standalone `struct $name$; // exposition only` ahead of the definition (issue #151): the
  synopsis usually needs it to compile.
- `\seebelow` — substitute *see below* for a return type: a leading one
  (deduced `auto` included) is replaced whole, and an explicit trailing
  return type keeps its SFINAE-friendly shape and renders
  `auto f(...) -> see below;`. `\seebelow noexcept`
  and `\seebelow explicit` substitute it for only the operand of the named
  conditional specifier, preserving its keyword and parentheses. Pairs with a
  `\remarks` specification of the masked type or condition.
- On an authored in-class type alias, bare `\seebelow` masks the complete
  alias RHS instead. `\impdef` is the alias-only spelling for an
  implementation-defined RHS; the two markers are mutually exclusive, and targeted
  `\seebelow` forms do not apply to an alias.
- On a documented namespace-scope variable (template), bare `\seebelow` masks the declared
  type as the draft's *unspecified* placeholder and drops the initializer — the
  customization-point-object shape, `inline constexpr unspecified name;` (issue #24). The
  mask takes the whole declared type, from its first written token through to the name, so a
  leading cv-qualifier and a reference declarator go with it (issue #33). The targeted forms
  have no variable meaning and are an Error.
- On a documented namespace-scope **concept**, bare `\seebelow` masks the
  constraint-expression, the same way it masks an alias's RHS (issue #50). The two are one
  rule: an entity whose *definition* is the implementation writes that definition as *see
  below*, where an entity whose *declared type* is writes the type as *unspecified*.
- **A namespace-scope `\expos` entity keeps its description.** It renders beside the
  standalone synopsis, as a class's own description does -- the draft describes
  exposition-only concepts and aliases in prose. The docblock used to be parsed only for
  its directives, so the description was dropped without a finding.
- `\expos` composes with either mask rather than displacing it (issues #38, #50): a variable
  carrying both renders `inline constexpr unspecified $name$; // exposition only`, and an
  alias or concept renders `using $name$ = see below; // exposition only`. The
  standalone-synopsis path reads the docblock for this, so the targeted forms are an Error
  there too — it used to read no marker at all and report nothing.
- `\constraints-in-decl` — keep the requires-clause in the itemdecl and emit no
  Constraints element (ranges-style wording) instead of the default extraction.
- `\asdraft` — the description is the baseline's ([plans/draft-import.md](plans/draft-import.md)).
  The front end sets `SpecItem::as_draft` (and `covers`, from `\covers <element> P`) and
  derives as usual; `inherit::resolve`, a Clang-free pass the driver runs after the baselines
  are built and before validation and the diff, replaces the item's description with the
  paired baseline item's. Authored elements replace the inherited one of their kind, and a
  derivation's conjuncts move onto the inherited element so the validator checks the draft's
  words against the code. Items pair by declared names, then by `diff::declaration_similarity`;
  the differ's own loose pairing uses the same measure, best first. The same marker on a class
  docblock or as a detached block takes a description with no declaration (the class's own
  wording, a section's prose), which pairs with one in the baseline section in order.
- `\itemdescr` — the first line of a docblock of its own: an item with an empty declaration
  (`SpecItem::bare_itemdescr`), the draft's `itemdescr` with no `itemdecl`. Beside it stand
  prose and elements, or `\asdraft`, one of the two, and no other marker. `classify` makes it a
  `SectionProse` event that carries the whole item, so it is placed as detached prose is.
  `attached_raw_comment` does not give a declaration an `\itemdescr` docblock that a blank
  line separates from it; directly on a declaration it is an Error. `diff::pair_nodes`
  pairs such items by their order alone, the draft's index names notwithstanding, and
  `inherit::resolve` has every one of them take part, so an `\asdraft` one after an
  authored one takes the baseline's of the same place.
- `\asdraft-synopsis` — the class's synopsis is the baseline's. The front end keeps the synopsis
  the declarations generate (`Synopsis::declared`, validator-only) beside the text, for this and
  for `\verbatim-synopsis`; `synopsis_check` (Clang-free) pairs the two texts' member declarations
  by name and signature likeness, and `inherit::resolve` writes `constexpr`, `explicit` and
  `noexcept` into the inherited text, moving the spans with it, while `--validate` warns on any
  remaining disagreement. A placeholder in a `noexcept` operand agrees with either. A line the
  class's declarations have no pair for, which is a member it has from a base class, pairs with
  the item of the same name in the sections around the synopsis, nearest first, and takes those
  three specifiers from it; the validator makes the same pairing for a synopsis that is text.
- `\at <anchor>` — explicit itemdescr placement for in-class-defined members, for a folded-in
  namespace entity, and — on a class *definition*'s own docblock — for that class's own
  wording, both nodes of it (§6, decision routed-wording-payload).
- `\verbatim-synopsis` — terminal escape hatch for synopsis content that cannot
  be code (e.g., the `std::hash` specializations block). **Terminal means terminal**: every
  decorated line after the marker is exact synopsis code: the grammar does not parse it as
  prose or tags, and the front end does not parse or format it as C++. Written as a class
  definition's own docblock, the payload *replaces* the extracted synopsis text while the
  class's members, roster, and derived wording are collected as usual; a standalone block
  becomes an ordinary anonymous synopsis, so all three backends render it through their
  normal code-block path. Nothing meant to remain markup can follow the payload in the same
  docblock.
- `\verbatim-itemdecl` — terminal escape hatch for an exact item declaration.
  Authored description elements before the marker form the item description;
  every following decorated line becomes one span-free signature, preserving
  line breaks and bytes without C++ parsing, formatting, index inference, or
  interpretation of draft markup; draft markup such as `@\seebelow@` in the payload is
  intentionally backend-raw. Multiple declarations in one payload are not split. Written as
  a declaration's own docblock, the payload *replaces* that declaration's extracted
  itemdecl — the item appears once, never as authored *and* parsed copies; a detached block
  still stands alone, pairing with `\omit`/`\merge` on a real declaration when one exists.
- `\freestanding` — emit the literal `// freestanding` synopsis comment.
- `\freestanding-deleted` — emit the distinct `// freestanding-deleted`
  synopsis comment used for facilities that a freestanding implementation
  declares as deleted. The two are distinct flags because [lib-intro] gives the comments
  distinct meanings. Either marker may live on an out-of-line definition even though the
  suffix is emitted on the earlier in-class declaration (§3.4).
- `\synopsis-here` — on a class definition's own docblock: where the class synopsis stands
  among the leading paragraphs (issue #292). All of a class's own wording used to follow
  its synopsis, and the draft does not always order a general subclause so:
  [expected.un.general] opens with a paragraph, then the synopsis, then the "is ill-formed"
  paragraph. The marker is positional, so the grammar handles it directly, like
  `\verbatim-itemdecl`: `Markers::synopsis_here` is the number of leading blocks before it.
  It ends the paragraph in progress, is an Error after a labelled element, a Warning when
  repeated, and an Error off a class. `attach_class_description` moves those blocks out of
  the description into `SynopsisDecl::opening`, which `build_tree` pushes ahead of the
  synopsis at the same placement key as a signatureless `SpecItem`, the node kind detached
  section prose already is, so it takes every wording check and needs nothing of a backend
  (§6). Where there is no synopsis to stand ahead of, because `\at` routed the class's
  wording or the class is folded into a gathered region, the opening prose leads the
  class's own nodes. A detached block is not a substitute: Clang attaches a lone comment
  before a class to that class across any number of blank lines. The two exceptions are
  an `\itemdescr` docblock and a lone `\asdraft`, which a blank line under them makes
  blocks of their own.
- `\specified` — on a `namespace`: its declarations render inside it rather than flattened
  into the enclosing one (§3.5, issue #209). The only marker a namespace takes, and it takes
  nothing else beside it; on anything but a namespace it is an Error.

## 5. Derivations from code

The principle: [structure.specifications] read backwards. *Constraints* = removed
from overload resolution = requires-clause. *Mandates* = ill-formed = static_assert.

### 5.1 Constraints

- Source: the decl's own **requires-clauses**, both positions — the one on its
  template parameter list and the trailing one — conjoined in
  [temp.constr.decl]/3 order. The two spellings are equivalent C++, so which one
  the author picks must not decide whether the spec is derived or retyped.
  A *constrained template parameter* (`template <integral T>`) and its
  abbreviated `auto` form are deliberately **not** a source: the draft shows
  those in the declaration rather than restating them as prose. Sema
  normalization is not used — it discards the written spellings the conjunct
  rewriter reads back.
- Phrasing rewriter over top-level `&&` conjuncts:
  - bool trait/variable → "`X` is `true`"
  - negation → "`X` is `false`"
  - concept-id with one template argument → "`X` models `C`", the draft's spelling; `X` is
    the written argument, rewritten like any other code (qualifiers dropped, exposition-only
    uses as exposids, the draft's qualifier order), issue #126
  - concept-id with no argument or several → "`C<...>` is satisfied"
  - unrecognized → verbatim "`expr` is `true`"
  - **no flattening through disjunctions**: `A && (B || C)` yields two conjuncts,
    the second verbatim.
- Default: the requires-clause is removed from the itemdecl and rendered as a
  *Constraints:* paragraph — a trailing clause by truncation, a template-head
  clause by excision. `\constraints-in-decl` overrides per decl, for either.
- **The synopsis drops the clause wherever the itemdecl drops it** (issue #281), so the
  synopsis and the item declaration of one member agree, and the clause is stated once: the
  draft's [expected.object.general] declares the converting constructors bare and
  [expected.object.cons] has their constraints. Which members those are is one pre-pass set,
  `build_constraints_stated`, keyed by canonical declaration like the freestanding map,
  because a class synopsis is extracted before the out-of-line definition carrying the
  markup is reached: every function that gets an item (an out-of-line member definition, a
  documented free function, a member whose markup is in the class, a definition in a
  `--source` file) and does not say `\constraints-in-decl`. `requires_clause_removals`
  turns both clause positions into dominant edits for the class synopsis (§3.4) and for a
  gathered header synopsis. A member with **no item** keeps its clause, since nothing else
  would state it: a `= default`/`= delete` member that is not described, and anything
  `\omit`ted or `\merge`d. A clause that goes whole takes no twin cut (§4.3), which would
  overlap its removal. The leakage findings for a name that only a dropped clause carried
  are now reported once, at the *Constraints* element, where they were reported twice.
- `detail::` concepts in constraints trip the leakage checker; fixits: replace
  the derived paragraph with authored `\constraints` prose, or mark that
  namespace-scope concept `\expos` so resolved uses become `\exposid` spans.

### 5.2 Mandates

- Consume the **maximal static_assert run after any leading body-local aliases**
  in the out-of-line body; flatten each condition at top-level `&&`; concatenate
  in source order (diagnostic order = specification order). Any other statement
  ends the prologue, so later assertions remain ordinary body code. Leading body-local
  aliases do not block the derivation. The leading aliases the consumed run names, directly
  or through another such alias, are introduced by one derived paragraph in source order,
  ahead of any authored leading prose: "Let `U` be `X`.", "Let `U` be `X` and `V` be `Y`.",
  "Let `U` be `X`, `V` be `Y`, and `W` be `Z`." (decision let-binding-wording); `X` is the
  alias's type, rewritten as the conjuncts are. An authored normative paragraph that opens
  "Let `U`", in any shape, introduces `U` already, and no paragraph is derived for it
  (issue #404). `*-equiv` extraction removes the consumed run and every alias a derived
  "Let" introduces; it also removes an alias the item's leading prose binds in exactly that
  sentence, and retains any other alias. An alias kept under a name a "Let" introduces is a
  drift warning: the sentence binds it to something else, or is in a shape that binds
  nothing.
- Consumed asserts are excluded from `\effects-equiv` extraction.
- `static_assert` messages are stripped.
- An authored `\mandates` replaces the derived wording. The suppressed
  derivation's conjuncts remain validator-only evidence, so drift detection can
  still warn when the authored text contradicts a specific assert or leaves one uncovered.
- Every direct class-scope static_assert routes, in source order, to one sibling
  paragraph immediately after the class synopsis in the active *general*
  subclause — or to the section an `\at` on the class names, together with the
  class's own description (§6): "A program that instantiates `C<T>` is ill-formed unless ...".
  Conditions use the same top-level `&&` flattening and phrasing as member
  Mandates; messages are stripped. The assertions themselves are omitted from
  the synopsis (§3.4). Assertions in a nested class belong to that class instead.
- An authored `\mandates` in the class definition's *own* docblock replaces
  that paragraph and inherits its conjuncts, the same replacement rule and the
  same validator-only drift evidence a member's authored Mandates gets.
- **The class's leading prose can stand for that paragraph instead** (issue #283). An
  authored `\mandates` renders under a label, and the draft states this requirement
  unlabelled, in its own words ([expected.un.general]: "A program that instantiates the
  definition of `unexpected` for a non-object type, an array type, ... is ill-formed").
  `\covers mandates P` on the class's docblock, without `\asdraft`, says the leading prose
  is that paragraph: the derived one is not rendered, and its conjuncts ride on a Mandates
  element with **no body**, carrying the claims. Nothing renders for it, a backend writing
  an element's label on its first block, and nothing is new in the IR: the element is the
  one an authored `\mandates` would have been, minus its words. The validator takes a claim
  on such an element to be about the leading prose (§9), reads that prose for the conjuncts
  it can recognize, as it always did for any item, and notes one that is neither recognized
  nor claimed. The claim is an Error on a class with no `static_assert`, in a docblock with
  no leading prose, and as `\covers constraints`, a class deriving no Constraints. The
  grammar reports the scoped form without `\asdraft` wherever it is written, not knowing
  what a docblock is attached to; `record_docblock` takes that finding back.

### 5.3 Conjunct rendering

Single "and"-joined sentence up to a threshold (≈3, configurable); bulleted list
beyond. Shared between Constraints and Mandates (`conjuncts.cpp`).
Authored `\item` lists bypass the threshold and preserve their own punctuation.

### 5.4 noexcept

Stays in the signature (conditional or plain); no *Throws:* derivation. The validator
cross-checks signature noexcept against any authored *Throws:* claiming otherwise, at Warning
severity (§9). There is **no** reverse check: the Lakos Rule keeps a narrow-contract
function un-`noexcept` even when it visibly never throws.

## 6. Entity rules

| Entity | Synopsis | Itemdecl/descr |
| --- | --- | --- |
| Public member, out-of-line def | yes | yes (markup at def) |
| Documented namespace-scope fn, def out of line | yes, first decl's signature | yes (markup at def, which places it) |
| `= default` / `= delete` | yes | no (unless `\describe`) |
| Pure virtual, no definition | yes | when it has an element or `\describe`; markup on the decl, `= 0` kept |
| Documented in-class decl of a fn defined elsewhere or nowhere | yes | Error naming the def; marker-only silent |
| Documented static data member | yes | yes, routed like an alias; bare `\seebelow` drops the initializer |
| Documented non-static or `\expos` data member | yes | Error: no itemdescr; marker-only silent |
| Defaulted twin with `\merge` | dropped | merged into primary |
| Hidden friend (`FOK_Undeclared`) | yes, `friend` kept | yes, markup in-class |
| In-class def (compiler bug) | yes | yes, markup in-class, `\at` if needed |
| Marked in-class function template | yes (unless `\merge`/`\omit`) | yes, ordinary member path |
| Private fn, unmarked | omitted, silent | — |
| Private fn/data/alias, `\expos` | yes, exposid + `// exposition only` | as referenced |
| Private alias, unmarked | omitted; rostered Private, so naming it elsewhere is a leak | — |
| Private member fn template, `\expos` | yes, exposid + `// exposition only` | as referenced; calls become expos uses |
| Field in anonymous struct/union, `\expos` | wrapper + exposed field; unmarked alternatives dropped | as referenced |
| Private data, unmarked | omitted | diagnostic nudge ("state not marked \expos") |
| In-class type alias with markup | yes | routed itemdecl; `\also` groups an adjacent alias |
| In-class type alias, unmarked | yes (synopsis-only) | none; absent from roster |
| Direct class-scope `static_assert` | removed | one adjacent general paragraph (§5.2) |
| Documented record/class-template *definition* | yes | its own description, no itemdecl; `\at` moves it |
| Namespace concept/variable/alias, `\expos` | standalone synopsis, exposid + `// exposition only` | as referenced |
| Namespace class template, `\expos` | standalone synopsis, exposid + `// exposition only` | uses as exposid |
| Namespace class, `\expos` | the same; a forward declaration renders as one too | uses as exposid |
| Specialization of an `\expos` primary | the same, under the primary's name | its own markers do not apply |
| Namespace record/class template, `\merge` or `\omit` | suppressed entirely | separately authored wording may remain |
| Any declaration, `\elsewhere` | suppressed; name is paper-visible | declaration is supplied by hand elsewhere |
| Namespace `using`, `\expos` | none; introduced uses become exposids | name is paper-visible |
| Documented record decl, never defined | — (no synopsis node) | yes, the declaration itself; `\also` groups |
| Record forward decl (defined elsewhere), or undocumented never-defined | none, silent | — |
| Documented namespace alias/alias template | — | yes, alias masking rules apply; `\also` groups |
| Documented namespace variable (template), concept | — | yes, the declaration whole (initializer/constraint kept) |
| Documented namespace variable (template), bare `\seebelow` | — | yes, type as *unspecified*, initializer dropped |
| Namespace variable (template), `\expos` + bare `\seebelow` | standalone, type as *unspecified* | — |
| Documented namespace concept, bare `\seebelow` | — | yes, constraint-expression as *see below* |
| Namespace alias/concept, `\expos` + bare `\seebelow` | standalone, definition as *see below* | — |
| Documented unsupported kind, or documented fn *declaration* | none | Error diagnostic from `generate` |

Authored in-class type aliases are **routed wording items**: an alias with a specgen docblock
becomes an ordinary itemdecl in the nearest `\ref` section (or the section named by `\at`);
adjacent aliases group with `\also`. Bare `\seebelow` masks the complete RHS as *see below*,
alias-only `\impdef` masks it as *implementation-defined*, and the two never combine (§4.3).
Marked aliases have `MemberKind::Alias` roster entries; unmarked aliases remain synopsis-only
and absent from the roster.

A class or class-template **definition**'s own docblock describes the *type*. Its
description elements become a **description-only item** — an ItemDescr carrying no
ItemDecl — placed immediately after the class synopsis and after the derived
class-scope paragraph of §5.2, in the same frame and at the same placement key, so
the three stay together through the placement sort and through a `--split`. The
leading paragraphs ahead of a `\synopsis-here` marker (§4.3) are a fourth node, placed
ahead of the synopsis at that same key. An `\at`
on that docblock sends both of the class's own nodes — the derived paragraph and this
item, in that order — to the section it names instead, keyed by the class's own offset,
which is the same route an in-class member and a folded-in namespace entity already take
and the same one whether or not the class is folded into a gathered `.syn` region
(issue #98, decision routed-wording-payload). The route earns a `Routed` roster entry
naming the class in both `name` and `parent`, so §9's dangling-route rule reports an
`\at` naming a section no `\rSec` opens rather than losing the wording silently; an
`\at` on a class with no wording of its own routes nothing and reports nothing. It is an
ordinary `SpecItem` node with an empty `signatures` list rather than a new node kind:
that is what puts the class's own prose through the span, table, leakage and drift
checks every other description already goes through, where a Synopsis deliberately is
*not* a wording site. Backends emit its numbered paragraphs directly, with neither an itemdecl nor an
itemdescr wrapper (§8). Grouping never
treats it as an `\also` primary or follower (it has no signatures to group), and §9
rejects an item carrying neither signatures nor elements the way it rejects an empty
synopsis. `\verbatim-itemdecl` and the `*-equiv` extraction markers are Errors on a
class definition: the first has `\verbatim-synopsis` as its class-level counterpart,
and the second needs a function body to extract.

A documented record or class-template declaration the header never defines (an undefined
primary — the normal way to write an algebra whose operations a model must register) is an
ordinary wording item: its itemdecl is the declaration through its semicolon, with the
template head kept on its own line, and adjacent primaries group with `\also`. A record
declaration whose entity is defined elsewhere in the header, or an undocumented never-defined
one, contributes nothing — in particular never an empty Synopsis, whose rendering was an
empty code block (§9's empty-synopsis check keeps it that way).

Documented namespace-scope aliases, alias templates, variables, variable templates,
concepts, and enumerations are likewise ordinary wording items, extracted whole through
their semicolon with constraint, enumerator-list and initializer kept, the way the draft
writes them ([concept.same], [tuple.helper]); the alias kinds carry the in-class alias
masking rules (`\impdef`, bare `\seebelow`) and group with `\also`. `\expos` on the
candidate kinds still takes the standalone-synopsis path above instead. An enumeration is
the one of them whose *definition* is what the wording shows — scoped or not, enum-base or
none — so its itemdecl is the enumerator list and its description says what the enumerators
mean, in a `\remarks` element carrying a `\libtab2` meanings table (§4.1), the shape
[fs.enum.file.type] writes (issue #74; a short authored `\item` list remains available and
renders equivalently). It is an exposition candidate like the others:
marked `\expos` it renders as a standalone exposition-only synopsis and its uses — its type,
and a qualified enumerator — take the exposid name (§3.5's TagTypeLoc hook). It is the one
kind bare `\seebelow` has nothing to write on, so the marker is an Error there rather than
a silent no-op. And the backstop for everything else: a docblock
on an entity kind that produces no wording — a namespace alias, a deduction guide, or a
function *declaration*, whose markup belongs at the definition — is an Error from `generate`
rather than a silent drop, unless `\omit`/`\merge`/`\expos` says the silence is
deliberate.

Exposition-only static members, including static member templates, can carry
an authored description (issue #215). They route through their class's `\ref`
group or an explicit `\at`, retaining their semantic entity in the roster.
Their item declarations use the exposition name and have no normative library
index. Bare `\seebelow` writes `= see below` in both the synopsis and item;
marker-only exposition stays in the synopsis. Non-static data members still
have no independent item description.

## 7. Intermediate representation

- Node vocabulary = wording ontology: Section (stable name, title, depth),
  Synopsis, ItemDecl, ItemDescr (typed description elements), WordingUnit;
  inline spans: tcode, exposid, placeholder, seebelow, impl-defined,
  ref(stable-name), library-index(optional enclosing class), cvqual, opt,
  math-variable, subscript, code-subscript, math, ordinal, ellipsis, note, example.
- **Code nodes are `{text, span table}`.**
- No typography, no paragraph numbers, no per-backend escapes.
- Concretely (`include/beman/specgen/ir.hpp`): `SpanKind`/`Span`/`CodeText`;
  `Inline`/`Paragraph` for prose; twenty-one `ElementKind`s in canonical
  [structure.specifications] order (the §4.1 tags), with `DescriptionElement` carrying
  one ordered `DescriptionBody`: `BodyParagraph`, `Itemize`, `Table2D`, `Table1D`, `Table`,
  extracted `EquivalentTo`, authored `AuthoredCode`, `Formula`, `EnvironmentBlock`, `Note`, or `Example` blocks.
  Informative bodies contain a nonrecursive sequence of prose, lists, tables,
  and authored code. A paragraph's continuation flag preserves
  the enclosing numbered paragraph after a list or table. A block that is not prose belongs to
  the paragraph before it unless its `opens_paragraph` is set, which only the draft importer
  does, where the draft numbered a note or an example by itself; `ir::opens_paragraph` is the
  one question the three backends ask of any block. Validator-only
  `derived`/`conjuncts` evidence remains separate from the rendered body;
  `ItemDecl`/`ItemDescr`/`SpecItem`; `IndexEntry`; `Section`/`Synopsis`/`FreeParagraph`/
  `Document`; and `canonicalize()`. Nodes share a common traversal substrate
  ([node-base-functor](decisions/node-base-functor.md),
  [visitation-rules](decisions/visitation-rules.md)).
- A `Synopsis` carries a **coverage roster**: its class's name plus one `SynopsisEntry`
  (disposition + `MemberKind`) per declaration. The roster is the validator's input for the
  coverage invariant and the hidden-name checks (§9). The document additionally carries four
  validator channels the front end alone can populate: `foreign_namespaces` (the
  implementation namespaces whose qualifiers survive the mapping, wherever their
  declarations live — only a `std`-rooted qualifier like `std::ranges::` is exempt, being
  the standard's own vocabulary), `foreign_declarations` (`ForeignDeclaration` records naming
  a *bare* reference whose declaration this run never documents — the unqualified complement
  of `foreign_namespaces`, issue #84), `implementation_records` (`ImplementationRecord`
  records naming a class defined in an implementation namespace with no marker, issue #482),
  and `unextracted_uses` (`BodyUse` records naming the members reached by bodies that never
  become wording).
- Itemdecl index entries are optional metadata with the draft's eight editorial
  kinds: global, constructor, destructor, member, memberx, memberexpos, zombie,
  and misc. The draft backend expands them to `\indexlibrary…`; others drop
  them. An index macro in a description's running text is not one of these but
  an `ir::IndexInline` in the prose. Synopsis indexes use a `library-index` code span instead, because the
  migrating draft form both prints and indexes the covered name: an empty
  payload renders `\libglobal`, and an enclosing-class payload renders
  `\libmember`. Non-draft backends preserve the covered name and drop the index.
- A concept named in code is a `concept` span, which the draft backend renders
  `\libconcept`, and a concept's own name in its itemdecl is a
  `concept-definition` span, rendered `\deflibconcept`, which is the concept's
  index entry, so that item has no `\indexlibraryglobal` (issue #539). The
  draft's build fails on a concept name in code without one. An
  exposition-only concept named in code is an `expos-concept` span, from a
  header and from the draft's `\exposconcept` alike, which the draft backend
  renders `\exposconcept` and the others as they render an `exposid`; its
  own name in its definition stays an `exposid`; a docblock writes it as the draft's listings do,
  `` `@\exposconcept{different-from}@<P, pair>` ``.
- A macro a header synopsis specifies, a `#define` with a `//! \specified`
  docblock directly above it, is a `macro` span on its name, which the draft
  backend renders `\libmacro`. The region writes it outside `namespace std`
  in source order, closing the enclosure before it and opening it again after
  it, as [cstddef.syn] writes `#define NULL`; every macro without the marker
  is the implementation's own and stays out (issue #494).
- Derive only editorial categories determined by AST identity. Constructors and
  destructors use their enclosing class; ordinary methods and documented
  in-class aliases are members; namespace functions, including hidden friends,
  are globals. Synopsis spans cover record names and visible unmarked aliases
  that have no itemdecl. Do not infer memberx, memberexpos, zombie, or misc.
  Grouped declarations retain a stable exact-value union of their indexes, so overloads
  index once and differently named aliases all survive.
- An ItemDecl also carries the **semantic entity names** its signatures declare. Unlike
  the optional editorial index above, this validator-only metadata is complete for every
  parsed declaration, including an undefined record primary that intentionally has no draft
  index entry. Grouping preserves the names alongside the signatures. The paper-wide
  validation path unions them with visible synopsis-roster names, so normative entities
  specified by a sibling document are visible across the paper (issue #109); recovering a
  declaration's identity from its formatted code text would violate §2's AST-for-structure
  rule.
- `Document::paper_entities` carries semantic names intentionally available to
  the paper despite having no rendered node. The front end records
  `\elsewhere` declarations and exposition-only namespace `using`
  declarations there; multi-document validation unions them with synopsis and
  ItemDecl names (issue #113, decision `paper-visible-names`).
- **Serializable** (`--emit-ir`): one JSON schema for emit and parse
  ([json-single-schema](decisions/json-single-schema.md)); `ir::emit_json` (`ir_json.hpp`)
  returns a `std::string` and `parse_document`/`parse_item`/`parse_code` read it back, with the round-trip
  invariant holding over every node, span, index, element kind, and disposition.
  Legacy description slots normalize to ordered bodies when read. New item nodes
  use `item-v4`, so older readers reject the changed contract visibly rather than
  skipping body content (decision [ordered-description-bodies](decisions/ordered-description-bodies.md)).
  The serialized form decouples the wg21org exporter and enables backend-independent golden
  tests.
- **Change marks** ([ir-level-diff](decisions/ir-level-diff.md),
  [plans/wording-diff.md](plans/wording-diff.md)): the wording diff's
  record of what a revision added or removed, carried in the IR because a `::: add` div or
  the draft's `\added` is an editing instruction, semantic to the paper, not typography.
  `Change` (`Same`, `Added`, `Removed`, and `Elided`, below) sits on every node kind, on a
  `DescriptionElement`, and on every block of a description body (`block_change` reads it off
  either body variant); a mark on a node covers everything beneath it and marks never nest.
  Prose carries a `ChangedInline`, a marked run of `PlainInline`s (the four unmarked inline
  kinds, a separate non-recursive variant), so a `\tcode` is marked whole or not at all.
  A run, a term and a footnote are the three inline kinds that hold other inlines, and what
  they hold is prose of the paragraph they stand in. A reader that wants a paragraph's code
  or its words, whatever holds them, takes its leaves (`ir::leaf_inlines`, a vector of
  `LeafInline`, the nine kinds that hold nothing), and `ir::inline_text` and
  `ir::paragraph_text` are what an inline and a paragraph say with the markup off. The
  validator's prose checks and the differ's similarity key read through these, so a new kind
  is said to be a leaf or not in one place. Code
  carries a `ChangeRun` table beside the span table rather than two more `SpanKind`s, because a
  run contains its spans whole; a run never crosses a line end, the draft's `@...@` escape
  being line-local. Every mark serializes under a key the schema omits at `Same` (and
  `changes` when empty), so a document emitted before the marks existed, and every unmarked
  document after, reads and re-emits byte for byte. `change_of`, `with_change` and
  `all_marked` reach the mark on a node of any kind; paper mode is `all_marked(..., Added)`,
  the diff of an empty baseline. `Elided` is the `items` context's fourth answer: unchanged
  and not shown, on one `FreeParagraph` standing in for a run of unchanged children, which
  every backend renders as its unnumbered ellipsis line. Under `decls`, an elided
  `BodyParagraph` similarly replaces an unchanged item description without a label or number.
- **Typesetting the draft's source carries** is in the IR, off to the side of the wording. The
  draft has a no-italic-correction twin of each italic macro (`\exposidnc`, `\placeholdernc`,
  `\seebelownc`, `\impdefnc`, `\exposconceptnc`) and its source chooses between the two by
  hand, so a paper that inherits a paragraph with `\asdraft` can only print the draft's text if
  the choice survives the import. `Span::no_correction` is three-state: unset is the plain
  macro, in a listing as in prose, which is what every generated span has and what the draft's
  source writes in a listing thirteen times in fourteen (issue #341), and the importer sets it
  only where the draft wrote the twin. An extracted declaration that pairs with a baseline
  declaration takes the baseline's form for each span the two share (`inherit`), and an
  extracted synopsis takes the forms of the baseline's synopsis of its class, so the one token
  a paper does not change is not the one token its wording differs in.
  `PlaceholderInline` and `ConceptRef` carry a plain flag, since prose takes the plain macro.
  The draft's line-break hints inside code (`\brk`, `\-`, `\linebreak`, `\newline`) are the
  other half: `CodeText::hints`, a third
  table beside `spans` and `changes`, each `LayoutHint` an offset into the text, a kind, and
  whether the draft wrote the empty group after the macro. A table, and not zero-width spans
  or the macro left in the text, because a hint can sit inside a span's name
  (`\exposid{bound-en\-tity}`) and spans do not nest, and because code text and span payloads
  that stay clean are what let the differ, the validator and the other two backends read the
  name and not the LaTeX. Only a backend writing draft LaTeX reads any of this: the shared
  span walk (`backend/code_spans.hpp`) takes a hint writer that defaults to writing nothing,
  and writes a hint between the pieces of escaped text or into a span's payload.
  One pair of hints is not about line breaking: `Reflexpr` and `ReflexprEnd`
  stand around a `\reflexpr` whose argument holds spans, which no span can
  (spans do not nest). A writer of draft LaTeX writes `\reflexpr{` in place of
  the two carets at the first (`ir::hint_width`) and `}` at the second; every
  other consumer reads the carets and the argument's own spans.
- **Where imported code came from** is beside it too: `CodeText::origin`, a shared
  `CodeSource` holding the file and, for each byte of the text, the range of the file it stands
  for (a span read from an `@...@` escape stands for the whole escape). It compares equal to
  every other and is not serialized, so it is never wording. The importer records it for the
  listings it reads, and only `backend/draft_edit` reads it, to place a paper's code changes in
  the draft's own source (`generate --apply-to-draft`).
  `without_typesetting` strips all of it, and the wording diff compares through it: two
  pieces that differ only there are the same wording, and the current revision's is kept.
  Code the diff does change is rebuilt from tokens and comes out with no hints.
  Prose has the same hints, in the same shape: a hint table on `TextInline` for running text,
  and on `PlaceholderInline`, `OldConceptRef` and `ConceptRef` for a hint inside the name
  (`\oldconcept{Unary\-Type\-Trait}`), with offsets into the text or the name. The draft's
  forced break in running text, `\\`, is a hint there too (`LayoutHintKind::ForcedBreak`). A hint that
  sits between two other inlines is a `TextInline` with a hint and no text. The diff cuts a
  text's hints along with its words (`ir::text_piece`, `ir::append_text`), so a paragraph it
  rebuilds keeps the hints in and beside the words it keeps. The draft's tie (`~`) is a hint
  of the same table, on the space it stands for (`LayoutHintKind::Tie`, `ir::tied_space`): the
  text has a plain space, so the words either side are two words to everything that reads the
  text, and a writer that writes the tie writes it in place of that space. It is the one hint
  the other two backends write, in running text only, as their own no-break space
  (`backend/tied_text.hpp`): the rest are advice to TeX's line breaker, and a tie is a
  statement about the wording's layout that holds in any target.
- **The wording diff** (`diff.hpp`, [plans/wording-diff.md](plans/wording-diff.md)):
  `diff::compare(baseline, current, options)` is the current document marked with what the
  revision added and removed. Structural where the IR has structure: among siblings a
  `Section` matches by stable name, a `Synopsis` by class, a `SpecItem` by its entities and
  signatures and then by entities alone (an overload set whose signature changed is one item
  with a code run); elements pair by kind in order; body blocks pair by kind and, for
  paragraphs and tables, by word similarity or stable name, a lone block always pairing with a
  lone block of its kind. A sequence diff (`diff/sequence.hpp`, Myers' shortest script with
  git's island cleanup) runs only where the content is a sequence: paragraphs word by word
  with code inlines and references atomic, code line by line and then token by token with
  spans atomic, a run never crossing a line end. Whatever the baseline had and the current
  lacks is carried over marked `Removed`, so the marked document holds both revisions' text;
  kept tokens take the current revision's spacing. A mark spans the changed tokens and not the
  whitespace around them (`\added{constexpr} R`), and a removal directly followed by an
  addition abuts it (`\removed{a}\added{b}`). Three laws hold and are tested: a document
  against itself under `all` is itself, an empty baseline marks every top-level node `Added`
  and nothing beneath (which is paper mode), and stripping either side of the marks gives back
  that revision, up to runs of whitespace. `Context` is `changed` (drop unchanged top-level
  nodes; the default), `all`, or `items` (also elide unchanged children of a changed section,
  an unchanged subsection keeping its own heading over one ellipsis, and one ellipsis wherever
  elisions would meet, across a section's end as well), or `decls` (the same section
  elision, plus one unnumbered ellipsis for a retained item's unchanged, nonempty
  description; changed descriptions and added or removed items stay whole).

Item descriptions carry an ordered `leading` body followed by their canonical
labelled elements. Item nodes emit `item-v4`; readers accept `item-v3`, `item-v2`
and legacy `item`. The new discriminator prevents a body-only reader from
silently ignoring leading wording. The semantic content predicate is
`ir::has_description`, shared by rendering, grouping, routing, and coverage.

## 8. Backends (serializers)

Same-kind element merging concatenates complete bodies in stable order, coalescing
adjacent itemizations while preserving every table and paragraph boundary. Each
backend renders blocks in that order and writes an element's label only once.

All backends emit **standalone fragments for transclusion**; the including
document owns framing. Fragment paths derive from stable names
(`optional.ctor.tex|md|org`), default split granularity per `\rSec3`.
Rendering the same document is idempotent, but split output is not pruned: the
ordered manifest is the caller's source of truth for reconciling stale files.

**Where a top-level section starts is two options, not one**, because it is two
quantities: `--base-section-depth` is the LaTeX backend's `\rSec` depth (3 by
default, the split granularity above), and `--base-heading-level` is the
markdown or org level a paper's wording sits at beneath the heading that
introduces it (2 by default). Each is a usage error on the backends that do not
measure in its unit, and one flag feeding both fields would collapse exactly
the distinction `mpark.hpp` and `org.hpp` are written to preserve
([wording-base-level](decisions/wording-base-level.md), issue #97).
The base moves the origin and nothing else — a nested section is always one
step below its parent, mpark saturates that *descent* at markdown's sixth
heading and org has no such limit — and since a fragment *is* a document, a
`--split` fragment starts at the same base a whole render does.

**A top-level section's draft number is the author's to give**
(`--section-number <stable-name>=<number>`, latex only, issue #265): a fragment
cannot know which subclause it is, and inside the draft macros' `wording`
environment an unknown number prints as a glyph. The latex backend writes
`\clausenumber{N}` ahead of the section's `\rSec`, guarded by `\ifdefined`;
the macro itself belongs to the draft macros. This is the one wording form not
yet in all three backends, because mpark and org have no macro to call; the
option is a usage error there, not an ignored flag. A name that matches no
top-level section of the paper is an error, as is an empty number and a second number for
one name. The name is checked against the documents as they came, before a wording diff
drops the sections that did not change (issue #287): a section's number is a fact about the
paper, so a build may list every section's and keep working when one stops changing. The
number of a section the diff leaves out is simply not written.

There are exactly three backends, and **adding wording to one means adding it to all three**:

- **Draft LaTeX** (`backend/latex.cpp`): `\begin{itemdecl}` / `\begin{itemdescr}` / `\pnum` /
  description macros; `@\exposid{...}@` escapes in code (`\exposid` in prose), unless the
  span says the draft wrote the no-correction twin (`Span::no_correction`, §7);
  `\ref`/`\iref`; `\tcode`, `\libconcept` (`\exposconcept` for an exposition-only concept),
  `\placeholder` (`\cv{}` for `cv`, `\cvqual` for another placeholder that stands for
  cv-qualifiers) and `\oldconcept` inlines; exact `lib2dtab2` tables, and a `Table2D` read from
  a `floattable` written back as one, with its column specification (`floattable_columns`), and a
  `Table` as the environment it was; a
  list item's blocks (`ir::ListItem::blocks`, a description body, so a nested list, a note
  and an example among them) directly after its
  `\item` line; all eight
  `\indexlibrary…` itemdecl forms and the `\libglobal`/`\libmember` synopsis spans,
  and `\libconcept`/`\deflibconcept`/`\libmacro` in code.
  A change mark (§7) renders in `macros.tex`'s own vocabulary: a marked node or element in
  `addedblock` / `removedblock`, a prose run as `\added{...}` / `\removed{...}` with the mark
  inside each `\tcode` in it (`\tcode{\removed{x}}`, since wg21-latex's marks are ulem's and
  lose a `\tcode` inside them), a code run as `@\added{...}@` with its text escaped as LaTeX
  text and the spans inside it in their escaped form (`\exposid{x}`, `draft_span_escaped`),
  the run having opened the escape. Paper mode (`--paper`), once
  refused here for want of anything to emit, is the empty-baseline diff: adjacent marked
  top-level nodes share one `addedblock`. `render_to_string` is the backend's whole surface.
- **mpark/wg21** (`backend/mpark.cpp`): the framework's pandoc markdown. One `::: wording`
  div per top-level node, `[#]{.pnum}` / `[#.#]{.pnum}` auto-numbering,
  `## Title [stable.name](){.sref} {-}` headings (a stable name is always an `.sref` *link*,
  which the framework prints as the bare `[x]`; a span it prints with the draft's title in front,
  issue #412), ```` ```cpp ```` fences, native pipe tables
  with caption anchors; index entries dropped. A change mark (§7) renders as the framework's
  editing instruction: a marked node or element in a `::: add` / `::: rm` div, a prose run as
  `[...]{.add}` / `[...]{.rm}`, a code run as `@[...]{.add}@` with the spans inside it in the
  `*x*` form the `$x$` shorthand abbreviates, since the run has opened the `@...@` already.
  Only an *added* paragraph takes the `x`, `x+1`, `x+2` literal in place of `[#]{.pnum}`; a
  retained or removed one keeps `#` and its number in the draft. The literals are one
  ascending run over the whole fragment, across every `::: wording` div in it, read back off
  the rendered text by the divs this backend wrote. The run does *not* restart per div the way
  `[#]` numbering does: the framework's filter counts `#` across divs and does not count a
  literal at all, so a per-div restart emitted `x` again at the top of each one (issue #57).
  Paper mode (`--paper`) is the empty-baseline diff: every top-level node marked added, which
  a run of adjacent marked top-level nodes renders as one `::: add` div outside their wording
  divs.
  The italic inlines (`PlaceholderInline`, `OldConceptRef`) look in mpark and org like what the
  draft prints, in the target's own emphasis: `*x*` and `*Cpp17X*` in mpark, a LaTeX/HTML export
  snippet in org, because org's `/x/` fails beside the punctuation these names sit against. Those
  targets are not semantic markup the way the draft's macros are; the look is the contract.
  The two span kinds the draft's own listings need follow the same rule. `CvQualifier` (the
  draft's `\cvqual{x}`) is italic as a `Placeholder` is, and LaTeX writes the macro the draft
  uses. `Optional` (`\opt{x}`) covers code that may be absent and prints it with an italic
  subscript "opt": `\opt{x}` in LaTeX, with the argument escaped as text because a macro argument
  is text mode in a listing's escape too; `x@~_opt_~@` in mpark, the framework manual's own
  spelling; `x<sub><var>opt</var></sub>` in org's HTML. Neither macro sets the code font, so a
  code inline that is one of them whole keeps its `\tcode`, as a placeholder does.
  Mathematics the draft writes inside code is two more kinds. `MathVariable` (`$i$`) is italic:
  `$i$` in LaTeX and, by the shorthand, in mpark; `<var>i</var>` in org's HTML. `Subscript`
  (`$_i$`) is a subscript, a name in italics and a number upright as mathematics sets them:
  `@~_i_~@` and `@~1~@` in mpark, `<sub>` in org's HTML, and in LaTeX the mathematics again, with
  a group when the subscript is longer than one character. The code's text has the subscript
  after an underscore (`T_i`), which is how a reader of the text alone would write it.
  `Ellipsis` (`$\dotsc$`) is the elements left out of a sequence, with the text `...`, which is
  what mpark and org write. In LaTeX a subscript and what it is on are one run of mathematics:
  a `MathVariable` directly before a `Subscript` is written `$r_K$`, and a `MathOpen` hint, kept
  in `CodeText::hints` with the line-break hints, says the draft opened the mathematics before
  the code the subscript is on, `$\tcode{T}_i$`. That is the draft's other spelling of `T$_i$`
  and prints the same, so it is typesetting and not a kind: the two are the same IR to the
  differ and to the other backends, and only `draft_code_inline` reads the hint.
  `CodeSubscript` (`$i_\tcode{x}$`) is code as a subscript, upright. `Ordinal`
  (`$i^\text{th}$`) is an ordinal suffix, a superscript in mpark (`^th^`) and org (`<sup>`),
  and in LaTeX it closes the mathematics that the variable or code before it opened, as a
  subscript does; a placeholder directly before a subscript opens it too. `Math` holds
  mathematics with no other kind as its LaTeX, written back verbatim in LaTeX, as TeX between
  dollars in mpark's `@...@`, and between `\(` and `\)` in org's HTML, outside the `<code>`,
  which MathJax does not read. A `CodeInline` with `mathematics` set is the same code and spans
  written in running text and not in a `\tcode` (`$\tcode{T}_i$` in prose): LaTeX leaves off
  the `\tcode`, and mpark and org put only its code in the code font (issue #339).
  The same rule places the three inlines that differ from a relative by one flag. A `ConceptRef`
  that is `exposition` (the draft's `\exposconcept`) is italic in the code font, as an
  exposition-only identifier is: `` `$x$` `` in mpark, an export snippet in org. A
  `PlaceholderInline` that is a `cv_qualifier` (`\cvqual`) looks like any placeholder. A
  `RefInline` that is `bare` (`\ref` in prose) is the reference without its parentheses.
  A fragment asks for the draft's code size when it needs it (issue #446). Code is wrapped at
  the draft's 97 columns (§3.6) and the framework's PDF, which sets code a size larger than
  the draft does, holds 89 (`kStockCodeColumns`). A fragment with a code block wider than
  that opens with a raw-LaTeX block that begins a TeX group and redefines `Highlighting`, the
  environment pandoc sets a code block in, at `\small`, and closes with one that ends the
  group. Blocks only: code in running text is set by `\Verb` and keeps the size of its prose,
  as in the draft. What is measured is the IR's code, a synopsis, an item declaration and
  the code blocks of a description, and not the rendered Markdown, whose markup has no
  width on the page. A fragment that fits is left at the paper's size, and so is the paper
  around a fragment that does not. The HTML never sees the request.
- **org** (`backend/org.cpp`): org for the `wg21org` exporter. `** Title [stable.name]`
  headings, `/Effects/:` element labels, `~code~` inlines, and code in
  `#+begin_codeblock` / `#+begin_itemdecl` **special** blocks, which the exporter passes to
  the draft's own listings environments. Normative paragraphs use `#+begin_pnum` special
  blocks. Every generated section carries `:UNNUMBERED: t`, the counterpart of mpark's
  `{-}` heading attribute; top-level sections also carry `:WG21_WORDING: t` so wg21org can
  apply draft paragraph numbering and presentation to each complete generated subtree.
  Stable-name references use real Org links with target-specific snippets for their literal
  bracketed descriptions. Tables are named, captioned native org tables; target-neutral
  `#+ATTR_WG21: :columns ...` proportions become `longtable` widths in LaTeX and `<col>`
  widths in HTML.
  A change mark (§7) renders in wg21org's forms: a marked section carries `:WG21_CHANGE: add`
  or `rm` in its properties, a marked leaf or element sits in an `addedblock` /
  `removedblock` special block (which org's stock export turns into the draft's environment
  of that name), a prose run is an `[[insert:][...]]` / `[[delete:][...]]` link whose
  cross-references are the `{{{sref(name)}}}` macro (org links do not nest), and a code run is
  the draft's own `@\added{...}@`, as the LaTeX backend writes it, except that a span inside
  the run is a nested escape with its own `@` delimiters, the form wg21org reads
  (`@\removed{@\exposid{val}@}@`), and the run's text is not escaped for LaTeX. Only a `pnum`
  under an added section or inside an `addedblock` takes an `x`, `x+1`, ... label, one run
  over the fragment, read back off the rendered text. Paper mode is the empty-baseline diff:
  every top-level node marked added.

Shared substrate: `render_code_spans` (`backend/code_spans.hpp`) walks a span table, handing each
backend's single `escape_span` both the semantic span and the covered source spelling; the
`RenderF`/`RenderedSectionF`/`render_fmap` algebra (`backend/render_fold.hpp`) is what all three backends are
written against ([backend-direct-algebra](decisions/backend-direct-algebra.md),
[no-typeclass-objects](decisions/no-typeclass-objects.md)). Before touching any of them:

- A description element's *label* ("Preconditions" for `\expects`, "Error conditions" for
  `\errors`) comes from `backend::element_label` (`backend/element_label.hpp`), not from `ir::element_name`, which
  spells the LaTeX macro and is simultaneously the IR's frozen JSON key. The two agree on
  eight of fifteen kinds, which is exactly enough to make a hand-written table look right
  and be wrong.
- mpark's span escape is `$x$` (its shorthand for `@*x*@`) and it is **not**
  backslash-escaped: the framework's scanner has no backslash handling, so a literal `@` or
  `$` in code text is passed through; the note on `render_code` in `mpark.cpp` says why, so
  do not "fix" it. The mpark backend also has no whole-span special case
  where LaTeX has one, because backticks supply the code font that `\tcode` supplies there;
  `mpark.test.cpp` asserts the opposite of its `latex.test.cpp` twin on purpose.
- `SpanKind::Ref` is a cross-reference **inside a code comment** and `ir::RefInline` is the
  prose one: they render `\ref{x}` / `@[x](){.sref}@` and `\iref{x}` / `([x](){.sref})`
  respectively, and the parentheses belong to the prose form only. The draft also writes `\ref`
  in prose, for the number a sentence reads as a noun ("Within subclause~`\ref{x}`, ..."): that
  is a `RefInline` with `bare` set, `\ref{x}` / `[x](){.sref}`, and still not a span. A Ref span is also the one
  kind LaTeX does *not* wrap in `@…@`, because the draft's `macros.tex` sets `texcl=true` and
  a `//` comment in a `codeblock` is already in TeX mode.
- The draft's `\tcode` argument is text mode. Escape literal code characters
  (`&`, `#`, `%`, braces, `$`, `~`, `^`, and backslash) before inserting
  semantic span macros. The draft loads the `underscore` package, so `_` stays
  literal in both code inlines and prose. The shared span walk accepts a literal-text escape
  hook for this purpose; listings keep its identity default. Table prose
  escapes its own ampersands before assembly, so a code inline is escaped
  once. Org's LaTeX inline snippets use the same `draft_code_inline` helper.
  The wg21org HTML exporter resolves that same `\ref{x}` to a local `CUSTOM_ID` when the
  paper defines `x`, and to `eel.is/c++draft/x` otherwise.
- The org backend has **no escape convention of its own**, because its code blocks are not
  code blocks: `#+begin_codeblock`/`#+begin_itemdecl` are org *special* blocks, which org's
  stock `org-latex-special-block` exports to `\begin{codeblock}` / `\begin{itemdecl}` (the
  draft's own `lstnewenvironment`s), reaching a wg21org paper via `common.tex`'s
  `\input{stdtex/macros}`. So `escapechar=@` and `texcl=true` are genuinely in force inside
  them, and the bytes there are the *same bytes* the LaTeX backend emits (verified by diffing
  the two renderings of one IR). That is why `draft_span_prose` / `draft_span_codeblock` /
  `draft_code_inline` live in `backend/draft_spans.hpp` rather than in `latex.cpp`: two backends
  writing one convention have to write it once. The blocks are not org src blocks: a src
  block's text is the exporter's to route rather than to read, and `{{{macro}}}` or `@…@`
  inside one would break `c++-ts-mode`.
- `LibraryIndex`, the two concept spans and the macro span are the byte-level exceptions to that
  block-interior identity: org preserves the covered name without the LaTeX
  `\libglobal`/`\libmember`/`\libconcept`/`\deflibconcept`/`\libmacro` wrapper, because paper
  fragments do not build the draft index and wg21org's code escapes model none of them.
  Mpark likewise keeps the covered name and drops the index effect.
- Out in org prose `@…@` is inert (it is a listings option), so a code inline carrying a
  span (or a literal `~`, which org's `~code~` cannot escape) leaves org for an
  paired `@@latex:…@@@@html:…@@` export snippets; every other inline is org-native.

**Fragment splitting belongs to no backend.** `render --split <dir>` writes one file per
top-level section, named from its stable name; `fragments::split`
(`include/beman/specgen/fragments.hpp`) does the cutting, and a `Fragment` carries a whole
`ir::Document`, so rendering one is the ordinary `render_to_string(document)` call. Do not add
a fragment-shaped entry point to a backend: per-backend framing already lands per fragment
(mpark's `::: wording` div, org's top-level `:WG21_WORDING:` property) because a fragment *is* a
document; the file extension is the only backend fact in the scheme, and it lives in the
driver. Consequences:

- Top-level nodes outside every section (the class synopses) gather into one root fragment
  whose name is the longest dotted prefix the section names share (`optional`), or whatever
  `--root` says.
- A section with no stable name, two fragments claiming one name, or a name that is not a
  plain dotted identifier is refused rather than written somewhere surprising
  (`usable_as_file_name` is the path-traversal boundary), as are loose nodes with no
  derivable name.
- Nothing is pruned: a renamed section leaves the previous run's file on disk, and the
  ordered manifest specgen prints on stdout (document order, which the directory listing
  loses) is what a caller reconciles against.

## 9. Validation

Informative bodies participate in span, table, reference, and leakage checks.
Their prose is excluded from normative drift evidence and Throws assertions.
Both the normative and informative block vocabularies are descriptor-driven in
saved IR. Backend informative-body visitors handle leaf blocks without recursive
visitation; note and example bodies cannot contain further informative bodies.

`render --validate` runs eight checks over an IR document. An Error makes validation skip
rendering; Warnings and Notes leave the exit code at 0. Findings follow a shared severity and
reporting taxonomy ([expected-error-taxonomy](decisions/expected-error-taxonomy.md)).

**The severity says who has the evidence** (issue #285). A Warning reports something the
validator verified: it holds both sides of what it compared, as when authored prose
contradicts a derived conjunct or a `noexcept` signature carries a *Throws* that throws. A
Note points at something a person has to check outside the tool, because the validator
cannot settle it: that it recognized no authored counterpart for a derived conjunct, that a
private member is unmarked, that a hidden helper is used by a body nothing extracts. The
split is what lets a build gate on one and read the other: `--warnings-as-errors` makes a
Warning stop the render as an Error does, and a Note never fails a run.

1. **Coverage invariant** (Error, either direction): every class-body declaration is exactly
   one of: merged twin, defaulted/deleted, `\omit`ted, a *public data member* — whose
   declaration is its specification, so there is no itemdescr to ask for
   (issue #82) — or paired with a markup block; every markup block resolves to a
   declaration; and every `\ref` group a header uses has a matching
   `\rSec`. The check reads the synopsis roster (§7), and a gathered header synopsis (§3.4)
   is checked like any other: it carries the folded-in classes' rosters, each entry naming
   its declaring class, so a finding says which class it is about even though the node
   itself names none (issue #45). Namespace-scope declarations are outside the invariant,
   including those folded into a gathered synopsis. A documented one produces wording and an
   undocumented one is an implementation helper (§3.3), so neither has a roster entry
   (issue #141).
2. **Leakage checker**: ordered-body paragraph and code collectors cover every body block.
   A paragraph's code is read off its leaves (`ir::leaf_inlines`, §7), so code inside a term,
   a footnote or a changed run is checked with the rest (issue #451).
   Every table is structurally checked, including repeated tables in same-kind elements.
   Every name token in rendered output must resolve to a std-visible
   documented entity, an expos-set member, a template parameter, or a local of the extracted
   body. Four clauses at two severities:
   - **Error** if the leak lands in wording text: an itemdecl, an *Equivalent to:* body, or
     backticked prose naming a member the reader cannot see (e.g. an extracted body calling a
     private `hard_reset()`).
   - **Error** for an unresolved implementation-namespace qualifier anywhere in rendered
     output: wording, itemdecl, and a **synopsis**. A specified namespace's qualifier
     (`views::`, §3.5) is not one: the front end never records it as foreign, since the
     rendered text declares what it names. A finding
     requires an actual qualifier occurrence: a bare English word matching a recorded foreign
     namespace is silent; only that identifier followed by `::` reports. (Hidden roster-name
     checks still inspect every identifier occurrence.) In a synopsis the roster half runs
     for exactly one hidden disposition, **Private** — an unmarked private member's own
     declaration is unconditionally dropped there, so an occurrence of its name is a
     surviving declaration reaching for it (`using type = raw;` naming the elided private
     alias) and cannot be the self-report a `\merge`d or `\omit`ted name would be. That
     premise is about one class, so the roster it reads is the **synopsis's own**, not the
     document's: a private member in one class says nothing about a same-named declaration
     in another. It follows that this half does not run on a gathered header synopsis at
     all — its code is several classes' concatenated, and a bare name there cannot be
     attributed to one of them. The qualifier half stays document-wide, a namespace being
     no class's member.
   - **Error** for a *bare* name whose reference-resolved declaration this run never
     documents (issue #84; `ir::ForeignDeclaration`): the unqualified complement of the
     qualifier clause above, for a helper sharing the header's own namespace so no written
     qualifier ever names it foreign — declared in an included, non-system header, one
     `#include` transitively reaches within this one specgen invocation (no cross-invocation
     reach: two headers generated in separate runs are still two runs). Resolved by the front
     end walking every reference in the main file the same way the qualifier clause's
     `ForeignQualifierCollector` does, classified by where the referenced declaration actually
     lives — main file or a `.syn`-gathered follow (§3.2, not foreign), a system header (the
     standard's own vocabulary, not foreign), or elsewhere (foreign) — never by guessing from
     rendered text alone the way `identifier_runs` does for the other clauses. `\expos`
     already reaches such a header (issue #36), so it is the fixit named first: unlike the
     qualifier clause, there usually *is* a declaration to mark. The clause is resolved but
     *reported* by text, so a spelling this run declares anywhere — an enumerator, a private
     member, an `\omit`ted one — is withheld by the front end and never reaches the validator
     (issue #93,
     [shared-spelling-foreign-name](decisions/shared-spelling-foreign-name.md)): two entities
     may share a word deliberately, and only one of them is foreign. The roster's own
     `documented` set does not settle it, an enumeration's enumerators being text inside an
     itemdecl rather than roster rows.
     A standard-qualified occurrence such as `std::move` is not a bare use of
     an unrelated foreign spelling. Ordinary C++ comment and literal contents
     are excluded from this bare-name occurrence check; the implementation
     qualifier and private-member checks retain their existing reach.
     When `render` receives several `--from-ir` inputs, it validates each document against
     the union of every input's visible roster names, synopsis names, and ItemDecl semantic
     entity names, plus explicit `paper_entities`. A normative entity specified by a sibling
     header — generated there, marked `\elsewhere`, or introduced by an exposition-only
     namespace `using` declaration — is therefore not foreign; a name no document specifies
     remains an Error (issues #109 and #113).
   - **Error** for an unqualified name the header declares in an implementation namespace —
     an unmarked, non-inline nested namespace, which flattens (§3.5) — with no `\expos`, no
     `\omit` and no docblock (issue #482; `ir::ImplementationRecord`). Wherever it renders —
     a class's own synopsis, a header synopsis, an alias that names it — it reads as a public
     name of the enclosing namespace, and a use inside the namespace writes no qualifier for
     the qualifier clause above to find, so the front end records the name. A qualified use
     is that clause's alone, and a spelling some other declaration of the run has is
     withheld, as for `ForeignDeclaration`.
   - **Note** if an undocumented helper **function** appears only in bodies the tool never
     extracts: a documented function without `\effects-equiv` is never printed, so the front
     end records what such bodies name (`unextracted_uses`, §7) and the validator notes any
     the roster says the reader cannot see. Only functions report here: a private data member
     read by a body is the private-data nudge's business, reported once at its declaration
     rather than once per body. A name the wording already leaked draws the Error and no
     note; that is the "only".

   Fixit trichotomy in all cases: mark `\expos`, rewrite in documented terms, or demote to
   authored prose.
3. **noexcept ↔ *Throws:* cross-check** (Warning): an authored *Throws:* contradicting a
   `noexcept` signature. Warn-only for a load-bearing reason: an Error would skip rendering,
   and a wrong *Throws:* paragraph should not cost the whole document. No reverse check, per
   §5.4.
4. **Mandates/Constraints drift** (Warning; Note for a conjunct with no recognized
   counterpart): authored prose vs. the suppressed derivation's
   conjuncts (§5.2), located at the specific assert. Agreement with suppressed
   derivation evidence is quiet; contradiction warns. Separately rendered
   derived/authored duplicates still warn. Same-type prose (`X is [not] the
   same type as Y`) matches `is_same_v<X, Y>` with the corresponding polarity.
   Leading normative `Let X be Y.` bindings substitute complete code identifiers
   within that item; duplicate introductions and cycles cannot establish a match.
   Informative notes/examples supply neither bindings nor drift evidence.
   The reverse direction is checked too: a derived conjunct with no comparable reading
   anywhere in the item's wording — not just its paired element, so a conjunct legitimately
   documented in a sibling element (e.g. `\remarks` instead of `\constraints`) stays silent —
   is reported as having no authored counterpart. That one is a **Note**: the validator
   reads boolean assertions, same-type prose and `Let` bindings, so what it knows is that it
   recognized no counterpart, and whether "is a specialization of `expected`" covers
   `is-expected-specialization<U>::value` is a question about English. `\covers` answers it,
   and an answered one is quiet. A miss on either direction costs nothing; an
   authored `\constraints` that is a strict textual subset of the real `requires`-clause used
   to validate clean, which this closes.
5. **Ordering lint** (Note): authored element order vs. canonical. This rule lives in the
   docblock grammar itself (§4); the pipeline's job is to carry the grammar's diagnostics out
   to the driver rather than compute anything new.
6. **Unmarked private data nudge** (Note): fires only on a class that already marks something
   `\expos` and still leaves a data member unmarked — narrower than "any unmarked private
   data", which reports the filler members of nearly every fixture. The rule it
   enforces: a class that uses `\expos` should mark *all* the state its wording leans on.
7. **Empty synopsis** (Error): a Synopsis whose code is empty, which every backend renders as
   an empty fenced code block — a blank box where a declaration should be. The front end no
   longer produces one (a record declaration that defines nothing becomes an ordinary
   itemdecl, or no node at all — §6), so a finding here means hand-written IR or a front-end
   regression.
8. **Empty item** (Error): a SpecItem carrying neither signatures nor description elements.
   An item with no signatures is legitimate — a class's own description (§6) is exactly that —
   and one with no description is the ordinary undescribed itemdecl; carrying neither renders
   as nothing at all, which is the same silent drop as the check above in the shape that
   leaves no blank box to notice it by.
9. **Label spelling** (Warning): a section's or table's stable name holding anything but
   lowercase letters, digits and dots. It becomes a `\label` in the LaTeX backend, and the
   draft's own build (`tools/check-output.sh`, "bad label") fails on any other spelling, so the
   wording would not survive being pasted into the draft (issue #467).
10. **Group order** (Note): a `\ref` group of a class synopsis that follows a group the
    Standard's synopses put after it: constructors, destructor, assignment, swap, iterators,
    capacity, element access, modifiers, observers, comparisons. The order is one table
    (`synopsis_order`, plan `docs/plans/spectidy-specread.md`, ruling `group-table`) that
    `specgen header tidy` reads too, so the two cannot disagree. A group whose title the
    table does not know is never reported, and a nested class's groups are its own. Nothing in
    the draft's tooling checks this order, and modifiers before observers is provisional.

Validator metadata on a Constraints or Mandates element may include explicit
`\covers [!]predicate` claims (decision `explicit-constraint-coverage`).
Each claim must identify exactly one derived conjunct of that kind and agree
with its polarity. A claim needs wording to be about: its own element's, or,
for an element with no body, the description's leading prose (§5.2, the
stand-in a class's leading prose leaves behind). Claims neither render nor participate in leakage checks;
recognizable contradictions and unrelated missing counterparts remain findings.
Items emit as `item-v4`, accepting legacy `item`, `item-v2`, and `item-v3` on
input, so older readers cannot silently discard coverage claims.

## 10. Testing strategy

- **Grammar unit tests**: parser over strings, no clang.
- **IR migration tests**: legacy item/description fields normalize into ordered
  bodies; new bodies round-trip; mixed legacy/new bodies fail. Tagged variants
  resolve their tag before reading fields, so late tags and overlapping table
  field names preserve their selected payload.
- **Golden files per backend**; IR goldens via `--emit-ir`. The golden harness
  ([golden-test-harness](decisions/golden-test-harness.md), `tests/golden/`,
  `run-golden.cmake`) registers each case as ctest → driver → `cmake -E compare_files`, in
  five modes:
  - `MODE=render` — render checked-in `expected.json` through a backend; a `BACKEND` argument
    registers `golden.<case>.<backend>` comparing `expected.md` / `expected.org`, so one
    input renders to one expected file per backend. `diff_marks` renders one hand-marked IR
    (§7) through all three, and `paper_mode`, `paper_mode_org` and `paper_mode_latex` pin that
    `--paper` is the empty-baseline diff byte for byte. A `BASELINE_IR` argument makes the
    render a diff (`--baseline-ir`), with `DIFF_CONTEXT` its level.
  - `MODE=generate` with a `BASELINE` header is the wording diff by the one-pass route: the
    `expected.json` is the *marked* document, the `.singlepass` sibling passes the baseline on
    its one-pass side and renders the marked IR plain on its two-pass side, and a `SELFDIFF_IR`
    argument registers `.selfdiff`, the identity law at the command line. The corpus pair
    `tests/corpus/diff/gadget.before.hpp` / `gadget.after.hpp` carries all of it: each header
    an ordinary golden, `diff_gadget` their diff, `diff_gadget_items` the same under `items`,
    the `_wording` cases its rendering in every backend, and `diff_gadget_render` the same
    mpark bytes by the `render --baseline-ir` route.
  - `MODE=validate` — stderr compared, exit 1 required unless `EXPECT_EXIT` says otherwise.
  - `MODE=generate` — run the front end over a corpus header; each case also registers a
    `.roundtrip` sibling (emit → parse → emit), a `.validate` sibling running
    `render --validate` over the checked-in `expected.json`, and a `.singlepass` sibling
    (`run-single-pass.cmake`) demanding that `generate <header>` render the same bytes
    `render --from-ir <expected.json>` does — the single-pass path against the two-pass one,
    with no third golden to maintain.
  - `MODE=diagnose` — a header's build-time stderr compared, run from the header's own
    directory so printed paths are relative.
  - `MODE=split` — the driver runs **twice** from a scratch directory with a relative
    `--split wording`, and the case compares the printed manifest, the *set* of files
    written, and each file against `expected.<backend>/`. Any change to a backend's
    document-level framing therefore moves the fragments goldens as well as that backend's
    own. `make goldens` regenerates wholesale.
- **Corpus** (`tests/corpus/*.hpp`): hand-curated Beman-style headers, hermetic by design
  ([hermetic-corpus](decisions/hermetic-corpus.md)): no external includes, so generation is
  reproducible anywhere. Corpus headers are clang-format-controlled, and their formatting is
  part of the extracted output, so goldens are regenerated after a header is reformatted.
  Every corpus header must satisfy the §9 coverage invariant and, by convention, validate
  clean, with four standing findings, each **pinned rather than skipped**:
  - `spec_namespace.hpp` is the fixture for a foreign qualifier surviving at all; it is
    registered `NO_VALIDATE` and its Error is pinned by its own validate golden. That is the
    opt-out to reuse if another header ever needs one; pin the diagnostic, never just skip
    the case. `spec_foreign_include.hpp` takes the same opt-out for the qualifier whose
    namespace is declared in an included header rather than the main file, and
    `spec_private_alias.hpp` for a synopsis declaration naming an elided private alias.
  - `spec_optional.hpp`'s default constructor calls the undocumented `hard_reset()`, and a
    validate golden pins the resulting Note. It needs no `NO_VALIDATE`: a Note leaves the
    exit code at 0.
- **Paired fixtures watch differential invariants.** `spec_doxygen.hpp` is
  `spec_widget.hpp` with Doxygen added at every position, and its expected IR is the widget
  skeleton's modulo the rename; if comment handling changes, the signal is those two goldens
  diverging together. `spec_doxygen_only.hpp` (a header documented entirely in
  Doxygen) has two goldens: the parse-and-round-trip, and a validate golden expecting one
  coverage Error per declaration and nothing else. Those Errors are the *desired* output;
  the failure the fixture exists to catch is silence, which would mean `@brief` prose had
  been promoted into wording.
- **The examples document's output is checked, not asserted.** Every command in
  `docs/examples.org` is a script under `examples/cli/`, and every output it shows is a file
  that script actually wrote, captured under `examples/cli/output/` by
  `examples/cli/run-all.sh` and checked in. Two kinds of ctest case cover them
  (`ctest -R examples.`): `examples.parity.*` compares a captured file against its golden
  twin and runs no binary at all: transitive proof, since the golden case already pins that
  file to what specgen printed; `examples.rerun.*` re-runs a script with the build's driver
  and compares everything it wrote, covering outputs with no golden twin. A script claiming a
  golden twin must reproduce the harness's invocation exactly, `--no-compile-commands`
  included, or parity breaks; captured files must contain no absolute path, which is why the
  diagnostics capture runs from the header's own directory and the fragment splits run from
  inside their output directory with a relative `--split wording`. Captures are regenerated
  from a non-sanitizer build and committed.
  The document's checked-in GFM export, `docs/examples.md`, embeds every file the document
  transcludes, and `examples.export.current` checks that it embeds their current text, byte
  for byte, without needing the Emacs that exporting does (issue #294). The export had
  fallen several releases behind unnoticed, and had stopped working: org-transclusion
  wraps a file's text in a source block as it is, so an org capture's first headline ended
  its block and the rest was exported as part of the document, until a capture with
  wg21org's change links made the export fail on a link it could not resolve. The export
  setup now comma-escapes transcluded text on the way in, which org removes again when it
  exports the block.
- **Acid test (draft)**: reverse-engineer [optional] into a Beman-style header;
  diff generated LaTeX against the std source. The residual diff enumerates
  missing markers and tunes the FormatStyle. The measurement against the untouched upstream
  `beman/optional/optional.hpp` is likewise out of tree, reproduced by the acid procedure
  instead of ctest (the corpus stays hermetic).
- **Acid test (mpark)**: render fragments through the wg21 pandoc pipeline.
- **Golden trio** (from optional.hpp, covering every derivation path):
  `emplace` (Mandates from assert + effects prose), `value_or` (Mandates +
  `\effects-equiv`), a converting constructor (long Constraints list, `detail::`
  leakage path).
- **Known unit-test-only guards** — holes the golden suite cannot see, watched by unit tests
  alone: no corpus string holds a control character at or above 0x10, so nothing in the
  golden suite can distinguish `{:02x}` from `{:02X}` in `write_json_string` (the IR unit tests are the only check on
  JSON-escaping changes); and no generate-mode golden renders to
  `.tex`, so the LaTeX span-escape rules above are guarded by `latex.test.cpp` plus the one
  `.tex` fragments golden, which is where the bare `\ref{…}` in a synopsis group comment is
  covered by something other than a unit test.

---

## 11. Component inventory

The build assembles the tool from these components, each following the shared CMake recipe
([component-recipe](decisions/component-recipe.md)). Shared low-level utilities live in
`foundation/`, consumed as a subtree with a local divergence log
([subtree-consumption](decisions/subtree-consumption.md)).

- **Semantic IR** — `include/beman/specgen/ir.hpp`, `src/beman/specgen/ir.cpp`.
  The §7 node vocabulary: spans and `CodeText`, prose inlines and paragraphs, the fifteen
  `ElementKind`s in canonical order, `DescriptionElement` + `EquivalentTo`,
  `ItemDecl` (signatures plus semantic entity names)/`ItemDescr`/`SpecItem`, `IndexEntry`,
  `Section`/`Synopsis`/`FreeParagraph`/
  `Document`, the coverage roster (`Disposition`, `MemberKind`, `SynopsisEntry`), the
  validator channels (`paper_entities`, `foreign_namespaces`, `foreign_declarations`,
  `unextracted_uses`), the change marks (`Change`, `ChangeRun`, `ChangedInline`,
  `PlainInline`, `change_of`, `with_change`, `all_marked`), the reading projections of
  prose (`LeafInline`, `leaf_inlines`, `inline_text`, `paragraph_text`), and
  `canonicalize()`.
- **IR serialization** — `include/beman/specgen/ir_json.hpp`, `src/beman/specgen/ir_json.cpp`.
  JSON round trip: `emit_json` (returns a `std::string`) and `parse_document`/`parse_item`/
  `parse_code` (return `std::expected<T, ParseError>`); one descriptor table per IR type
  drives both directions, on the generic `json/` components. Above `ir`, and depended on
  only by the driver, the examples, and tests.
- **JSON** — `include/beman/specgen/json/`, namespace `json`, three
  IR-agnostic header-only components: `writer.hpp` (escaping and the comma-placing scopes),
  `reader.hpp` (the `Reader` lexer), and `descriptor.hpp` (the per-type schema tables and the
  emit and parse walkers over them, on the other two).
- **Docblock grammar** — `include/beman/specgen/docblock.hpp`,
  `src/beman/specgen/docblock.cpp`. Decoration stripping for the §1 comment vocabulary, the
  §4.1 element tags, the §4.3 structural markers, the multi-paragraph rule, backtick inlines,
  cross-checks, three-severity diagnostics.
- **Lowering** — `include/beman/specgen/lower.hpp`, `src/beman/specgen/lower.cpp`.
  `lowering::lower`: `grammar::Docblock` → `ir::ItemDescr`; prose inline mapping, marker
  interpretation, placement/visibility directives carried out of band, canonicalization.
- **Conjunct renderer** — `include/beman/specgen/conjuncts.hpp`,
  `src/beman/specgen/conjuncts.cpp`. The §5.3 sentence/itemize rendering shared by
  Constraints and Mandates.
- **LaTeX backend** — `include/beman/specgen/backend/latex.hpp`,
  `src/beman/specgen/backend/latex.cpp`. Draft LaTeX per §8; `render_to_string` is the whole
  surface.
- **mpark backend** — `include/beman/specgen/backend/mpark.hpp`,
  `src/beman/specgen/backend/mpark.cpp`. The wg21 framework's pandoc markdown per §8,
  including paper mode.
- **org backend** — `include/beman/specgen/backend/org.hpp`,
  `src/beman/specgen/backend/org.cpp`. Org for the `wg21org` exporter per §8,
  including paper mode.
- **Backend substrate** — four header-only components under `include/beman/specgen/backend/`,
  below the backends that use them: `code_spans.hpp` (`render_code_spans`), `render_fold.hpp`
  (the `RenderF`/`render_fmap` algebra), `element_label.hpp` (`element_label`), and
  `draft_spans.hpp` (the shared draft span/inline spellings, `draft_span_prose`,
  `draft_span_escaped`, `draft_span_codeblock`, `draft_code_inline`, and the draft's change
  marks, `draft_change_prose`, `draft_change_codeblock`, `draft_change_environment`).
- **Sequence diff** — `include/beman/specgen/diff/sequence.hpp`, header-only, Tier A.
  Myers' shortest edit script over any two random-access ranges (`edit_script`) and git's
  island-joining cleanup (`join_islands`), for the wording diff
  ([plans/wording-diff.md](plans/wording-diff.md)).
- **Wording diff** — `include/beman/specgen/diff.hpp`, `src/beman/specgen/diff.cpp`, Tier A.
  §7's `diff::compare`: the prose and code tokenizers, the structural matcher over nodes,
  elements and blocks, the three `Context` levels, and `has_marks`.
- **Code tokens** — `include/beman/specgen/code_tokens.hpp`, `src/beman/specgen/code_tokens.cpp`,
  Tier A. The lexer a listing is cut by to be compared with another, and when two tokens are the
  same token (issue #452): a span whole, a word, or one other character, with whitespace
  between them and never one of them. The differ and `backend/draft_edit` both cut with it.
- **Pairing** — `include/beman/specgen/pairing.hpp`, `src/beman/specgen/pairing.cpp`, Tier A.
  Which node of one list is which node of another (issue #452): the names an item declares, how
  alike two declarations read and how alike they must read to pair by reading alone, and the
  claim table with its two orders, first come and best first. The differ, description
  inheritance and `backend/draft_edit` each bring their own rule of who may pair and make their
  claims here, so an overload set pairs one way for the marks, the description and the edit.
  `diff/matching.hpp`'s `best_first_matching`, which the synopsis check and the draft edit's
  signatures pair with, is the same claim table over two ranges.
- **Docblock writer** — `include/beman/specgen/docblock_writer.hpp`,
  `src/beman/specgen/docblock_writer.cpp`, Tier A. The inverse of the docblock grammar (§4): a description as
  the `//!` markup that reads back as it, for the header commands that put the draft's wording above a
  declaration (docs/plans/spectidy-specread.md). Its law is `round_trip`: what the grammar and the lowering make
  of the markup is the wording that was written, as the wording diff compares wording. What a docblock cannot
  say, the writer names in a finding and never drops silently; an exposition-only name in a code inline is the
  front end's to mark (§4.1) and is compared as such. `tools/docblock_census/` counts the law over the draft's
  library clauses; the plan records the count.
- **Draft import** — `include/beman/specgen/draft_import.hpp`,
  `src/beman/specgen/draft_import.cpp`, Tier A. `specgen import`
  ([plans/draft-import.md](plans/draft-import.md)): the working draft's LaTeX read into the IR,
  the inverse of the LaTeX backend over what the backend writes. It scans a source file into
  `\rSecN` sections, items, description elements and blocks, and lowers the inline macros the
  IR has a kind for; anything else is a `RawInline` and a Warning naming the macro and the
  subclause, so no LaTeX reaches the mpark and org backends unreported. Each imported item
  carries `entities` taken from its `\indexlibrary` entries, which is the key the differ pairs
  items by. An `itemdescr` with no `itemdecl` before it ("The expression `m.lock()` ... has
  the following semantics:") is an item with no declarations and `bare_itemdescr` set, which
  tells it from running prose: LaTeX writes its `itemdescr` alone, and the differ does not
  pair it with prose. `import_from_directory` finds a document's top-level sections by stable name among
  a source directory's `*.tex` files, for `generate --baseline-draft`.
- **Baseline tree** — `include/beman/specgen/baseline_tree.hpp`,
  `src/beman/specgen/baseline_tree.cpp`, Tier A. `--baseline-rev`'s git revision checked out
  into a scratch tree for the run (`read-tree` into a temporary index, then `checkout-index`:
  neither the real index nor the worktree list is touched), with the remap of a header path and
  of the path-taking compile arguments under the repository's top level into that tree, and
  the "exists at the revision" question. Git is the tool's one subprocess, driven without a
  shell; a path outside the repository is left alone. Unit-tested against a throwaway
  `git init` repository, never a golden: the corpus is hermetic
  ([hermetic-corpus](decisions/hermetic-corpus.md)).
- **Fragment split** — `include/beman/specgen/fragments.hpp`,
  `src/beman/specgen/fragments.cpp`. `fragments::split` per §8; backend-agnostic, with
  `usable_as_file_name` as the path boundary.
- **Validators** — `include/beman/specgen/validate/`. The §9 checks as cases of a shared
  validation algebra over the IR.
- **Build document** — `include/beman/specgen/frontend/build_document.hpp`,
  `src/beman/specgen/frontend/build_document.cpp`. §3 end to end: `build_document` and
  `build_document_with_sources`, composing the components below.
- **Classify** — `frontend/classify.hpp`/`.cpp`. Stage 1 of the document build (decision
  `document-build-stages`): each raw declaration or comment into a `DocEvent`. `classify`
  takes the item and a `UnitContext`: everything `build_document` worked out about the
  translation unit before the first item, as one value that contains the `CodeContext`,
  the `SynopsisRules`, the document's files and the remaining pre-pass results. A
  pre-pass result a new entity rule needs is a new member of it (issue #447). `classify`
  itself is a comment's rule, or the first of an ordered table of declaration rules that
  claims the declaration: an exposition-only namespace entity's synopsis, a documented
  namespace entity's item, a class's or class template's synopsis, a function defined in
  a source file, a member of an omitted class, and last a function definition's item.
  Each rule is a function of the item and the unit; a new entity rule is a new function
  and a line in the table.
- **Header synopsis** — `frontend/header_synopsis.hpp`/`.cpp`. A gathered `.syn` region's
  declarations and structure comments, assembled into one synopsis in `namespace std`;
  `extract_header_declaration` takes the masks and a `HeaderDeclarationForm`. The fold
  that gathers a region is `build_document.cpp`'s, as part of stage 1 over the unit.
- **Source files** — `frontend/source_files.hpp`/`.cpp`, with `frontend/source_file.hpp`.
  Issue #149: markup harvested from out-of-line definitions in a source file's own parse.
- **Front-end parse** — `frontend/parse_header.hpp`/`.cpp`. §3.1's one parse path:
  `parse_header` (the fixed arguments, the bundled resource directory, and the resolved
  extra arguments), `parse_sources`, and the `unparsed_header` failure.
- **Document files** — `frontend/document_files.hpp`/`.cpp`. Which files make up one
  document (issue #77) and its top-level declarations: `DocumentFiles`,
  `collect_top_level_decl`, `collect_expos_scope_decl`.
- **File views** — `frontend/file_views.hpp`/`.cpp`. The text, comments and skipped
  preprocessor ranges of the file a location is in, and how a diagnostic names it.
- **Decl projections** — `frontend/decl_projections.hpp`/`.cpp`. The function a
  declaration is, and which of an entity's declarations it is.
- **Interleave** — `frontend/interleave.hpp`/`.cpp`. `collect_interleaved` (§3.2's
  decl/comment interleave as a flat list, for `dump-decls`).
- **Build failure** — `frontend/build_failure.hpp`. What a front-end entry point reports
  when it cannot build what it was asked for.
- **Section markers** — `section_markers.hpp`/`.cpp`. The `/// END [stable]` fence and
  the `// \ref{stable}` group comment, as scans over raw comment text. Clang-free.
- **Qualifiers** — `frontend/qualifiers.hpp`/`.cpp`. §3.5's reference-resolved namespace
  mapping: `namespace_qualifier_edits`, and `marked_uses` for the uses of namespace-scope
  exposition-only declarations and of every other concept, each with the span kind it
  takes.
- **Docblock lookup** — `frontend/docblock_lookup.hpp`/`.cpp`. A line's comment vocabulary
  (§1), where markup starts in a merged comment, the comment attached to a declaration,
  and its directives and findings.
- **Declaration masks** — `frontend/declaration_masks.hpp`/`.cpp`. What `\seebelow` and
  `\impdef` mask on an alias, a concept or a function, as source ranges.
- **Synopsis edits** — `synopsis_edits.hpp`/`.cpp`. §3.4's edit algebra: `SynopsisEdit`,
  the back-to-front order, and the enclosing mask that wins over nested edits.
  Clang-free.
- **Directive sets** — `frontend/directive_sets.hpp`/`.cpp`. The marker pre-passes:
  `build_omit_set`, `build_expos_set`, `build_namespace_drop_set`, `build_seebelow_map`,
  `build_freestanding_map`, `build_specified_namespace_set`; and §3.5's namespace
  projections, `rendered_namespace` and `declarator_qualifier`.
- **Code context** — `frontend/code_context.hpp`. `Source`: the `SourceManager` and
  `LangOptions` the text is read with, and the offset arithmetic over them (`offset`,
  `file_offset`, `end_of_token`, `token_end`), taken by a function that reads source text
  and respells nothing. `CodeContext` is a `Source` and the rest of what it takes to turn
  a range of the source into the code the document shows, travelling as one value: the
  namespace drop set and exposition-only set it is respelled by (§3.5, §4.1), and the
  ranges the preprocessor skipped. Built once per translation unit after the pre-passes;
  the derivations, the itemdecl and synopsis extractions and the attach functions take it
  in place of its parts (issue #447).
- **Coverage roster** — `frontend/coverage_roster.hpp`/`.cpp`. §9: `build_roster`, every
  entity a synopsis declares and its disposition.
- **Foreign names** — `frontend/foreign_names.hpp`/`.cpp`. §9's leakage inputs: the
  paper's own entities, and the foreign namespaces and declarations a document names.
- **Body uses** — `frontend/body_uses.hpp`/`.cpp`. §9: the class members a body the
  wording leaves unrendered still names.
- **Attach** — `frontend/attach.hpp`/`.cpp`. §3.3 and §4.2: a docblock attached to the
  declaration it documents, with its derived elements and extracted `\effects-equiv` /
  `\returns-expr` bodies, as an `AttachedItem`: `attach_function`, `attach_alias`,
  `attach_static_member`, `build_spec_item`, and kin.
- **In-class items** — `frontend/inclass_items.hpp`/`.cpp`. §3.3's sub-case: the
  documented members defined in a class body, and the `\ref` groups they sit under.
- **Itemdecl** — `frontend/itemdecl.hpp`/`.cpp`. §3.3: a documented function's or
  alias's itemdecl text, read from its first declaration.
- **Constraints** — `frontend/constraints.hpp`/`.cpp`. §5.1's derivation, and
  `phrase_conjunct`, which the Mandates derivations share.
- **Mandates** — `frontend/mandates.hpp`/`.cpp`. §5.2's derivation from a body's leading
  static_asserts.
- **Class-head Mandates** — `frontend/class_head_mandates.hpp`/`.cpp`. A class's own
  description: Mandates from its body's leading static_asserts, and its docblock.
- **Synopsis extraction** — `frontend/synopsis_extraction.hpp`/`.cpp`. §3.4:
  `extract_synopsis` for a class, `extract_freestanding_declaration` and
  `extract_namespace_expos_synopsis` for namespace-scope declarations, and
  `add_declaration_masks`. `SynopsisRules` is what a class synopsis shows of its class:
  the omit set, the mask and freestanding maps, the stated constraints and the two
  rendering options, beside the `CodeContext` that says how the code is spelled. A class
  synopsis is built by one rule per kind of member over the walk's state as one object.
  `DeclarationMasks` is what a marker masks in a declaration's own spelling and
  `FreestandingForm` how a free-standing declaration is written; `ExtractionEdits` is one
  extraction's edits and sentinels, and the back-to-front apply.
- **Merged twins** — `frontend/merged_twins.hpp`/`.cpp`. §4.3: which of a survivor's
  trailing conjuncts its `\merge`d twins cut, and the edits that cut them.
- **Requires-clauses** — `frontend/requires_clauses.hpp`/`.cpp`. A declaration's
  requires-clauses in both positions, and their top-level `&&` conjuncts.
- **Record members** — `frontend/record_members.hpp`/`.cpp`. A class's real members,
  the function a member declares, and where a member declaration's text ends.
- **Expos spellings** — `frontend/expos_spellings.hpp`/`.cpp`. §3.5's name-match
  exception: a class's own exposition-only members, rewritten in its fragments and prose.
- **Draft formatting** — `frontend/draft_format.hpp`/`.cpp`. §3.6 step 2: `format_draft`,
  `format_and_recover` (format, then recover the sentinels) and `format_expr_fragment`.
  The interface is strings; the `FormatStyle` and every `clang::format` call stay inside.
- **Span sentinels** — `span_sentinels.hpp`/`.cpp`. §3.6 steps 1 and 3 without the
  formatter: `SpanInfo`, `span_sentinel`, `resize_sentinels`, `recover_sentinels`.
  Clang-free, so it is in the core library.
- **Front-end link probe** — `frontend/smoke_check.hpp`/`.cpp`. `smoke_check` parses a
  snippet and runs clang-format, proving both LLVM surfaces are in the binary.
- **Crash handler** — `frontend/crash_handler.hpp`/`.cpp`. `install_crash_handler` puts
  LLVM's stack trace behind a banner naming the build, and switches on LLVM's pretty
  stack trace. In the front-end library because that is where LLVM is reachable.
- **Declaration trace** — `frontend/declaration_trace.hpp`/`.cpp`. A `DeclarationTrace`
  on the stack says, in a crash report, which declaration the front end was working on
  and what it was doing to it. One is live in `classify`, in `extract_synopsis` and per
  member in class synopsis extraction, the roster and in-class attachment, and in
  split_inline's walks.
- **Driver** — `tools/specgen/`. `main.cpp` is the table of commands, and each
  command is a file beside it (`generate.cpp`, `render.cpp`, `import.cpp`,
  `dump_decls.cpp`, and `header.cpp`, a group with a table of its own: the
  commands that rewrite a header, of which `split` is the first, `conform.cpp`, the
  one that compares a header with the draft, and `expand.cpp`, the one that writes the draft's
  description where an `\asdraft` stood for it); `wording.cpp` is the pipeline `generate` and `render`
  share, and `driver.cpp` the usage text. The §2 CLI: `generate` (`--emit-ir` or the
  single-pass render), `render` (`--from-ir`), the wording options both share
  (`--backend`, `--validate`, `--split`/`--root`, `--paper`, `--depfile`/`--dep-target`,
  and the wording diff's `--baseline-ir`, `--baseline-header` and `--baseline-rev` on
  `generate` alone, and `--diff-context`) in `emit_wording` for one document and `emit_paper`
  for several (§2.1), and `dump-decls`. A baseline pairs with the documents in order (a
  revision names every document's baseline at once: its own path in the baseline tree, or the
  empty document when the revision lacks it, noted on stderr), is diffed after validation and
  before rendering, implies `--paper` and replaces its mechanism, and with `--emit-ir` makes
  the emitted IR the marked document. A run takes one kind of baseline.
- **split_inline** — `include/beman/specgen/split_inline/{command,edits,rewrite}.hpp`,
  `src/beman/specgen/split_inline/{command,edits,rewrite}.cpp` (its own library, on the front end),
  reached as `specgen header split` (`tools/specgen/header.cpp`) and, for one more release, as
  `tools/split_inline/main.cpp`: one `run_command`, two names; cases under `tests/split_inline/`,
  each run against both. `specgen header tidy` is the same command with a pass more,
  `draft_marks.{hpp,cpp}`: `//! \asdraft` on the out-of-line definition of each member the draft
  describes, for `specgen header conform`;
  `draft_sections.{hpp,cpp}`: the draft's `\rSec` sections written after a class that has none of them,
  at the draft's depths, for `specgen header conform`;
  `group_headings.{hpp,cpp}`: the draft's `\ref` groups written into a class body, for
  `specgen header conform`, each above the first run of the members the draft has in it;
  `insert_members.{hpp,cpp}`: the draft's public member functions a class lacks, written into it at the
  draft's place, for `specgen header conform --insert`, as stubs where the draft describes them, and
  as detached `\verbatim-itemdecl` items after the class where it does not write them in C++,
  and the draft's descriptions with no declaration as detached `\itemdescr` items in their sections;
  `member_order.{hpp,cpp}`: the member functions of a class between two access specifiers in the order
  of the draft's synopsis, for `specgen header conform --reorder`;
  `qualify_std.{hpp,cpp}`: `std::` on each name of the main file that Clang resolved into `std` and
  that is written without it, and the standard headers of the names used, by Clang's table of the
  library, for `specgen header new`, which writes a class from the draft's synopsis
  (`class_shell`, in `insert_members`) and fills it as `conform --insert` fills one;
  `expand_as_draft.{hpp,cpp}`: a description as docblock markup over the `\asdraft` line of a docblock,
  for `specgen header expand`, which finds the docblock by `ir::SpecItem::descr_origin`: the front end
  records there where it read an item's docblock;
  `group_order.{hpp,cpp}`: the `\ref` groups of each class body in `synopsis_order`'s order, as
  text over the classes' extents so that it is tested without Clang; and another,
  `definition_order.{hpp,cpp}`: each run of out-of-line member definitions in the order of
  their declarations, and `section_order.{hpp,cpp}`: a definition under the `\rSec` section
  its group names and the sections in the groups' order, both on the same footing; `shape.{hpp,cpp}`
  is `tidy`'s oracle, the classes with their data members in order and the functions with their
  types, compared before and after
  ([plans/split-inline.md](plans/split-inline.md)). `rewrite` is the planner, which reads the
  AST and answers with a list of byte-range edits; `edits` is that list and its application,
  which reach no Clang. Each has its component tests under
  `tests/beman/specgen/split_inline/`: the planner's parse a snippet and read the plan, one
  case a rule. A
  second executable, not a driver command, that turns a header with in-class member
  definitions into the §1 shape: the class body left declaration-only by the §3.4 splice
  (`spliced_tail_begin`), each definition written after the class inside its own namespace
  block with the template heads, qualifier and `inline` an out-of-line definition needs, and
  hidden friends and defaulted or deleted members untouched. `--move-comments` carries `//!`
  docblocks to the definitions (`attached_raw_comment`, the §3.1 anchor rule) and places each
  under the `\rSec` section its `\ref` group names, so `generate` renders the same wording
  from either form. Links `beman::specgen.frontend` for the parse and the compile-argument
  precedence; produces no IR.
- **Dependency fragment** — `depfile.hpp`/`.cpp`. Make escaping, the one-rule target list
  and the `-MP` block. Tier A and clang-free: *which* files a parse read is the front end's
  answer (`frontend::DocumentBuild::sources`) and which were written is the driver's, but
  the formatting is neither.
- **Golden harness** — `tests/golden/`, `tests/golden/run-golden.cmake`,
  `tests/golden/run-single-pass.cmake`. The §10 modes: render (per backend), validate,
  generate (with `.roundtrip`/`.validate`/`.singlepass` siblings), diagnose, split.
- **Corpus** — `tests/corpus/*.hpp`. The hermetic fixture headers of §10, one per feature
  area (markers, constraints, mandates, in-class members, expos, seebelow, namespaces, equiv
  bodies, conditional compilation, Doxygen, aliases, verbatim blocks, indexes, empty ref
  groups, header synopses, and more).
- **Unit tests** — `tests/beman/specgen/**`. Catch2 cases per component, including the §10
  unit-test-only guards.
- **Examples** — `examples/cli/`, `docs/examples.org`, `examples/emit_ir.cpp`. The checked
  example scripts and captured outputs of §10, plus a minimal
  parse-docblock → hand-built-IR → JSON demo.
- **CI** — `.github/workflows/ci_tests.yml`. The Beman preset lanes plus an LLVM-installing
  front-end job.

## 12. Cross-cutting rules

- **Tool, not library** ([tool-not-library](decisions/tool-not-library.md)): `beman.specgen`
  is an executable that generates wording. This is what justifies the narrow supported
  toolchain set and the C++26 floor
  ([cxx26-baseline](decisions/cxx26-baseline.md)).
- **Output discipline** ([format-print-output](decisions/format-print-output.md)):
  interpolate with `std::format`, print with `std::print`/`std::println` to a `FILE*`. Do not
  build a message by `+` and `std::to_string`, and do not thread a `std::ostream&` through a
  producer so its leaves can `<<` into it: return the text and write it once. Streams keep
  one job: moving bytes that are already built (which is why `read_all` in the driver slurps
  with one). Concretely: `ir::emit_json` returns a `std::string`,
  `json`'s writer scopes append to a `std::string&`, and each backend's
  `render_to_string` is its entire surface.
- **One wording convention, three writers**: anything that changes what wording *says* lands
  in all three backends (§8), and anything that changes a backend's document-level framing
  moves the fragments goldens too (§10).
- **Pin, don't skip**: a fixture that legitimately produces a diagnostic gets that diagnostic
  pinned by a golden (§10), never a skipped check.
- **Diagnostics are said out loud**: the grammar's findings, unrecognized draft headings, and
  fence mismatches all report rather than silently self-correct (§3.2, §4), while `generate`
  still emits IR where it can. An error among them fails the run after the output is
  written; stderr says what it was.
