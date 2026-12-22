#!/usr/bin/env python3
"""The test of the checks of the listings in "tinyzim check".

Usage: python3 tests/check-listings.py <tinyzim program>

The test makes copies of test files of $TINYZIM_DATA with one defect in a
listing (the page "Search indexes"), and with a correct MD5 at checksumPos,
so that only the check of the listing can find the defect:

  * nons/small.zim: titlePtrPos points to the bytes of
    X/listing/titleOrdered/v0 (measured on each file of nons). The copy
    gets a copy of the title pointer list after its checksum, titlePtrPos
    points to it, and two items of v0 change places: the listing then
    differs from the title pointer list, and the title pointer list is in
    order.
  * noTitleListingV0/wikibooks_be_all_nopic_2017-02.zim, in
    X/listing/titleOrdered/v1:
      - two items with different titles change places (not in order);
      - the last item is the entry of the listing itself (not in C);
      - one item is entryCount (out of the path pointer list).

For each copy, "tinyzim check" must end with exit code 2, with one line on
stderr that names the defect, with no sanitizer report. The original
files must pass "tinyzim check" with exit code 0.

It fails, and does not skip, when TINYZIM_DATA is not set or a file is
absent.
"""

import hashlib
import os
import struct
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True  # no ref/__pycache__ in the repository
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "ref"))
import zimref  # noqa: E402

TIMEOUT = 10
SANITIZER = (b"Sanitizer", b"runtime error")
V0 = b"listing/titleOrdered/v0"
V1 = b"listing/titleOrdered/v1"


def listing(path, name):
    """(the position of the first item in the file, the number of items,
    the index of the listing entry, the titles of all entries)."""
    zim = zimref.Archive(zimref.open_source(path))
    entries = list(zim.entries())
    for e in entries:
        if e.namespace == b"X" and e.path == name:
            start = zim.cluster_ptrs()[e.cluster]
            info = zim.src.read_exact(start, 1, "the cluster")[0]
            if info not in (0, 1):
                raise SystemExit("FAIL: %s: %s is not in a cluster with no "
                                 "compression and 4-byte offsets"
                                 % (path, name.decode()))
            off = zim.src.read_exact(start + 1 + 4 * e.blob, 8, "offsets")
            a, b = struct.unpack("<II", off)
            return (start + 1 + a, (b - a) // 4, e.index,
                    [x.title for x in entries])
    raise SystemExit("FAIL: %s has no X/%s" % (path, name.decode()))


def with_md5(data):
    """data with the MD5 of the bytes before checksumPos at checksumPos."""
    pos = struct.unpack_from("<Q", data, 72)[0]
    data[pos:pos + 16] = hashlib.md5(bytes(data[:pos])).digest()
    return data


def item(data, pos, k):
    return struct.unpack_from("<I", data, pos + 4 * k)[0]


def set_item(data, pos, k, value):
    struct.pack_into("<I", data, pos + 4 * k, value)


def run_check(program, path):
    r = subprocess.run([program, "check", path], stdin=subprocess.DEVNULL,
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       timeout=TIMEOUT)
    return r.returncode, r.stdout, r.stderr


def main():
    if len(sys.argv) != 2 or not os.access(sys.argv[1], os.X_OK):
        print("usage: tests/check-listings.py <tinyzim program>",
              file=sys.stderr)
        return 1
    program = sys.argv[1]
    folder = os.environ.get("TINYZIM_DATA")
    if not folder:
        print("FAIL: TINYZIM_DATA is not set. Set it to the folder of the "
              "test files, and run scripts/get-data.sh.", file=sys.stderr)
        return 1
    nons = os.path.join(folder, "nons", "small.zim")
    books = os.path.join(folder, "noTitleListingV0",
                         "wikibooks_be_all_nopic_2017-02.zim")
    for path in (nons, books):
        if not os.path.isfile(path):
            print("FAIL: absent: %s" % path, file=sys.stderr)
            return 1

    cases = []  # (name, bytes, the word that stderr must have)

    data = bytearray(open(nons, "rb").read())
    pos, count, _, _ = listing(nons, V0)
    struct.pack_into("<Q", data, 40, len(data))
    data += data[pos:pos + 4 * count]
    a, b = item(data, pos, 0), item(data, pos, 1)
    set_item(data, pos, 0, b)
    set_item(data, pos, 1, a)
    cases.append(("nons/small.zim: v0 items 0 and 1 change places",
                  with_md5(data), b"titleOrdered/v0 differs from the title"))

    original = open(books, "rb").read()
    pos, count, own, titles = listing(books, V1)
    entry_count = struct.unpack_from("<I", original, 24)[0]
    # Two neighbour items with different titles.
    k = next(k for k in range(count - 1)
             if titles[item(original, pos, k)]
             != titles[item(original, pos, k + 1)])
    data = bytearray(original)
    a, b = item(data, pos, k), item(data, pos, k + 1)
    set_item(data, pos, k, b)
    set_item(data, pos, k + 1, a)
    cases.append(("wikibooks: v1 items %d and %d change places" % (k, k + 1),
                  with_md5(data), b"titleOrdered/v1 is not in order"))
    data = bytearray(original)
    set_item(data, pos, count - 1, own)
    cases.append(("wikibooks: the last v1 item is the listing entry",
                  with_md5(data), b"not in the namespace C"))
    data = bytearray(original)
    set_item(data, pos, count - 1, entry_count)
    cases.append(("wikibooks: the last v1 item is entryCount",
                  with_md5(data), b"entryCount or more"))

    fails = []
    for path in (nons, books):
        code, out, err = run_check(program, path)
        if code != 0 or err:
            fails.append("tinyzim check %s: exit code %d: %r"
                         % (path, code, err[:300]))
    with tempfile.TemporaryDirectory(prefix="tinyzim-listings-") as tmp:
        for n, (name, data, word) in enumerate(cases):
            path = os.path.join(tmp, "%d.zim" % n)
            with open(path, "wb") as f:
                f.write(data)
            code, out, err = run_check(program, path)
            if code != 2:
                fails.append("%s: exit code %d, expected 2" % (name, code))
            elif any(s in err for s in SANITIZER):
                fails.append("%s: a sanitizer report: %r" % (name, err[:300]))
            elif err.count(b"\n") != 1 or word not in err:
                fails.append("%s: stderr %r, expected one line with %r"
                             % (name, err[:300], word))
            else:
                print("%s: %s" % (name, err.decode("utf-8", "replace")
                                  .strip().split(": check: ", 1)[-1]))
    for f in fails:
        print("FAIL: %s" % f, file=sys.stderr)
    if fails:
        print("check-listings: FAIL: %d failed" % len(fails), file=sys.stderr)
        return 1
    print("check-listings: ok: %d copies with a defect in a listing and a "
          "correct MD5: tinyzim check ends with exit code 2, with one line "
          "on stderr that names the defect" % len(cases))
    return 0


if __name__ == "__main__":
    sys.exit(main())
