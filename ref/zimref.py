#!/usr/bin/env python3
"""zimref: the reference reader of tinyzim.

Written from the ZIM specification only
(https://wiki.openzim.org/wiki/ZIM_file_format, revision 31500 of
2026-09-12). It reads no code of libzim or of another ZIM reader. It uses the
Python standard library, `lzma`, and `ctypes` to the system `libzstd.so.1`.

Commands:
  info <file>  the fields of the header, one "name value" line each, and a
               last line "checksum equal <md5>" when the MD5 of the archive
               is equal to the checksum in the archive.
  list <file>  one line for each entry, in the order of the path list:
               index, namespace, path, title, and the MIME type, or
               "-> <index>" for a redirect.
  dump <file>  one line for each entry that is not a redirect: namespace,
               path, size, and the sha256 of the content.

The fields of a line are separated by one TAB. In a path, a title, or a MIME
type, each byte below 0x20, the byte 0x7f, and the byte "\\" are written as
"\\xNN", so that each line of output is one line. The other bytes are written
as they are in the file. A title that is empty in the file is written as the
path (the specification: "in case it is empty, the path is used as title").

Exit codes: 0 when the command read the file; 1 for a bad command line; 2
for a file that it cannot read, with one line on stderr.

Which bytes are the archive:
  * A file that starts with the magic number: the archive starts at 0.
  * A chunk of a split archive, "<name>.zimaa", "<name>.zimab", ... (the
    specification, "Split ZIM archives in chunks"): the archive is the
    chunks of <name> from "aa", in order, joined. Any chunk opens the set.
  * A file that does not start with the magic number: the archive is
    embedded (the specification, "Header"), and starts at the first magic
    number in the file.
  * A file that starts with "BEGINZIMMULTIPART" and ends with
    "ENDZIMMULTIPART": the archive is the parts between these markers,
    separated by "NEWSECTIONZIMMULTI", joined. NOT FROM THE SPECIFICATION:
    this is the layout of the files "*.zim.embedded.multi" of
    zim-testing-suite 0.10.0, as seen in their bytes.
"""

import ctypes
import hashlib
import lzma
import os
import re
import struct
import sys

MAGIC = 72173914
MAGIC_BYTES = struct.pack("<I", MAGIC)
HEADER = struct.Struct("<IHH16sIIQQQQIIQ")
HEADER_FIELDS = (
    "magicNumber", "majorVersion", "minorVersion", "uuid", "entryCount",
    "clusterCount", "pathPtrPos", "titlePtrPos", "clusterPtrPos",
    "mimeListPos", "mainPage", "layoutPage", "checksumPos",
)
REDIRECT = 0xFFFF
DEPRECATED = (0xFFFE, 0xFFFD)
MULTI_BEGIN = b"BEGINZIMMULTIPART"
MULTI_SEP = b"NEWSECTIONZIMMULTI"
MULTI_END = b"ENDZIMMULTIPART"
BLOCK = 1 << 20


class ZimError(Exception):
    """A file that the reader cannot read."""


# ---------------------------------------------------------------- sources

class Source:
    """The bytes of one archive, with one read-at function."""

    size = 0

    def read_at(self, off, n):
        raise NotImplementedError

    def close(self):
        pass

    def read_exact(self, off, n, what):
        if off < 0 or n < 0 or off + n > self.size:
            raise ZimError("%s at offset %d, length %d, is out of the archive "
                           "(size %d)" % (what, off, n, self.size))
        data = self.read_at(off, n)
        if len(data) != n:
            raise ZimError("%s at offset %d: short read" % (what, off))
        return data


class FilesSource(Source):
    """One or more files joined, from an offset in the first file."""

    def __init__(self, paths, start=0):
        self.files = []
        self.size = 0
        try:
            for i, p in enumerate(paths):
                f = open(p, "rb")
                n = os.fstat(f.fileno()).st_size - (start if i == 0 else 0)
                self.files.append((self.size, n, f, start if i == 0 else 0))
                self.size += n
        except OSError:
            self.close()
            raise

    def read_at(self, off, n):
        out = []
        for base, length, f, skip in self.files:
            if n == 0:
                break
            if off >= base + length or off + n <= base:
                continue
            inner = off - base
            take = min(n, length - inner)
            f.seek(skip + inner)
            part = f.read(take)
            out.append(part)
            off += len(part)
            n -= len(part)
            if len(part) != take:
                break
        return b"".join(out)

    def close(self):
        for _, _, f, _ in self.files:
            f.close()


class BytesSource(Source):
    def __init__(self, data):
        self.data = data
        self.size = len(data)

    def read_at(self, off, n):
        return self.data[off:off + n]


SPLIT_NAME = re.compile(r"^(.*\.zim)([a-z])([a-z])$")


def chunk_names(prefix):
    """The names of the chunks of a split archive, from "aa", while they exist."""
    names = []
    for a in range(26):
        for b in range(26):
            p = "%s%s%s" % (prefix, chr(97 + a), chr(97 + b))
            if not os.path.exists(p):
                return names
            names.append(p)
    return names


def find_magic(path):
    """The offset of the first magic number in the file, or None."""
    with open(path, "rb") as f:
        base = 0
        tail = b""
        while True:
            block = f.read(BLOCK)
            if not block:
                return None
            data = tail + block
            i = data.find(MAGIC_BYTES)
            if i >= 0:
                return base - len(tail) + i
            tail = data[-(len(MAGIC_BYTES) - 1):]
            base += len(block)


def open_source(path):
    m = SPLIT_NAME.match(path)
    if m:
        names = chunk_names(m.group(1))
        if path not in names:
            raise ZimError("a chunk of a split archive, but %saa, ..., is not "
                           "a set of chunks that holds it" % m.group(1))
        return FilesSource(names)
    with open(path, "rb") as f:
        first = f.read(len(MULTI_BEGIN))
    if first.startswith(MAGIC_BYTES):
        return FilesSource([path])
    if first == MULTI_BEGIN:
        with open(path, "rb") as f:
            data = f.read()
        if not data.endswith(MULTI_END):
            raise ZimError("starts with %s but does not end with %s"
                           % (MULTI_BEGIN.decode(), MULTI_END.decode()))
        body = data[len(MULTI_BEGIN):len(data) - len(MULTI_END)]
        return BytesSource(b"".join(body.split(MULTI_SEP)))
    start = find_magic(path)
    if start is None:
        raise ZimError("no ZIM magic number (%d) in the file" % MAGIC)
    return FilesSource([path], start)


# ---------------------------------------------------------------- archive

def u16(b, o):
    return struct.unpack_from("<H", b, o)[0]


def u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def u64(b, o):
    return struct.unpack_from("<Q", b, o)[0]


class Entry:
    __slots__ = ("index", "mime", "namespace", "path", "title", "target",
                 "cluster", "blob")


class Archive:
    def __init__(self, src):
        self.src = src
        if src.size < HEADER.size:
            raise ZimError("the archive (%d bytes) is smaller than the header "
                           "(%d bytes)" % (src.size, HEADER.size))
        values = HEADER.unpack(src.read_exact(0, HEADER.size, "the header"))
        self.header = dict(zip(HEADER_FIELDS, values))
        if self.header["magicNumber"] != MAGIC:
            raise ZimError("the magic number is %d, not %d"
                           % (self.header["magicNumber"], MAGIC))
        self._mimes = None
        self._path_ptrs = None
        self._cluster_ptrs = None

    def h(self, name):
        return self.header[name]

    # The checksum: "pointer to the md5checksum of this archive without the
    # checksum itself. This points always 16 bytes before the end of the
    # archive."
    def checksum(self):
        pos = self.h("checksumPos")
        if pos < HEADER.size or pos + 16 > self.src.size:
            raise ZimError("checksumPos %d is out of the archive (size %d)"
                           % (pos, self.src.size))
        stored = self.src.read_exact(pos, 16, "the checksum")
        md5 = hashlib.md5()
        off = 0
        while off < pos:
            n = min(BLOCK, pos - off)
            md5.update(self.src.read_exact(off, n, "the archive"))
            off += n
        return stored, md5.digest()

    def check_version(self):
        major = self.h("majorVersion")
        if major not in (5, 6):
            raise ZimError("majorVersion %d: this reader knows 5 and 6" % major)

    def cstring(self, off, what):
        """A zero-terminated string at off, without the zero."""
        out = []
        while True:
            if off >= self.src.size:
                raise ZimError("%s has no end (zero byte) in the archive" % what)
            block = self.src.read_at(off, min(256, self.src.size - off))
            if not block:
                raise ZimError("%s: short read" % what)
            i = block.find(b"\0")
            if i >= 0:
                out.append(block[:i])
                return b"".join(out), off + i + 1
            out.append(block)
            off += len(block)

    def mimes(self):
        if self._mimes is None:
            off = self.h("mimeListPos")
            if off < HEADER.size:
                raise ZimError("mimeListPos %d is inside the header (%d bytes)"
                               % (off, HEADER.size))
            mimes = []
            while True:
                s, off = self.cstring(off, "the MIME type list")
                if s == b"":
                    break
                mimes.append(s)
            self._mimes = mimes
        return self._mimes

    def pointer_list(self, pos, count, what):
        data = self.src.read_exact(pos, 8 * count, what)
        return struct.unpack("<%dQ" % count, data)

    def path_ptrs(self):
        if self._path_ptrs is None:
            self._path_ptrs = self.pointer_list(
                self.h("pathPtrPos"), self.h("entryCount"),
                "the path pointer list")
        return self._path_ptrs

    def cluster_ptrs(self):
        if self._cluster_ptrs is None:
            self._cluster_ptrs = self.pointer_list(
                self.h("clusterPtrPos"), self.h("clusterCount"),
                "the cluster pointer list")
        return self._cluster_ptrs

    def entry(self, index):
        off = self.path_ptrs()[index]
        what = "the directory entry %d" % index
        fixed = self.src.read_exact(off, 8, what)
        e = Entry()
        e.index = index
        e.mime = u16(fixed, 0)
        param_len = fixed[2]
        e.namespace = fixed[3:4]
        e.target = e.cluster = e.blob = None
        if e.mime in DEPRECATED:
            # The specification gives no layout after the namespace for these
            # entries, and says: "ignore the whole dirent".
            e.path = e.title = b""
            return e
        if e.mime == REDIRECT:
            e.target = u32(self.src.read_exact(off + 8, 4, what), 0)
            if e.target >= self.h("entryCount"):
                raise ZimError("%s: redirect index %d, but entryCount is %d"
                               % (what, e.target, self.h("entryCount")))
            pos = off + 12
        else:
            if e.mime >= len(self.mimes()):
                raise ZimError("%s: MIME type %d, but the MIME type list has "
                               "%d types" % (what, e.mime, len(self.mimes())))
            rest = self.src.read_exact(off + 8, 8, what)
            e.cluster, e.blob = u32(rest, 0), u32(rest, 4)
            if e.cluster >= self.h("clusterCount"):
                raise ZimError("%s: cluster %d, but clusterCount is %d"
                               % (what, e.cluster, self.h("clusterCount")))
            pos = off + 16
        e.path, pos = self.cstring(pos, what + ": the path")
        e.title, pos = self.cstring(pos, what + ": the title")
        self.src.read_exact(pos, param_len, what + ": the parameter")
        if e.title == b"":
            e.title = e.path
        return e

    def entries(self):
        """Each entry, in the order of the path list. It checks that the
        order is by "<namespace><path>", as the specification says."""
        self.check_version()
        last = None
        for i in range(self.h("entryCount")):
            e = self.entry(i)
            if e.mime not in DEPRECATED:
                key = e.namespace + e.path
                if last is not None and key <= last:
                    raise ZimError("the path list is not in order at entry %d"
                                   % i)
                last = key
            yield e

    # -- clusters

    def cluster_end(self, start):
        """The end of the bytes of the cluster that starts at start: the next
        cluster, the checksum, or the end of the archive."""
        ends = [p for p in self.cluster_ptrs() if p > start]
        pos = self.h("checksumPos")
        if pos > start:
            ends.append(pos)
        ends.append(self.src.size)
        return min(ends)

    def cluster(self, number):
        """The blobs of a cluster: a list of bytes objects."""
        what = "the cluster %d" % number
        start = self.cluster_ptrs()[number]
        end = self.cluster_end(start)
        info = self.src.read_exact(start, 1, what)[0]
        raw = self.src.read_exact(start + 1, end - start - 1, what)
        compression = info & 0x0F
        extended = bool(info & 0x10)
        if extended and self.h("majorVersion") != 6:
            raise ZimError("%s is extended, but majorVersion is %d"
                           % (what, self.h("majorVersion")))
        if compression in (0, 1):
            data = raw
        elif compression == 4:
            data = unxz(raw, what)
        elif compression == 5:
            data = unzstd(raw, what)
        else:
            raise ZimError("%s: compression %d is not 0, 1, 4, or 5"
                           % (what, compression))
        size = 8 if extended else 4
        fmt = "<Q" if extended else "<I"
        if len(data) < size:
            raise ZimError("%s: no blob offset" % what)
        first = struct.unpack_from(fmt, data, 0)[0]
        if first < size or first % size != 0:
            raise ZimError("%s: the first blob offset %d is not a nonzero "
                           "multiple of %d" % (what, first, size))
        if first > len(data):
            raise ZimError("%s: the first blob offset %d is after the end of "
                           "the data (%d bytes)" % (what, first, len(data)))
        count = first // size
        offsets = struct.unpack_from("<%d%s" % (count, fmt[1]), data, 0)
        for a, b in zip(offsets, offsets[1:]):
            if b < a:
                raise ZimError("%s: the blob offsets are not in order" % what)
        if offsets[-1] > len(data):
            raise ZimError("%s: the last blob offset %d is after the end of "
                           "the data (%d bytes)"
                           % (what, offsets[-1], len(data)))
        return [data[a:b] for a, b in zip(offsets, offsets[1:])]


def unxz(raw, what):
    d = lzma.LZMADecompressor(format=lzma.FORMAT_XZ)
    try:
        data = d.decompress(raw)
    except lzma.LZMAError as exc:
        raise ZimError("%s: XZ: %s" % (what, exc))
    if not d.eof:
        raise ZimError("%s: the XZ stream has no end" % what)
    return data


class _InBuffer(ctypes.Structure):
    _fields_ = [("src", ctypes.c_void_p), ("size", ctypes.c_size_t),
                ("pos", ctypes.c_size_t)]


class _OutBuffer(ctypes.Structure):
    _fields_ = [("dst", ctypes.c_void_p), ("size", ctypes.c_size_t),
                ("pos", ctypes.c_size_t)]


_zstd = None


def zstd_lib():
    global _zstd
    if _zstd is None:
        try:
            lib = ctypes.CDLL("libzstd.so.1")
        except OSError as exc:
            raise ZimError("cannot load libzstd.so.1: %s" % exc)
        lib.ZSTD_createDStream.restype = ctypes.c_void_p
        lib.ZSTD_createDStream.argtypes = []
        lib.ZSTD_freeDStream.restype = ctypes.c_size_t
        lib.ZSTD_freeDStream.argtypes = [ctypes.c_void_p]
        lib.ZSTD_initDStream.restype = ctypes.c_size_t
        lib.ZSTD_initDStream.argtypes = [ctypes.c_void_p]
        lib.ZSTD_decompressStream.restype = ctypes.c_size_t
        lib.ZSTD_decompressStream.argtypes = [
            ctypes.c_void_p, ctypes.POINTER(_OutBuffer),
            ctypes.POINTER(_InBuffer)]
        lib.ZSTD_isError.restype = ctypes.c_uint
        lib.ZSTD_isError.argtypes = [ctypes.c_size_t]
        lib.ZSTD_getErrorName.restype = ctypes.c_char_p
        lib.ZSTD_getErrorName.argtypes = [ctypes.c_size_t]
        _zstd = lib
    return _zstd


def unzstd(raw, what):
    """Decompresses one Zstandard frame from the start of raw."""
    lib = zstd_lib()
    stream = lib.ZSTD_createDStream()
    if not stream:
        raise ZimError("%s: ZSTD_createDStream failed" % what)
    try:
        ret = lib.ZSTD_initDStream(stream)
        if lib.ZSTD_isError(ret):
            raise ZimError("%s: zstd: %s"
                           % (what, lib.ZSTD_getErrorName(ret).decode()))
        src = ctypes.create_string_buffer(raw, len(raw))
        inb = _InBuffer(ctypes.cast(src, ctypes.c_void_p), len(raw), 0)
        out = ctypes.create_string_buffer(BLOCK)
        parts = []
        while True:
            outb = _OutBuffer(ctypes.cast(out, ctypes.c_void_p), BLOCK, 0)
            ret = lib.ZSTD_decompressStream(stream, ctypes.byref(outb),
                                            ctypes.byref(inb))
            if lib.ZSTD_isError(ret):
                raise ZimError("%s: zstd: %s"
                               % (what, lib.ZSTD_getErrorName(ret).decode()))
            parts.append(out.raw[:outb.pos])
            if ret == 0:
                return b"".join(parts)
            if inb.pos == inb.size and outb.pos < outb.size:
                raise ZimError("%s: the Zstandard frame has no end" % what)
    finally:
        lib.ZSTD_freeDStream(stream)


# ---------------------------------------------------------------- output

_ESCAPE = {b: b"\\x%02x" % b for b in list(range(0x20)) + [0x5C, 0x7F]}


def esc(data):
    if not any(b in _ESCAPE for b in data):
        return data
    return b"".join(_ESCAPE.get(b, bytes((b,))) for b in data)


def cmd_info(zim, out):
    for name in HEADER_FIELDS:
        value = zim.h(name)
        if name == "uuid":
            value = value.hex()
        out.write(b"%s %s\n" % (name.encode(), str(value).encode()))
    stored, computed = zim.checksum()
    if stored != computed:
        out.write(b"checksum differs %s %s\n"
                  % (stored.hex().encode(), computed.hex().encode()))
        out.flush()
        raise ZimError("the MD5 of the archive is %s, the checksum in the "
                       "archive is %s" % (computed.hex(), stored.hex()))
    out.write(b"checksum equal %s\n" % computed.hex().encode())


def cmd_list(zim, out):
    for e in zim.entries():
        if e.mime in DEPRECATED:
            kind = b"deprecated %#06x" % e.mime
        elif e.mime == REDIRECT:
            kind = b"-> %d" % e.target
        else:
            kind = esc(zim.mimes()[e.mime])
        out.write(b"%d\t%s\t%s\t%s\t%s\n" % (
            e.index, esc(e.namespace), esc(e.path), esc(e.title), kind))


def cmd_dump(zim, out):
    content = [e for e in zim.entries()
               if e.mime != REDIRECT and e.mime not in DEPRECATED]
    # Read each cluster one time: take the entries by cluster, and write the
    # lines in the order of the path list.
    number, blobs = None, None
    results = {}
    for e in sorted(content, key=lambda e: (e.cluster, e.blob)):
        if e.cluster != number:
            number, blobs = e.cluster, zim.cluster(e.cluster)
        if e.blob >= len(blobs):
            raise ZimError("the directory entry %d: blob %d, but the cluster "
                           "%d has %d blobs"
                           % (e.index, e.blob, e.cluster, len(blobs)))
        blob = blobs[e.blob]
        results[e.index] = (len(blob), hashlib.sha256(blob).hexdigest())
    for e in content:
        size, sha = results[e.index]
        out.write(b"%s\t%s\t%d\t%s\n"
                  % (esc(e.namespace), esc(e.path), size, sha.encode()))


COMMANDS = {"info": cmd_info, "list": cmd_list, "dump": cmd_dump}


def main(argv):
    if len(argv) != 3 or argv[1] not in COMMANDS:
        sys.stderr.write("usage: zimref.py info|list|dump <file>\n")
        return 1
    path = argv[2]
    out = sys.stdout.buffer
    src = None
    try:
        src = open_source(path)
        COMMANDS[argv[1]](Archive(src), out)
        out.flush()
    except (ZimError, OSError, MemoryError) as exc:
        out.flush()
        msg = str(exc).replace("\n", " ")
        sys.stderr.write("zimref: %s: %s\n" % (path, msg))
        return 2
    finally:
        if src is not None:
            src.close()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
