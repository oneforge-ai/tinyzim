#!/bin/bash
# make check-4g-blobs: blob offsets that cross 4 GiB in one
# extended cluster.
#
#   bash tests/check-4g-blobs.sh <mk-blobs4g> <64-bit test_blobs4g> <-m32 test_blobs4g>
#
# It makes a new folder in ${TMPDIR:-/tmp} (ext4 keeps the zero bytes of
# the archive as holes), writes the archive of tests/blobs4g.h into it with
# mk-blobs4g, and runs each test on it: 2 runs, one line each. At its end,
# also when a run fails or the script is stopped, it removes the archive
# file by its name (blobs.zim) and then the empty folder. Exit code 0: each
# run passed; 1: a run or mk-blobs4g failed.
set -u

if [ $# -ne 3 ]; then
    echo "usage: check-4g-blobs.sh <mk-blobs4g> <64-bit test_blobs4g> <-m32 test_blobs4g>" >&2
    exit 2
fi
mk=$1
t64=$2
t32=$3
# The longest time of one run, in seconds.
RUN_LIMIT=${RUN_LIMIT:-120}

dir=$(mktemp -d "${TMPDIR:-/tmp}/tinyzim-4g-blobs.XXXXXX") || exit 1
case "$dir" in
*/tinyzim-4g-blobs.*) ;;
*) echo "check-4g-blobs: mktemp gave an unexpected folder: $dir" >&2; exit 1 ;;
esac

cleanup() {
    rm -f -- "$dir/blobs.zim"
    rmdir -- "$dir" || echo "check-4g-blobs: the folder $dir is not empty" >&2
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP

if ! "$mk" "$dir"; then
    echo "check-4g-blobs: mk-blobs4g failed" >&2
    exit 1
fi

fail=0
for t in "$t64" "$t32"; do
    timeout "$RUN_LIMIT" "$t" "$dir"
    code=$?
    if [ "$code" -ne 0 ]; then
        echo "check-4g-blobs: $t: exit code $code" >&2
        fail=1
    fi
done
if [ "$fail" -ne 0 ]; then
    echo "check-4g-blobs: FAIL" >&2
    exit 1
fi
exit 0
