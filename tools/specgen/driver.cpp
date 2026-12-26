// tools/specgen/driver.cpp                                  -*-C++-*-
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
// The usage text and the reading of a file whole.

#include "driver.hpp"

#include <cstdio>
#include <expected>
#include <format>
#include <fstream>
#include <ios>
#include <iostream>
#include <optional>
#include <print>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace beman::specgen::driver {

namespace {

// The usage text is passed to std::print as an *argument*, never as the
// format string: it is ordinary prose that happens to be a string literal,
// and formatting it would make any brace someone later adds to it a parse
// error rather than a character (decision format-print-output).
constexpr std::string_view kUsage = R"(usage: specgen <command> [options]

commands:
  render      render IR JSON to wording fragments
  generate    render a C++ header to wording fragments
  import      read subclauses of the working draft's LaTeX into IR JSON
  dump-decls  print a header's decl/comment interleave (debug)
  header      rewrite a header, or compare one with the draft; `header split
              --help`, `header tidy --help`, `header conform --help`,
              `header expand --help` and `header new --help` describe the
              commands of the group

import options:
  <file.tex>                the draft source file holding the subclauses
                             (exactly one)
  --section <stable-name>   a subclause to import, with its subsections; the
                             result has one top-level section per use, in the
                             order given. Required, and may be repeated
  -o, --output <file>       write the IR here instead of to standard output

  A construct the IR has no kind for is kept as raw LaTeX and reported as a
  warning naming it and the subclause. A name the file lacks is an error.

dump-decls options:
  <header>                  the header to parse (exactly one)
  --compile-commands <dir>  read compile flags for <header> from <dir>'s
                             compile_commands.json
  --no-compile-commands     suppress the search for a compile_commands.json
                             above <header>, which is otherwise done by
                             default (no effect alongside --compile-commands
                             or a `--` tail; both already outrank the search)
  -- <clang args>...        pass these to Clang verbatim instead of consulting
                             any compile_commands.json; everything after the
                             first bare `--` is taken as-is, with no further
                             option parsing

generate options:
  <header>...                the headers to parse, one document each and all
                             of them one paper, in the order named; with none,
                             parse a stock snippet as a link-proving smoke
                             check
  --synopsis-parameter-names keep|drop
                             with drop, a synopsis declares a function's
                             parameters without their names, as the draft's
                             synopses mostly do; an item declaration keeps
                             them. A name the declaration uses again, in a
                             noexcept or a requires-clause, stays. Default keep
  --keep-synopsis-comments  keep every plain comment of a class body in its
                             synopsis. By default a synopsis keeps a
                             `// \ref{x}, title` group header and a comment
                             that starts `\syn`, printed without the marker,
                             and drops the rest as implementation comments
  --source <file>           a source file defining members the preceding
                             header declares: a documented definition in it
                             supplies that member's wording, as one in the
                             header would. Parsed as its own translation unit,
                             with its own compile flags; may be repeated
  --emit-ir                 emit the document tree (design §3.2) as IR JSON
                             for a later `render --from-ir`, instead of
                             rendering wording here. One document per file is
                             what the format is, so this takes one header
  --backend <name>          latex (default), mpark, or org
  --validate                run the wording validators before rendering; a
                             finding at error severity aborts the render
                             (exit 1) instead. An error found reading the
                             header's docblocks fails the run with or without
                             it, after the wording is written
  --warnings-as-errors      with --validate: a finding at warning severity
                             fails the run too, in the same way. A warning is
                             something specgen verified; a note is something
                             to check outside it, and never fails the run
  --paper                   mark the whole fragment as added wording: the
                             editing-instruction form of each backend, with
                             paragraphs numbered as added under mpark and org
  --new-root <name>         treat <name> and every stable name beneath it as
                             a clause proposed by this paper (mpark and org),
                             rather than one already in the working draft. May be
                             repeated; references beneath any root use a local
                             target
  --baseline-ir <file>      the wording diff: render what changed since this
                             saved IR, marked in the backend's editing form.
                             May be repeated, one per document in order;
                             implies --paper
  --baseline-header <path>  the wording diff against this header's wording,
                             parsed with the same compile flags as the header
                             it pairs with, in order. May be repeated
  --baseline-rev <rev>      the wording diff against the headers as they were
                             at this git revision of their repository, checked
                             out into a scratch tree for the run; a header the
                             revision lacks is new wording. One per run
  --baseline-draft <dir>    the wording diff against the C++ working draft:
                             the top-level sections the headers generate are
                             read, by stable name, from the *.tex files in
                             this draft source directory; a section it lacks
                             is new wording. One per run
  --inherit-draft <dir>     resolve \asdraft against the draft in this
                             directory, as --baseline-draft does, but render
                             the wording itself and not a diff. One per run
  --apply-to-draft <dir>    resolve \asdraft against the draft in this
                             directory, and write its source files with the
                             paper's changes made in them, each changed file
                             to the directory -o names; a change that cannot
                             be placed is an error. One per run
  --diff-context <level>    with a baseline: `changed` (the default) keeps the
                             sections that changed, `all` keeps every section,
                             `items` also elides the unchanged items inside a
                             changed section; `decls` also elides an unchanged
                             description inside a changed item
  --base-heading-level <n>  heading level of a top-level section; nested
                             sections descend from it (mpark and org only;
                             2 by default). One to six under mpark, markdown's
                             deepest heading; org has no upper limit
  --base-section-depth <n>  \rSec depth of a top-level section; nested sections
                             descend from it (latex only; 3 by default, the
                             draft's library split granularity)
  --section-number <name>=<number>
                            give a top-level section its number in the draft
                             (latex only): `\clausenumber{<number>}` is written
                             ahead of its \rSec, so a fragment's headings and
                             references print 22.10.17.4 and not the draft
                             macros' unknown-number glyph. May be repeated
  --split <dir>             write one fragment per top-level section into <dir>,
                             named from its stable name (optional.ctor.tex), and
                             list the paths written on standard output
  --root <name>             name the fragment holding the nodes outside every
                             section (--split only); derived from the sections'
                             common stable-name prefix when omitted. With
                             several headers, repeats to name each document's
                             root fragment, pairing in order
  -o, --output <file>       write the whole here instead of standard output
                             ("-" is standard output); alongside --split, write
                             both the whole and the fragments
  --depfile <file>          write a Makefile dependency fragment naming what
                             this run produced and every file its parse read,
                             with an empty rule per prerequisite so a deleted
                             header rebuilds rather than erroring. System
                             headers are left out
  --dep-target <name>       name this target in the dependency fragment
                             instead of the files actually written; repeats
                             (--depfile only)
  --compile-commands <dir>  read compile flags for <header> from <dir>'s
                             compile_commands.json
  --no-compile-commands     suppress the search for a compile_commands.json
                             above <header>, which is otherwise done by
                             default (no effect alongside --compile-commands
                             or a `--` tail; both already outrank the search)
  -- <clang args>...        pass these to Clang verbatim instead of consulting
                             any compile_commands.json; everything after the
                             first bare `--` is taken as-is, with no further
                             option parsing

render options:
  --from-ir <file>          IR JSON to read; "-" for standard input (required).
                             May be repeated, once per document of one paper:
                             --validate then runs across the union of their
                             documented names, so a name specified by a
                             sibling document is not foreign. Several inputs
                             render as one paper -- joined in order for a
                             single output, split into per-clause fragments,
                             or both -- and --root, when given at all, repeats
                             too, pairing with each --from-ir in order
  --backend <name>          latex (default), mpark, or org
  --validate                run the wording validators before rendering; a
                             finding at error severity aborts the render
                             (exit 1) instead
  --warnings-as-errors      with --validate: a finding at warning severity
                             aborts the render too. A warning is something
                             specgen verified; a note is something to check
                             outside it, and never fails the run
  --paper                   mark the whole fragment as added wording: the
                             editing-instruction form of each backend, with
                             paragraphs numbered as added under mpark and org
  --new-root <name>         treat <name> and every stable name beneath it as
                             a clause proposed by this paper (mpark and org),
                             rather than one already in the working draft. May be
                             repeated; references beneath any root use a local
                             target
  --baseline-ir <file>      the wording diff: render what changed since this
                             saved IR, marked in the backend's editing form.
                             May be repeated, one per document in order;
                             implies --paper
  --diff-context <level>    with a baseline: `changed` (the default) keeps the
                             sections that changed, `all` keeps every section,
                             `items` also elides the unchanged items inside a
                             changed section; `decls` also elides an unchanged
                             description inside a changed item
  --base-heading-level <n>  heading level of a top-level section; nested
                             sections descend from it (mpark and org only;
                             2 by default). One to six under mpark, markdown's
                             deepest heading; org has no upper limit
  --base-section-depth <n>  \rSec depth of a top-level section; nested sections
                             descend from it (latex only; 3 by default, the
                             draft's library split granularity)
  --section-number <name>=<number>
                            give a top-level section its number in the draft
                             (latex only): `\clausenumber{<number>}` is written
                             ahead of its \rSec, so a fragment's headings and
                             references print 22.10.17.4 and not the draft
                             macros' unknown-number glyph. May be repeated
  --split <dir>             write one fragment per top-level section into <dir>,
                             named from its stable name (optional.ctor.tex), and
                             list the paths written on standard output
  --root <name>             name the fragment holding the nodes outside every
                             section (--split only); derived from the sections'
                             common stable-name prefix when omitted. With
                             several --from-ir inputs, repeats to name each
                             document's root fragment, pairing in order
  -o, --output <file>       write the whole here instead of standard output
                             ("-" is standard output); alongside --split, write
                             both the whole and the fragments
  --depfile <file>          write a Makefile dependency fragment naming what
                             this run produced and the IR files it read, with
                             an empty rule per prerequisite. Standard input is
                             not a file, so it is left out
  --dep-target <name>       name this target in the dependency fragment
                             instead of the files actually written; repeats
                             (--depfile only)

header commands:
  conform <header> --draft <dir> --section <stable-name>...
                            report where the classes of <header> and the
                             draft's synopses of them differ; with -o or
                             --in-place, write the draft's `\ref` group
                             headings, `\rSec` sections and `\asdraft`
                             markers into it,
                             with --insert the members it lacks, and
                             with --reorder its members in the draft's order
  expand <header> --draft <dir> (<name>... | --all)
                            with -o or --in-place, write the draft's
                             description of each `\asdraft` item named
                             where its `\asdraft` line is
  new --draft <dir> --section <stable-name>... --namespace <name> -o <file>
                            write the skeleton of a header from the draft's
                             synopses: each class with the members the draft
                             declares in C++, a stub for each one it
                             describes, and `std::` on the names of the
                             library
  split <header> [options]  move the in-class member function definitions of
                             <header> out of line
  tidy <header> [options]   `split`, and then the `\ref` groups of each class
                             body in the order the Standard's synopses keep,
                             the `\rSec` sections after it in the groups'
                             order, and the out-of-line definitions in the
                             order of their declarations

  Only the commands of this group write a header, and none of them reads
  markup into wording.

general:
  -h, --help                show this message
  --version                 show the version
)";

} // namespace

int usage(std::FILE* out, int code) {
    std::print(out, "{}", kUsage);
    return code;
}

// Slurping stays on streams (decision format-print-output): std::format and std::print are for
// *formatting*, and this reads bytes rather than interpolating any. This is
// the only reason <iostream>/<sstream> are still included above.
std::optional<std::string> read_all(const std::string& path) {
    if (path == "-") {
        std::ostringstream buffer;
        buffer << std::cin.rdbuf();
        return buffer.str();
    }
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::nullopt;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

// read_all(), lifted into the expected carrier (decision expected-error-taxonomy: a single fallible step)
// so render_command's pipeline below is one `.and_then(...)` chain instead of
// an `if (!x) return` ladder.
std::expected<std::string, std::string> read_all_or_fail(const std::string& path) {
    if (auto text = read_all(path))
        return *std::move(text);
    return std::unexpected(std::format("specgen: cannot read '{}'", path));
}

} // namespace beman::specgen::driver
