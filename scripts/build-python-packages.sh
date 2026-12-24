#!/usr/bin/env bash
set -euo pipefail

ZSTD_URL=https://github.com/facebook/zstd/releases/download/v1.6.0/zstd-1.6.0.tar.gz
ZSTD_SHA256=2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8
XZ_URL=https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.gz
XZ_SHA256=7393bd41ebac79c9817547f27b599a55db5574978f5902453f5a9e6665fec789
SETUPTOOLS_URL=https://files.pythonhosted.org/packages/ef/55/6dc6d6bb953bdfc52519a0059592c52b6e3b8ad51cf8256dffceb55b0610/setuptools-84.2.1-py3-none-any.whl
SETUPTOOLS_SHA256=ca140b45d5325a9478f880e351484f62fef15f336462e449ca0c03c873d589c2

if [ $# -ne 1 ]; then
    echo "usage: scripts/build-python-packages.sh <new or empty folder>" >&2
    exit 64
fi
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/python-package-images.sh"

mkdir -p -- "$1"
out=$(realpath -- "$1")
if [ -n "$(ls -A -- "$out")" ]; then
    echo "FAIL: the folder is not empty: $out" >&2
    exit 1
fi
work=$(mktemp -d "$out/.build.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
mkdir "$work/downloads" "$work/packages" "$work/home"

download() {
    local url=$1 sha=$2
    local file=$work/downloads/${url##*/}
    curl -fsSL --retry 3 -o "$file" -- "$url"
    printf '%s  %s\n' "$sha" "$file" | sha256sum --check --quiet
}

in_image() {
    local image=$1
    shift
    docker run --rm --network none --cpus "${BUILD_CPUS:-8}" \
        --user "$(id -u):$(id -g)" -e HOME=/work/home \
        -v "$root:/repository:ro" -v "$work:/work" \
        "$image" bash /repository/scripts/build-python-package-in-image.sh "$@"
}

download "$ZSTD_URL" "$ZSTD_SHA256"
download "$XZ_URL" "$XZ_SHA256"
download "$SETUPTOOLS_URL" "$SETUPTOOLS_SHA256"
in_image "$MANYLINUX_IMAGE" source
in_image "$MANYLINUX_IMAGE" wheel
in_image "$MUSLLINUX_IMAGE" wheel
mv -- "$work"/packages/* "$out/"
(cd "$out" && stat -c '%s bytes: %n' -- *)
