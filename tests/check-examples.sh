#!/usr/bin/env bash
set -uo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
. "$root/scripts/data-list.sh"
data_require_dir || exit 1

page="$root/docs/read-a-zim-file-in-c.md"
cc=${CC:-cc}
sanitizers="-fsanitize=address,undefined -fno-sanitize-recover=all"
climate=noTitleListingV0/wikipedia_en_climate_change_mini_2024-06.zim
archives="nons/small.zim withns/small.zim $climate"
header_defect=nons/invalid.smaller_than_header.zim
no_list_message="the archive has no article listing (X/listing/titleOrdered/v1)"
no_list_code=3
line_limit=80

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

fails=0
runs=0
fail() { echo "FAIL: $1" >&2; fails=$((fails + 1)); }

run_example() {
    timeout 60 "$tmp/$1" "${@:2}" > "$tmp/out" 2> "$tmp/err"
    code=$?
    runs=$((runs + 1))
    if grep -qE 'Sanitizer|runtime error' "$tmp/err"; then
        fail "$*: a sanitizer report: $(head -c 300 "$tmp/err")"
    fi
}

expect_error() {
    local wanted_code=$1 wanted_text=$2 what=$3
    if [ "$code" -ne "$wanted_code" ] || [ "$(wc -l < "$tmp/err")" -ne 1 ] \
        || [ -s "$tmp/out" ] || ! grep -qF -- "$wanted_text" "$tmp/err"; then
        fail "$what: exit code $code, stderr: $(head -c 300 "$tmp/err"); expected $wanted_code, no output, and one line with '$wanted_text'"
    fi
}

compare_with_zimref() {
    local name=$1 rel=$2 answer
    python3 "$root/tests/example_answers.py" "$name" "$TINYZIM_DATA/$rel" "${@:3}" > "$tmp/want" 2> "$tmp/refused"
    answer=$?
    run_example "$name" "$TINYZIM_DATA/$rel" "${@:3}"
    if [ "$answer" -eq "$no_list_code" ]; then
        expect_error 2 "$no_list_message" "$*"
        echo "$*: no list of articles; exit code 2 with the message of the page"
    elif [ "$answer" -ne 0 ]; then
        fail "example_answers.py $*: $(tail -n 1 "$tmp/refused")"
    elif [ "$name" = find_title ] && [ ! -s "$tmp/want" ]; then
        expect_error 1 "no title starts with" "$*"
        echo "$*: no title; exit code 1"
    elif [ "$code" -ne 0 ] || [ -s "$tmp/err" ]; then
        fail "$*: exit code $code, stderr: $(head -c 300 "$tmp/err")"
    elif ! cmp -s "$tmp/out" "$tmp/want"; then
        fail "$* differs from zimref.py: $(diff "$tmp/out" "$tmp/want" | head -n 6)"
    else
        echo "$*: $(wc -l < "$tmp/want") lines equal to zimref.py"
    fi
}

arguments_after_file() {
    [ "$1" = find_title ] && echo Test
}

library=()
for source in "$root"/src/*.c; do
    [ "${source##*/}" = codec_none.c ] || library+=("$source")
done
examples="list_articles find_title read_all"
for name in $examples; do
    source="$root/examples/$name.c"
    if [ "$(wc -l < "$source")" -ge "$line_limit" ]; then
        fail "$name.c has $line_limit lines or more"
    fi
    if ! "$cc" -std=c11 -Wall -Wextra -Werror $sanitizers -g -I"$root/include" \
        "$source" "${library[@]}" -lzstd -llzma -o "$tmp/$name"; then
        echo "check-examples: FAIL: $name.c does not build" >&2
        exit 1
    fi
done

for rel in $archives $header_defect; do
    [ -f "$TINYZIM_DATA/$rel" ] || fail "absent: $TINYZIM_DATA/$rel; run scripts/get-data.sh"
done

for rel in $archives; do
    compare_with_zimref list_articles "$rel"
    compare_with_zimref read_all "$rel"
    for start in "" Test "Climate change" Sea climate "~absent~"; do
        compare_with_zimref find_title "$rel" "$start"
    done
done

for name in $examples; do
    run_example "$name" "$TINYZIM_DATA/$header_defect" $(arguments_after_file "$name")
    expect_error 2 "$name: " "$name $header_defect"
    echo "$name $header_defect: exit code $code: $(sed "s|$TINYZIM_DATA/||" "$tmp/err")"
    run_example "$name"
    expect_error 64 "usage: $name" "$name with no argument"
    "$tmp/$name" "$TINYZIM_DATA/nons/small.zim" $(arguments_after_file "$name") > /dev/full 2> "$tmp/err"
    code=$?
    : > "$tmp/out"
    expect_error 2 "$name: stdout" "$name with a full output device"
done

defects=0
for path in "$TINYZIM_DATA"/*/invalid.*.zim; do
    defects=$((defects + 1))
    for name in $examples; do
        run_example "$name" "$path" $(arguments_after_file "$name")
        if [ "$code" -gt 2 ] || { [ "$code" -eq 2 ] && [ "$(wc -l < "$tmp/err")" -ne 1 ]; }; then
            fail "$name ${path#"$TINYZIM_DATA/"}: exit code $code, stderr: $(head -c 300 "$tmp/err")"
        fi
    done
done
[ "$defects" -gt 0 ] || fail "no invalid file in $TINYZIM_DATA"

python3 "$root/tests/page_blocks.py" programs "$page" "$root/examples" || fail "a program on the page differs from its file"
if ! grep -qxF -- "$no_list_message" "$page"; then
    fail "the page does not name the message '$no_list_message'"
fi

copy="$tmp/copy"
mkdir -p "$copy/build"
cp -r "$root/Makefile" "$root/include" "$root/src" "$root/examples" "$copy"
ln -s "$TINYZIM_DATA/$climate" "$copy/build/climate.zim"
python3 "$root/tests/page_blocks.py" commands "$page" "$copy" || fail "a command on the page does not give the output that the page shows"

if [ "$fails" -ne 0 ]; then
    echo "check-examples: FAIL: $fails failed" >&2
    exit 1
fi
echo "check-examples: ok: 3 programs, $runs runs, $defects invalid files with no sanitizer report"
