#!/usr/bin/env bash
set -uo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
log=$(mktemp)
trap 'rm -f -- "$log"' EXIT

LD_PRELOAD="$SANITIZERS" ASAN_OPTIONS=detect_leaks=1 \
    python3 "$root/tests/python_read_all.py" \
    "$TINYZIM_DATA/nons/small.zim" \
    "$TINYZIM_DATA/withns/small.zim" \
    "$TINYZIM_DATA/nons/invalid.offset_in_cluster.zim" \
    "$TINYZIM_DATA/nons/invalid.bad_mimetype_in_dirent.zim" \
    "$TINYZIM_DATA/nons/invalid.bad_mimetype_list.zim" > "$log" 2>&1

if ! grep -q 'LeakSanitizer' "$log"; then
    echo "FAIL: LeakSanitizer gave no report; it finds memory of Python itself in each run" >&2
    exit 1
fi
if grep -E ' in [A-Za-z_]+ src/' "$log"; then
    echo "FAIL: memory of the C library is not free at the end" >&2
    exit 1
fi
echo "check-python-leaks: ok: the C library has no leak in 5 files"
