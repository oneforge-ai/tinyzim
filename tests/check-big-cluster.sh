#!/usr/bin/env bash
# The memory of "tinyzim check" on one Zstandard cluster of 64 MiB
#
# Usage: tests/check-big-cluster.sh <mk-big-cluster program> <tinyzim program>
#
# Use the program with no sanitizer (build/tinyzim): the sanitizer uses
# more memory.
#
#   * mk-big-cluster writes an archive with one Zstandard cluster: 16384
#     blobs of 4096 bytes 'z' (64 MiB), and one content entry for each blob.
#     The script writes the MD5 of the archive at checksumPos (Python
#     hashlib).
#   * "/usr/bin/time -f %M tinyzim check <archive>" ends within 60 s with
#     exit code 0, its output says 16384 content entries and 67108864 bytes,
#     and the peak RSS is below 16 MB (16000000 bytes, 15625 KiB; %M is in
#     KiB).
set -uo pipefail

if [ $# -ne 2 ] || [ ! -x "$1" ] || [ ! -x "$2" ]; then
    echo "usage: tests/check-big-cluster.sh <mk-big-cluster program> <tinyzim program>" >&2
    exit 1
fi
mk=$1
tz=$2
limit_kib=15625

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
zim=$tmp/big.zim

if ! info=$("$mk" "$zim"); then
    echo "check-big-cluster: FAIL: mk-big-cluster" >&2
    exit 1
fi
if ! python3 - "$zim" <<'EOF'
import hashlib, struct, sys
b = bytearray(open(sys.argv[1], "rb").read())
pos = struct.unpack_from("<Q", b, 72)[0]
assert pos + 16 == len(b), "checksumPos is not 16 bytes before the end"
b[pos:pos + 16] = hashlib.md5(b[:pos]).digest()
open(sys.argv[1], "wb").write(b)
EOF
then
    echo "check-big-cluster: FAIL: cannot write the MD5" >&2
    exit 1
fi

timeout -k 1 60 /usr/bin/time -f "%M" -o "$tmp/rss" "$tz" check "$zim" \
    > "$tmp/out" 2> "$tmp/err"
code=$?
fails=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }
if [ "$code" -ne 0 ]; then
    fail "tinyzim check: exit code $code, stderr: $(head -c 300 "$tmp/err")"
fi
grep -qx "entries 16384: 16384 content, 0 redirect, 0 deprecated" "$tmp/out" \
    || fail "tinyzim check: no line 'entries 16384: 16384 content, ...': $(head -c 300 "$tmp/out")"
grep -qx "content 67108864 bytes" "$tmp/out" \
    || fail "tinyzim check: no line 'content 67108864 bytes'"
[ "$(tail -n 1 "$tmp/out")" = ok ] || fail "tinyzim check: the last line is not ok"
rss=$(tail -n 1 "$tmp/rss")
if ! [[ "$rss" =~ ^[0-9]+$ ]]; then
    fail "no peak RSS from /usr/bin/time: '$rss'"
elif [ "$rss" -ge "$limit_kib" ]; then
    fail "the peak RSS of tinyzim check is $rss KiB, not below $limit_kib KiB"
fi
if [ "$fails" -ne 0 ]; then
    echo "check-big-cluster: FAIL: $fails failed ($info)" >&2
    exit 1
fi
echo "check-big-cluster: ok: $info; tinyzim check exit code 0, peak RSS $rss KiB (below $limit_kib KiB)"
