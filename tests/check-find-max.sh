#!/usr/bin/env bash
# The test of a bad <max> of "tinyzim find-article <file> <prefix> <max>"
# on noTitleListingV0/small.zim of $TINYZIM_DATA.
#
# Usage: tests/check-find-max.sh <tinyzim program>
#
#   * The prefix "T" with a <max> of 1 ends with exit code 0, one line on
#     stdout, and no line on stderr: an article title starts with "T". So a
#     tool that accepts a bad <max> does not end with exit code 1 ("no
#     article title starts with ...") in the next step.
#   * The same prefix with a <max> of 0, -1, and x ends with exit code 2, no
#     output on stdout, and one line on stderr that names "<max>".
#
# It fails, and does not skip, when TINYZIM_DATA is not set or the file is
# absent.
set -uo pipefail

if [ $# -ne 1 ] || [ ! -x "$1" ]; then
    echo "usage: tests/check-find-max.sh <tinyzim program>" >&2
    exit 1
fi
tz=$1
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/data-list.sh"

data_require_dir || exit 1
rel=noTitleListingV0/small.zim
file=$TINYZIM_DATA/$rel
prefix=T
if [ ! -f "$file" ]; then
    echo "check-find-max: FAIL: absent: $file; run scripts/get-data.sh" >&2
    exit 1
fi

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
fail() {
    echo "FAIL: tinyzim find-article $rel $prefix $1: exit code $code, expected $2;" \
        "stdout: $(head -c 300 "$tmp/out"); stderr: $(head -c 300 "$tmp/err")" >&2
    fails=$((fails + 1))
}

# run <max>: runs find-article, with the exit code in $code, stdout in
# $tmp/out, and stderr in $tmp/err.
run() {
    "$tz" find-article "$file" "$prefix" "$1" > "$tmp/out" 2> "$tmp/err"
    code=$?
}

run 1
if [ "$code" -ne 0 ] || [ "$(wc -l < "$tmp/out")" -ne 1 ] || [ -s "$tmp/err" ]; then
    fail 1 "0, one line on stdout, and no line on stderr"
fi

for bad in 0 -1 x; do
    run "$bad"
    if [ "$code" -ne 2 ] || [ -s "$tmp/out" ] \
            || [ "$(wc -l < "$tmp/err")" -ne 1 ] \
            || ! grep -qF '<max>' "$tmp/err"; then
        fail "$bad" "2, no output on stdout, and one line on stderr that names <max>"
    fi
done

if [ "$fails" -ne 0 ]; then
    echo "check-find-max: FAIL: $fails failed" >&2
    exit 1
fi
echo "check-find-max: ok: find-article $rel $prefix with a <max> of 0, -1, and x ends with exit code 2 and one line on stderr that names <max>; with a <max> of 1 it prints one article"
