#!/usr/bin/env bash
# Downloads each file of data/files.txt into $TINYZIM_DATA/<folder>/<file>,
# and checks its size and its sha256. A file that is already there with the
# correct sha256 is not downloaded again.
#
#   scripts/get-data.sh           the files of data/files.txt into $TINYZIM_DATA
#   scripts/get-data.sh --large   the files of data/files-large.txt into
#                                 $TINYZIM_DATA_LARGE (for make check-large)
#
# Exit code 0: each file is there with its sha256. Exit code 1: an error.
# Exit code 64: a wrong use.
set -euo pipefail

. "$(dirname "${BASH_SOURCE[0]}")/data-list.sh"

var=TINYZIM_DATA
case $# in
    0) ;;
    1)
        if [ "$1" = --large ]; then
            var=TINYZIM_DATA_LARGE
            DATA_LIST_NAME=files-large.txt
        else
            echo "usage: scripts/get-data.sh [--large]" >&2
            exit 64
        fi ;;
    *) echo "usage: scripts/get-data.sh [--large]" >&2; exit 64 ;;
esac

if [ -n "${!var:-}" ] && [ ! -e "${!var}" ]; then
    mkdir -p -- "${!var}"
fi
data_require_dir "$var"
dir=${!var}
entries=$(data_entries)

fails=0
got=0
kept=0
while read -r rel sha size url; do
    [ -n "$rel" ] || continue
    dest="$dir/$rel"
    if [ -f "$dest" ] && [ "$(sha256sum < "$dest" | cut -d' ' -f1)" = "$sha" ]; then
        kept=$((kept + 1))
        continue
    fi
    mkdir -p -- "$(dirname "$dest")"
    part="$dest.part"
    if ! curl -fsSL --retry 3 -o "$part" -- "$url"; then
        echo "FAIL: download failed: $url" >&2
        rm -f -- "$part"
        fails=$((fails + 1))
        continue
    fi
    have_size=$(stat -c %s -- "$part")
    have_sha=$(sha256sum < "$part" | cut -d' ' -f1)
    if [ "$have_size" != "$size" ] || [ "$have_sha" != "$sha" ]; then
        echo "FAIL: $rel: size $have_size sha256 $have_sha; the list says size $size sha256 $sha" >&2
        rm -f -- "$part"
        fails=$((fails + 1))
        continue
    fi
    mv -f -- "$part" "$dest"
    got=$((got + 1))
done <<< "$entries"

echo "get-data: $got downloaded, $kept already correct, $fails failed, in $dir"
[ "$fails" -eq 0 ]
