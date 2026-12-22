#!/usr/bin/env python3
"""The facts of an archive that set the memory of a read.

    python3 tests/zim-facts.py <archive>

It reads the archive with the reference reader (ref/zimref.py), not with
tinyzim, and writes one "name value..." line for each fact:

    clusters <compression> <count>          the count of clusters for each
                                            compression (none, xz, zstd)
    window <compression> <bytes>            the largest decoder window of a
                                            cluster of that compression: the
                                            window size of the Zstandard frame
                                            header, or the dictionary size of
                                            the LZMA2 filter of the first XZ
                                            block
    largest-cluster <number> <compression> <bytes> <blobs>
                                            the largest decompressed cluster
    largest-cluster-<compression> <number> <bytes> <blobs>
                                            the largest decompressed cluster
                                            of that compression
    largest-content <index> <ns>/<path> <bytes> <cluster> <compression>
                                            the largest content entry
    largest-content-<compression> <index> <ns>/<path> <bytes> <cluster>
                                            the largest content entry in a
                                            cluster of that compression

The decompressed size of a cluster is the end of its last blob (the last
blob offset). The content size of an entry is the size of its blob. A
redirect and a deprecated entry have no content.
"""

import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "ref"))
import zimref  # noqa: E402

NAMES = {0: "none", 1: "none", 4: "xz", 5: "zstd"}
ZSTD_MAGIC = 0xFD2FB528


def zstd_window(raw):
    """The window size of the first Zstandard frame (RFC 8878, 3.1.1.1)."""
    if len(raw) < 6 or struct.unpack_from("<I", raw, 0)[0] != ZSTD_MAGIC:
        raise zimref.ZimError("no Zstandard frame")
    fhd = raw[4]
    fcs_flag, single = fhd >> 6, (fhd >> 5) & 1
    if not single:
        wd = raw[5]
        log = 10 + (wd >> 3)
        return (1 << log) + ((1 << log) >> 3) * (wd & 7)
    # Single segment: the window is the frame content size.
    pos = 5 + (0, 1, 2, 4)[fhd & 3]
    size = (1, 2, 4, 8)[fcs_flag]
    fmt = {1: "<B", 2: "<H", 4: "<I", 8: "<Q"}[size]
    value = struct.unpack_from(fmt, raw, pos)[0]
    return value + 256 if size == 2 else value


def varint(raw, pos):
    value, shift = 0, 0
    while True:
        b = raw[pos]
        pos += 1
        value |= (b & 0x7F) << shift
        shift += 7
        if not b & 0x80:
            return value, pos


def xz_dict_size(raw):
    """The dictionary size of the LZMA2 filter of the first XZ block (the
    .xz file format 1.1.0, 3.1 and 5.3.1)."""
    if raw[:6] != b"\xfd7zXZ\x00":
        raise zimref.ZimError("no XZ stream")
    pos = 12
    flags = raw[pos + 1]
    pos += 2
    if flags & 0x40:
        _, pos = varint(raw, pos)
    if flags & 0x80:
        _, pos = varint(raw, pos)
    for _ in range((flags & 3) + 1):
        fid, pos = varint(raw, pos)
        psize, pos = varint(raw, pos)
        props = raw[pos:pos + psize]
        pos += psize
        if fid == 0x21:
            p = props[0] & 0x3F
            if p == 40:
                return 0xFFFFFFFF
            return (2 | (p & 1)) << (p // 2 + 11)
    raise zimref.ZimError("no LZMA2 filter in the first XZ block")


def main(argv):
    if len(argv) != 2:
        sys.stderr.write("usage: zim-facts.py <archive>\n")
        return 1
    src = zimref.open_source(argv[1])
    try:
        zim = zimref.Archive(src)
        content = {}
        for e in zim.entries():
            if e.mime == zimref.REDIRECT or e.mime in zimref.DEPRECATED:
                continue
            content.setdefault(e.cluster, []).append(e)
        counts, windows = {}, {}
        largest_cluster = None
        by_kind = {}  # compression -> (number, total, blobs)
        largest = {}  # compression -> (size, entry, cluster)
        for number, start in enumerate(zim.cluster_ptrs()):
            what = "the cluster %d" % number
            end = zim.cluster_end(start)
            info = src.read_exact(start, 1, what)[0]
            name = NAMES.get(info & 0x0F, str(info & 0x0F))
            counts[name] = counts.get(name, 0) + 1
            if name in ("xz", "zstd"):
                head = src.read_exact(start + 1, min(64, end - start - 1), what)
                w = zstd_window(head) if name == "zstd" else xz_dict_size(head)
                windows[name] = max(windows.get(name, 0), w)
            blobs = zim.cluster(number)
            size = 8 if info & 0x10 else 4
            total = (len(blobs) + 1) * size + sum(len(b) for b in blobs)
            if largest_cluster is None or total > largest_cluster[2]:
                largest_cluster = (number, name, total, len(blobs))
            if name not in by_kind or total > by_kind[name][1]:
                by_kind[name] = (number, total, len(blobs))
            for e in content.get(number, []):
                n = len(blobs[e.blob])
                if name not in largest or n > largest[name][0]:
                    largest[name] = (n, e, number)
        out = sys.stdout
        for name in sorted(counts):
            out.write("clusters %s %d\n" % (name, counts[name]))
        for name in sorted(windows):
            out.write("window %s %d\n" % (name, windows[name]))
        out.write("largest-cluster %d %s %d %d\n" % largest_cluster)
        for name in sorted(by_kind):
            out.write("largest-cluster-%s %d %d %d\n"
                      % ((name,) + by_kind[name]))

        def path(e):
            return "%s/%s" % (zimref.esc(e.namespace).decode(),
                              zimref.esc(e.path).decode())

        top = max(largest, key=lambda k: largest[k][0])
        n, e, number = largest[top]
        out.write("largest-content %d %s %d %d %s\n"
                  % (e.index, path(e), n, number, top))
        for name in sorted(largest):
            n, e, number = largest[name]
            out.write("largest-content-%s %d %s %d %d\n"
                      % (name, e.index, path(e), n, number))
    except zimref.ZimError as exc:
        sys.stderr.write("zim-facts.py: %s\n" % exc)
        return 2
    finally:
        src.close()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
