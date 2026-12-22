#!/usr/bin/env bash
# The test of the test data: each file of data/files.txt is in
# $TINYZIM_DATA/<folder>/<file> with its sha256. It fails, and does not
# skip, when TINYZIM_DATA is not set or a file is absent. Each message names
# the variable or the file.
set -euo pipefail

. "$(dirname "${BASH_SOURCE[0]}")/../scripts/data-list.sh"

data_require_dir
entries=$(data_entries)

fails=0
total=0
while read -r rel sha size url; do
    [ -n "$rel" ] || continue
    total=$((total + 1))
    path="$TINYZIM_DATA/$rel"
    if [ ! -f "$path" ]; then
        echo "FAIL: absent: $path" >&2
        fails=$((fails + 1))
        continue
    fi
    have=$(sha256sum < "$path" | cut -d' ' -f1)
    if [ "$have" != "$sha" ]; then
        echo "FAIL: sha256 differs: $path: $have, the list says $sha" >&2
        fails=$((fails + 1))
    fi
done <<< "$entries"

if [ "$total" -eq 0 ]; then
    echo "FAIL: the list of test files has no file: $(data_list_file)" >&2
    exit 1
fi
if [ "$fails" -ne 0 ]; then
    echo "check-data: FAIL: $fails of $total files absent or different; run scripts/get-data.sh" >&2
    exit 1
fi
echo "check-data: ok: $total files with their sha256 in $TINYZIM_DATA"
