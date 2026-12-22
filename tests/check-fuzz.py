#!/usr/bin/env python3
"""The change test with a seed.

Usage: python3 tests/check-fuzz.py <tinyzim program> <seed> <count>

Use the program of the sanitizer build (build/asan/tinyzim). "make
check-fuzz SEED=<seed> N=<count>" runs it.

The test makes <count> copies of $TINYZIM_DATA/withns/small.zim. Each copy
has 1 to 4 changes, from a random generator with the seed "<seed>:<copy>".
A change is one of:

  * a byte with a different value (an XOR with 1 to 255);
  * a 4-byte or an 8-byte little-endian integer with a value from a list of
    limits (0, 1, the size of the file, 2^31 - 1, 2^32 - 1, 2^63, 2^64 - 1,
    and more), or a random value.

Half of the changes are at a position in the whole file. The other half are
at a position in the parts that tell the reader where the data is: the
header, the MIME type list, the first 33 bytes of each cluster (the
information byte and the first offsets), the directory entries, and the
pointer lists.

For each copy, "tinyzim check" and "tinyzim ls" must end within 10 s, with
exit code 0, 1, or 2, with no signal, with no sanitizer report, and with at
most one line on stderr. "tinyzim check" must end with exit code 2: the MD5
at checksumPos is of each byte before it, and each copy differs from the
original file.

A copy that fails stays in build/fuzz-fail/<seed>-<copy>.zim, and the
message gives its changes and the command to run again. The same seed and
count give the same copies.

It fails, and does not skip, when TINYZIM_DATA is not set or the file is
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

TIMEOUT = 10
SANITIZER = (b"Sanitizer", b"runtime error")


def usage():
    print("usage: tests/check-fuzz.py <tinyzim program> <seed> <count>",
          file=sys.stderr)
    sys.exit(1)


def structure_ranges(data):
    """The ranges [start, end) of the parts that tell the reader where the
    data is. data is a valid archive (the original file)."""
    size = len(data)
    (_magic, _major, _minor, _uuid, entries, clusters, path_pos, title_pos,
     cluster_pos, mime_pos, _main, _layout, _checksum_pos) = struct.unpack_from(
         "<IHH16sIIQQQQIIQ", data, 0)
    starts = list(struct.unpack_from("<%dQ" % clusters, data, cluster_pos))
    dirents = list(struct.unpack_from("<%dQ" % entries, data, path_pos))
    ranges = [(0, mime_pos), (mime_pos, min(starts))]
    ranges += [(c, min(c + 33, size)) for c in starts]
    # The directory entries and the pointer lists: from the first of them
    # to the end of the file (the checksum too).
    first = min(dirents + [path_pos, cluster_pos]
                + ([title_pos] if title_pos < size else []))
    ranges.append((first, size))
    return ranges


def limits(size):
    return [0, 1, 2, 7, 8, 15, 16, 79, 80, size - 16, size - 1, size,
            size + 1, 0x7fffffff, 0x80000000, 0xfffffffe, 0xffffffff,
            1 << 32, 1 << 63, (1 << 64) - 1]


def change(data, ranges, rng):
    """Changes data (a bytearray) in place. Gives a list of the changes in
    words."""
    size = len(data)
    weights = [end - start for start, end in ranges]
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


def run(program, op, path):
    """Runs "tinyzim <op> <path>". Gives the exit code (None for no end),
    and None or the text of a failure."""
    try:
        r = subprocess.run([program, op, path], stdin=subprocess.DEVNULL,
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                           timeout=TIMEOUT)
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
    if op == "check" and code != 2:
        return code, "exit code %d, not 2, on a changed copy" % code
    return code, None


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
    original = os.path.join(folder, "withns", "small.zim")
    if not os.path.isfile(original):
        print("FAIL: absent: %s" % original, file=sys.stderr)
        return 1
    with open(original, "rb") as f:
        data = f.read()

    # The original file must pass, or each copy fails for a different
    # reason.
    for op in ("check", "ls"):
        r = subprocess.run([program, op, original], stdout=subprocess.DEVNULL,
                           stderr=subprocess.PIPE, timeout=TIMEOUT)
        if r.returncode != 0 or r.stderr:
            print("FAIL: tinyzim %s %s: exit code %d: %r"
                  % (op, original, r.returncode, r.stderr[:300]),
                  file=sys.stderr)
            return 1

    ranges = structure_ranges(data)
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    keep = os.path.join(root, "build", "fuzz-fail")
    tmp = tempfile.mkdtemp(prefix="tinyzim-fuzz-")

    def one(k):
        rng = random.Random("%d:%d" % (seed, k))
        copy = bytearray(data)
        done = change(copy, ranges, rng)
        if copy == data:
            # Two changes can give the original bytes again.
            copy[0] ^= 0x01
            done.append("byte 0 xor 0x01")
        path = os.path.join(tmp, "%d.zim" % k)
        with open(path, "wb") as f:
            f.write(copy)
        failures = []
        codes = {}
        for op in ("check", "ls"):
            codes[op], text = run(program, op, path)
            if text is not None:
                failures.append("tinyzim %s: %s" % (op, text))
        if failures:
            os.makedirs(keep, exist_ok=True)
            kept = os.path.join(keep, "%d-%d.zim" % (seed, k))
            shutil.copyfile(path, kept)
            failures = ["copy %d (%s; kept in %s): %s"
                        % (k, ", ".join(done), kept, f) for f in failures]
        os.unlink(path)
        return codes, failures

    try:
        workers = min(8, os.cpu_count() or 1)
        with concurrent.futures.ThreadPoolExecutor(workers) as pool:
            results = list(pool.map(one, range(count)))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    fails = [f for _, r in results for f in r]
    ls_codes = {}
    for codes, _ in results:
        ls_codes[codes["ls"]] = ls_codes.get(codes["ls"], 0) + 1
    for f in fails:
        print("FAIL: %s" % f, file=sys.stderr)
    if fails:
        print("check-fuzz: FAIL: %d failures in %d copies (seed %d); run "
              "again with: make check-fuzz SEED=%d N=%d"
              % (len(fails), count, seed, seed, count), file=sys.stderr)
        return 1
    print("check-fuzz: ok: seed %d, %d changed copies of withns/small.zim: "
          "tinyzim check ends with exit code 2 and tinyzim ls with exit code "
          "0, 1, or 2, with no signal, no sanitizer report, at most one line "
          "on stderr, within %d s (ls: %s)"
          % (seed, count, TIMEOUT,
             ", ".join("%d copies exit code %s" % (n, c)
                       for c, n in sorted(ls_codes.items(), key=str))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
