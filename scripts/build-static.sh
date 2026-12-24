#!/usr/bin/env bash
set -euo pipefail

image=alpine@sha256:deacde40308b959536d03736c06b3d40e090189155a25fe244ec5c606cf9dc2e

if [ $# -ne 1 ]; then
    echo "usage: scripts/build-static.sh <folder>" >&2
    exit 64
fi
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
version=$(sed -n 's/^version = "\(.*\)"$/\1/p' "$root/python/pyproject.toml")
if [ -z "$version" ]; then
    echo "build-static: python/pyproject.toml has no version" >&2
    exit 1
fi
mkdir -p "$1"
out=$(cd "$1" && pwd)
work=$(mktemp -d)
remove_work() {
    chmod -R u+w "$work"
    rm -rf -- "$work"
}
trap remove_work EXIT

docker run --rm -i --cpus 8 --user "$(id -u):$(id -g)" \
    -v "$root:/source:ro" -v "$work:/work" \
    "$image" sh -s "$version" <<'IN_CONTAINER'
set -eu
version=$1
tools=/work/tools

install_packages() {
    folder=$1
    arch=$2
    shift 2
    mkdir -p "$folder/etc/apk/keys"
    cp /etc/apk/repositories "$folder/etc/apk/"
    cp /usr/share/apk/keys/"$arch"/* "$folder/etc/apk/keys/"
    apk --quiet --root "$folder" --arch "$arch" --usermode --initdb \
        --no-scripts --no-cache add "$@"
}

print_linked_packages() {
    apk --root "$1" --arch "$2" list --installed 2> /dev/null \
        | grep -E '^(musl-dev|zstd-static|xz-static|compiler-rt)-[0-9]' \
        | sed 's/ .*//' | sort | tr '\n' ' '
}

build_program() {
    arch=$1
    target=$2
    shift 2
    sysroot=/work/$arch
    install_packages "$sysroot" "$arch" \
        musl-dev zstd-dev zstd-static xz-dev xz-static compiler-rt
    builtins=$(find "$sysroot/usr/lib" -name 'libclang_rt.builtins*.a')
    sources=$(find /source/src -name '*.c' ! -name codec_none.c | sort)
    program=/work/programs/tinyzim-$version-linux-$arch
    LD_LIBRARY_PATH=$tools/usr/lib "$tools/usr/bin/clang" \
        --target="$target" --sysroot="$sysroot" "$@" \
        -std=c11 -Wall -Wextra -Werror -O2 -ffunction-sections -fdata-sections \
        -I/source/include -static -nostdlib --ld-path="$tools/usr/bin/ld.lld" \
        -Wl,--gc-sections -Wl,--strip-all -Wl,-z,noexecstack \
        "$sysroot/usr/lib/crt1.o" "$sysroot/usr/lib/crti.o" \
        /source/cli/tinyzim.c $sources \
        -lzstd -llzma -lc "$builtins" "$sysroot/usr/lib/crtn.o" \
        -o "$program"
    echo "${program##*/}: $(print_linked_packages "$sysroot" "$arch")"
}

mkdir /work/programs
install_packages "$tools" x86_64 clang lld
build_program x86_64 x86_64-alpine-linux-musl
build_program aarch64 aarch64-alpine-linux-musl
build_program armv7 armv7-alpine-linux-musleabihf -march=armv7-a -mfpu=vfpv3-d16 -mthumb
IN_CONTAINER

cp "$work"/programs/* "$out/"
cd "$out"
sha256sum tinyzim-"$version"-linux-{x86_64,aarch64,armv7}
