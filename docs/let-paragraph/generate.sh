#!/bin/sh
# docs/let-paragraph/generate.sh                                      -*-sh-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Generate the wording for the two headers beside this script, in each
# backend. Everything under output/ is what these commands wrote.
#
# The driver is $SPECGEN, or the binary `make install-release` installs.
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_ROOT=$(CDPATH= cd -- "$HERE/../.." && pwd)
SPECGEN=${SPECGEN:-$REPO_ROOT/.install/bin/specgen}
DIR=docs/let-paragraph
OUT=$DIR/output

cd "$REPO_ROOT"
rm -rf "$OUT"
mkdir -p "$OUT"

for backend in latex mpark org; do
    # The derived paragraphs: a fragment for each subclause.
    "$SPECGEN" generate "$DIR/let_paragraph.hpp" --backend "$backend" --validate \
        --no-compile-commands --split "$OUT/wording/$backend" --root synopsis \
        >/dev/null 2>"$OUT/wording.$backend.diag"

    # The "Let" that disagrees with the code.
    "$SPECGEN" generate "$DIR/let_drift.hpp" --backend "$backend" --validate \
        --no-compile-commands --split "$OUT/drift/$backend" --root synopsis \
        >/dev/null 2>"$OUT/drift.$backend.diag"
done

"$SPECGEN" --version >"$OUT/specgen-version.txt"
