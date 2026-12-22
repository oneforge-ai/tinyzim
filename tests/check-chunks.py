#!/usr/bin/env python3
"""The check of the chunks of a split copy.

    python3 tests/check-chunks.py <archive> <output of scripts/zim-split.py>

Each line of the output of zim-split.py ends with "<first byte> <size>".
The check passes when there are 3 chunks or more, the first chunk starts at
byte 0, each chunk starts where the chunk before it ends, the last chunk ends
at the end of the archive, and each chunk but the first starts at the start
of a cluster (a value of the cluster pointer list of the header). It reads
the header and the cluster pointer list of <archive> itself, with no code of
zim-split.py. Exit code 0: it passes. 1: it fails, with one line on stderr.
"""

import os
import struct
import sys


def main(argv):
    if len(argv) != 3:
        sys.stderr.write("usage: check-chunks.py <archive> <zim-split output>\n")
        return 1
    path, listing = argv[1], argv[2]
    with open(path, "rb") as f:
        head = f.read(80)
        # The header: clusterCount at byte 28, clusterPtrPos at byte 48.
        count = struct.unpack_from("<I", head, 28)[0]
        ptr_pos = struct.unpack_from("<Q", head, 48)[0]
        f.seek(ptr_pos)
        starts = set(struct.unpack("<%dQ" % count, f.read(8 * count)))
    with open(listing) as f:
        rows = [line.split() for line in f if line.strip()]
    offs = [int(r[-2]) for r in rows]
    sizes = [int(r[-1]) for r in rows]
    bad = [o for o in offs[1:] if o not in starts]
    end = offs[-1] + sizes[-1] if rows else 0
    ok = (len(rows) >= 3 and offs[0] == 0 and not bad
          and end == os.path.getsize(path)
          and all(a + s == b for a, s, b in zip(offs, sizes, offs[1:])))
    if not ok:
        sys.stderr.write("FAIL: the chunks: %d chunks, first bytes %s, end %d "
                         "(the file has %d bytes); not the start of a cluster: "
                         "%s\n" % (len(rows), offs, end, os.path.getsize(path),
                                   bad))
        return 1
    print("ok: %d chunks; each chunk after the first starts at a cluster"
          % len(rows))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
