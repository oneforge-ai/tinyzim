#!/bin/bash
# make check-4g-window: a new window of blob offsets at a position
# above 4 GiB.
#
#   bash tests/check-4g-window.sh <mk-window4g> <64-bit test_window4g> <-m32 test_window4g>
#
# It makes a new folder in ${TMPDIR:-/tmp}, writes the archive of
# tests/window4g.h into it with mk-window4g, and runs each test on it: 2
# runs, one line each. At its end, also when a run fails or the script is
# stopped, it removes the archive file by its name (window.zim) and then the
# empty folder. Exit code 0: each run passed; 1: a run or mk-window4g
# failed.
set -u

if [ $# -ne 3 ]; then
    echo "usage: check-4g-window.sh <mk-window4g> <64-bit test_window4g> <-m32 test_window4g>" >&2
    exit 2
fi
mk=$1
t64=$2
t32=$3
# The longest time of one run, in seconds.
RUN_LIMIT=${RUN_LIMIT:-120}

# The window of the reader: mk-window4g fails when the archive has too few
# blobs for it.
src=$(dirname -- "$0")/../src/content.c
window=$(sed -n 's/^#define TZ_WINDOW \([0-9][0-9]*\)u$/\1/p' "$src")
if [ -z "$window" ]; then
    echo "check-4g-window: no line '#define TZ_WINDOW <number>u' in $src" >&2
    exit 1
fi

dir=$(mktemp -d "${TMPDIR:-/tmp}/tinyzim-4g-window.XXXXXX") || exit 1
case "$dir" in
*/tinyzim-4g-window.*) ;;
*) echo "check-4g-window: mktemp gave an unexpected folder: $dir" >&2; exit 1 ;;
esac

cleanup() {
    rm -f -- "$dir/window.zim"
    rmdir -- "$dir" || echo "check-4g-window: the folder $dir is not empty" >&2
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP

if ! "$mk" "$dir" "$window"; then
    echo "check-4g-window: mk-window4g failed" >&2
    exit 1
fi

fail=0
for t in "$t64" "$t32"; do
    timeout "$RUN_LIMIT" "$t" "$dir"
    code=$?
    if [ "$code" -ne 0 ]; then
        echo "check-4g-window: $t: exit code $code" >&2
        fail=1
    fi
done
if [ "$fail" -ne 0 ]; then
    echo "check-4g-window: FAIL" >&2
    exit 1
fi
exit 0
