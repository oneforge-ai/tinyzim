# Shared by scripts/get-data.sh and tests/check-data.sh. Source it; do not run it.
#
# data_list_file: the list of test files: data/$DATA_LIST_NAME (the default
# is files.txt; scripts/get-data.sh --large and tests/check-large.sh set
# files-large.txt). TINYZIM_LIST overrides it (the self-tests use a small
# list).
# data_entries: prints "<relative path> <sha256> <size> <address>" for each
# line of the list. The relative path is "<folder>/<file>", the last two
# parts of the address.

data_list_file() {
    if [ -n "${TINYZIM_LIST:-}" ]; then
        printf '%s\n' "$TINYZIM_LIST"
    else
        printf '%s\n' "$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/data/${DATA_LIST_NAME:-files.txt}"
    fi
}

data_entries() {
    local list url sha size extra file dir n=0
    list=$(data_list_file)
    if [ ! -r "$list" ]; then
        echo "FAIL: cannot read the list of test files: $list" >&2
        return 1
    fi
    while read -r url sha size extra || [ -n "$url" ]; do
        n=$((n + 1))
        case "$url" in ''|'#'*) continue ;; esac
        if [ -n "$extra" ] || [ -z "$size" ] \
            || ! [[ "$sha" =~ ^[0-9a-f]{64}$ ]] || ! [[ "$size" =~ ^[0-9]+$ ]]; then
            echo "FAIL: $list:$n: a line must be '<address> <sha256> <size>'" >&2
            return 1
        fi
        file=${url##*/}
        dir=${url%/*}
        dir=${dir##*/}
        case "$dir/$file" in
            /*|*/|.*|*/.*)
                echo "FAIL: $list:$n: the address must end with <folder>/<file>, with no '.' at the start of a part: $url" >&2
                return 1 ;;
        esac
        printf '%s %s %s %s\n' "$dir/$file" "$sha" "$size" "$url"
    done < "$list"
}

# data_require_dir [<variable>]: fails with a message that names the
# variable when it is not set, is empty, or is not a folder. The default
# variable is TINYZIM_DATA; make check-large uses TINYZIM_DATA_LARGE.
data_require_dir() {
    local var=${1:-TINYZIM_DATA}
    if [ -z "${!var+x}" ]; then
        echo "FAIL: $var is not set. Set it to the folder of the test files, and run scripts/get-data.sh$([ "$var" = TINYZIM_DATA ] || echo ' --large')." >&2
        return 1
    fi
    if [ -z "${!var}" ]; then
        echo "FAIL: $var is empty. Set it to the folder of the test files." >&2
        return 1
    fi
    if [ ! -d "${!var}" ]; then
        echo "FAIL: $var is not a folder: ${!var}" >&2
        return 1
    fi
}
