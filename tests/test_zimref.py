#!/usr/bin/env python3
"""The self-test of ref/zimref.py. It needs no test file: it builds small
archives from the ZIM specification, with a known content, and runs the
three commands on them. It covers what the test files of $TINYZIM_DATA do
not have: clusters with compression 0, extended clusters (8-byte offsets),
a control byte in a path, and the errors of a cluster."""

import ctypes
import hashlib
import lzma
import os
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ZIMREF = os.path.join(ROOT, "ref", "zimref.py")


def zstd_compress(data):
    lib = ctypes.CDLL("libzstd.so.1")
    lib.ZSTD_compressBound.restype = ctypes.c_size_t
    lib.ZSTD_compressBound.argtypes = [ctypes.c_size_t]
    lib.ZSTD_compress.restype = ctypes.c_size_t
    lib.ZSTD_compress.argtypes = [ctypes.c_void_p, ctypes.c_size_t,
                                  ctypes.c_char_p, ctypes.c_size_t,
                                  ctypes.c_int]
    lib.ZSTD_isError.restype = ctypes.c_uint
    lib.ZSTD_isError.argtypes = [ctypes.c_size_t]
    bound = lib.ZSTD_compressBound(len(data))
    out = ctypes.create_string_buffer(bound)
    n = lib.ZSTD_compress(out, bound, data, len(data), 3)
    assert not lib.ZSTD_isError(n)
    return out.raw[:n]


def cluster(blobs, compression, extended=False):
    size = 8 if extended else 4
    fmt = "<Q" if extended else "<I"
    offsets = [size * (len(blobs) + 1)]
    for b in blobs:
        offsets.append(offsets[-1] + len(b))
    body = b"".join(struct.pack(fmt, o) for o in offsets) + b"".join(blobs)
    if compression == 4:
        body = lzma.compress(body, format=lzma.FORMAT_XZ)
    elif compression == 5:
        body = zstd_compress(body)
    return bytes([compression | (0x10 if extended else 0)]) + body


def build(entries, clusters, major=6, minor=1, mimes=(b"text/html",
                                                       b"text/plain")):
    """entries: (namespace, path, title, mime, cluster, blob) or
    (namespace, path, title, "redirect", target). They must be in order."""
    mime_list = b"".join(m + b"\0" for m in mimes) + b"\0"
    pos = 80 + len(mime_list)
    dirents = []
    for e in entries:
        if e[3] == "redirect":
            d = struct.pack("<HBcII", 0xFFFF, 0, e[0], 0, e[4])
        else:
            d = struct.pack("<HBcIII", e[3], 0, e[0], 0, e[4], e[5])
        dirents.append(d + e[1] + b"\0" + e[2] + b"\0")
    dirent_pos = []
    for d in dirents:
        dirent_pos.append(pos)
        pos += len(d)
    path_ptr = pos
    pos += 8 * len(entries)
    title_ptr = pos
    pos += 4 * len(entries)
    cluster_ptr = pos
    pos += 8 * len(clusters)
    cluster_pos = []
    for c in clusters:
        cluster_pos.append(pos)
        pos += len(c)
    checksum_pos = pos
    header = struct.pack("<IHH16sIIQQQQIIQ", 72173914, major, minor,
                         b"0123456789abcdef", len(entries), len(clusters),
                         path_ptr, title_ptr, cluster_ptr, 80, 0xFFFFFFFF,
                         0xFFFFFFFF, checksum_pos)
    body = (header + mime_list + b"".join(dirents)
            + b"".join(struct.pack("<Q", p) for p in dirent_pos)
            + b"".join(struct.pack("<I", i) for i in range(len(entries)))
            + b"".join(struct.pack("<Q", p) for p in cluster_pos)
            + b"".join(clusters))
    assert len(body) == checksum_pos
    return body + hashlib.md5(body).digest()


BLOBS = {
    1: [b"<p>one</p>", b"", b"plain"],
    4: [b"xz " * 50, b"second"],
    5: [b"zstd " * 40],
}


def sample(extended=False, major=6):
    clusters = [cluster(BLOBS[1], 1), cluster(BLOBS[4], 4, extended),
                cluster(BLOBS[5], 5), cluster([b"zero"], 0)]
    entries = [
        (b"C", b"a.html", b"", 0, 0, 0),
        (b"C", b"b\tc", b"Tab", 1, 0, 1),
        (b"C", b"empty", b"Empty", 1, 0, 2),
        (b"C", b"r", b"Redirect", "redirect", 0),
        (b"C", b"x1", b"X1", 1, 1, 0),
        (b"C", b"x2", b"X2", 1, 1, 1),
        (b"M", b"Zero", b"", 1, 3, 0),
        (b"M", b"Zstd", b"", 1, 2, 0),
    ]
    return build(entries, clusters, major=major)


def sha(b):
    return hashlib.sha256(b).hexdigest()


class ZimrefTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def write(self, name, data):
        path = os.path.join(self.tmp.name, name)
        with open(path, "wb") as f:
            f.write(data)
        return path

    def run_ref(self, cmd, path):
        p = subprocess.run([sys.executable, ZIMREF, cmd, path],
                           capture_output=True)
        return p.returncode, p.stdout.decode("utf-8", "replace"), \
            p.stderr.decode("utf-8", "replace")

    def ok(self, cmd, path):
        code, out, err = self.run_ref(cmd, path)
        self.assertEqual((code, err), (0, ""), out)
        return out

    def fails(self, cmd, path, text):
        code, out, err = self.run_ref(cmd, path)
        self.assertEqual(code, 2, out + err)
        self.assertNotIn("Traceback", err)
        self.assertEqual(err.count("\n"), 1, err)
        self.assertIn(text, err)

    def test_info(self):
        data = sample()
        out = self.ok("info", self.write("a.zim", data))
        lines = out.splitlines()
        self.assertEqual(lines[0], "magicNumber 72173914")
        self.assertIn("entryCount 8", lines)
        self.assertIn("clusterCount 4", lines)
        self.assertIn("uuid " + b"0123456789abcdef".hex(), lines)
        self.assertEqual(lines[-1], "checksum equal "
                         + hashlib.md5(data[:-16]).hexdigest())

    def test_list(self):
        out = self.ok("list", self.write("a.zim", sample()))
        self.assertEqual(out.splitlines(), [
            "0\tC\ta.html\ta.html\ttext/html",
            "1\tC\tb\\x09c\tTab\ttext/plain",
            "2\tC\tempty\tEmpty\ttext/plain",
            "3\tC\tr\tRedirect\t-> 0",
            "4\tC\tx1\tX1\ttext/plain",
            "5\tC\tx2\tX2\ttext/plain",
            "6\tM\tZero\tZero\ttext/plain",
            "7\tM\tZstd\tZstd\ttext/plain",
        ])

    def expected_dump(self):
        rows = [(b"C", b"a.html", BLOBS[1][0]), (b"C", b"b\\x09c", BLOBS[1][1]),
                (b"C", b"empty", BLOBS[1][2]), (b"C", b"x1", BLOBS[4][0]),
                (b"C", b"x2", BLOBS[4][1]), (b"M", b"Zero", b"zero"),
                (b"M", b"Zstd", BLOBS[5][0])]
        return ["%s\t%s\t%d\t%s" % (ns.decode(), p.decode(), len(c), sha(c))
                for ns, p, c in rows]

    def test_dump(self):
        out = self.ok("dump", self.write("a.zim", sample()))
        self.assertEqual(out.splitlines(), self.expected_dump())

    def test_dump_extended_cluster(self):
        out = self.ok("dump", self.write("a.zim", sample(extended=True)))
        self.assertEqual(out.splitlines(), self.expected_dump())

    def test_extended_cluster_in_version_5_fails(self):
        path = self.write("a.zim", sample(extended=True, major=5))
        self.fails("dump", path, "extended")

    def test_embedded_and_split(self):
        data = sample()
        want = {c: self.ok(c, self.write("a.zim", data))
                for c in ("info", "list", "dump")}
        emb = self.write("e.zim.embedded", b"some bytes " + data + b"END")
        third = len(data) // 3
        chunks = [self.write("s.zim" + suffix, data[i * third:
                                                    (i + 1) * third if i < 2
                                                    else len(data)])
                  for i, suffix in enumerate(("aa", "ab", "ac"))]
        for path in [emb] + chunks:
            for c in ("info", "list", "dump"):
                self.assertEqual(self.ok(c, path), want[c], (path, c))

    def test_multipart_wrapper(self):
        data = sample()
        parts = [data[i:i + 100] for i in range(0, len(data), 100)]
        path = self.write("m.zim.embedded.multi", b"BEGINZIMMULTIPART"
                          + b"NEWSECTIONZIMMULTI".join(parts)
                          + b"ENDZIMMULTIPART")
        self.assertEqual(self.ok("dump", path).splitlines(),
                         self.expected_dump())

    def test_bad_checksum(self):
        data = bytearray(sample())
        data[-1] ^= 1
        path = self.write("a.zim", bytes(data))
        code, out, err = self.run_ref("info", path)
        self.assertEqual(code, 2)
        self.assertIn("checksum differs", out)
        self.assertEqual(err.count("\n"), 1)
        self.ok("dump", path)

    def test_unknown_compression(self):
        clusters = [cluster([b"z"], 1)]
        clusters[0] = bytes([2]) + clusters[0][1:]
        path = self.write("a.zim", build([(b"C", b"a", b"", 0, 0, 0)],
                                         clusters))
        self.fails("dump", path, "compression 2")

    def test_bad_xz_stream(self):
        c = bytearray(cluster([b"data" * 100], 4))
        c[30] ^= 0xFF
        path = self.write("a.zim", build([(b"C", b"a", b"", 0, 0, 0)],
                                         [bytes(c)]))
        self.fails("dump", path, "XZ")

    def test_truncated_zstd_frame(self):
        c = cluster([bytes(range(256)) * 40], 5)
        good = build([(b"C", b"a", b"", 0, 0, 0)], [c])
        # The cluster is cut: the checksum position moves back, so the
        # cluster ends 10 bytes early.
        bad = bytearray(good[:-16 - 10])
        struct.pack_into("<Q", bad, 72, len(bad))
        bad += hashlib.md5(bytes(bad)).digest()
        self.fails("dump", self.write("a.zim", bytes(bad)), "Zstandard")

    def test_redirect_out_of_range(self):
        path = self.write("a.zim", build(
            [(b"C", b"a", b"", 0, 0, 0), (b"C", b"b", b"", "redirect", 5)],
            [cluster([b"z"], 1)]))
        self.fails("list", path, "redirect index 5")

    def test_not_a_zim_file(self):
        self.fails("info", self.write("a.txt", b"hello\n" * 30), "magic")

    def test_absent_file(self):
        self.fails("info", os.path.join(self.tmp.name, "absent.zim"),
                   "absent.zim")

    def test_usage(self):
        p = subprocess.run([sys.executable, ZIMREF, "nothing"],
                           capture_output=True)
        self.assertEqual(p.returncode, 1)


if __name__ == "__main__":
    unittest.main()
