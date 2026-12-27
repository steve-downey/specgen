#!/bin/sh
# tools/release/consumers.sh                                        -*-sh-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# usage: consumers.sh <staged dir> [<clang argument>...]
#
# Do the staged specgen's `generate` and `header split` survive the headers specgen's
# consumers really write (issue #534)? The release's own corpus covers kinds
# of declaration; this covers real combinations of them. A consumer upgrading
# found #480, which crashed every release for three days.
#
# Each directory under consumers/ is a snapshot of one consumer: its headers'
# include closure, and a consumer.txt naming the commit it was taken from, the
# Clang arguments, and the headers to run. Each header goes through
# `specgen generate` and `specgen header split`, from a copy of the snapshot, since
# `header split` writes its scratch file beside the header.
#
# Only a signal fails the run. A finding, or exit 1, is the consumer's business
# and is reported, not judged: a snapshot written against an older specgen may
# draw findings a newer one adds.
#
# Clang arguments after the staged directory go to every parse, after the
# consumer's own: the build image needs --gcc-install-dir=, as smoke.sh does.
# Refresh a snapshot with consumers/refresh.sh.
set -eu

stage=$(readlink -f "$1")
shift
here=$(dirname "$(readlink -f "$0")")
status=0

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# run <label> <command>...: run one tool, and fail the run on a signal.
run() {
    label=$1
    shift
    set +e
    "$@" >"$work/out" 2>"$work/err"
    code=$?
    set -e
    if [ "$code" -gt 128 ]; then
        echo "consumers: $label died with signal $((code - 128))" >&2
        cat "$work/err" >&2
        status=1
    else
        echo "consumers: $label exit $code, $(wc -l <"$work/err") lines on stderr"
    fi
}

for manifest in "$here"/consumers/*/consumer.txt; do
    consumer=$(basename "$(dirname "$manifest")")
    rm -rf "${work:?}/$consumer"
    cp -R "$(dirname "$manifest")" "$work/$consumer"
    args=$(sed -n 's/^args //p' "$manifest")
    for header in $(sed -n 's/^header //p' "$manifest"); do
        # The arguments are word-split on purpose: consumer.txt writes them as
        # a command line would.
        # shellcheck disable=SC2086
        (cd "$work/$consumer" &&
            run "$consumer/$header generate" "$stage/bin/specgen" generate "$header" --no-compile-commands -- $args "$@" &&
            run "$consumer/$header header split" "$stage/bin/specgen" header split "$header" --no-compile-commands -- $args "$@" &&
            exit "$status") || status=1
    done
done

[ "$status" -eq 0 ] && echo "consumers: ok"
exit "$status"
