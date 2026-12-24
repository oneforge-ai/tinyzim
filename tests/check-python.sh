#!/usr/bin/env bash
set -uo pipefail

if [ $# -ne 3 ]; then
    echo "usage: tests/check-python.sh <package> <package with sanitizers> <decoder counter>" >&2
    exit 1
fi
root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
package=$(realpath "$1")
sanitized=$(realpath "$2")
counter=$(realpath "$3")
. "$root/scripts/data-list.sh"
data_require_dir || exit 1

logs=$(mktemp -d)
trap 'rm -rf -- "$logs"' EXIT
export PYTHONDONTWRITEBYTECODE=1
sanitizers="$("${CC:-cc}" -print-file-name=libasan.so) $("${CC:-cc}" -print-file-name=libubsan.so)"

names=()
pids=()
start() {
    local name=$1
    shift
    "$@" > "$logs/$name" 2>&1 &
    names+=("$name")
    pids+=($!)
}

for part in samples reader invalid examples; do
    start "$part" env PYTHONPATH="$package" \
        python3 "$root/tests/test_python_$part.py"
    start "$part-sanitized" env PYTHONPATH="$sanitized" \
        LD_PRELOAD="$sanitizers" ASAN_OPTIONS=detect_leaks=0 \
        python3 "$root/tests/test_python_$part.py"
done
start large-content-sanitized env PYTHONPATH="$sanitized" \
    LD_PRELOAD="$sanitizers" ASAN_OPTIONS=detect_leaks=0 \
    python3 "$root/tests/test_python_large_content.py"
start default-memory env PYTHONPATH="$package" \
    python3 "$root/tests/test_python_default_memory.py"
start clusters env PYTHONPATH="$package" LD_PRELOAD="$counter" \
    python3 "$root/tests/test_python_clusters.py"
start leaks env PYTHONPATH="$sanitized" SANITIZERS="$sanitizers" \
    bash "$root/tests/check-python-leaks.sh"
start install bash "$root/tests/check-python-install.sh"

fails=0
for i in "${!pids[@]}"; do
    if wait "${pids[$i]}"; then
        echo "ok: ${names[$i]}"
    else
        echo "FAIL: ${names[$i]}"
        fails=$((fails + 1))
    fi
    sed 's/^/    /' "$logs/${names[$i]}"
done
if [ "$fails" -ne 0 ]; then
    echo "check-python: FAIL: $fails of ${#pids[@]} parts" >&2
    exit 1
fi
echo "check-python: ok: ${#pids[@]} parts"
