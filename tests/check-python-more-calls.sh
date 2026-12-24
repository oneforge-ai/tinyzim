#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/data-list.sh"
data_require_dir

package=build/python
make --no-print-directory -C "$root" "$package/tinyzim/_libtinyzim.so"
export PYTHONDONTWRITEBYTECODE=1
PYTHONPATH="$root/$package" python3 "$root/tests/test_python_more_calls.py"
echo "check-python-more-calls: ok"
