#!/usr/bin/env bash
# The self-test of scripts/get-data.sh and tests/check-data.sh. It uses a
# small list (TINYZIM_LIST) of file:// addresses in a temporary folder, so it
# needs no network and does not touch $TINYZIM_DATA.
set -uo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
get="$root/scripts/get-data.sh"
check="$root/tests/check-data.sh"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
pass() { echo "ok: $1"; }
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

# run <name> <expected: 0 or nonzero> <text that the output must hold> <command...>
run() {
    local name=$1 want=$2 text=$3 code
    shift 3
    "$@" > "$tmp/out" 2>&1
    code=$?
    if [ "$want" = 0 ] && [ "$code" -ne 0 ]; then
        fail "$name: exit code $code, expected 0"; sed 's/^/    /' "$tmp/out" >&2; return
    fi
    if [ "$want" != 0 ] && [ "$code" -eq 0 ]; then
        fail "$name: exit code 0, expected not 0"; sed 's/^/    /' "$tmp/out" >&2; return
    fi
    if [ -n "$text" ] && ! grep -qF -- "$text" "$tmp/out"; then
        fail "$name: the output does not hold '$text'"; sed 's/^/    /' "$tmp/out" >&2; return
    fi
    pass "$name"
}

# The source: two files in two folders.
mkdir -p "$tmp/src/data/nons" "$tmp/src/data/withns"
printf 'first file\n' > "$tmp/src/data/nons/a.zim"
printf 'second file, longer\n' > "$tmp/src/data/withns/b.zim"
line() { printf 'file://%s %s %s\n' "$1" "$(sha256sum < "$1" | cut -d' ' -f1)" "$(stat -c %s "$1")"; }
{
    echo "# a comment"
    echo
    line "$tmp/src/data/nons/a.zim"
    line "$tmp/src/data/withns/b.zim"
} > "$tmp/list.txt"
export TINYZIM_LIST="$tmp/list.txt"
mkdir "$tmp/d"

run "get-data into an empty folder" 0 "2 downloaded" env TINYZIM_DATA="$tmp/d" "$get"
if cmp -s "$tmp/src/data/nons/a.zim" "$tmp/d/nons/a.zim" \
    && cmp -s "$tmp/src/data/withns/b.zim" "$tmp/d/withns/b.zim"; then
    pass "get-data keeps the folder names"
else
    fail "get-data keeps the folder names: $(cd "$tmp/d" && find . -type f | sort | tr '\n' ' ')"
fi
run "get-data again downloads nothing" 0 "2 already correct" env TINYZIM_DATA="$tmp/d" "$get"
run "get-data makes an absent folder" 0 "2 downloaded" env TINYZIM_DATA="$tmp/new/d" "$get"
run "get-data with no TINYZIM_DATA fails" nonzero "TINYZIM_DATA" env -u TINYZIM_DATA "$get"

run "check-data passes" 0 "ok: 2 files" env TINYZIM_DATA="$tmp/d" "$check"
run "check-data with no TINYZIM_DATA fails" nonzero "TINYZIM_DATA" env -u TINYZIM_DATA "$check"
run "check-data with an empty TINYZIM_DATA fails" nonzero "TINYZIM_DATA" env TINYZIM_DATA= "$check"
run "check-data with a TINYZIM_DATA that is not a folder fails" nonzero "TINYZIM_DATA" \
    env TINYZIM_DATA="$tmp/absent" "$check"

cp -r "$tmp/d" "$tmp/d2"
rm "$tmp/d2/withns/b.zim"
run "check-data names an absent file" nonzero "withns/b.zim" env TINYZIM_DATA="$tmp/d2" "$check"

cp -r "$tmp/d" "$tmp/d3"
printf 'changed\n' > "$tmp/d3/nons/a.zim"
run "check-data names a file with a different sha256" nonzero "nons/a.zim" env TINYZIM_DATA="$tmp/d3" "$check"
run "get-data replaces a file with a different sha256" 0 "1 downloaded" env TINYZIM_DATA="$tmp/d3" "$get"

sed 's/ [0-9a-f]\{64\} / 0000000000000000000000000000000000000000000000000000000000000000 /' \
    "$tmp/list.txt" > "$tmp/badsha.txt"
mkdir "$tmp/d4"
run "get-data fails on a wrong sha256" nonzero "nons/a.zim" \
    env TINYZIM_LIST="$tmp/badsha.txt" TINYZIM_DATA="$tmp/d4" "$get"
if [ -z "$(find "$tmp/d4" -type f)" ]; then
    pass "get-data keeps no file with a wrong sha256"
else
    fail "get-data keeps no file with a wrong sha256: $(find "$tmp/d4" -type f | tr '\n' ' ')"
fi

printf 'file:///x/nons/a.zim abc 1\n' > "$tmp/badline.txt"
run "check-data fails on a bad line of the list" nonzero "badline.txt:1" \
    env TINYZIM_LIST="$tmp/badline.txt" TINYZIM_DATA="$tmp/d" "$check"

printf '# only a comment\n' > "$tmp/empty.txt"
run "check-data fails on a list with no file" nonzero "no file" \
    env TINYZIM_LIST="$tmp/empty.txt" TINYZIM_DATA="$tmp/d" "$check"

if [ "$fails" -ne 0 ]; then
    echo "test-data-scripts: FAIL: $fails failed" >&2
    exit 1
fi
echo "test-data-scripts: ok"
