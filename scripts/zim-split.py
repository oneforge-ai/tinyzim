#!/usr/bin/env python3
"""zim-split: makes a split copy of a ZIM archive.

    python3 scripts/zim-split.py [--chunks N] [--drop XY] <archive> <folder>

The rule is in the ZIM specification, "Split ZIM archives in chunks": the
archive is cut between clusters, and the chunks are named "<name>.zimaa",
"<name>.zimab", ... (<name>.zim is the name of the archive). This script cuts
the archive at the start of a cluster only: it reads the cluster pointer
list (clusterPtrPos and clusterCount of the header), and for each cut it
takes the start of the cluster that is nearest to an equal part of the size.

--chunks N  the number of chunks, 3 or more (default 4). The script fails
            when the archive has not enough clusters for N - 1 different
            cuts.
--drop XY   do not write the chunk "<name>.zimXY". A control of the test:
            the copy with no chunk "ab" is not the archive.

It writes "<chunk> <first byte> <size>" for each chunk on stdout.
Exit code 0: the chunks are written. 1: an error, with one line on stderr.
64: a wrong use.
"""

import os
import struct
import sys

MAGIC = 72173914
HEADER = struct.Struct("<IHH16sIIQQQQIIQ")
BLOCK = 1 << 20


class SplitError(Exception):
    pass


def chunk_suffix(i):
    return chr(97 + i // 26) + chr(97 + i % 26)


def cuts_of(path, chunks):
    """The offsets where the chunks 2 to N start: each one is the start of a
    cluster."""
    size = os.path.getsize(path)
    with open(path, "rb") as f:
        head = f.read(HEADER.size)
        if len(head) != HEADER.size:
            raise SplitError("the file (%d bytes) is smaller than the header"
                             % size)
        h = HEADER.unpack(head)
        if h[0] != MAGIC:
            raise SplitError("the file does not start with the ZIM magic "
                             "number: this script splits a plain archive only")
        count, ptr_pos = h[5], h[8]
        if ptr_pos + 8 * count > size:
            raise SplitError("the cluster pointer list (%d pointers at %d) "
                             "ends after the file (%d bytes)"
                             % (count, ptr_pos, size))
        f.seek(ptr_pos)
        ptrs = struct.unpack("<%dQ" % count, f.read(8 * count))
    starts = sorted(set(p for p in ptrs if 0 < p < size))
    cuts = []
    for k in range(1, chunks):
        target = size * k // chunks
        free = [p for p in starts if not cuts or p > cuts[-1]]
        # Keep one start for each of the next cuts.
        free = free[:len(free) - (chunks - 1 - k)] if chunks - 1 - k else free
        if not free:
            raise SplitError("the archive has %d clusters: not enough for %d "
                             "chunks" % (count, chunks))
        cuts.append(min(free, key=lambda p: (abs(p - target), p)))
    return size, cuts


def copy_range(src, dst_path, start, length):
    src.seek(start)
    with open(dst_path, "wb") as out:
        left = length
        while left:
            block = src.read(min(BLOCK, left))
            if not block:
                raise SplitError("short read at %d" % (start + length - left))
            out.write(block)
            left -= len(block)


def main(argv):
    chunks, drop, args = 4, None, []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a in ("--chunks", "--drop") and i + 1 < len(argv):
            if a == "--chunks":
                if not argv[i + 1].isdigit():
                    return usage()
                chunks = int(argv[i + 1])
            else:
                drop = argv[i + 1]
            i += 2
        elif a.startswith("--"):
            return usage()
        else:
            args.append(a)
            i += 1
    if len(args) != 2 or not 3 <= chunks <= 26 * 26:
        return usage()
    src_path, folder = args
    name = os.path.basename(src_path)
    if not name.endswith(".zim"):
        print("zim-split: FAIL: the name of the archive must end with .zim: %s"
              % src_path, file=sys.stderr)
        return 1
    try:
        size, cuts = cuts_of(src_path, chunks)
        bounds = [0] + cuts + [size]
        os.makedirs(folder, exist_ok=True)
        with open(src_path, "rb") as src:
            for k in range(chunks):
                suffix = chunk_suffix(k)
                dst = os.path.join(folder, name + suffix)
                start, length = bounds[k], bounds[k + 1] - bounds[k]
                if suffix == drop:
                    print("%s dropped %d %d" % (dst, start, length))
                    continue
                copy_range(src, dst, start, length)
                print("%s %d %d" % (dst, start, length))
    except (OSError, SplitError) as e:
        print("zim-split: FAIL: %s" % e, file=sys.stderr)
        return 1
    return 0


def usage():
    print("usage: python3 scripts/zim-split.py [--chunks N (3 or more)] "
          "[--drop XY] <archive.zim> <folder>", file=sys.stderr)
    return 64


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
