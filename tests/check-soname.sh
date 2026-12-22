#!/usr/bin/env bash
set -uo pipefail

if [ $# -ne 1 ] || [ ! -f "$1" ]; then
    echo "usage: tests/check-soname.sh <libtinyzim.so>" >&2
    exit 1
fi
library=$1
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT

fail() {
    echo "FAIL: $*" >&2
    exit 1
}

soname_of() {
    readelf -d "$1" | sed -n 's/.*(SONAME).*\[\(.*\)\]$/\1/p'
}

abi_of() {
    printf '#include "tinyzim.h"\nTZ_ABI_VERSION\n' \
        | "${CC:-cc}" -E -P -I"$1/include" - | tail -n 1
}

expect_soname() {
    local want="libtinyzim.so.$2" have
    have=$(soname_of "$1")
    [ "$have" = "$want" ] || fail "$1 has the SONAME '$have', not '$want'"
}

abi=$(abi_of "$root")
[[ "$abi" =~ ^[0-9]+$ ]] || fail "TZ_ABI_VERSION is '$abi', not a number"
expect_soname "$library" "$abi"

cat > "$work/caller.c" <<'C'
#include "tinyzim.h"

int main(void)
{
    return tz_abi_version() == TZ_ABI_VERSION ? 0 : 1;
}
C
folder=$(cd "$(dirname "$library")" && pwd)
"${CC:-cc}" -I"$root/include" "$work/caller.c" -L"$folder" -ltinyzim \
    -o "$work/caller" || fail "a program does not link with $library"
LD_LIBRARY_PATH="$folder" "$work/caller" \
    || fail "a program that is linked with $library does not run"

next=$((abi + 1))
mkdir "$work/next"
cp -R "$root/Makefile" "$root/include" "$root/src" "$work/next/"
sed -i "s/^#define TZ_ABI_VERSION .*/#define TZ_ABI_VERSION $next/" \
    "$work/next/include/tinyzim.h"
env -u MAKEFLAGS -u MAKELEVEL -u MFLAGS \
    make -s -C "$work/next" CC="${CC:-cc}" shared \
    || fail "the copy with TZ_ABI_VERSION $next does not build"
expect_soname "$work/next/build/libtinyzim.so" "$next"

echo "check-soname: ok: libtinyzim.so.$abi, and libtinyzim.so.$next in a copy with TZ_ABI_VERSION $next"
