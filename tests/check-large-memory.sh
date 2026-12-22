#!/usr/bin/env bash
# The memory limits of make check-large: the peak RSS of the
# release build of tinyzim on the large file of data/files-large.txt.
#
# Usage: tests/check-large-memory.sh <tinyzim> <cat limit KiB> <check limit KiB>
#
#   1. "tinyzim cat" of the largest content of the file (the path and the
#      size are below; tests/zim-facts.py gives them) ends with exit code 0,
#      writes that many bytes, and its peak RSS is below <cat limit KiB>.
#   2. "tinyzim check" of the file ends with exit code 0, and its peak RSS
#      is below <check limit KiB>.
#
# The peak RSS is "%M" of /usr/bin/time (KiB). Use the build with no
# sanitizer (build/tinyzim): the sanitizer uses more memory. The README
# ("The memory") gives the measured values and the reason of the limits.
# The control: a limit of 1024 KiB makes the check fail. It fails, and does
# not skip, when TINYZIM_DATA_LARGE is not set or the file is absent. Each
# failure writes a line that starts with "FAIL:".
set -uo pipefail

if [ $# -ne 3 ] || [ ! -x "$1" ] || ! [[ "$2" =~ ^[0-9]+$ ]] \
        || ! [[ "$3" =~ ^[0-9]+$ ]]; then
    echo "usage: tests/check-large-memory.sh <tinyzim> <cat limit KiB> <check limit KiB>" >&2
    exit 1
fi
tinyzim=$1 cat_limit=$2 check_limit=$3
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
DATA_LIST_NAME=files-large.txt
. "$root/scripts/data-list.sh"

# The largest content of wikipedia_en_100_full_2026-11.zim (tests/zim-facts.py,
# line largest-content): a cluster with no compression.
largest_path='C/_assets_/0c70a452f799bfe840676ee341124611/The_March_(1964_film).webm.240p.vp9.webm'
largest_size=78571637

data_require_dir TINYZIM_DATA_LARGE || exit 1
entries=$(data_entries) || exit 1
read -r rel _ <<< "$entries"
file="$TINYZIM_DATA_LARGE/$rel"
if [ ! -f "$file" ]; then
    echo "FAIL: absent: $file (run TINYZIM_DATA_LARGE=$TINYZIM_DATA_LARGE scripts/get-data.sh --large)" >&2
    exit 1
fi

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
fails=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

# measure <name> <limit KiB> <command...>: the output of the command goes to
# $tmp/out, its peak RSS (KiB) to $rss, and its exit code to $code.
measure() {
    local name=$1 limit=$2
    shift 2
    /usr/bin/time -f "%M" -o "$tmp/rss" "$@" > "$tmp/out" 2> "$tmp/err"
    code=$?
    rss=$(tail -n 1 "$tmp/rss")
    if [ "$code" -ne 0 ]; then
        fail "$name: exit code $code: $(head -c 300 "$tmp/err")"
        return 1
    fi
    if ! [[ "$rss" =~ ^[0-9]+$ ]]; then
        fail "$name: no peak RSS from /usr/bin/time: '$rss'"
        return 1
    fi
    if [ "$rss" -ge "$limit" ]; then
        fail "$name: the peak RSS is $rss KiB, not below the limit $limit KiB"
        return 1
    fi
    return 0
}

if measure "tinyzim cat $largest_path" "$cat_limit" \
        "$tinyzim" cat "$file" "$largest_path"; then
    size=$(stat -c %s "$tmp/out")
    if [ "$size" -ne "$largest_size" ]; then
        fail "tinyzim cat $largest_path: $size bytes, expected $largest_size"
    else
        echo "ok: tinyzim cat of the largest content ($largest_size bytes): peak RSS $rss KiB, below $cat_limit KiB"
    fi
fi

if measure "tinyzim check" "$check_limit" "$tinyzim" check "$file"; then
    if [ "$(tail -n 1 "$tmp/out")" != ok ]; then
        fail "tinyzim check: the last line is not ok"
    else
        echo "ok: tinyzim check: peak RSS $rss KiB, below $check_limit KiB"
    fi
fi

if [ "$fails" -ne 0 ]; then
    echo "check-large-memory: FAIL: $fails failed" >&2
    exit 1
fi
echo "check-large-memory: ok"
