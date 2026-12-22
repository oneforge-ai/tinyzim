#!/usr/bin/env bash
# The compare of tz_find_article_prefix and of "tinyzim find-article" with
# the listing X/listing/titleOrdered/v1 that ref/zimref.py reads, on the
# test files of $TINYZIM_DATA.
#
# Usage: tests/check-articles.sh <tz-articles program> <tinyzim program>
#
# A valid file is a file of data/files.txt whose name does not start with
# "invalid." and does not end with ".embedded.multi" (as in
# tests/check-entries.sh). For each valid file:
#   * tests/article_queries.py reads the blob of the listing with
#     ref/zimref.py, and writes the queries (the full title of each item,
#     and its first 1 and 3 bytes, "" and "~absent~") and the expected
#     answers: the first item, in the order of the listing, whose title
#     starts with the query. "tz-articles find" must give the same answers.
#   * a file with the listing: "tinyzim find-article <file> <title>" for the
#     title of the item in the middle of the listing ends with exit code 0,
#     and prints the line of "zimref.py list" for the expected entry. The
#     script prints this title for each file.
#   * a file with no listing: "tz-articles find" gives "no-article-list",
#     and "tinyzim find-article <file> A" ends with exit code 2.
#
# It fails, and does not skip, when TINYZIM_DATA is not set or a file is
# absent.
set -uo pipefail

if [ $# -ne 2 ] || [ ! -x "$1" ] || [ ! -x "$2" ]; then
    echo "usage: tests/check-articles.sh <tz-articles program> <tinyzim program>" >&2
    exit 1
fi
articles=$1
tz=$2
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/data-list.sh"

data_require_dir || exit 1
entries=$(data_entries) || exit 1

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
with=0
without=0
n_queries=0
n_items=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

while read -r rel sha size url; do
    [ -n "$rel" ] || continue
    case "${rel##*/}" in
    invalid.*|*.embedded.multi) continue ;;
    esac
    path="$TINYZIM_DATA/$rel"
    if [ ! -f "$path" ]; then
        fail "absent: $path; run scripts/get-data.sh"
        continue
    fi
    if ! python3 "$root/tests/article_queries.py" "$path" "$tmp/q" "$tmp/want" "$tmp/named" 2> "$tmp/qerr"; then
        fail "article_queries.py $rel: $(head -c 300 "$tmp/qerr")"
        continue
    fi
    if ! "$articles" find "$path" < "$tmp/q" > "$tmp/got" 2> "$tmp/cerr"; then
        fail "tz-articles find $rel: $(head -c 300 "$tmp/cerr")"
        continue
    fi
    if ! cmp -s "$tmp/got" "$tmp/want"; then
        fail "tz-articles find $rel differs from the listing: $(diff "$tmp/got" "$tmp/want" | head -n 6 | tr '\n' ' ')"
        continue
    fi
    n_queries=$((n_queries + $(wc -l < "$tmp/q")))
    if [ ! -s "$tmp/named" ]; then
        without=$((without + 1))
        "$tz" find-article "$path" A > "$tmp/out" 2> "$tmp/cerr"
        code=$?
        if [ "$code" -ne 2 ] || [ -s "$tmp/out" ] || [ "$(wc -l < "$tmp/cerr")" -ne 1 ]; then
            fail "tinyzim find-article $rel A: exit code $code, expected 2 with one line on stderr (no listing)"
        fi
        echo "$rel: no listing; find-article ends with exit code 2"
        continue
    fi
    with=$((with + 1))
    n_items=$((n_items + $(sed -n 's/ items$//p' "$tmp/qerr")))
    # The title of the middle item, unescaped, and its expected index.
    title=$(python3 -c '
import sys
line = open(sys.argv[1], "rb").read().rstrip(b"\n")
title = line.rsplit(b"\t", 1)[0]
out = bytearray()
i = 0
while i < len(title):
    if title[i:i + 2] == b"\\x":
        out.append(int(title[i + 2:i + 4], 16))
        i += 4
    else:
        out.append(title[i])
        i += 1
sys.stdout.buffer.write(bytes(out))
' "$tmp/named")
    index=$(cut -f2 "$tmp/named")
    if ! python3 "$root/ref/zimref.py" list "$path" > "$tmp/ref" 2> "$tmp/referr"; then
        fail "zimref.py list $rel: $(head -c 300 "$tmp/referr")"
        continue
    fi
    "$tz" find-article "$path" "$title" > "$tmp/out" 2> "$tmp/cerr"
    code=$?
    if [ "$code" -ne 0 ] || [ -s "$tmp/cerr" ]; then
        fail "tinyzim find-article $rel '$title': exit code $code, stderr: $(head -c 300 "$tmp/cerr")"
        continue
    fi
    if ! cmp -s "$tmp/out" <(awk -F'\t' -v i="$index" '$1 == i' "$tmp/ref"); then
        fail "tinyzim find-article $rel '$title': '$(head -c 300 "$tmp/out")', expected the entry $index of zimref.py list"
        continue
    fi
    echo "$rel: find-article '$title' ends with exit code 0: $(tr '\t' ' ' < "$tmp/out")"
done <<< "$entries"

if [ "$with" -eq 0 ] || [ "$without" -eq 0 ]; then
    fail "$with valid files with the listing and $without with no listing; expected 1 or more of each"
fi
if [ "$fails" -ne 0 ]; then
    echo "check-articles: FAIL: $fails failed" >&2
    exit 1
fi
echo "check-articles: ok: $n_queries tz_find_article_prefix queries as expected from the listing X/listing/titleOrdered/v1 ($with valid files with the listing, $n_items items; $without valid files with no listing); find-article ends with exit code 0 on each file with the listing, and with 2 on each file with no listing"
