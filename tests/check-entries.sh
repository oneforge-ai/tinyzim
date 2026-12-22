#!/usr/bin/env bash
# The compare of tz_entry, tz_find_path, and tz_find_title_prefix with
# ref/zimref.py on the test files of $TINYZIM_DATA.
#
# Usage: tests/check-entries.sh <tz-list program>
#
# A valid file is a file of data/files.txt whose name does not start with
# "invalid." and does not end with ".embedded.multi". For each valid file:
#   * "tz-list list" is equal to "zimref.py list": for each entry, the
#     index, the namespace, the path, the title, and the MIME type or the
#     redirect;
#   * tz_find_path finds each path of "zimref.py list" at its index, and
#     gives "not found" for paths that are not in the file
#     (tests/entry_queries.py paths);
#   * tz_find_title_prefix gives, for prefixes of each title, the least
#     title that starts with the prefix, or "not found"
#     (tests/entry_queries.py titles). When the title pointer list is not
#     in the archive (titlePtrPos + 4 * entryCount > checksumPos + 16, the
#     size of the archive), it gives "no title list".
# For each "invalid.*" file and each "*.embedded.multi" file: "tz-list
# list" ends with exit code 0 or 2, with no sanitizer report, and with one
# line on stderr for exit code 2.
#
# It fails, and does not skip, when TINYZIM_DATA is not set or a file is
# absent.
set -uo pipefail

if [ $# -ne 1 ] || [ ! -x "$1" ]; then
    echo "usage: tests/check-entries.sh <tz-list program>" >&2
    exit 1
fi
list=$1
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/data-list.sh"
queries=(python3 "$root/tests/entry_queries.py")

data_require_dir || exit 1
entries=$(data_entries) || exit 1

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
valid=0
other=0
n_entries=0
n_paths=0
n_titles=0
no_titles=0
small_paths=
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

# compare <name> <rel>: compares $tmp/<name>.c with $tmp/<name>.want.
compare() {
    if ! cmp -s "$tmp/$1.c" "$tmp/$1.want"; then
        fail "$1 $2 differs from the expected answers: $(diff "$tmp/$1.c" "$tmp/$1.want" | head -n 6 | tr '\n' ' ')"
        return 1
    fi
}

while read -r rel sha size url; do
    [ -n "$rel" ] || continue
    path="$TINYZIM_DATA/$rel"
    if [ ! -f "$path" ]; then
        fail "absent: $path; run scripts/get-data.sh"
        continue
    fi
    "$list" list "$path" > "$tmp/c" 2> "$tmp/cerr"
    code=$?
    case "${rel##*/}" in
    invalid.*|*.embedded.multi)
        other=$((other + 1))
        if [ "$code" -ne 0 ] && [ "$code" -ne 2 ]; then
            fail "tz-list list $rel: exit code $code, expected 0 or 2"
        fi
        if grep -qE 'Sanitizer|runtime error' "$tmp/cerr"; then
            fail "tz-list list $rel: a sanitizer report: $(head -c 300 "$tmp/cerr")"
        fi
        if [ "$code" -eq 2 ] && [ "$(wc -l < "$tmp/cerr")" -ne 1 ]; then
            fail "tz-list list $rel: exit code 2 with $(wc -l < "$tmp/cerr") lines on stderr, expected 1"
        fi
        ;;
    *)
        valid=$((valid + 1))
        if [ "$code" -ne 0 ] || [ -s "$tmp/cerr" ]; then
            fail "tz-list list $rel: exit code $code, stderr: $(head -c 300 "$tmp/cerr")"
            continue
        fi
        if ! python3 "$root/ref/zimref.py" list "$path" > "$tmp/ref" 2> "$tmp/referr"; then
            fail "zimref.py list $rel: $(head -c 300 "$tmp/referr")"
            continue
        fi
        if [ ! -s "$tmp/ref" ]; then
            fail "zimref.py list $rel: no entries"
            continue
        fi
        if ! cmp -s "$tmp/c" "$tmp/ref"; then
            fail "tz_entry $rel differs from zimref.py list: $(diff "$tmp/c" "$tmp/ref" | head -n 6 | tr '\n' ' ')"
            continue
        fi
        n_entries=$((n_entries + $(wc -l < "$tmp/ref")))

        # tz_find_path
        "${queries[@]}" paths "$tmp/ref" "$tmp/q" "$tmp/paths.want" || { fail "entry_queries.py paths $rel"; continue; }
        if ! "$list" find-path "$path" < "$tmp/q" > "$tmp/paths.c" 2> "$tmp/cerr"; then
            fail "tz-list find-path $rel: $(head -c 300 "$tmp/cerr")"
        elif compare paths "$rel"; then
            n_paths=$((n_paths + $(wc -l < "$tmp/q")))
            if [ "$rel" = withns/small.zim ]; then
                small_paths="$(grep -vc '^not-found$' "$tmp/paths.want") paths found, $(grep -c '^not-found$' "$tmp/paths.want") paths not found"
            fi
        fi

        # tz_find_title_prefix
        if ! python3 "$root/ref/zimref.py" info "$path" > "$tmp/info" 2> "$tmp/referr"; then
            fail "zimref.py info $rel: $(head -c 300 "$tmp/referr")"
            continue
        fi
        # The numbers can pass 2^53: Python compares them, not awk.
        flag=$(python3 -c '
import sys
h = dict(l.split(" ", 1) for l in open(sys.argv[1]).read().splitlines())
end = int(h["checksumPos"]) + 16
print("no" if int(h["titlePtrPos"]) + 4 * int(h["entryCount"]) > end else "yes")
' "$tmp/info")
        if [ "$flag" != yes ] && [ "$flag" != no ]; then
            fail "$rel: cannot read titlePtrPos, entryCount, and checksumPos from zimref.py info"
            continue
        fi
        if [ "$flag" = no ]; then
            no_titles=$((no_titles + 1))
            "${queries[@]}" titles "$tmp/ref" "$tmp/q" "$tmp/titles.want" --no-title-list || { fail "entry_queries.py titles $rel"; continue; }
        else
            "${queries[@]}" titles "$tmp/ref" "$tmp/q" "$tmp/titles.want" || { fail "entry_queries.py titles $rel"; continue; }
        fi
        if ! "$list" find-title "$path" < "$tmp/q" > "$tmp/titles.c" 2> "$tmp/cerr"; then
            fail "tz-list find-title $rel: $(head -c 300 "$tmp/cerr")"
        elif compare titles "$rel"; then
            n_titles=$((n_titles + $(wc -l < "$tmp/q")))
        fi
        ;;
    esac
done <<< "$entries"

if [ -z "$small_paths" ]; then
    fail "no find-path result for withns/small.zim"
fi
if [ "$valid" -eq 0 ] || [ "$other" -eq 0 ]; then
    fail "the list has $valid valid files and $other other files; expected 1 or more of each"
fi
if [ "$fails" -ne 0 ]; then
    echo "check-entries: FAIL: $fails failed ($valid valid files, $other invalid or multipart files)" >&2
    exit 1
fi
echo "check-entries: ok: $n_entries entries of $valid valid files equal to zimref.py list; $n_paths tz_find_path queries and $n_titles tz_find_title_prefix queries as expected ($no_titles files with no title list); withns/small.zim: $small_paths; $other invalid or multipart files end with exit code 0 or 2"
