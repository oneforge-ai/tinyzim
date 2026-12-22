#!/usr/bin/env bash
# The check of the rules of the library with nm:
#   * no call to exit, abort, or a print function;
#   * no global data (no symbol of type B or D).
#
# Usage: tests/check-lib.sh <libtinyzim.a>
set -uo pipefail

if [ $# -ne 1 ] || [ ! -f "$1" ]; then
    echo "usage: tests/check-lib.sh <libtinyzim.a>" >&2
    exit 1
fi
lib=$1
fails=0

undefined=$(nm -u "$lib") || { echo "FAIL: nm -u $lib failed" >&2; exit 1; }
bad=$(printf '%s\n' "$undefined" \
    | grep -wE 'exit|_exit|_Exit|abort|printf|fprintf|vprintf|vfprintf|puts|fputs|putchar|perror|__printf_chk|__fprintf_chk' || true)
if [ -n "$bad" ]; then
    echo "FAIL: $lib calls a forbidden function: $(echo $bad)" >&2
    fails=$((fails + 1))
fi

data=$(nm "$lib" | grep -c ' [BD] ')
if [ "$data" != 0 ]; then
    echo "FAIL: $lib has $data global data symbols (B or D): $(nm "$lib" | grep ' [BD] ' | head -n 5 | tr '\n' ' ')" >&2
    fails=$((fails + 1))
fi

if [ "$fails" -ne 0 ]; then
    exit 1
fi
echo "check-lib: ok: $lib calls no exit, abort, or print function, and has no global data"
