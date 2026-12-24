#!/bin/sh
set -eu

package=$1
shift
case "$package" in
    *.whl)
        for compiler in cc gcc clang; do
            if command -v "$compiler" > /dev/null; then
                echo "FAIL: the image of a wheel has a compiler: $compiler" >&2
                exit 1
            fi
        done
        options= ;;
    *) options=--no-build-isolation ;;
esac
cd /tmp
python3 -m venv --system-site-packages venv
venv/bin/python -m pip install --quiet --disable-pip-version-check --no-index \
    $options "$package"
venv/bin/python /read.py "$@"
