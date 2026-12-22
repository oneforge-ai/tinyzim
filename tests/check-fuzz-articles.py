#!/usr/bin/env python3
"""The change test with a seed of the listings of titles, in the
form of tests/check-fuzz.py.

Usage: python3 tests/check-fuzz-articles.py <tinyzim program> <seed> <count>

Use the program of the sanitizer build (build/asan/tinyzim). "make
check-fuzz-articles SEED=<seed> N=<count>" runs it.

The test makes <count> copies of $TINYZIM_DATA/noTitleListingV0/small.zim
(the listing X/listing/titleOrdered/v1, no title pointer list) and <count>
copies of $TINYZIM_DATA/nons/small.zim (the title pointer list, and the
listings v0 and v1). Each copy has 1 to 4 changes, from a random generator
with the seed "<seed>:<file>:<copy>". The changes are those of
tests/check-fuzz.py: a byte with a different value, or a 4-byte or an
8-byte little-endian integer with a value from a list of limits or a random
value. Half of the changes are at a position in the whole file. The other
half are at a position in the parts that tell the reader where the data
is, and in the listings: the header, the MIME type list, the first 33 bytes
of each cluster, the directory entries, the pointer lists, and the bytes
of the listings v0 and v1 (the listings have a larger weight: each byte of
a listing counts 8 times).

For each copy, "tinyzim find-article" (the prefixes "", "Test", and "M"),
"tinyzim find-title" (the prefix "Test"), and "tinyzim check" must end
within 10 s, with exit code 0, 1, or 2, with no signal, with no sanitizer
report, and with at most one line on stderr. "tinyzim check" must end with
exit code 2: the MD5 at checksumPos is of each byte before it, and each
copy differs from the original file.

A copy that fails stays in build/fuzz-fail/articles-<seed>-<file>-<copy>.zim,
and the message gives its changes and the command to run again. The same
seed and count give the same copies.

It fails, and does not skip, when TINYZIM_DATA is not set or a file is
absent.
"""

import concurrent.futures
import os
import random
import shutil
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
FILES = ("noTitleListingV0/small.zim", "nons/small.zim")
LISTINGS = (b"listing/titleOrdered/v0", b"listing/titleOrdered/v1")
# The commands for each copy: (arguments after the file, must be 2).
COMMANDS = ((("check",), True),
            (("find-title", "Test"), False),
            (("find-article", ""), False),
            (("find-article", "Test"), False),
            (("find-article", "M"), False))
LISTING_WEIGHT = 8


def usage():
    print("usage: tests/check-fuzz-articles.py <tinyzim program> <seed> "
          "<count>", file=sys.stderr)
    sys.exit(1)


def listing_ranges(path):
    """The ranges [start, end) in the file of the bytes of the listings v0
    and v1. The listings are in clusters with no compression."""
    zim = zimref.Archive(zimref.open_source(path))
    ranges = []
    for e in zim.entries():
        if e.namespace != b"X" or e.path not in LISTINGS:
            continue
        start = zim.cluster_ptrs()[e.cluster]
        raw = zim.src.read_exact(start, 1, "the cluster")
        if raw[0] & 0x0F not in (0, 1):
            raise SystemExit("FAIL: %s: the listing %s is in a compressed "
                             "cluster" % (path, e.path.decode()))
        size = 8 if raw[0] & 0x10 else 4
        fmt = "<Q" if size == 8 else "<I"
        offsets = zim.src.read_exact(start + 1 + size * e.blob, 2 * size,
                                     "the blob offsets")
        a = struct.unpack_from(fmt, offsets, 0)[0]
        b = struct.unpack_from(fmt, offsets, size)[0]
        if b > a:
            ranges.append((start + 1 + a, start + 1 + b))
    return ranges


def structure_ranges(data):
    """The ranges [start, end) of the parts that tell the reader where the
    data is (as tests/check-fuzz.py)."""
    size = len(data)
    (_magic, _major, _minor, _uuid, entries, clusters, path_pos, title_pos,
     cluster_pos, mime_pos, _main, _layout, _checksum_pos) = struct.unpack_from(
         "<IHH16sIIQQQQIIQ", data, 0)
    starts = list(struct.unpack_from("<%dQ" % clusters, data, cluster_pos))
    dirents = list(struct.unpack_from("<%dQ" % entries, data, path_pos))
    ranges = [(0, mime_pos), (mime_pos, min(starts))]
    ranges += [(c, min(c + 33, size)) for c in starts]
    first = min(dirents + [path_pos, cluster_pos]
                + ([title_pos] if title_pos < size else []))
    ranges.append((first, size))
    return ranges


def limits(size):
    return [0, 1, 2, 3, 4, 7, 8, 15, 16, 79, 80, size - 16, size - 1, size,
            size + 1, 0x7fffffff, 0x80000000, 0xfffffffe, 0xffffffff,
            1 << 32, 1 << 63, (1 << 64) - 1]


def change(data, ranges, weights, rng):
    """Changes data (a bytearray) in place. Gives a list of the changes in
    words."""
    size = len(data)
    done = []
    for _ in range(rng.randint(1, 4)):
        if rng.random() < 0.5:
            pos = rng.randrange(size)
        else:
            start, end = rng.choices(ranges, weights=weights)[0]
            pos = rng.randrange(start, end)
        if rng.random() < 0.5:
            x = rng.randint(1, 255)
            data[pos] ^= x
            done.append("byte %d xor 0x%02x" % (pos, x))
        else:
            width = rng.choice((4, 8))
            pos = min(pos, size - width)
            if rng.random() < 0.75:
                value = rng.choice(limits(size))
            else:
                value = rng.getrandbits(8 * width)
            value &= (1 << (8 * width)) - 1
            data[pos:pos + width] = value.to_bytes(width, "little")
            done.append("%d bytes at %d = %d" % (width, pos, value))
    return done


def run(program, args, path, must_fail):
    """Runs "tinyzim <args[0]> <path> <args[1:]>". Gives the exit code (None
    for no end), and None or the text of a failure."""
    try:
        r = subprocess.run([program, args[0], path] + list(args[1:]),
                           stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                           stderr=subprocess.PIPE, timeout=TIMEOUT)
    except subprocess.TimeoutExpired:
        return None, "no end within %d s" % TIMEOUT
    code, err = r.returncode, r.stderr
    if code < 0:
        return code, "the signal %d" % -code
    if any(s in err for s in SANITIZER):
        return code, "a sanitizer report: %r" % err[:300]
    if code not in (0, 1, 2):
        return code, "exit code %d: %r" % (code, err[:300])
    if err.count(b"\n") > 1:
        return code, "more than one line on stderr: %r" % err[:300]
    if must_fail and code != 2:
        return code, "exit code %d, not 2, on a changed copy" % code
    return code, None


def name_of(args):
    return " ".join(args[:1] + tuple(repr(a) for a in args[1:]))


def main():
    if len(sys.argv) != 4:
        usage()
    program, seed_text, count_text = sys.argv[1:]
    if not (os.path.isfile(program) and os.access(program, os.X_OK)):
        usage()
    try:
        seed = int(seed_text)
        count = int(count_text)
    except ValueError:
        usage()
    if count < 1:
        usage()
    folder = os.environ.get("TINYZIM_DATA")
    if not folder:
        print("FAIL: TINYZIM_DATA is not set. Set it to the folder of the "
              "test files, and run scripts/get-data.sh.", file=sys.stderr)
        return 1

    originals = []
    for rel in FILES:
        path = os.path.join(folder, rel)
        if not os.path.isfile(path):
            print("FAIL: absent: %s" % path, file=sys.stderr)
            return 1
        # The original file must pass check and find-article, or each copy
        # fails for a different reason.
        for args in (("check",), ("find-article", "Test")):
            r = subprocess.run([program, args[0], path] + list(args[1:]),
                               stdout=subprocess.DEVNULL,
                               stderr=subprocess.PIPE, timeout=TIMEOUT)
            if r.returncode != 0 or r.stderr:
                print("FAIL: tinyzim %s %s: exit code %d: %r"
                      % (name_of(args), path, r.returncode, r.stderr[:300]),
                      file=sys.stderr)
                return 1
        with open(path, "rb") as f:
            data = f.read()
        lists = listing_ranges(path)
        if not lists:
            print("FAIL: %s has no listing" % path, file=sys.stderr)
            return 1
        ranges = structure_ranges(data) + lists
        weights = [end - start for start, end in ranges]
        weights[-len(lists):] = [LISTING_WEIGHT * (end - start)
                                 for start, end in lists]
        originals.append((rel, data, ranges, weights))

    keep = os.path.join(ROOT, "build", "fuzz-fail")
    tmp = tempfile.mkdtemp(prefix="tinyzim-fuzz-articles-")

    def one(job):
        f, k = job
        rel, data, ranges, weights = originals[f]
        rng = random.Random("%d:%s:%d" % (seed, rel, k))
        copy = bytearray(data)
        done = change(copy, ranges, weights, rng)
        if copy == data:
            # Two changes can give the original bytes again.
            copy[0] ^= 0x01
            done.append("byte 0 xor 0x01")
        path = os.path.join(tmp, "%d-%d.zim" % (f, k))
        with open(path, "wb") as out:
            out.write(copy)
        failures = []
        codes = {}
        for args, must_fail in COMMANDS:
            codes[args], text = run(program, args, path, must_fail)
            if text is not None:
                failures.append("tinyzim %s: %s" % (name_of(args), text))
        if failures:
            os.makedirs(keep, exist_ok=True)
            kept = os.path.join(keep, "articles-%d-%s-%d.zim"
                                % (seed, rel.split("/")[0], k))
            shutil.copyfile(path, kept)
            failures = ["%s copy %d (%s; kept in %s): %s"
                        % (rel, k, ", ".join(done), kept, x)
                        for x in failures]
        os.unlink(path)
        return f, codes, failures

    jobs = [(f, k) for f in range(len(originals)) for k in range(count)]
    try:
        workers = min(8, os.cpu_count() or 1)
        with concurrent.futures.ThreadPoolExecutor(workers) as pool:
            results = list(pool.map(one, jobs))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    fails = [x for _, _, r in results for x in r]
    for x in fails:
        print("FAIL: %s" % x, file=sys.stderr)
    if fails:
        print("check-fuzz-articles: FAIL: %d failures in %d copies (seed %d); "
              "run again with: make check-fuzz-articles SEED=%d N=%d"
              % (len(fails), len(jobs), seed, seed, count), file=sys.stderr)
        return 1
    # The exit codes of find-article "Test" for each file.
    parts = []
    for f, (rel, _, _, _) in enumerate(originals):
        tally = {}
        for g, codes, _ in results:
            if g == f:
                c = codes[("find-article", "Test")]
                tally[c] = tally.get(c, 0) + 1
        parts.append("%s: %s" % (rel, ", ".join(
            "%d copies exit code %s" % (n, c)
            for c, n in sorted(tally.items(), key=str))))
    print("check-fuzz-articles: ok: seed %d, %d changed copies of each of %s: "
          "tinyzim check ends with exit code 2, and find-article and "
          "find-title with exit code 0, 1, or 2, with no signal, no sanitizer "
          "report, at most one line on stderr, within %d s (find-article "
          "'Test': %s)"
          % (seed, count, " and ".join(FILES), TIMEOUT, "; ".join(parts)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
