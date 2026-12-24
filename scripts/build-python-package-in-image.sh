#!/usr/bin/env bash
set -euo pipefail

if [ "$*" != source ] && [ "$*" != wheel ]; then
    echo "usage: scripts/build-python-package-in-image.sh source|wheel" >&2
    exit 64
fi
downloads=/work/downloads
packages=/work/packages
part=$(mktemp -d /work/part.XXXXXX)
cd "$part"

/opt/python/cp312-cp312/bin/python -m venv --system-site-packages venv
venv/bin/python -m pip install --quiet --disable-pip-version-check --no-index \
    "$downloads"/setuptools-*.whl

build_source_package() {
    mkdir tree
    cp -R /repository/include /repository/src /repository/python tree/
    rm -rf tree/python/build tree/python/*.egg-info
    venv/bin/python -m build --sdist --no-isolation --outdir "$packages" tree/python
}

build_decoders() {
    mkdir zstd xz
    tar xzf "$downloads"/zstd-*.tar.gz --strip-components=1 -C zstd
    tar xzf "$downloads"/xz-*.tar.gz --strip-components=1 -C xz
    make -s -j "$(nproc)" -C zstd/lib libzstd.a CFLAGS="-O3 -fPIC" \
        ZSTD_LIB_COMPRESSION=0 ZSTD_LIB_DICTBUILDER=0 ZSTD_LIB_DEPRECATED=0
    mkdir -p decoders/include decoders/lib
    cp zstd/lib/zstd.h zstd/lib/zstd_errors.h decoders/include/
    cp zstd/lib/libzstd.a decoders/lib/
    (
        cd xz
        ./configure --quiet --prefix="$part/decoders" --disable-shared \
            --enable-static --with-pic --disable-encoders --disable-threads \
            --disable-xz --disable-xzdec --disable-lzmadec --disable-lzmainfo \
            --disable-scripts --disable-doc --disable-nls
        make -s -j "$(nproc)" install
    )
}

add_decoder_licences() {
    local project=$1/pyproject.toml
    mkdir "$1/licenses"
    cp zstd/LICENSE "$1/licenses/zstd-LICENSE.txt"
    cp xz/COPYING.0BSD "$1/licenses/xz-COPYING.0BSD.txt"
    sed -i \
        -e 's|^license = "MIT"$|license = "MIT AND BSD-3-Clause AND 0BSD"|' \
        -e 's|^license-files = \["LICENSE"\]$|license-files = ["LICENSE", "licenses/*"]|' \
        "$project"
    grep -qx 'license = "MIT AND BSD-3-Clause AND 0BSD"' "$project"
    grep -qx 'license-files = \["LICENSE", "licenses/\*"\]' "$project"
}

build_wheel() {
    mkdir package raw
    tar xzf "$packages"/tinyzim-*.tar.gz --strip-components=1 -C package
    build_decoders
    add_decoder_licences package
    CFLAGS="-I$part/decoders/include" \
        LDFLAGS="-L$part/decoders/lib -Wl,--exclude-libs,ALL" \
        venv/bin/python -m build --wheel --no-isolation --outdir raw package
    auditwheel repair --strip --wheel-dir "$packages" raw/tinyzim-*.whl
}

if [ "$1" = source ]; then
    build_source_package
else
    build_wheel
fi
