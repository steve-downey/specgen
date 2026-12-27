#!/usr/bin/env python3
# tools/census-report.py                                          -*-Python-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
"""Write the loop-expression census from the census reports.

The census build target (CENSUS_TARGET of algorithms_check_style_gates, in
cmake/algorithms-check.cmake) runs the report-only `algorithms-census`
clang-tidy check over every translation unit in the style gates' scope and
keeps what each run printed. This script reads those files,
keeps one row per site (a header is seen by every translation unit that
includes it, and a template by each of its instantiations), gives each row a
shape, and writes the census.

A row's shape comes from the shapes file (CENSUS_SHAPES) when a person has
read the site and said what it is, and otherwise from the rules in
`guess`, which go by what the check could see and are marked as guesses. The
shapes file names a site by kind, file, function and its ordinal among the
sites of that kind in that function, so a row survives lines moving and is
orphaned, visibly, only when its function gains or loses a site.

What the report says about where it comes from is the project's: by default
one line naming the target that writes it, and with --preamble the Markdown
in that file instead, such as a link to the plan the census serves.
"""

import argparse
import collections
import pathlib
import re
import sys

SITE = re.compile(
    r"^(?P<file>/[^:]+):(?P<line>\d+):(?P<column>\d+): warning: "
    r"census (?P<kind>[a-z-]+): (?P<fields>.*) \[algorithms-census\]$"
)

KINDS = ["iota", "for-each", "neighbour", "loop"]

SHAPES = [
    "position-as-element",
    "neighbour-read",
    "prefix-walk",
    "pairing-claims",
    "scatter",
    "text-cursor",
    "effect-walk",
    "tree-walk",
    "primitive",
    "not-a-finding",
    "unclassified",
]

FIELDS = {
    "iota": ["function", "statement", "indices"],
    "for-each": ["function", "range", "callable", "writes"],
    "neighbour": ["function", "read", "index", "index-kind", "element"],
    "loop": ["function", "kind", "reason"],
}


def fields_of(kind, text):
    """The `name=value; name=value` fields of a finding, in FIELDS order.

    A value may itself hold "; " (a quoted statement does), so the split is
    at the next known field name and not at every separator.
    """
    names = FIELDS[kind]
    pattern = "".join(
        rf"{re.escape(name)}=(?P<f{index}>.*?)" + ("; " if index + 1 < len(names) else "$")
        for index, name in enumerate(names)
    )
    found = re.match("^" + pattern, text)
    if not found:
        raise SystemExit(f"census-report: cannot read fields of a {kind} finding: {text}")
    # A loop's own `kind` (for, while, ...) would shadow the finding's.
    stored = {"kind": "loop"}
    return {stored.get(name, name): found.group(f"f{index}") for index, name in enumerate(names)}


def read_sites(reports, root):
    sites = {}
    for report in sorted(reports.glob("*.txt")):
        for line in report.read_text().splitlines():
            found = SITE.match(line)
            if not found:
                continue
            path = pathlib.Path(found["file"])
            if not path.is_relative_to(root):
                continue
            key = (str(path.relative_to(root)), int(found["line"]), int(found["column"]), found["kind"])
            sites.setdefault(key, fields_of(found["kind"], found["fields"]))
    rows = [
        {"file": file, "line": line, "column": column, "kind": kind, **fields}
        for (file, line, column, kind), fields in sorted(sites.items())
    ]
    ordinals = collections.Counter()
    for row in rows:
        within = (row["kind"], row["file"], row["function"])
        ordinals[within] += 1
        row["key"] = (*within, ordinals[within])
    return rows


def guess(row):
    """A shape from what the check saw alone, and what the guess rests on."""
    kind = row["kind"]
    if kind == "iota":
        uses = [tuple(map(int, found)) for found in re.findall(r"(\d+) uses, (\d+) as subscript, (\d+) as neighbour", row["indices"])]
        if any(neighbour for _, _, neighbour in uses):
            return "neighbour-read", "an index is read at an offset"
        if uses and all(total and total == subscript for total, subscript, _ in uses):
            return "position-as-element", "every index use is a subscript"
        return "unclassified", ""
    if kind == "neighbour":
        if row["element"] == "character":
            return "text-cursor", "the neighbour is a character"
        return "neighbour-read", "a subscript at a literal offset"
    if kind == "for-each":
        if "not a lambda" in row["callable"]:
            return "unclassified", "the callable is not a lambda the check can read"
        if "returns a value" in row["callable"]:
            return "unclassified", "the lambda returns a value"
        writes = [] if row["writes"] == "(none)" else row["writes"].split(", ")
        captured = {write.split(" ")[0].split(".")[0] for write in writes} - {"element", "this"}
        appends = re.compile(r"\.(push_back|emplace_back|append|append_range|insert|emplace)$| \+=$")
        if not writes:
            return "effect-walk", "writes nothing the check can see"
        if not captured:
            return "effect-walk", "writes only its element or its own object"
        if len(captured) == 1 and all(appends.search(write) for write in writes if not write.startswith(("element", "this"))):
            return "effect-walk", "appends to one captured variable: a transform, a filter or a fold"
        if all(write.endswith(" ()") for write in writes):
            return "effect-walk", "calls captured callables"
        return "effect-walk", f"writes {len(captured)} captured variables"
    if row["reason"] == "(unmarked)":
        return "unclassified", "unmarked"
    reason = row["reason"].lower()
    rules = [
        ("primitive", r"\bimplements\b|\bis the fold\b|the fold itself|the primitive"),
        ("pairing-claims", r"claim|unpaired|\bpairs each|pairing"),
        ("scatter", r"scatter|watermark|descending position"),
        ("tree-walk", r"recursive|descent|parent.chain|ancestor|astvisitor|walk up|linked structure|linked history"),
        ("text-cursor", r"cursor|\bposition|\bscan|\boffset|character|variable-width|consume|skipping|lexer|token"),
        ("effect-walk", r"side effect|effect|formatted output|for_each-shaped|not a fold|in place|mutat|appends? "),
    ]
    for shape, pattern in rules:
        if re.search(pattern, reason):
            return shape, "the marker's reason"
    return "unclassified", ""


def read_shapes(path):
    """The shapes a person has assigned: key -> (shape, note)."""
    shapes = {}
    if not path.exists():
        return shapes
    for number, line in enumerate(path.read_text().splitlines(), start=1):
        if not line.strip() or line.startswith("#"):
            continue
        parts = line.split("\t")
        if len(parts) < 5 or parts[4] not in SHAPES:
            raise SystemExit(f"census-report: {path}:{number}: want kind, file, function, ordinal, shape[, note]")
        shapes[(parts[0], parts[1], parts[2], int(parts[3]))] = (parts[4], parts[5] if len(parts) > 5 else "")
    return shapes


def code(text):
    return "`" + text.replace("`", "'").replace("|", "\\|") + "`"


def prose(text):
    return text.replace("|", "\\|").replace("<", "&lt;").replace("*", "\\*").replace("_", "\\_")


def table(header, rows):
    yield "| " + " | ".join(header) + " |"
    yield "| " + " | ".join("---" for _ in header) + " |"
    for row in rows:
        yield "| " + " | ".join(row) + " |"
    yield ""


def render(rows, orphans, shapes_name, preamble):
    yield "<!-- SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception -->"
    yield "<!-- markdownlint-disable -->"
    yield ""
    yield "# Loop-expression census"
    yield ""
    yield from preamble
    yield f"A shape marked *read* was assigned by a person in `{shapes_name}`; one marked *guess* is the generator's, from what the check could see."
    yield ""
    yield "## Totals"
    yield ""
    by_kind = collections.Counter(row["kind"] for row in rows)
    yield from table(["Kind", "Sites"], [[kind, str(by_kind[kind])] for kind in KINDS])
    loops = [row for row in rows if row["kind"] == "loop"]
    bare = sum(row["reason"] == "(no reason given)" for row in loops)
    unmarked = sum(row["reason"] == "(unmarked)" for row in loops)
    yield f"Of the {len(loops)} loops, {unmarked} carry no marker and {bare} carry the marker with no reason after it."
    yield ""

    by_shape = collections.Counter((row["shape"], row["kind"]) for row in rows)
    read = collections.Counter(row["shape"] for row in rows if row["source"] == "read")
    yield from table(
        ["Shape", *KINDS, "All", "Read"],
        [
            [shape, *(str(by_shape[(shape, kind)] or "") for kind in KINDS),
             str(sum(by_shape[(shape, kind)] for kind in KINDS)), str(read[shape] or "")]
            for shape in SHAPES
            if any(by_shape[(shape, kind)] for kind in KINDS)
        ],
    )

    by_file = collections.defaultdict(collections.Counter)
    for row in rows:
        by_file[row["file"]][row["kind"]] += 1
    ranked = sorted(by_file.items(), key=lambda item: (-sum(item[1].values()), item[0]))
    yield "## By file"
    yield ""
    yield from table(
        ["File", *KINDS, "All"],
        [[code(file), *(str(counts[kind] or "") for kind in KINDS), str(sum(counts.values()))] for file, counts in ranked],
    )

    def where(row):
        return f"`{row['file']}:{row['line']}`"

    def shape(row):
        note = f" ({prose(row['note'])})" if row["note"] else ""
        return f"{row['shape']}, *{row['source']}*{note}"

    of = lambda kind: [row for row in rows if row["kind"] == kind]

    yield "## `views::iota`"
    yield ""
    yield "How each integer lambda parameter of the statement the range reaches is used."
    yield ""
    yield from table(
        ["Site", "Function", "Statement", "Index use", "Shape"],
        [[where(r), code(r["function"]), code(r["statement"]), prose(r["indices"]), shape(r)] for r in of("iota")],
    )

    yield "## `for_each`"
    yield ""
    yield "What the callable writes through the variables it captures by reference."
    yield "A non-const member call counts as a write, so an accessor with a non-const overload (`back`, `begin`) is over-reported."
    yield ""
    yield from table(
        ["Site", "Function", "Range", "Callable", "Writes", "Shape"],
        [[where(r), code(r["function"]), code(r["range"]), prose(r["callable"]), code(r["writes"]), shape(r)] for r in of("for-each")],
    )

    yield "## Neighbour reads"
    yield ""
    yield "A subscript at `i + n` or `i - n` for a literal `n`."
    yield ""
    yield from table(
        ["Site", "Function", "Read", "Index", "Shape"],
        [[where(r), code(r["function"]), code(r["read"]), f"`{r['index']}`, {r['index-kind']}", shape(r)] for r in of("neighbour")],
    )

    yield "## Loops"
    yield ""
    yield "Every loop statement, with the reason its marker gives."
    yield ""
    yield from table(
        ["Site", "Function", "Loop", "Reason", "Shape"],
        [[where(r), code(r["function"]), r["loop"], prose(r["reason"]), shape(r)] for r in of("loop")],
    )

    if orphans:
        yield "## Orphaned shapes"
        yield ""
        yield f"Rows of `{shapes_name}` that name no site: the function gained or lost a site of that kind, and the rows after it want re-reading."
        yield ""
        yield from table(["Kind", "File", "Function", "Ordinal"], [[k, code(f), code(fn), str(n)] for k, f, fn, n in sorted(orphans)])


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=pathlib.Path, required=True)
    parser.add_argument("--reports", type=pathlib.Path, required=True)
    parser.add_argument("--shapes", type=pathlib.Path, required=True)
    parser.add_argument("--out", type=pathlib.Path, required=True)
    parser.add_argument("--target", default="census", help="the build target that writes the report, named in its default preamble")
    parser.add_argument("--preamble", type=pathlib.Path, help="Markdown to open the report with, in place of the default line")
    parser.add_argument("--keys", action="store_true", help="print each site's shapes-file key and guess, and write nothing")
    arguments = parser.parse_args()

    root = arguments.root.resolve()
    rows = read_sites(arguments.reports, root)
    if not rows:
        raise SystemExit(f"census-report: no findings under {arguments.reports}")
    assigned = read_shapes(arguments.shapes)
    for row in rows:
        if row["key"] in assigned:
            row["shape"], row["note"] = assigned[row["key"]]
            row["source"] = "read"
        else:
            row["shape"], row["note"] = guess(row)
            row["source"] = "guess"
    orphans = set(assigned) - {row["key"] for row in rows}

    if arguments.keys:
        for row in rows:
            print("\t".join([*map(str, row["key"]), row["shape"], f"{row['file']}:{row['line']}"]))
        return 0

    shapes_name = arguments.shapes.resolve().relative_to(root).as_posix()
    if arguments.preamble:
        preamble = arguments.preamble.read_text().rstrip("\n").splitlines()
    else:
        preamble = [f"Generated by building the `{arguments.target}` target; do not edit."]
    arguments.out.write_text("\n".join(render(rows, orphans, shapes_name, preamble)).rstrip("\n") + "\n")
    print(f"census-report: {len(rows)} sites, {len(orphans)} orphaned shapes -> {arguments.out}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
