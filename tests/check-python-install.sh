#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
unset PYTHONPATH

cmp "$root/LICENSE" "$root/python/LICENSE"
python3 -m venv "$tmp/venv"
"$tmp/venv/bin/pip" install --quiet --disable-pip-version-check "$root/python"
cd "$tmp"
"$tmp/venv/bin/python" -c "import tinyzim.reader"
"$tmp/venv/bin/python" "$root/python/examples/print_entry.py" \
    "$TINYZIM_DATA/nons/small.zim" main.html > "$tmp/installed"
python3 -B "$root/ref/zimref.py" dump "$TINYZIM_DATA/nons/small.zim" \
    | grep -qP "\tmain.html\t.*\t$(sha256sum < "$tmp/installed" | cut -d' ' -f1)$"
"$tmp/venv/bin/pip" --disable-pip-version-check list --format=freeze | grep '^tinyzim=='
echo "check-python-install: ok: pip installs python/ into a new virtual environment, and the module reads a file there"
