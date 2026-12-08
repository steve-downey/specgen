#!/bin/sh
# docs/let-paragraph/render.sh                                        -*-sh-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Typeset the wording generate.sh wrote into rendered/, which is committed:
# wording.pdf, wording.mpark.html and wording.org.html. The frameworks are the
# checkouts WG21_LATEX, MPARK_WG21 and WG21ORG name, as for
# docs/optional-ref-monadic/render.sh, and one that is unset is skipped.
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
OUT=$HERE/output/wording
RENDERED=$HERE/rendered
TITLE="Let paragraphs: generated wording"
PARTS="expected.object.monadic format.arg simd.loadstore"

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
rm -rf "$RENDERED"
mkdir -p "$RENDERED"

record() { # record <name> <checkout>
    printf '%s: %s\n' "$1" "$(git -C "$2" log -1 --format='%h %cs' -- .)" >>"$RENDERED/frameworks.txt"
}

run() { # run <command>...: show what it printed only if it fails
    "$@" >"$WORK/console" 2>&1 || {
        tail -30 "$WORK/console" >&2
        exit 1
    }
}

cd "$WORK"

if [ -n "${WG21_LATEX:-}" ]; then
    cp "$OUT"/latex/*.tex .
    {
        printf '%s\n' '\documentclass[a4paper,10pt,oneside,openany,final,article]{memoir}' \
            '\input{common}' '\begin{document}' "\\chapter*{$TITLE}" '\begin{wording}'
        for part in $PARTS; do printf '\\input{%s}\n' "$part"; done
        printf '%s\n' '\end{wording}' '\end{document}'
    } >wording.tex
    run env TEXINPUTS="$WG21_LATEX//:" latexmk -pdflua -interaction=nonstopmode -halt-on-error wording.tex
    cp wording.pdf "$RENDERED/wording.pdf"
    record wg21-latex "$WG21_LATEX"
fi

if [ -n "${MPARK_WG21:-}" ]; then
    {
        printf -- '---\ntitle: "%s"\ndocument: specgen example\ndate: today\naudience: LWG\n---\n\n' "$TITLE"
        for part in $PARTS; do
            cat "$OUT/mpark/$part.md"
            echo
        done
    } >wording.md
    printf 'OUTDIR := .\ninclude %s/flat.mk\n' "$MPARK_WG21" >Makefile
    run make -s wording.html
    cp wording.html "$RENDERED/wording.mpark.html"
    record mpark/wg21 "$MPARK_WG21"
fi

if [ -n "${WG21ORG:-}" ]; then
    {
        printf '#+title: %s\n#+DOCNUMBER: specgen example\n#+AUDIENCE: LWG\n' "$TITLE"
        printf '#+options: toc:nil num:nil\n\n* Wording\n:PROPERTIES:\n:UNNUMBERED: t\n:END:\n\n'
        for part in $PARTS; do printf '#+INCLUDE: "%s"\n\n' "$OUT/org/$part.org"; done
    } >wording.org
    rm -f wording.html
    cd "$WG21ORG"
    run env WG21_BABEL=no "${EMACS:-emacs}" --batch --init-directory=emacs.d \
        --load emacs.d/export-init.el --eval '(setq enable-local-variables :all)' \
        --load ox-wg21html.el --visit "$WORK/wording.org" -f my-wg21-export-to-html -f wg21org-exit
    cp "$WORK/wording.html" "$RENDERED/wording.org.html"
    record wg21org "$WG21ORG"
fi
