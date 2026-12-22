#!/usr/bin/env bash
# The self-test of the scripts of make check-large:
# scripts/get-data.sh --large, scripts/zim-split.py, and the start of
# tests/check-large.sh. It needs no large file and no network: it uses a
# small list (TINYZIM_LIST) of file:// addresses in a temporary folder, and
# one file of $TINYZIM_DATA for the split copy.
#
# Usage: tests/test-large-scripts.sh <tinyzim>
set -uo pipefail

if [ $# -ne 1 ] || [ ! -x "$1" ]; then
    echo "usage: tests/test-large-scripts.sh <tinyzim>" >&2
    exit 1
fi
tinyzim=$1
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/data-list.sh"
data_require_dir || exit 1
get="$root/scripts/get-data.sh"
split="$root/scripts/zim-split.py"
large="$root/tests/check-large.sh"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
pass() { echo "ok: $1"; }
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

# run <name> <expected: 0, nonzero, or a number> <text that the output must
# hold> <command...>
run() {
    local name=$1 want=$2 text=$3 code
    shift 3
    "$@" > "$tmp/out" 2>&1
    code=$?
    if { [ "$want" = 0 ] && [ "$code" -ne 0 ]; } \
        || { [ "$want" = nonzero ] && [ "$code" -eq 0 ]; } \
        || { [ "$want" != 0 ] && [ "$want" != nonzero ] && [ "$code" -ne "$want" ]; }; then
        fail "$name: exit code $code, expected $want"; sed 's/^/    /' "$tmp/out" >&2; return
    fi
    if [ -n "$text" ] && ! grep -qF -- "$text" "$tmp/out"; then
        fail "$name: the output does not hold '$text'"; sed 's/^/    /' "$tmp/out" >&2; return
    fi
    pass "$name"
}

# --- scripts/get-data.sh --large
mkdir -p "$tmp/src/data/wikipedia"
printf 'a large file\n' > "$tmp/src/data/wikipedia/big.zim"
printf 'file://%s %s %s\n' "$tmp/src/data/wikipedia/big.zim" \
    "$(sha256sum < "$tmp/src/data/wikipedia/big.zim" | cut -d' ' -f1)" \
    "$(stat -c %s "$tmp/src/data/wikipedia/big.zim")" > "$tmp/list.txt"
mkdir "$tmp/small"
run "get-data --large into TINYZIM_DATA_LARGE" 0 "1 downloaded" \
    env TINYZIM_LIST="$tmp/list.txt" TINYZIM_DATA="$tmp/small" \
    TINYZIM_DATA_LARGE="$tmp/large" "$get" --large
if cmp -s "$tmp/src/data/wikipedia/big.zim" "$tmp/large/wikipedia/big.zim" \
    && [ -z "$(ls -A "$tmp/small")" ]; then
    pass "get-data --large writes into TINYZIM_DATA_LARGE only"
else
    fail "get-data --large writes into TINYZIM_DATA_LARGE only"
fi
run "get-data --large again downloads nothing" 0 "1 already correct" \
    env TINYZIM_LIST="$tmp/list.txt" TINYZIM_DATA_LARGE="$tmp/large" "$get" --large
run "get-data --large with no TINYZIM_DATA_LARGE fails" nonzero "TINYZIM_DATA_LARGE is not set" \
    env -u TINYZIM_DATA_LARGE TINYZIM_LIST="$tmp/list.txt" TINYZIM_DATA="$tmp/small" "$get" --large
run "get-data with an unknown option fails" 64 "usage" env TINYZIM_DATA="$tmp/small" "$get" --big
run "get-data --large reads data/files-large.txt" 0 \
    "https://download.kiwix.org/zim/wikipedia/wikipedia_en_100_full_2026-11.zim" \
    env -u TINYZIM_LIST bash -c '. "$1/scripts/data-list.sh"; DATA_LIST_NAME=files-large.txt; data_entries' _ "$root"
run "get-data with no option still reads data/files.txt" 0 "withns/small.zim" \
    env -u TINYZIM_LIST bash -c '. "$1/scripts/data-list.sh"; data_entries' _ "$root"

# --- tests/check-large.sh: no file, no skip
sample="$root/tests/large-cat.txt"
run "check-large with no TINYZIM_DATA_LARGE fails" nonzero "TINYZIM_DATA_LARGE is not set" \
    env -u TINYZIM_DATA_LARGE -u TINYZIM_LIST bash "$large" "$tinyzim" "$sample" 4
run "check-large with an empty TINYZIM_DATA_LARGE fails" nonzero "TINYZIM_DATA_LARGE is empty" \
    env -u TINYZIM_LIST TINYZIM_DATA_LARGE= bash "$large" "$tinyzim" "$sample" 4
mkdir "$tmp/empty"
run "check-large with an empty folder names the absent file" nonzero \
    "absent: $tmp/empty/wikipedia/wikipedia_en_100_full_2026-11.zim" \
    env -u TINYZIM_LIST TINYZIM_DATA_LARGE="$tmp/empty" bash "$large" "$tinyzim" "$sample" 4
printf 'changed\n' > "$tmp/large/wikipedia/big.zim"
run "check-large fails on a file with a different sha256" nonzero "the list says" \
    env TINYZIM_LIST="$tmp/list.txt" TINYZIM_DATA_LARGE="$tmp/large" bash "$large" "$tinyzim" "$sample" 4

# --- scripts/zim-split.py, on a file of 18 clusters
zim="$TINYZIM_DATA/noTitleListingV0/wikipedia_en_climate_change_mini_2024-06.zim"
"$tinyzim" ls "$zim" > "$tmp/whole.ls"
"$tinyzim" check "$zim" > "$tmp/whole.check"
for n in 3 5; do
    run "zim-split --chunks $n" 0 "" python3 "$split" --chunks "$n" "$zim" "$tmp/split$n"
    cp "$tmp/out" "$tmp/split$n.out"
    run "zim-split --chunks $n: each cut is at a cluster" 0 "ok: $n chunks" \
        python3 "$root/tests/check-chunks.py" "$zim" "$tmp/split$n.out"
    have=$(ls "$tmp/split$n" | tr '\n' ' ')
    letters=abcdefghijklmnopqrstuvwxyz
    want=$(for i in $(seq 0 $((n - 1))); do
        printf 'wikipedia_en_climate_change_mini_2024-06.zima%s ' "${letters:i:1}"
    done)
    if [ "$have" = "$want" ]; then
        pass "zim-split --chunks $n: the names of the chunks"
    else
        fail "zim-split --chunks $n: the names of the chunks: '$have', expected '$want'"
    fi
    if cat "$tmp/split$n"/*.zim?? | cmp -s - "$zim"; then
        pass "zim-split --chunks $n: the chunks joined are the file"
    else
        fail "zim-split --chunks $n: the chunks joined are the file"
    fi
    first="$tmp/split$n/wikipedia_en_climate_change_mini_2024-06.zimaa"
    if "$tinyzim" ls "$first" | cmp -s - "$tmp/whole.ls" \
        && "$tinyzim" check "$first" | cmp -s - "$tmp/whole.check"; then
        pass "zim-split --chunks $n: ls and check of the copy are equal"
    else
        fail "zim-split --chunks $n: ls and check of the copy are equal"
    fi
done
run "zim-split --drop ab writes no chunk ab" 0 "zimab dropped" \
    python3 "$split" --chunks 3 --drop ab "$zim" "$tmp/drop"
if [ -e "$tmp/drop/wikipedia_en_climate_change_mini_2024-06.zimab" ]; then
    fail "zim-split --drop ab: the chunk ab is there"
fi
run "check of the copy with no chunk ab fails" 2 "" \
    "$tinyzim" check "$tmp/drop/wikipedia_en_climate_change_mini_2024-06.zimaa"
# check-chunks.py must fail on a cut that is not at a cluster, and on
# chunks that are not the whole file.
awk 'NR == 2 { $(NF-1) += 1; } { print }' "$tmp/split3.out" > "$tmp/badcut.out"
run "check-chunks fails on a cut that is not at a cluster" 1 "not the start of a cluster" \
    python3 "$root/tests/check-chunks.py" "$zim" "$tmp/badcut.out"
head -n 2 "$tmp/split3.out" > "$tmp/short.out"
run "check-chunks fails on 2 chunks" 1 "FAIL: the chunks" \
    python3 "$root/tests/check-chunks.py" "$zim" "$tmp/short.out"
run "zim-split with 2 chunks is a wrong use" 64 "usage" python3 "$split" --chunks 2 "$zim" "$tmp/x"
run "zim-split fails on a file with 2 clusters for 4 chunks" 1 "not enough" \
    python3 "$split" --chunks 4 "$TINYZIM_DATA/withns/wikibooks_be_all_nopic_2017-02.zim" "$tmp/y"
cp "$TINYZIM_DATA/withns/small.zim.embedded" "$tmp/embedded.zim"
run "zim-split fails on a file that is not a plain archive" 1 "magic" \
    python3 "$split" --chunks 3 "$tmp/embedded.zim" "$tmp/z"
run "zim-split fails on a name that does not end with .zim" 1 "must end with .zim" \
    python3 "$split" --chunks 3 "$TINYZIM_DATA/withns/small.zim.embedded" "$tmp/z"

if [ "$fails" -ne 0 ]; then
    echo "test-large-scripts: FAIL: $fails failed" >&2
    exit 1
fi
echo "test-large-scripts: ok"
