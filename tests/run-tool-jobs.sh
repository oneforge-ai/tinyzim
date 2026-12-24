#!/bin/sh
set -u

jobs=$1
output=$2
shift 2
mkdir -p "$output"
while IFS='	' read -r number command file path; do
    "$@" "$command" "$file" ${path:+"$path"} \
        > "$output/$number.out" 2> "$output/$number.err" < /dev/null
    echo "$?" > "$output/$number.code"
done < "$jobs"
