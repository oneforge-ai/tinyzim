#!/usr/bin/env bash
set -uo pipefail

qemu_image=alpine@sha256:deacde40308b959536d03736c06b3d40e090189155a25fe244ec5c606cf9dc2e
systems=(debian:stable alpine:latest fedora:43)
qemu_arm64=(/qemu/usr/bin/qemu-aarch64 -cpu cortex-a53)
qemu_arm32=(/qemu/usr/bin/qemu-arm -cpu cortex-a8)

usage() { echo "usage: tests/check-static.sh <folder> [small|large|4g]" >&2; exit 64; }
[ $# -ge 1 ] && [ $# -le 2 ] && [ -d "$1" ] || usage
data_kind=${2:-small}
case "$data_kind" in small|large|4g) ;; *) usage ;; esac
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
programs=$(cd "$1" && pwd)
. "$root/scripts/data-list.sh"

stop() { echo "FAIL: $1" >&2; exit 1; }
fails=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

make -s -C "$root" tinyzim build/mk-4g || stop "make tinyzim build/mk-4g"
normal=$root/build/tinyzim

work=$(mktemp -d)
remove_work() {
    chmod -R u+w "$work"
    rm -rf -- "$work"
}
trap remove_work EXIT
mkdir "$work/qemu" "$work/outputs"

case "$data_kind" in
small)
    data_require_dir || exit 1
    data=$(cd "$TINYZIM_DATA" && pwd)
    entries=$(data_entries) || exit 1
    ;;
large)
    DATA_LIST_NAME=files-large.txt
    data_require_dir TINYZIM_DATA_LARGE || exit 1
    data=$(cd "$TINYZIM_DATA_LARGE" && pwd)
    entries=$(data_entries) || exit 1
    ;;
4g)
    data=$work/4g
    mkdir "$data"
    "$root/build/mk-4g" "$data" > "$work/mk-4g.txt" || stop "mk-4g"
    entries=$'one.zim\nsplit.zimaa'
    ;;
esac
files=$(cut -d' ' -f1 <<< "$entries")

program_for() {
    local found=("$programs"/tinyzim-*-linux-"$1")
    [ "${#found[@]}" -eq 1 ] && [ -x "${found[0]}" ] \
        || stop "$programs must have one program tinyzim-<version>-linux-$1"
    basename "${found[0]}"
}

check_program_file() {
    local program=$1 machine=$2
    readelf -h "$programs/$program" | grep -qE "Machine: +$machine\$" \
        || fail "$program: the processor is not $machine"
    if readelf -lW "$programs/$program" | grep -q INTERP; then
        fail "$program: it needs a program loader"
    fi
    if readelf -d "$programs/$program" | grep -q NEEDED; then
        fail "$program: it needs a shared library"
    fi
}

jobs_of_file() {
    local rel=$1 index namespace path rest
    printf '%s\t%s\t%s\n' info "$rel" "" ls "$rel" "" \
        find-title "$rel" T find-article "$rel" A
    [ "$data_kind" = 4g ] || printf 'check\t%s\t\n' "$rel"
    case "$rel" in nons/small.zim|withns/small.zim|one.zim|split.zimaa) ;; *) return ;; esac
    while IFS=$'\t' read -r index namespace path rest; do
        [[ "$namespace$path" != *'\x'* ]] || stop "$rel: a path with an escape: $path"
        [[ "$path" != Big_blob* ]] || continue
        printf 'cat\t%s\t%s\n' "$rel" "$namespace/$path"
    done < <("$normal" ls "$data/$rel")
}

list_jobs() {
    local rel
    while read -r rel; do
        [ -f "$data/$rel" ] || stop "absent: $data/$rel; run scripts/get-data.sh"
        jobs_of_file "$rel"
    done <<< "$files" | awk '{ print NR "\t" $0 }'
}

is_valid_file() {
    case "${1##*/}" in invalid.*|*.embedded.multi) return 1 ;; esac
}

check_normal_results() {
    local number command rel path
    while IFS=$'\t' read -r number command rel path; do
        is_valid_file "$rel" || continue
        case "$command" in find-*) continue ;; esac
        [ "$(cat "$work/outputs/normal/$number.code")" = 0 ] \
            || fail "the normal build: $command $rel $path: $(cat "$work/outputs/normal/$number.err")"
        [ -s "$work/outputs/normal/$number.out" ] || [ "$command" = cat ] \
            || fail "the normal build: $command $rel gives no output"
    done < "$work/jobs"
}

run_in_container() {
    local name=$1 image=$2
    shift 2
    docker run --rm --network none --cpus 8 --user "$(id -u):$(id -g)" \
        -v "$root/tests:/tests:ro" -v "$data:/data:ro" \
        -v "$programs:/programs:ro" -v "$work/qemu:/qemu:ro" \
        -v "$work/jobs:/jobs:ro" -v "$work/outputs:/outputs" \
        -e LD_LIBRARY_PATH=/qemu/usr/lib -w /data "$image" \
        sh /tests/run-tool-jobs.sh /jobs "/outputs/$name" "$@"
}

sums_of() { (cd "$work/outputs/$1" && sha256sum -- *); }

compare_with_normal() {
    local name=$1 sums number command rel path differences
    shift
    if ! run_in_container "$name" "$@"; then
        fail "$name: the container did not end with exit code 0"
        return
    fi
    sums=$(sums_of "$name")
    if [ "$sums" = "$normal_sums" ]; then
        echo "ok: $name: the output, the errors, and the exit code of each of $(wc -l < "$work/jobs") runs are equal to the normal build"
        return
    fi
    differences=$(diff <(echo "$normal_sums") <(echo "$sums") \
        | sed -n 's/^[<>] [0-9a-f]*  \([0-9]*\)\..*/\1/p' | sort -nu)
    while IFS=$'\t' read -r number command rel path; do
        if grep -qx "$number" <<< "$differences"; then
            fail "$name: $command $rel $path: exit code $(cat "$work/outputs/$name/$number.code"), stderr '$(head -c 300 "$work/outputs/$name/$number.err")'; the normal build: exit code $(cat "$work/outputs/normal/$number.code"), stderr '$(head -c 300 "$work/outputs/normal/$number.err")'"
        fi
    done < "$work/jobs"
}

x86_64=$(program_for x86_64) || exit 1
aarch64=$(program_for aarch64) || exit 1
armv7=$(program_for armv7) || exit 1
check_program_file "$x86_64" "Advanced Micro Devices X86-64"
check_program_file "$aarch64" AArch64
check_program_file "$armv7" ARM

list_jobs > "$work/jobs" || exit 1
(cd "$data" && sh "$root/tests/run-tool-jobs.sh" "$work/jobs" "$work/outputs/normal" "$normal")
check_normal_results
normal_sums=$(sums_of normal)

docker run --rm --user "$(id -u):$(id -g)" -v "$work/qemu:/qemu" "$qemu_image" sh -c '
    mkdir -p /qemu/etc/apk &&
    cp -r /etc/apk/keys /etc/apk/repositories /qemu/etc/apk/ &&
    apk --quiet --root /qemu --usermode --initdb --no-scripts --no-cache \
        add qemu-aarch64 qemu-arm' || stop "cannot install QEMU"

for system in "${systems[@]}"; do
    compare_with_normal "x86_64-${system/:/-}" "$system" "/programs/$x86_64"
done
compare_with_normal aarch64-qemu "$qemu_image" "${qemu_arm64[@]}" "/programs/$aarch64"
compare_with_normal armv7-qemu "$qemu_image" "${qemu_arm32[@]}" "/programs/$armv7"

valid_files=()
while read -r rel; do
    if is_valid_file "$rel"; then valid_files+=("$rel"); fi
done <<< "$files"
codecs=$(cd "$data" && python3 "$root/tests/count-codecs.py" "${valid_files[@]}") \
    || fail "cannot count the clusters of each compression"
echo "the clusters with a content, for each valid file:"
echo "$codecs"
for codec in xz zstd; do
    if [ "$data_kind" = small ] && ! grep -qE " $codec=[1-9]" <<< "$codecs"; then
        fail "no valid file has a cluster with the compression $codec"
    fi
done

if [ "$fails" -ne 0 ]; then
    echo "check-static: FAIL: $fails failed" >&2
    exit 1
fi
echo "check-static: ok: ${#valid_files[@]} valid files of $(wc -l <<< "$files") files; the ARM programs ran in QEMU, not on a device"
