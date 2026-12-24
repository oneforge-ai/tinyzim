#!/usr/bin/env bash
set -uo pipefail

SOURCE_IMAGE_BASE=debian:trixie-slim@sha256:faa19aad47c2bab02ff384beff2e98af8a452d6a089015a639b502e123d48979
MANYLINUX_USERS=(
    python:3.10-slim@sha256:6ff506466f8b1e981719b468cc0023b8ef000b983cdec0eafe119d01f379e31d
    python:3.14-slim@sha256:6d1ef73b35eb9aa9e2e268517bc82e2e8ec7a74dbac397b46c70b020331084d0
)
MUSLLINUX_USERS=(
    python:3.10-alpine@sha256:8ca9f9d0f4df2af674092e7e9d79ce7985e783cecfe070f8ea850801b6520bf7
    python:3.14-alpine@sha256:9d944bbbe74e157fd2489f44c5217fdf29c5edde90a11f1a99626570ae0ce193
)
SAMPLES=(
    nons/small.zim
    withns/small.zim
    nons/wikipedia_en_climate_change_mini_2024-06.zim
)

if [ $# -ne 1 ] || [ ! -d "$1" ]; then
    echo "usage: tests/check-python-packages.sh <folder of the packages>" >&2
    exit 64
fi
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
folder=$(realpath -- "$1")
. "$root/scripts/python-package-images.sh"
. "$root/scripts/data-list.sh"
data_require_dir || exit 1
data=$(realpath -- "$TINYZIM_DATA")

fails=0
result() {
    if [ "$1" -eq 0 ]; then
        echo "ok: $2"
    else
        echo "FAIL: $2" >&2
        fails=$((fails + 1))
    fi
}

one_file() {
    local files
    mapfile -t files < <(compgen -G "$folder/$1")
    if [ "${#files[@]}" -ne 1 ]; then
        echo "FAIL: ${#files[@]} files $1 in $folder, and not 1" >&2
        return 1
    fi
    printf '%s\n' "${files[0]##*/}"
}

source_package=$(one_file 'tinyzim-*.tar.gz') || exit 1
manylinux=$(one_file 'tinyzim-*-py3-none-*manylinux*_x86_64.whl') || exit 1
musllinux=$(one_file 'tinyzim-*-py3-none-musllinux*_x86_64.whl') || exit 1

expected=$(for sample in "${SAMPLES[@]}"; do
    python3 -B "$root/ref/zimref.py" dump "$data/$sample" || exit 1
done | cut -f3,4)
if [ $? -ne 0 ] || [ -z "$expected" ]; then
    echo "FAIL: ref/zimref.py cannot read the samples" >&2
    exit 1
fi
main=$(python3 -B "$root/ref/zimref.py" dump "$data/${SAMPLES[0]}" \
    | awk -F '\t' '$1 == "C" && $2 == "main.html" { print $2 "\t" $3 "\t" $4 }')
if [ -z "$main" ]; then
    echo "FAIL: ${SAMPLES[0]} has no main.html" >&2
    exit 1
fi

read_in_image() {
    local image=$1 package=$2 found
    found=$(docker run --rm --network none --cpus "${CHECK_CPUS:-8}" \
        --user "$(id -u):$(id -g)" -e HOME=/tmp \
        -v "$folder/$package:/packages/$package:ro" \
        -v "$root/tests/python-package-in-image.sh:/check.sh:ro" \
        -v "$root/tests/python_package_read.py:/read.py:ro" \
        -v "$data:/data:ro" \
        "$image" sh /check.sh "/packages/$package" "${SAMPLES[@]/#//data/}") \
        && [ "$(cut -f2,3 <<< "$found")" = "$expected" ] \
        && [ "$(grep -m1 -P '^main\.html\t' <<< "$found")" = "$main" ]
}

source_image=tinyzim-source-package-check
docker build --quiet --tag "$source_image" - > /dev/null << END
FROM $SOURCE_IMAGE_BASE
RUN apt-get update && apt-get install -y --no-install-recommends \
    gcc libc6-dev liblzma-dev libzstd-dev python3-pip python3-setuptools python3-venv
END
result $? "the image with gcc, setuptools, libzstd, and liblzma"
read_in_image "$source_image" "$source_package"
result $? "$source_package in ${SOURCE_IMAGE_BASE%@*}"
for image in "${MANYLINUX_USERS[@]}"; do
    read_in_image "$image" "$manylinux"
    result $? "$manylinux in ${image%@*}"
done
for image in "${MUSLLINUX_USERS[@]}"; do
    read_in_image "$image" "$musllinux"
    result $? "$musllinux in ${image%@*}"
done

platform_of() {
    docker run --rm --network none --user "$(id -u):$(id -g)" -e HOME=/tmp \
        -v "$folder/$2:/packages/$2:ro" "$1" auditwheel show "/packages/$2" \
        | tr '\n' ' ' | grep -oP 'platform tag: "\K[^"]+'
}

platform=$(platform_of "$MANYLINUX_IMAGE" "$manylinux")
[[ $platform == manylinux_*_x86_64 ]]
result $? "auditwheel show: $manylinux has the tag ${platform:-(none)}"
platform=$(platform_of "$MUSLLINUX_IMAGE" "$musllinux")
[[ $platform == musllinux_*_x86_64 ]]
result $? "auditwheel show: $musllinux has the tag ${platform:-(none)}"
python3 -B "$root/tests/python_package_licences.py" "$folder/$manylinux" "$folder/$musllinux"
result $? "the licences of tinyzim, zstd, and xz in the two wheels"

if [ "$fails" -ne 0 ]; then
    echo "check-python-packages: FAIL: $fails" >&2
    exit 1
fi
echo "check-python-packages: ok"
