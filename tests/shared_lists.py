"""The part of tests/check-shared.py for the list
handle (tz_list_open, tz_list_count, tz_list_item, tz_list_prefix, and
tz_list_close).

For each valid file of data/files.txt, and for each kind of list (the title
pointer list, TZ_LIST_TITLES, and X/listing/titleOrdered/v1,
TZ_LIST_ARTICLES), it compares:
  * the count and each item with the bytes of the list that ref/zimref.py
    reads: [titlePtrPos, titlePtrPos + 4 * entryCount) of the archive, or
    the blob of the listing;
  * the range of tz_list_prefix for the first byte of each title (and its
    namespace) with the lowest and the highest position of the items whose
    title starts with that byte. The script finds them with a scan of the
    items, not with a binary search.
A file with no list: tz_list_open gives TZ_ERR_NO_TITLE_LIST or
TZ_ERR_NO_ARTICLE_LIST, and a NULL handle.
"""
import os
import struct
import sys
from ctypes import (POINTER, byref, c_char, c_char_p, c_int, c_uint32,
                    c_uint64, c_void_p)

import shared_core

NO_TITLE_LIST_POS = 0xFFFFFFFFFFFFFFFF
LISTING = (b"X", b"listing/titleOrdered/v1")


def zimref_module(t):
    sys.dont_write_bytecode = True  # no ref/__pycache__ in the repository
    ref = os.path.join(t.root, "ref")
    if ref not in sys.path:
        sys.path.insert(0, ref)
    import zimref
    return zimref


def ref_lists(zimref, path):
    """{kind: (items, keys) or None} from the bytes that zimref.py reads."""
    zim = zimref.Archive(zimref.open_source(path))
    entries = list(zim.entries())
    by_index = {e.index: e for e in entries}
    out = {"titles": None, "articles": None}
    pos, n = zim.h("titlePtrPos"), zim.h("entryCount")
    if pos != NO_TITLE_LIST_POS and pos <= zim.src.size \
            and 4 * n <= zim.src.size - pos:
        data = zim.src.read_exact(pos, 4 * n, "the title pointer list")
        items = list(struct.unpack("<%dI" % n, data))
        out["titles"] = (items, [(by_index[i].namespace, by_index[i].title)
                                 for i in items])
    for e in entries:
        if (e.namespace, e.path) == LISTING:
            blob = zim.cluster(e.cluster)[e.blob]
            items = list(struct.unpack("<%dI" % (len(blob) // 4), blob))
            out["articles"] = (items, [(b"C", by_index[i].title)
                                       for i in items])
    return out


class Lists:
    def __init__(self, t):
        self.open = t.fn("tz_list_open", c_int,
                         [c_void_p, c_int, POINTER(c_void_p)])
        self.count = t.fn("tz_list_count", c_uint64, [c_void_p])
        self.item = t.fn("tz_list_item", c_int,
                         [c_void_p, c_uint64, POINTER(c_uint32)])
        self.prefix = t.fn("tz_list_prefix", c_int,
                           [c_void_p, c_char, c_char_p, POINTER(c_uint64),
                            POINTER(c_uint64)])
        self.close = t.fn("tz_list_close", c_int, [c_void_p])


def check_list(t, core, lists, K, rel, a, kind, want):
    """Gives a short text for the note, or None after a failure."""
    code = K["TZ_LIST_TITLES"] if kind == "titles" else K["TZ_LIST_ARTICLES"]
    h = c_void_p(1)
    err = lists.open(a, code, byref(h))
    if want is None:
        absent = (K["TZ_ERR_NO_TITLE_LIST"] if kind == "titles"
                  else K["TZ_ERR_NO_ARTICLE_LIST"])
        if err != absent or h.value:
            t.fail("%s: tz_list_open %s with no list: %s, handle %r"
                   % (rel, kind, core.strerror(err).decode(), h.value))
            return None
        return "%s: no list" % kind
    if err != K["TZ_OK"] or not h.value:
        t.fail("%s: tz_list_open %s: %s" % (rel, kind,
                                            core.strerror(err).decode()))
        return None
    try:
        items, keys = want
        if lists.count(h) != len(items):
            t.fail("%s: tz_list_count %s: %d; the bytes of the list: %d"
                   % (rel, kind, lists.count(h), len(items)))
            return None
        index = c_uint32()
        for k, i in enumerate(items):
            err = lists.item(h, k, byref(index))
            if err != K["TZ_OK"] or index.value != i:
                t.fail("%s: tz_list_item %s %d: %s, %d; the bytes of the "
                       "list: %d" % (rel, kind, k, core.strerror(err).decode(),
                                     index.value, i))
                return None
        err = lists.item(h, len(items), byref(index))
        if err != K["TZ_ERR_RANGE"]:
            t.fail("%s: tz_list_item %s at the count: %s, expected "
                   "TZ_ERR_RANGE" % (rel, kind, core.strerror(err).decode()))
        # The lowest and the highest position of each first byte.
        ranges = {}
        for k, (ns, title) in enumerate(keys):
            key = (ns, title[:1])
            low, _ = ranges.get(key, (k, k))
            ranges[key] = (low, k)
        first, end = c_uint64(), c_uint64()
        for (ns, prefix), (low, high) in sorted(ranges.items()):
            err = lists.prefix(h, ns, prefix, byref(first), byref(end))
            if err != K["TZ_OK"] or (first.value, end.value) != (low, high + 1):
                t.fail("%s: tz_list_prefix %s %r %r: %s, [%d, %d); the scan "
                       "of the items: [%d, %d)"
                       % (rel, kind, ns, prefix, core.strerror(err).decode(),
                          first.value, end.value, low, high + 1))
                return None
        return "%s: %d items and %d prefixes of 1 byte" % (kind, len(items),
                                                            len(ranges))
    finally:
        if lists.close(h) != K["TZ_OK"]:
            t.fail("%s: tz_list_close" % rel)


def run(t):
    core = shared_core.Lib(t)
    lists = Lists(t)
    zimref = zimref_module(t)
    K = t.const
    if lists.close(None) != K["TZ_OK"] or lists.count(None) != 0:
        t.fail("tz_list_close(NULL) or tz_list_count(NULL)")
    for rel, path in t.valid_files():
        try:
            want = ref_lists(zimref, path)
        except (zimref.ZimError, OSError) as exc:
            t.fail("zimref.py %s: %s" % (rel, exc))
            continue
        a = c_void_p()
        err = core.open(path.encode(), byref(a))
        if err != K["TZ_OK"]:
            t.fail("%s: tz_open: %s" % (rel, core.strerror(err).decode()))
            continue
        try:
            words = [check_list(t, core, lists, K, rel, a, kind, want[kind])
                     for kind in ("titles", "articles")]
        finally:
            core.close(a)
        if all(words):
            t.note("%s: the lists equal to the bytes that zimref.py reads: "
                   "%s" % (rel, "; ".join(words)))
