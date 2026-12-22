#!/usr/bin/env python3
"""The test of 3 invalid files with a correct MD5.

Usage: python3 tests/check-fixed-md5.py <tinyzim program>

Use the program of the sanitizer build (build/asan/tinyzim).

In 3 "invalid.*" files of $TINYZIM_DATA, the only change that
"tinyzim check" found before was the MD5 at checksumPos. This test
makes a copy of each file, and writes at checksumPos the MD5 of the bytes
before checksumPos (the specification, "Header": checksumPos). For each
copy, "tinyzim check" must fail cleanly: exit code 2, no signal, no
sanitizer report, one line on stderr that starts with "tinyzim: ", within
10 s. And the line must not hold "MD5", because the MD5 of the copy is
correct.

The control: a copy of each valid small.zim with the same rewrite of the
MD5 gives exit code 0 for "tinyzim check". So the rewrite of the MD5 is
correct, and a failure of an invalid copy is not a failure of the MD5.

It fails, and does not skip, when TINYZIM_DATA is not set or a file is
absent.
"""
import hashlib
import os
import re
import struct
import subprocess
import sys
import tempfile

# <folder>/<file>: the defect that "tinyzim check" must find before the MD5.
INVALID = [
    "withns/invalid.outofbounds_titleptrpos.zim",
    "nons/invalid.outofbounds_titleptrpos.zim",
    "noTitleListingV0/invalid.bad_mimetype_list.zim",
]
VALID = [
    "withns/small.zim",
    "nons/small.zim",
    "noTitleListingV0/small.zim",
]
SANITIZER = re.compile(rb"Sanitizer|runtime error")


def fixed_md5_copy(src, dst):
    """Writes src to dst with the MD5 of the bytes before checksumPos at
    checksumPos. Returns the MD5 in hex."""
    with open(src, "rb") as f:
        data = bytearray(f.read())
    if len(data) < 80:
        raise ValueError(f"{src}: smaller than the header")
    (pos,) = struct.unpack_from("<Q", data, 72)
    if pos + 16 > len(data):
        raise ValueError(f"{src}: checksumPos {pos} is out of the file")
    md5 = hashlib.md5(bytes(data[:pos])).digest()
    data[pos:pos + 16] = md5
    with open(dst, "wb") as f:
        f.write(data)
    return md5.hex()


def run(tz, path):
    """Runs "tinyzim check <path>". Returns (code, stderr bytes), or
    (None, b"") when the run does not end within 10 s."""
    try:
        p = subprocess.run([tz, "check", path], stdout=subprocess.DEVNULL,
                           stderr=subprocess.PIPE, timeout=10)
    except subprocess.TimeoutExpired:
        return None, b""
    return p.returncode, p.stderr


def main():
    if len(sys.argv) != 2 or not os.access(sys.argv[1], os.X_OK):
        print("usage: tests/check-fixed-md5.py <tinyzim program>",
              file=sys.stderr)
        return 1
    tz = sys.argv[1]
    data_dir = os.environ.get("TINYZIM_DATA", "")
    if not data_dir or not os.path.isdir(data_dir):
        print("FAIL: TINYZIM_DATA is not set or is not a folder",
              file=sys.stderr)
        return 1
    fails = []
    with tempfile.TemporaryDirectory() as tmp:
        for i, rel in enumerate(VALID + INVALID):
            src = os.path.join(data_dir, rel)
            if not os.path.isfile(src):
                fails.append(f"absent: {src}")
                continue
            copy = os.path.join(tmp, f"{i}.zim")
            try:
                md5 = fixed_md5_copy(src, copy)
            except ValueError as e:
                fails.append(str(e))
                continue
            code, err = run(tz, copy)
            name = f"tinyzim check {rel} with the MD5 {md5}"
            if code is None:
                fails.append(f"{name}: no end within 10 s")
                continue
            if code < 0:
                fails.append(f"{name}: the signal {-code}")
                continue
            if SANITIZER.search(err):
                fails.append(f"{name}: a sanitizer report: {err[:300]!r}")
                continue
            if rel in VALID:
                if code != 0:
                    fails.append(f"{name}: exit code {code}, not 0 "
                                 f"(the control): {err[:300]!r}")
                continue
            lines = err.splitlines()
            if code != 2:
                fails.append(f"{name}: exit code {code}, not 2")
            elif len(lines) != 1 or not lines[0].startswith(b"tinyzim: "):
                fails.append(f"{name}: stderr is not one line that starts "
                             f"with 'tinyzim: ': {err[:300]!r}")
            elif b"MD5" in lines[0]:
                fails.append(f"{name}: the message names the MD5: "
                             f"{lines[0].decode(errors='replace')}")
            else:
                print(f"{rel}: {lines[0].decode(errors='replace')}")
    for f in fails:
        print(f"FAIL: {f}", file=sys.stderr)
    if fails:
        print(f"check-fixed-md5: FAIL: {len(fails)} failures",
              file=sys.stderr)
        return 1
    print(f"check-fixed-md5: ok: {len(VALID)} valid copies with a "
          f"rewritten MD5 pass check, and {len(INVALID)} invalid copies with "
          f"a correct MD5 fail cleanly with a message that does not name "
          f"the MD5")
    return 0


if __name__ == "__main__":
    sys.exit(main())
