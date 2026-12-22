#!/usr/bin/env bash
# The test of ref/zimref.py on the test files of $TINYZIM_DATA.
#
# A valid file is a file of data/files.txt whose name does not start with
# "invalid.". For each valid file:
#   * info, list, and dump end with exit code 0, with nothing on stderr;
#   * the last line of info is "checksum equal <md5>";
#   * list prints entryCount lines (entryCount of info), with the indexes
#     0, 1, 2, ... in order;
#   * dump prints one line for each line of list that is not a redirect;
#   * the same archive in a different file (".embedded", ".embedded.multi",
#     a chunk "_splitted.zimNN") gives the same output as the archive.
# For each "invalid.*" file: each command ends with exit code 0 or 2, with
# no Python traceback, and with one line on stderr for exit code 2.
#
# It fails, and does not skip, when TINYZIM_DATA is not set or a file is
# absent.
set -uo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/data-list.sh"
ref=(python3 "$root/ref/zimref.py")

data_require_dir || exit 1
entries=$(data_entries) || exit 1

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
valid=0
invalid=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

# run <command> <file>: writes $tmp/out and $tmp/err, sets $code.
run() {
    "${ref[@]}" "$1" "$2" > "$tmp/out" 2> "$tmp/err"
    code=$?
}

# The archive that a different file holds, or nothing.
same_as() {
    case "$1" in
        *.zim.embedded.multi) echo "${1%.embedded.multi}" ;;
        *.zim.embedded) echo "${1%.embedded}" ;;
        *_splitted.zim[a-z][a-z]) echo "${1%_splitted.zim[a-z][a-z]}.zim" ;;
    esac
}

while read -r rel sha size url; do
    [ -n "$rel" ] || continue
    path="$TINYZIM_DATA/$rel"
    if [ ! -f "$path" ]; then
        fail "absent: $path; run scripts/get-data.sh"
        continue
    fi
    case "${rel##*/}" in
    invalid.*)
        invalid=$((invalid + 1))
        for c in info list dump; do
            run "$c" "$path"
            if [ "$code" -ne 0 ] && [ "$code" -ne 2 ]; then
                fail "$c $rel: exit code $code, expected 0 or 2"
            fi
            if grep -q Traceback "$tmp/err"; then
                fail "$c $rel: a Python traceback on stderr"
            fi
            if [ "$code" -eq 2 ] && [ "$(wc -l < "$tmp/err")" -ne 1 ]; then
                fail "$c $rel: exit code 2 with $(wc -l < "$tmp/err") lines on stderr, expected 1"
            fi
        done
        ;;
    *)
        valid=$((valid + 1))
        for c in info list dump; do
            run "$c" "$path"
            cp "$tmp/out" "$tmp/$c"
            if [ "$code" -ne 0 ] || [ -s "$tmp/err" ]; then
                fail "$c $rel: exit code $code, stderr: $(head -c 300 "$tmp/err")"
            fi
        done
        if ! tail -n 1 "$tmp/info" | grep -qE '^checksum equal [0-9a-f]{32}$'; then
            fail "info $rel: the last line is not 'checksum equal <md5>': $(tail -n 1 "$tmp/info")"
        fi
        count=$(sed -n 's/^entryCount \([0-9]*\)$/\1/p' "$tmp/info")
        lines=$(wc -l < "$tmp/list")
        if [ -z "$count" ] || [ "$lines" -ne "$count" ]; then
            fail "list $rel: $lines lines, entryCount is '$count'"
        fi
        if ! cut -f1 "$tmp/list" | awk '$0 != NR - 1 { exit 1 }'; then
            fail "list $rel: the indexes are not 0, 1, 2, ... in order"
        fi
        content=$(cut -f5 "$tmp/list" | grep -vc '^-> ')
        if [ "$(wc -l < "$tmp/dump")" -ne "$content" ]; then
            fail "dump $rel: $(wc -l < "$tmp/dump") lines, list has $content entries that are not redirects"
        fi
        base=$(same_as "$rel")
        if [ -n "$base" ]; then
            for c in info list dump; do
                run "$c" "$TINYZIM_DATA/$base"
                if ! cmp -s "$tmp/out" "$tmp/$c"; then
                    fail "$c $rel: the output differs from the output of $base"
                fi
            done
        fi
        ;;
    esac
done <<< "$entries"

# A known answer that does not come from zimref: withns/small.zim holds
# I/favicon.png in a cluster with no compression. The bytes from the PNG
# signature to the end of the IEND chunk are the content of the entry.
small="$TINYZIM_DATA/withns/small.zim"
if [ -f "$small" ]; then
    want=$(python3 -c '
import hashlib, sys
d = open(sys.argv[1], "rb").read()
a = d.index(b"\x89PNG\r\n\x1a\n")
b = d.index(b"IEND\xaeB`\x82", a) + 8
print("I\tfavicon.png\t%d\t%s" % (b - a, hashlib.sha256(d[a:b]).hexdigest()))
' "$small")
    run dump "$small"
    if ! grep -qxF "$want" "$tmp/out"; then
        fail "dump withns/small.zim: no line '$want'"
    fi
else
    fail "absent: $small; run scripts/get-data.sh"
fi

if [ "$valid" -eq 0 ] || [ "$invalid" -eq 0 ]; then
    fail "the list has $valid valid files and $invalid invalid files; expected 1 or more of each"
fi
if [ "$fails" -ne 0 ]; then
    echo "check-ref: FAIL: $fails failed ($valid valid files, $invalid invalid files)" >&2
    exit 1
fi
echo "check-ref: ok: $valid valid files, $invalid invalid files"
