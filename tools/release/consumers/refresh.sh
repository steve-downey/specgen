#!/bin/sh
# tools/release/consumers/refresh.sh                                -*-sh-*-
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# usage: refresh.sh <consumer> <checkout> <commit>
#
# Retake the snapshot of one consumer (consumers.sh, issue #534) from a
# checkout of its repository at <commit>: the include closure of each header
# its consumer.txt lists, as `$CXX -M` finds it under the consumer's own
# include directory, replaces the snapshot's, and consumer.txt records the
# commit. A file the commit does not have, such as transcode's generated
# config_generated.hpp, is kept as it was. Run it from anywhere; review and
# commit the result like any other change.
set -eu

consumer=$1
checkout=$2
commit=$3
here=$(dirname "$(readlink -f "$0")")
snapshot=$here/$consumer
manifest=$snapshot/consumer.txt
[ -f "$manifest" ] || {
    echo "refresh: no $manifest" >&2
    exit 1
}
cxx=${CXX:-g++}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
git -C "$checkout" archive "$commit" include | tar -x -C "$work"
full=$(git -C "$checkout" rev-parse "$commit")

# Generated files the commit lacks go into the tree first, so the closure
# can be computed through them.
(cd "$snapshot" && find include -type f) | while read -r file; do
    [ -e "$work/$file" ] || {
        mkdir -p "$work/$(dirname "$file")"
        cp "$snapshot/$file" "$work/$file"
    }
done

args=$(sed -n 's/^args //p' "$manifest")
# shellcheck disable=SC2086
closure=$(cd "$work" && for header in $(sed -n 's/^header //p' "$manifest"); do
    $cxx $args -M "$header" | tr ' \\' '\n\n' | grep '^include/'
done | sort -u)

rm -rf "$snapshot/include"
(cd "$work" && tar -cf - $closure) | tar -xf - -C "$snapshot"
sed -i "s/^commit .*/commit $full/" "$manifest"
echo "refresh: $consumer at $full, $(echo "$closure" | wc -l) files"
