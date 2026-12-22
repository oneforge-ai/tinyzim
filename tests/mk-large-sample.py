#!/usr/bin/env python3
"""Writes the sample of `make check-large` (tests/large-cat.txt) on stdout.

    python3 tests/mk-large-sample.py <archive> > tests/large-cat.txt

The sample is a fixed list of entries of the large file: for each cluster
that holds a content entry, the content entry with the lowest blob number,
and the content entry with the highest blob number (one line when they are
the same entry). The order is the order of the clusters. An entry whose path
has a byte that zimref.py writes as "\\xNN" is not taken: the next entry of
the cluster is taken.

The sha256 of each line comes from the reference reader (ref/zimref.py, the
blob of the cluster). tests/check-large-sample.py compares it with
"zimref.py dump" and with "tinyzim cat".
"""

import hashlib
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "ref"))
import zimref  # noqa: E402


def main(argv):
    if len(argv) != 2:
        sys.stderr.write("usage: mk-large-sample.py <archive>\n")
        return 1
    src = zimref.open_source(argv[1])
    try:
        zim = zimref.Archive(src)
        by_cluster = {}
        for e in zim.entries():
            if e.mime == zimref.REDIRECT or e.mime in zimref.DEPRECATED:
                continue
            if zimref.esc(e.path) != e.path or zimref.esc(e.namespace) != e.namespace:
                continue
            by_cluster.setdefault(e.cluster, []).append(e)
        out = sys.stdout
        out.write("# The sample of make check-large, written by "
                  "tests/mk-large-sample.py\n")
        out.write("# from wikipedia_en_100_full_2026-11.zim. For each cluster "
                  "with content: the content\n")
        out.write("# entries with the lowest and the highest blob number.\n")
        out.write("# Each line: <index> TAB <namespace>/<path> TAB "
                  "<sha256 of the content>\n")
        for number in sorted(by_cluster):
            entries = sorted(by_cluster[number], key=lambda e: (e.blob, e.index))
            picks = [entries[0]]
            if entries[-1].index != entries[0].index:
                picks.append(entries[-1])
            blobs = zim.cluster(number)
            for e in picks:
                sha = hashlib.sha256(blobs[e.blob]).hexdigest()
                out.write("%d\t%s/%s\t%s\n" % (
                    e.index, e.namespace.decode(), e.path.decode(), sha))
    finally:
        src.close()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
