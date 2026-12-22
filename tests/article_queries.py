#!/usr/bin/env python3
"""The queries of tz-articles find, and their expected answers, from the
content of the listing X/listing/titleOrdered/v1 that ref/zimref.py reads

Usage:
  article_queries.py <file> <queries> <expected> <named>

For each item of the listing (an index in the path pointer list), the
queries are the prefixes of tests/entry_queries.py: the full title of the
entry, and its first 1 and 3 bytes. Then the queries "" and "~absent~".
The expected answer of a query is the index of the first item of the
listing, in the order of the listing, whose title starts with the query,
or "not-found". The answer does not come from a sort: the order is the
order of the bytes of the listing.

A file with no listing: one query "~absent~", with the expected answer
"no-article-list".

<named> gets one line "<title>\\t<index>": the full title of the item in
the middle of the listing, and its expected answer, for a run of
"tinyzim find-article". It is empty for a file with no listing.

The queries have the escapes of zimref.py. A line of stderr gives the
number of items. Exit code 0 on success, 1 for a bad use, 2 when zimref.py
cannot read the listing.
"""

import os
import struct
import sys

sys.dont_write_bytecode = True  # no ref/__pycache__ in the repository
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "ref"))
import zimref  # noqa: E402

LISTING = (b"X", b"listing/titleOrdered/v1")


def listing_items(zim):
    """The items of the listing, or None when the archive has no entry with
    its namespace and path."""
    for e in zim.entries():
        if (e.namespace, e.path) != LISTING:
            continue
        if e.cluster is None:
            raise zimref.ZimError("the listing is not a content entry")
        blob = zim.cluster(e.cluster)[e.blob]
        if len(blob) % 4 != 0:
            raise zimref.ZimError("the listing has %d bytes, not a multiple "
                                  "of 4" % len(blob))
        return list(struct.unpack("<%dI" % (len(blob) // 4), blob))
    return None


def main(argv):
    if len(argv) != 5:
        sys.stderr.write(__doc__)
        return 1
    try:
        zim = zimref.Archive(zimref.open_source(argv[1]))
        items = listing_items(zim)
        titles = []
        if items is not None:
            n = zim.h("entryCount")
            for k, index in enumerate(items):
                if index >= n:
                    raise zimref.ZimError("the item %d is %d, entryCount is "
                                          "%d" % (k, index, n))
                titles.append(zim.entry(index).title)
    except (zimref.ZimError, OSError) as exc:
        sys.stderr.write("article_queries: %s: %s\n" % (argv[1], exc))
        return 2

    queries, expected = [], []
    named = []
    if items is None:
        queries.append(zimref.esc(b"~absent~") + b"\n")
        expected.append(b"no-article-list\n")
    else:
        asked, seen = [], set()
        for title in titles:
            for prefix in (title, title[:1], title[:3]):
                if prefix not in seen:
                    seen.add(prefix)
                    asked.append(prefix)
        for prefix in (b"", b"~absent~"):
            if prefix not in seen:
                seen.add(prefix)
                asked.append(prefix)
        # The first item (in the order of the listing) for each prefix of
        # each length that a query has.
        lengths = sorted({len(p) for p in asked})
        first = {}
        for k, title in enumerate(titles):
            for length in lengths:
                if length > len(title):
                    break
                first.setdefault(title[:length], k)
        for prefix in asked:
            queries.append(zimref.esc(prefix) + b"\n")
            k = first.get(prefix)
            expected.append(b"not-found\n" if k is None
                            else b"%d\n" % items[k])
        if items:
            mid = len(items) // 2
            k = first[titles[mid]]
            named.append(zimref.esc(titles[mid]) + b"\t%d\n" % items[k])
    with open(argv[2], "wb") as f:
        f.writelines(queries)
    with open(argv[3], "wb") as f:
        f.writelines(expected)
    with open(argv[4], "wb") as f:
        f.writelines(named)
    sys.stderr.write("%s items\n" % ("no listing" if items is None
                                     else len(items)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
