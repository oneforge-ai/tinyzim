#!/usr/bin/env bash
# The compare of tz_header and tz_mime with ref/zimref.py on the test files
# of $TINYZIM_DATA.
#
# Usage: tests/check-header.sh <tz-info program>
#
# A valid file is a file of data/files.txt whose name does not start with
# "invalid." and does not end with ".embedded.multi". For each valid file:
#   * tz-info ends with exit code 0, with nothing on stderr;
#   * its 13 lines of the header are equal to the output of
#     "zimref.py info" without the line of the checksum;
#   * its "mime <index> <type>" lines are equal to the MIME type list of
#     zimref.
# For each "invalid.*" file and each "*.embedded.multi" file: tz-info ends
# with exit code 0 or 2, with no sanitizer report, and with one line on
# stderr for exit code 2.
#
# It fails, and does not skip, when TINYZIM_DATA is not set or a file is
# absent.
set -uo pipefail

if [ $# -ne 1 ] || [ ! -x "$1" ]; then
    echo "usage: tests/check-header.sh <tz-info program>" >&2
    exit 1
fi
info=$1
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/data-list.sh"

data_require_dir || exit 1
entries=$(data_entries) || exit 1

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
valid=0
other=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

# The MIME type list of zimref, in the format of tz-info.
ref_mimes() {
    python3 -c '
import sys
sys.dont_write_bytecode = True  # no ref/__pycache__ in the repository
sys.path.insert(0, sys.argv[1])
import zimref
src = zimref.open_source(sys.argv[2])
try:
    out = sys.stdout.buffer
    for i, m in enumerate(zimref.Archive(src).mimes()):
        out.write(b"mime %d %s\n" % (i, m))
finally:
    src.close()
' "$root/ref" "$1"
}

while read -r rel sha size url; do
    [ -n "$rel" ] || continue
    path="$TINYZIM_DATA/$rel"
    if [ ! -f "$path" ]; then
        fail "absent: $path; run scripts/get-data.sh"
        continue
    fi
    "$info" "$path" > "$tmp/c" 2> "$tmp/cerr"
    code=$?
    case "${rel##*/}" in
    invalid.*|*.embedded.multi)
        other=$((other + 1))
        if [ "$code" -ne 0 ] && [ "$code" -ne 2 ]; then
            fail "tz-info $rel: exit code $code, expected 0 or 2"
        fi
        if grep -qE 'Sanitizer|runtime error' "$tmp/cerr"; then
            fail "tz-info $rel: a sanitizer report: $(head -c 300 "$tmp/cerr")"
        fi
        if [ "$code" -eq 2 ] && [ "$(wc -l < "$tmp/cerr")" -ne 1 ]; then
            fail "tz-info $rel: exit code 2 with $(wc -l < "$tmp/cerr") lines on stderr, expected 1"
        fi
        ;;
    *)
        valid=$((valid + 1))
        if [ "$code" -ne 0 ] || [ -s "$tmp/cerr" ]; then
            fail "tz-info $rel: exit code $code, stderr: $(head -c 300 "$tmp/cerr")"
            continue
        fi
        python3 "$root/ref/zimref.py" info "$path" > "$tmp/ref" 2> "$tmp/referr"
        rcode=$?
        if [ "$rcode" -ne 0 ]; then
            fail "zimref.py info $rel: exit code $rcode: $(head -c 300 "$tmp/referr")"
            continue
        fi
        grep -v '^checksum ' "$tmp/ref" > "$tmp/ref-header"
        if [ "$(wc -l < "$tmp/ref-header")" -ne 13 ]; then
            fail "zimref.py info $rel: $(wc -l < "$tmp/ref-header") lines of the header, expected 13"
        fi
        head -n 13 "$tmp/c" > "$tmp/c-header"
        if ! cmp -s "$tmp/c-header" "$tmp/ref-header"; then
            fail "tz_header $rel differs from zimref.py info: $(diff "$tmp/c-header" "$tmp/ref-header" | head -n 6 | tr '\n' ' ')"
        fi
        tail -n +14 "$tmp/c" > "$tmp/c-mime"
        if ! ref_mimes "$path" > "$tmp/ref-mime" 2> "$tmp/referr"; then
            fail "the MIME list of zimref $rel: $(head -c 300 "$tmp/referr")"
        elif [ ! -s "$tmp/ref-mime" ]; then
            fail "the MIME list of zimref $rel is empty"
        elif ! cmp -s "$tmp/c-mime" "$tmp/ref-mime"; then
            fail "tz_mime $rel differs from zimref: $(diff "$tmp/c-mime" "$tmp/ref-mime" | head -n 6 | tr '\n' ' ')"
        fi
        ;;
    esac
done <<< "$entries"

if [ "$valid" -eq 0 ] || [ "$other" -eq 0 ]; then
    fail "the list has $valid valid files and $other other files; expected 1 or more of each"
fi
if [ "$fails" -ne 0 ]; then
    echo "check-header: FAIL: $fails failed ($valid valid files, $other invalid or multipart files)" >&2
    exit 1
fi
echo "check-header: ok: tz_header and tz_mime equal to zimref on $valid valid files; $other invalid or multipart files end with exit code 0 or 2"
