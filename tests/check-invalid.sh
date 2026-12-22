#!/usr/bin/env bash
# The test of the invalid files: "fails cleanly".
#
# Usage: tests/check-invalid.sh <tinyzim program>
#
# Use the program of the sanitizer build (build/asan/tinyzim).
#
#   * tests/invalid.txt has one line for each "invalid.*" file of
#     data/files.txt, and no other line. Each line has a known operation
#     (info, ls, cat <namespace>/<path>, or check) and a reason.
#   * For each line: "tinyzim <operation> <file>" fails cleanly: exit code
#     2, no signal, no sanitizer report, one line on stderr that starts
#     with "tinyzim: ", within 10 s.
#   * Copies of withns/small.zim cut to 0 bytes, 40 bytes, 80 bytes, and a
#     quarter, a half, three quarters of the size, and the size less 1
#     byte: "tinyzim check" fails cleanly.
#
# It fails, and does not skip, when TINYZIM_DATA is not set or a file is
# absent.
set -uo pipefail

if [ $# -ne 1 ] || [ ! -x "$1" ]; then
    echo "usage: tests/check-invalid.sh <tinyzim program>" >&2
    exit 1
fi
tz=$1
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
list=$root/tests/invalid.txt
. "$root/scripts/data-list.sh"

data_require_dir || exit 1
entries=$(data_entries) || exit 1

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

# fails_cleanly <name> <argument>...: runs tinyzim with the arguments, and
# checks "fails cleanly". <name> is the name of the run in a message.
fails_cleanly() {
    local name=$1 code lines
    shift
    timeout -k 1 10 "$tz" "$@" > /dev/null 2> "$tmp/err"
    code=$?
    if [ "$code" -eq 124 ] || [ "$code" -eq 137 ]; then
        fail "$name: no end within 10 s"
        return
    fi
    if [ "$code" -gt 128 ]; then
        fail "$name: the signal $((code - 128))"
        return
    fi
    if grep -qE 'Sanitizer|runtime error' "$tmp/err"; then
        fail "$name: a sanitizer report: $(head -c 300 "$tmp/err")"
        return
    fi
    if [ "$code" -ne 2 ]; then
        fail "$name: exit code $code, not 2"
        return
    fi
    lines=$(wc -l < "$tmp/err")
    if [ "$lines" -ne 1 ] || ! head -n 1 "$tmp/err" | grep -q '^tinyzim: '; then
        fail "$name: stderr is not one line that starts with 'tinyzim: ': $(head -c 300 "$tmp/err")"
    fi
}

# The invalid files of data/files.txt.
want=$(awk '{ split($1, p, "/"); if (p[2] ~ /^invalid\./) print $1 }' <<< "$entries" | sort)
if [ -z "$want" ]; then
    fail "data/files.txt has no invalid.* file"
fi

# The lines of tests/invalid.txt.
if [ ! -r "$list" ]; then
    echo "FAIL: cannot read $list" >&2
    exit 1
fi
n=0
runs=0
declare -A seen=()
while IFS= read -r line || [ -n "$line" ]; do
    n=$((n + 1))
    case "$line" in ''|'#'*) continue ;; esac
    IFS=$'\t' read -r rel op reason extra <<< "$line"
    if [ -z "$rel" ] || [ -z "$op" ] || [ -z "$reason" ] || [ -n "$extra" ]; then
        fail "$list:$n: a line must be '<folder>/<file> TAB <operation> TAB <reason>'"
        continue
    fi
    if [ -n "${seen[$rel]+x}" ]; then
        fail "$list:$n: a second line for $rel"
        continue
    fi
    seen[$rel]=1
    if ! grep -qxF -- "$rel" <<< "$want"; then
        fail "$list:$n: $rel is not an invalid.* file of data/files.txt"
        continue
    fi
    path=$TINYZIM_DATA/$rel
    if [ ! -f "$path" ]; then
        fail "$list:$n: absent: $path"
        continue
    fi
    case "$op" in
        info|ls|check)
            fails_cleanly "tinyzim $op $rel ($list:$n)" "$op" "$path" ;;
        'cat '?*)
            arg=${op#cat }
            if [[ "$arg" == *' '* ]]; then
                fail "$list:$n: the operation 'cat' takes one path: $op"
                continue
            fi
            fails_cleanly "tinyzim cat $rel $arg ($list:$n)" cat "$path" "$arg" ;;
        *)
            fail "$list:$n: an unknown operation: $op (info, ls, cat <path>, or check)"
            continue ;;
    esac
    runs=$((runs + 1))
done < "$list"

while IFS= read -r rel; do
    [ -n "$rel" ] || continue
    if [ -z "${seen[$rel]+x}" ]; then
        fail "$list: no line for $rel"
    fi
done <<< "$want"
total=$(grep -c . <<< "$want")

# Copies of withns/small.zim, cut.
small=$TINYZIM_DATA/withns/small.zim
cuts=0
if [ ! -f "$small" ]; then
    fail "absent: $small"
else
    size=$(stat -c %s "$small")
    for keep in 0 40 80 $((size / 4)) $((size / 2)) $((size * 3 / 4)) $((size - 1)); do
        head -c "$keep" "$small" > "$tmp/cut.zim"
        fails_cleanly "tinyzim check withns/small.zim cut to $keep of $size bytes" \
            check "$tmp/cut.zim"
        cuts=$((cuts + 1))
    done
fi

if [ "$fails" -ne 0 ]; then
    echo "check-invalid: FAIL: $fails failures" >&2
    exit 1
fi
echo "check-invalid: ok: $runs lines of tests/invalid.txt for $total invalid.* files of data/files.txt, and $cuts cut copies of withns/small.zim, fail cleanly (exit code 2, no signal, no sanitizer report, one line on stderr, within 10 s)"
