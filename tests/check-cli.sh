#!/usr/bin/env bash
# The test of the command-line tool tinyzim on the test files of
# $TINYZIM_DATA, against ref/zimref.py.
#
# Usage: tests/check-cli.sh <tinyzim program>
#
#   * The use: no argument, an unknown command, and a wrong number of
#     arguments end with exit code 64; "-h" ends with exit code 0.
#     cli/tinyzim.c includes only "tinyzim.h" and headers of the system.
#   * For each valid file of data/files.txt (the name does not start with
#     "invalid." and does not end with ".embedded.multi"):
#       - "tinyzim ls" is equal to "zimref.py list";
#       - "tinyzim check" ends with exit code 0, its last line is "ok", and
#         its line "checksum equal <md5>" is equal to the last line of
#         "zimref.py info";
#       - the first 13 lines of "tinyzim info" are equal to the first 13
#         lines of "zimref.py info".
#   * For withns/small.zim and nons/small.zim: "tinyzim cat <file>
#     <namespace>/<path>" gives the size and the sha256 of "zimref.py
#     dump" for each entry that is not a redirect; a redirect gives the
#     content of its target; a path that is not in the file gives exit
#     code 1. "tinyzim find-title" gives the line of "zimref.py list" of
#     the entry, exit code 1 for a prefix that no title has, and exit code
#     2 on a file with no title pointer list.
#   * Copies of withns/small.zim with one defect each (a title pointer list
#     out of order, an entry two times in the title pointer list, a path
#     pointer list out of order, a loop of redirects, a different
#     checksum): "tinyzim check" ends with exit code 2 and one line on
#     stderr that names the defect.
#   * For each "invalid.*" file and each "*.embedded.multi" file: "tinyzim
#     check" ends with exit code 2; info, ls, cat, find-title, and check end
#     within 10 s with exit code 0, 1, or 2, with no sanitizer report, and
#     with one line on stderr for exit code 1 or 2.
#
# It fails, and does not skip, when TINYZIM_DATA is not set or a file is
# absent.
set -uo pipefail

if [ $# -ne 1 ] || [ ! -x "$1" ]; then
    echo "usage: tests/check-cli.sh <tinyzim program>" >&2
    exit 1
fi
tz=$1
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/data-list.sh"
ref=(python3 "$root/ref/zimref.py")

data_require_dir || exit 1
entries=$(data_entries) || exit 1

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
valid=0
other=0
n_ls=0
n_cat=0
n_defects=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

# expect_code <code> <description> <command...>: runs the command, with
# stdout in $tmp/out and stderr in $tmp/err.
expect_code() {
    local want=$1 what=$2 code
    shift 2
    "$@" > "$tmp/out" 2> "$tmp/err"
    code=$?
    if [ "$code" -ne "$want" ]; then
        fail "$what: exit code $code, expected $want; stderr: $(head -c 300 "$tmp/err")"
        return 1
    fi
}

# --- the use
expect_code 64 "tinyzim with no argument" "$tz"
expect_code 64 "tinyzim with an unknown command" "$tz" list "$root/README.md"
expect_code 64 "tinyzim ls with no file" "$tz" ls
expect_code 64 "tinyzim cat with no path" "$tz" cat "$root/README.md"
expect_code 64 "tinyzim info with two files" "$tz" info a b
expect_code 0 "tinyzim -h" "$tz" -h
expect_code 2 "tinyzim info of a file that is absent" "$tz" info "$tmp/absent.zim"
bad_includes=$(grep -E '^[[:space:]]*#[[:space:]]*include' "$root/cli/tinyzim.c" \
    | grep -vE '#include <[a-z0-9_/]+\.h>|#include "tinyzim\.h"')
if [ -n "$bad_includes" ]; then
    fail "cli/tinyzim.c includes more than the public header: $bad_includes"
fi

# --- the valid files, and the invalid and multipart files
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
        for args in "info" "ls" "cat|A/main.html" "find-title|T" "check"; do
            IFS='|' read -r -a a <<< "$args"
            timeout 10 "$tz" "${a[0]}" "$path" "${a[@]:1}" > /dev/null 2> "$tmp/err"
            code=$?
            if [ "$code" -gt 2 ]; then
                fail "tinyzim ${a[*]} $rel: exit code $code, expected 0, 1, or 2 within 10 s"
            fi
            if grep -qE 'Sanitizer|runtime error' "$tmp/err"; then
                fail "tinyzim ${a[*]} $rel: a sanitizer report: $(head -c 300 "$tmp/err")"
            fi
            if [ "$code" -ge 1 ] && [ "$(wc -l < "$tmp/err")" -ne 1 ]; then
                fail "tinyzim ${a[*]} $rel: exit code $code with $(wc -l < "$tmp/err") lines on stderr, expected 1"
            fi
            if [ "${a[0]}" = check ] && [ "$code" -ne 2 ]; then
                fail "tinyzim check $rel: exit code $code, expected 2"
            fi
        done
        ;;
    *)
        valid=$((valid + 1))
        if ! "${ref[@]}" list "$path" > "$tmp/ref.list" 2> "$tmp/referr" \
            || ! "${ref[@]}" info "$path" > "$tmp/ref.info" 2> "$tmp/referr"; then
            fail "zimref.py $rel: $(head -c 300 "$tmp/referr")"
            continue
        fi
        if [ ! -s "$tmp/ref.list" ]; then
            fail "zimref.py list $rel: no entries"
            continue
        fi
        if expect_code 0 "tinyzim ls $rel" "$tz" ls "$path"; then
            if ! cmp -s "$tmp/out" "$tmp/ref.list"; then
                fail "tinyzim ls $rel differs from zimref.py list: $(diff "$tmp/out" "$tmp/ref.list" | head -n 6 | tr '\n' ' ')"
            else
                n_ls=$((n_ls + $(wc -l < "$tmp/ref.list")))
            fi
        fi
        if expect_code 0 "tinyzim check $rel" "$tz" check "$path"; then
            if [ "$(tail -n 1 "$tmp/out")" != ok ]; then
                fail "tinyzim check $rel: the last line is not ok"
            fi
            if [ "$(grep '^checksum ' "$tmp/out")" != "$(tail -n 1 "$tmp/ref.info")" ]; then
                fail "tinyzim check $rel: '$(grep '^checksum ' "$tmp/out")', zimref.py info: '$(tail -n 1 "$tmp/ref.info")'"
            fi
        fi
        if expect_code 0 "tinyzim info $rel" "$tz" info "$path"; then
            if [ "$(head -n 13 "$tmp/out")" != "$(head -n 13 "$tmp/ref.info")" ]; then
                fail "tinyzim info $rel differs from zimref.py info: $(diff <(head -n 13 "$tmp/out") <(head -n 13 "$tmp/ref.info") | head -n 4 | tr '\n' ' ')"
            fi
        fi
        ;;
    esac
done <<< "$entries"

# --- cat and find-title on small.zim
for rel in withns/small.zim nons/small.zim; do
    path="$TINYZIM_DATA/$rel"
    [ -f "$path" ] || continue
    if ! "${ref[@]}" dump "$path" > "$tmp/dump" 2> "$tmp/referr" \
        || ! "${ref[@]}" list "$path" > "$tmp/list" 2> "$tmp/referr"; then
        fail "zimref.py $rel: $(head -c 300 "$tmp/referr")"
        continue
    fi
    checked=0
    while IFS=$'\t' read -r ns p size sha; do
        case "$ns$p" in *'\x'*) continue ;; esac
        if expect_code 0 "tinyzim cat $rel $ns/$p" "$tz" cat "$path" "$ns/$p"; then
            got="$(wc -c < "$tmp/out") $(sha256sum < "$tmp/out" | cut -d' ' -f1)"
            if [ "$got" != "$size $sha" ]; then
                fail "tinyzim cat $rel $ns/$p: size and sha256 $got, zimref.py dump: $size $sha"
            else
                checked=$((checked + 1))
            fi
        fi
    done < "$tmp/dump"
    if [ "$checked" -eq 0 ]; then
        fail "tinyzim cat $rel: no entry checked"
    fi
    n_cat=$((n_cat + checked))
    expect_code 1 "tinyzim cat $rel of a path that is not in the file" \
        "$tz" cat "$path" "A/no-such-entry"
    expect_code 1 "tinyzim find-title $rel of a prefix that no title has" \
        "$tz" find-title "$path" "no such title"
    # The entry with the title "Test ZIM file" (main.html in both files).
    want=$(awk -F'\t' '$4 == "Test ZIM file"' "$tmp/list")
    if expect_code 0 "tinyzim find-title $rel Test" "$tz" find-title "$path" "Test"; then
        if [ -z "$want" ] || [ "$(cat "$tmp/out")" != "$want" ]; then
            fail "tinyzim find-title $rel Test: '$(cat "$tmp/out")', zimref.py list: '$want'"
        fi
    fi
done
# A redirect: "-/favicon" of withns/small.zim is a redirect to I/favicon.png.
if expect_code 0 "tinyzim cat withns/small.zim -/favicon" "$tz" cat "$TINYZIM_DATA/withns/small.zim" "-/favicon"; then
    want=$(awk -F'\t' '$1 == "I" && $2 == "favicon.png" { print $4 }' <("${ref[@]}" dump "$TINYZIM_DATA/withns/small.zim"))
    if [ -z "$want" ] || [ "$(sha256sum < "$tmp/out" | cut -d' ' -f1)" != "$want" ]; then
        fail "tinyzim cat withns/small.zim -/favicon: not the content of I/favicon.png"
    fi
fi
expect_code 2 "tinyzim find-title on a file with no title pointer list" \
    "$tz" find-title "$TINYZIM_DATA/noTitleListingV0/small.zim" "Test"

# --- copies of withns/small.zim with one defect each
# defect <name> <text on stderr> <python code that changes the bytes b>
defect() {
    local name=$1 text=$2 code
    python3 - "$TINYZIM_DATA/withns/small.zim" "$tmp/$name.zim" "$3" <<'EOF' || { fail "cannot write the defect $name"; return; }
import struct, sys
b = bytearray(open(sys.argv[1], "rb").read())
h = {"pathPtrPos": struct.unpack_from("<Q", b, 32)[0],
     "titlePtrPos": struct.unpack_from("<Q", b, 40)[0],
     "checksumPos": struct.unpack_from("<Q", b, 72)[0]}
def path_ptr(i):
    return struct.unpack_from("<Q", b, h["pathPtrPos"] + 8 * i)[0]
def swap(pos, size, i, j):
    a, c = pos + size * i, pos + size * j
    b[a:a + size], b[c:c + size] = b[c:c + size], b[a:a + size]
exec(sys.argv[3])
open(sys.argv[2], "wb").write(b)
EOF
    "$tz" check "$tmp/$name.zim" > /dev/null 2> "$tmp/err"
    code=$?
    if [ "$code" -ne 2 ] || [ "$(wc -l < "$tmp/err")" -ne 1 ] || ! grep -qF "$text" "$tmp/err"; then
        fail "tinyzim check of the defect $name: exit code $code, stderr '$(head -c 300 "$tmp/err")', expected 2 and '$text'"
    else
        n_defects=$((n_defects + 1))
    fi
}
defect title-order "the title pointer list is not in order" \
    'swap(h["titlePtrPos"], 4, 0, 1)'
defect title-twice "the title pointer list has two times the entry" \
    'b[h["titlePtrPos"] + 4:h["titlePtrPos"] + 8] = b[h["titlePtrPos"]:h["titlePtrPos"] + 4]'
defect path-order "the path pointer list is not in order" \
    'swap(h["pathPtrPos"], 8, 1, 2)'
defect redirect-loop "a loop of redirects" \
    'assert struct.unpack_from("<H", b, path_ptr(0))[0] == 0xffff; struct.pack_into("<I", b, path_ptr(0) + 8, 0)'
defect checksum "the MD5 of the archive is" \
    'b[h["checksumPos"] + 15] ^= 0xff'

if [ "$valid" -eq 0 ] || [ "$other" -eq 0 ]; then
    fail "the list has $valid valid files and $other other files; expected 1 or more of each"
fi
if [ "$fails" -ne 0 ]; then
    echo "check-cli: FAIL: $fails failed ($valid valid files, $other invalid or multipart files)" >&2
    exit 1
fi
echo "check-cli: ok: the use and the exit code 64; tinyzim ls equal to zimref.py list for $valid valid files ($n_ls entries), with check exit code 0 and the checksum of zimref.py info; cat equal to zimref.py dump for $n_cat entries of small.zim; $n_defects defects found by check; $other invalid or multipart files end with exit code 0, 1, or 2, and check gives 2"
