#!/usr/bin/env bash
# The compare of the cluster reader (tz_cluster_open, tz_cluster_next,
# tz_cluster_close) with "ref/zimref.py dump" on the test files of
# $TINYZIM_DATA.
#
# Usage: tests/check-clusters.sh <tz-clusters program>
#
# A valid file is a file of data/files.txt whose name does not start with
# "invalid." and does not end with ".embedded.multi" (as in
# tests/check-content.sh). For each valid file, "tz-clusters dump <file>
# <part size>" is equal to "zimref.py dump", for the part sizes 65536 and
# 4093 (a size that is not a power of 2). For withns/small.zim, also for
# the part size 1. "zimref.py dump" must give 1 line or more.
# For each "invalid.*" file and each "*.embedded.multi" file: "tz-clusters
# dump <file> 4093" ends within 10 s with exit code 0 or 2, with no
# sanitizer report, and with one line on stderr for exit code 2.
#
# It fails, and does not skip, when TINYZIM_DATA is not set or a file is
# absent.
set -uo pipefail

if [ $# -ne 1 ] || [ ! -x "$1" ]; then
    echo "usage: tests/check-clusters.sh <tz-clusters program>" >&2
    exit 1
fi
tool=$1
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/data-list.sh"

data_require_dir || exit 1
entries=$(data_entries) || exit 1

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
valid=0
other=0
runs=0
n_entries=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

while read -r rel sha size url; do
    [ -n "$rel" ] || continue
    path="$TINYZIM_DATA/$rel"
    if [ ! -f "$path" ]; then
        fail "absent: $path; run scripts/get-data.sh"
        continue
    fi
    case "${rel##*/}" in
    invalid.*|*.embedded.multi)
        other=$((other + 1))
        timeout 10 "$tool" dump "$path" 4093 > "$tmp/c" 2> "$tmp/cerr"
        code=$?
        if [ "$code" -ne 0 ] && [ "$code" -ne 2 ]; then
            fail "tz-clusters dump $rel: exit code $code, expected 0 or 2 within 10 s"
        fi
        if grep -qE 'Sanitizer|runtime error' "$tmp/cerr"; then
            fail "tz-clusters dump $rel: a sanitizer report: $(head -c 300 "$tmp/cerr")"
        fi
        if [ "$code" -eq 2 ] && [ "$(wc -l < "$tmp/cerr")" -ne 1 ]; then
            fail "tz-clusters dump $rel: exit code 2 with $(wc -l < "$tmp/cerr") lines on stderr, expected 1"
        fi
        ;;
    *)
        valid=$((valid + 1))
        if ! python3 "$root/ref/zimref.py" dump "$path" > "$tmp/ref" 2> "$tmp/referr"; then
            fail "zimref.py dump $rel: $(head -c 300 "$tmp/referr")"
            continue
        fi
        if [ ! -s "$tmp/ref" ]; then
            fail "zimref.py dump $rel: no entries"
            continue
        fi
        sizes="65536 4093"
        [ "$rel" = withns/small.zim ] && sizes="$sizes 1"
        for part in $sizes; do
            runs=$((runs + 1))
            "$tool" dump "$path" "$part" > "$tmp/c" 2> "$tmp/cerr"
            code=$?
            if [ "$code" -ne 0 ] || [ -s "$tmp/cerr" ]; then
                fail "tz-clusters dump $rel $part: exit code $code, stderr: $(head -c 300 "$tmp/cerr")"
            elif ! cmp -s "$tmp/c" "$tmp/ref"; then
                fail "tz-clusters dump $rel $part differs from zimref.py dump: $(diff "$tmp/c" "$tmp/ref" | head -n 6 | tr '\n' ' ')"
            else
                n_entries=$((n_entries + $(wc -l < "$tmp/ref")))
            fi
        done
        ;;
    esac
done <<< "$entries"

if [ "$valid" -eq 0 ] || [ "$other" -eq 0 ]; then
    fail "the list has $valid valid files and $other other files; expected 1 or more of each"
fi
if [ "$fails" -ne 0 ]; then
    echo "check-clusters: FAIL: $fails failed ($valid valid files, $other invalid or multipart files)" >&2
    exit 1
fi
echo "check-clusters: ok: the size and the sha256 of $n_entries contents in $runs runs on $valid valid files, through tz_cluster_open/next/close, equal to zimref.py dump; $other invalid or multipart files end with exit code 0 or 2"
