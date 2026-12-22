#!/usr/bin/env bash
# The compare of tz_content and tz_content_alloc with "ref/zimref.py dump"
# on the test files of $TINYZIM_DATA.
#
# Usage: tests/check-content.sh <tz-dump program>
#
# First, "tz-dump sha256" (tests/sha256.c) must give the sha256 of
# sha256sum for some inputs.
#
# A valid file is a file of data/files.txt whose name does not start with
# "invalid." and does not end with ".embedded.multi". For each valid file,
# "tz-dump dump" (tz_content_alloc) and "tz-dump dump-buf" (tz_content into
# a buffer of the caller) are equal to "zimref.py dump": for each entry
# that is not a redirect, the namespace, the path, the size, and the sha256
# of the content. "zimref.py dump" must give 1 line or more.
# For each "invalid.*" file and each "*.embedded.multi" file: "tz-dump
# dump" ends within 10 s with exit code 0 or 2, with no sanitizer report,
# and with one line on stderr for exit code 2.
#
# It fails, and does not skip, when TINYZIM_DATA is not set or a file is
# absent.
set -uo pipefail

if [ $# -ne 1 ] || [ ! -x "$1" ]; then
    echo "usage: tests/check-content.sh <tz-dump program>" >&2
    exit 1
fi
dump=$1
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/data-list.sh"

data_require_dir || exit 1
entries=$(data_entries) || exit 1

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
valid=0
other=0
n_entries=0
n_bytes=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

# The SHA-256 of the test tool against sha256sum: lengths around the
# blocks of 64 bytes, and a part of a test file.
sha_inputs=0
for n in 0 1 55 56 63 64 65 119 120 1000 100000; do
    head -c "$n" /dev/urandom > "$tmp/in"
    want=$(sha256sum < "$tmp/in" | cut -d' ' -f1)
    got=$("$dump" sha256 < "$tmp/in")
    if [ "$got" != "$want" ]; then
        fail "tz-dump sha256 of $n bytes: $got, sha256sum: $want"
    fi
    sha_inputs=$((sha_inputs + 1))
done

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
        timeout 10 "$dump" dump "$path" > "$tmp/c" 2> "$tmp/cerr"
        code=$?
        if [ "$code" -ne 0 ] && [ "$code" -ne 2 ]; then
            fail "tz-dump dump $rel: exit code $code, expected 0 or 2 within 10 s"
        fi
        if grep -qE 'Sanitizer|runtime error' "$tmp/cerr"; then
            fail "tz-dump dump $rel: a sanitizer report: $(head -c 300 "$tmp/cerr")"
        fi
        if [ "$code" -eq 2 ] && [ "$(wc -l < "$tmp/cerr")" -ne 1 ]; then
            fail "tz-dump dump $rel: exit code 2 with $(wc -l < "$tmp/cerr") lines on stderr, expected 1"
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
        ok=1
        for mode in dump dump-buf; do
            "$dump" "$mode" "$path" > "$tmp/c" 2> "$tmp/cerr"
            code=$?
            if [ "$code" -ne 0 ] || [ -s "$tmp/cerr" ]; then
                fail "tz-dump $mode $rel: exit code $code, stderr: $(head -c 300 "$tmp/cerr")"
                ok=0
            elif ! cmp -s "$tmp/c" "$tmp/ref"; then
                fail "tz-dump $mode $rel differs from zimref.py dump: $(diff "$tmp/c" "$tmp/ref" | head -n 6 | tr '\n' ' ')"
                ok=0
            fi
        done
        if [ "$ok" -eq 1 ]; then
            n_entries=$((n_entries + $(wc -l < "$tmp/ref")))
            n_bytes=$((n_bytes + $(awk -F'\t' '{ s += $3 } END { printf "%d", s }' "$tmp/ref")))
        fi
        ;;
    esac
done <<< "$entries"

if [ "$valid" -eq 0 ] || [ "$other" -eq 0 ]; then
    fail "the list has $valid valid files and $other other files; expected 1 or more of each"
fi
if [ "$fails" -ne 0 ]; then
    echo "check-content: FAIL: $fails failed ($valid valid files, $other invalid or multipart files)" >&2
    exit 1
fi
echo "check-content: ok: tests/sha256.c equal to sha256sum on $sha_inputs inputs; the size and the sha256 of $n_entries contents ($n_bytes bytes) of $valid valid files equal to zimref.py dump, with tz_content_alloc and with tz_content; $other invalid or multipart files end with exit code 0 or 2"
