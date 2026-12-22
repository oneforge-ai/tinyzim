#!/usr/bin/env python3
"""The queries of tz-list find-path and find-title, and their expected
answers, from the output of "zimref.py list".

Usage:
  entry_queries.py paths <list> <queries> <expected>
  entry_queries.py titles <list> <queries> <expected> [--no-title-list]

paths: one query "<namespace>\\t<path>" for each entry that is not
deprecated, with the expected answer: the index of the entry. Then, for
each entry, one query for a path that is not in the list ("<path>~absent"),
and two queries before the first entry and after the last entry, with the
expected answer "not-found".

titles: for each entry that is not deprecated, the queries "<namespace>\\t
<prefix>" for the full title and for its first 1 and 3 bytes, and one query
"~absent~" for each namespace. The expected answer is "<namespace>\\t<title>"
of the least "<namespace><title>" (as bytes) that starts with the query, or
"not-found". This order comes from Python, not from the title pointer list
of the archive. With --no-title-list, each expected answer is
"no-title-list".

The fields have the escapes of zimref.py.
"""

import bisect
import os
import sys

sys.dont_write_bytecode = True  # no ref/__pycache__ in the repository
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "ref"))
import zimref  # noqa: E402


def unesc(field):
    out = bytearray()
    i = 0
    while i < len(field):
        if field[i:i + 2] == b"\\x":
            out.append(int(field[i + 2:i + 4], 16))
            i += 4
        else:
            out.append(field[i])
            i += 1
    return bytes(out)


def read_list(path):
    """(index, namespace, path, title, kind) of each line, unescaped."""
    entries = []
    with open(path, "rb") as f:
        for line in f:
            fields = line.rstrip(b"\n").split(b"\t")
            if len(fields) != 5:
                raise SystemExit("entry_queries: a line of %s has %d fields"
                                 % (path, len(fields)))
            entries.append((int(fields[0]), unesc(fields[1]),
                            unesc(fields[2]), unesc(fields[3]), fields[4]))
    return entries


def line(ns, text):
    return zimref.esc(ns) + b"\t" + zimref.esc(text) + b"\n"


def paths(entries):
    queries, expected = [], []
    live = [e for e in entries if not e[4].startswith(b"deprecated ")]
    keys = set()
    for index, ns, path, _, _ in live:
        queries.append(line(ns, path))
        expected.append(b"%d\n" % index)
        keys.add((ns, path))
    absent = [(ns, path + b"~absent") for _, ns, path, _, _ in live]
    absent += [(b"\x01", b"a"), (b"\x7e", b"\x7e\x7e\x7e")]
    for ns, path in absent:
        if (ns, path) in keys:
            continue
        queries.append(line(ns, path))
        expected.append(b"not-found\n")
    return queries, expected


def titles(entries, no_title_list):
    live = [e for e in entries if not e[4].startswith(b"deprecated ")]
    keys = sorted(ns + title for _, ns, _, title, _ in live)
    asked = []
    seen = set()
    for _, ns, _, title, _ in live:
        for prefix in (title, title[:1], title[:3]):
            if (ns, prefix) not in seen:
                seen.add((ns, prefix))
                asked.append((ns, prefix))
    for ns in sorted({e[1] for e in live}):
        asked.append((ns, b"~absent~"))
    queries, expected = [], []
    for ns, prefix in asked:
        queries.append(line(ns, prefix))
        if no_title_list:
            expected.append(b"no-title-list\n")
            continue
        want = ns + prefix
        i = bisect.bisect_left(keys, want)
        if i < len(keys) and keys[i].startswith(want):
            expected.append(line(keys[i][:1], keys[i][1:]))
        else:
            expected.append(b"not-found\n")
    return queries, expected


def main(argv):
    if len(argv) not in (5, 6) or argv[1] not in ("paths", "titles") \
            or (len(argv) == 6 and (argv[1] != "titles"
                                    or argv[5] != "--no-title-list")):
        sys.stderr.write(__doc__)
        return 1
    entries = read_list(argv[2])
    if argv[1] == "paths":
        queries, expected = paths(entries)
    else:
        queries, expected = titles(entries, len(argv) == 6)
    with open(argv[3], "wb") as f:
        f.writelines(queries)
    with open(argv[4], "wb") as f:
        f.writelines(expected)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
