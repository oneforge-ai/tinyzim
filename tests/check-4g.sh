#!/bin/bash
# make check-4g: reads at positions above 4 GiB.
#
#   bash tests/check-4g.sh <mk-4g> <64-bit test_4g> <-m32 test_4g>
#
# It makes a new folder in ${TMPDIR:-/tmp} (ext4 keeps the zero bytes of
# the archives as holes), writes the two archives of tests/zim4g.h into it
# with mk-4g, and runs each test on each archive: 4 runs, one line each.
# At its end, also when a run fails or the script is stopped, it removes
# the archive files by their names (one.zim, split.zimaa to split.zimac)
# and then the empty folder. Exit code 0: each run passed; 1: a run or
# mk-4g failed.
set -u

if [ $# -ne 3 ]; then
    echo "usage: check-4g.sh <mk-4g> <64-bit test_4g> <-m32 test_4g>" >&2
    exit 2
fi
mk=$1
t64=$2
t32=$3
# The longest time of one run, in seconds.
RUN_LIMIT=${RUN_LIMIT:-120}

dir=$(mktemp -d "${TMPDIR:-/tmp}/tinyzim-4g.XXXXXX") || exit 1
case "$dir" in
*/tinyzim-4g.*) ;;
*) echo "check-4g: mktemp gave an unexpected folder: $dir" >&2; exit 1 ;;
esac

cleanup() {
    rm -f -- "$dir/one.zim" "$dir/split.zimaa" "$dir/split.zimab" \
        "$dir/split.zimac"
    rmdir -- "$dir" || echo "check-4g: the folder $dir is not empty" >&2
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP

if ! "$mk" "$dir"; then
    echo "check-4g: mk-4g failed" >&2
    exit 1
fi

fail=0
for t in "$t64" "$t32"; do
    for kind in one split; do
        timeout "$RUN_LIMIT" "$t" "$kind" "$dir"
        code=$?
        if [ "$code" -ne 0 ]; then
            echo "check-4g: $t $kind: exit code $code" >&2
            fail=1
        fi
    done
done
if [ "$fail" -ne 0 ]; then
    echo "check-4g: FAIL" >&2
    exit 1
fi
exit 0
