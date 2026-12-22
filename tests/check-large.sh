#!/usr/bin/env bash
# make check-large: the release build of tinyzim on the large file
# of data/files-large.txt, in $TINYZIM_DATA_LARGE/<folder>/<file>.
#
# Usage: tests/check-large.sh <tinyzim> <sample> <chunks> [<drop>]
#
#   1. The file is there, with the sha256 and the size of the list.
#   2. "tinyzim check" ends with exit code 0, a line "checksum equal", and
#      the last line "ok".
#   3. "tinyzim ls" gives entryCount lines, and is equal to "zimref.py list".
#   4. The sample <sample> (tests/large-cat.txt): the sha256 of "tinyzim cat"
#      is equal to that of "zimref.py dump" (tests/check-large-sample.py).
#   5. scripts/zim-split.py makes a split copy in <chunks> chunks (3 or
#      more) in a temporary folder. Each chunk but the first starts at the
#      start of a cluster. "tinyzim ls" and "tinyzim check" on the copy give
#      the same output as on the whole file. <drop> (for example "ab") is a
#      control: the split script does not write that chunk, and the check
#      must fail.
#
# It fails, and does not skip, when TINYZIM_DATA_LARGE is not set or the
# file is absent. Each failure writes a line that starts with "FAIL:".
set -uo pipefail

if [ $# -lt 3 ] || [ $# -gt 4 ] || [ ! -x "$1" ]; then
    echo "usage: tests/check-large.sh <tinyzim> <sample> <chunks> [<drop>]" >&2
    exit 1
fi
tinyzim=$1 sample=$2 chunks=$3 drop=${4:-}
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
DATA_LIST_NAME=files-large.txt
. "$root/scripts/data-list.sh"
start_time=$(date +%s.%N)
elapsed() { awk -v a="$start_time" -v b="$(date +%s.%N)" 'BEGIN { printf "%.1f", b - a }'; }

data_require_dir TINYZIM_DATA_LARGE || exit 1
entries=$(data_entries) || exit 1
if [ "$(grep -c . <<< "$entries")" -ne 1 ]; then
    echo "FAIL: the list $(data_list_file) must have one file" >&2
    exit 1
fi
read -r rel sha size url <<< "$entries"
file="$TINYZIM_DATA_LARGE/$rel"
if [ ! -f "$file" ]; then
    echo "FAIL: absent: $file (run TINYZIM_DATA_LARGE=$TINYZIM_DATA_LARGE scripts/get-data.sh --large)" >&2
    exit 1
fi
have_size=$(stat -c %s -- "$file")
have_sha=$(sha256sum < "$file" | cut -d' ' -f1)
if [ "$have_size" != "$size" ] || [ "$have_sha" != "$sha" ]; then
    echo "FAIL: $file: size $have_size sha256 $have_sha; the list says size $size sha256 $sha" >&2
    exit 1
fi
echo "ok: $rel: size $size, sha256 $sha"

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
fails=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

# 2. check
"$tinyzim" check "$file" > "$tmp/check.out" 2> "$tmp/check.err"
code=$?
if [ "$code" -ne 0 ]; then
    fail "tinyzim check: exit code $code: $(head -c 300 "$tmp/check.err")"
elif ! grep -q '^checksum equal ' "$tmp/check.out" \
        || [ "$(tail -n 1 "$tmp/check.out")" != ok ]; then
    fail "tinyzim check: no line 'checksum equal', or the last line is not 'ok'"
else
    echo "ok: tinyzim check: $(grep '^checksum equal ' "$tmp/check.out")"
fi

# 3. ls
count=$("$tinyzim" info "$file" | awk '$1 == "entryCount" { print $2 }')
"$tinyzim" ls "$file" > "$tmp/ls.out" 2> "$tmp/ls.err"
code=$?
python3 "$root/ref/zimref.py" list "$file" > "$tmp/ref.ls" 2> "$tmp/ref.err"
ref_code=$?
lines=$(wc -l < "$tmp/ls.out")
if [ "$code" -ne 0 ]; then
    fail "tinyzim ls: exit code $code: $(head -c 300 "$tmp/ls.err")"
elif [ "$ref_code" -ne 0 ]; then
    fail "zimref.py list: exit code $ref_code: $(head -c 300 "$tmp/ref.err")"
elif [ -z "$count" ] || [ "$lines" -ne "$count" ]; then
    fail "tinyzim ls: $lines lines, entryCount is '$count'"
elif ! cmp -s "$tmp/ls.out" "$tmp/ref.ls"; then
    fail "tinyzim ls is not equal to zimref.py list: $(cmp "$tmp/ls.out" "$tmp/ref.ls" 2>&1)"
else
    echo "ok: tinyzim ls: $lines lines (entryCount $count), equal to zimref.py list"
fi

# 4. the cat sample
if ! python3 "$root/tests/check-large-sample.py" "$tinyzim" "$file" "$sample"; then
    fail "the cat sample $sample"
fi

# 5. the split copy
name=${rel##*/}
split_args=(--chunks "$chunks")
[ -n "$drop" ] && split_args+=(--drop "$drop")
if ! python3 "$root/scripts/zim-split.py" "${split_args[@]}" "$file" "$tmp/split" > "$tmp/split.out"; then
    fail "scripts/zim-split.py ${split_args[*]}"
else
    sed 's/^/    /' "$tmp/split.out"
    # Each chunk but the first starts at the start of a cluster; the chunks
    # are the whole file; there are 3 chunks or more.
    if ! python3 "$root/tests/check-chunks.py" "$file" "$tmp/split.out"; then
        fail "the chunks of the split copy"
    fi
    first="$tmp/split/${name}aa"
    "$tinyzim" ls "$first" > "$tmp/split-ls.out" 2> "$tmp/split-ls.err"
    code=$?
    if [ "$code" -ne 0 ] || ! cmp -s "$tmp/split-ls.out" "$tmp/ls.out"; then
        fail "the split copy: tinyzim ls (exit code $code) is not equal to ls of the whole file: $(head -c 300 "$tmp/split-ls.err")"
    else
        echo "ok: the split copy: tinyzim ls equal to the whole file"
    fi
    "$tinyzim" check "$first" > "$tmp/split-check.out" 2> "$tmp/split-check.err"
    code=$?
    if [ "$code" -ne 0 ] || ! cmp -s "$tmp/split-check.out" "$tmp/check.out"; then
        fail "the split copy: tinyzim check (exit code $code) is not equal to check of the whole file: $(head -c 300 "$tmp/split-check.err")"
    else
        echo "ok: the split copy: tinyzim check equal to the whole file, exit code 0"
    fi
fi

seconds=$(elapsed)
if [ "$fails" -ne 0 ]; then
    echo "check-large: FAIL: $fails failed, in $seconds s" >&2
    exit 1
fi
echo "check-large: ok, in $seconds s"
