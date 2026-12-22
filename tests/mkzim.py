"""Makes small ZIM archives for the tests, with a correct MD5.

It is a module: tests/check-defects.py imports it. It needs the Python
standard library only, and ctypes to the system libzstd.so.1 (as
ref/zimref.py). The layout: the header, the MIME type list, the directory
entries, the path pointer list, the title pointer list, the cluster pointer
list, the clusters, and the MD5.
"""
import ctypes
import hashlib
import lzma
import struct

NO_PAGE = 0xFFFFFFFF
NO_TITLE_LIST = 0xFFFFFFFFFFFFFFFF
NONE, XZ, ZSTD = 1, 4, 5

# The numbers of ZSTD_cParameter (zstd.h).
ZSTD_C_COMPRESSION_LEVEL, ZSTD_C_CONTENT_SIZE, ZSTD_C_CHECKSUM = 100, 200, 201

_zstd = None


def _zstd_lib():
    global _zstd
    if _zstd is None:
        lib = ctypes.CDLL("libzstd.so.1")
        size, ptr = ctypes.c_size_t, ctypes.c_void_p
        lib.ZSTD_createCCtx.restype = ptr
        lib.ZSTD_createCCtx.argtypes = []
        lib.ZSTD_freeCCtx.argtypes = [ptr]
        lib.ZSTD_compressBound.restype = size
        lib.ZSTD_compressBound.argtypes = [size]
        lib.ZSTD_CCtx_setParameter.restype = size
        lib.ZSTD_CCtx_setParameter.argtypes = [ptr, ctypes.c_int, ctypes.c_int]
        lib.ZSTD_compress2.restype = size
        lib.ZSTD_compress2.argtypes = [ptr, ptr, size, ctypes.c_char_p, size]
        lib.ZSTD_isError.restype = ctypes.c_uint
        lib.ZSTD_isError.argtypes = [size]
        _zstd = lib
    return _zstd


def zstd(raw):
    """One Zstandard frame with a checksum, and with no content size (as
    "zstd --check" writes it for a pipe)."""
    lib = _zstd_lib()
    ctx = lib.ZSTD_createCCtx()
    try:
        for name, value in ((ZSTD_C_COMPRESSION_LEVEL, 1),
                            (ZSTD_C_CONTENT_SIZE, 0), (ZSTD_C_CHECKSUM, 1)):
            if lib.ZSTD_isError(lib.ZSTD_CCtx_setParameter(ctx, name, value)):
                raise RuntimeError("ZSTD_CCtx_setParameter %d" % name)
        cap = lib.ZSTD_compressBound(len(raw))
        out = ctypes.create_string_buffer(cap)
        n = lib.ZSTD_compress2(ctx, out, cap, raw, len(raw))
        if lib.ZSTD_isError(n):
            raise RuntimeError("ZSTD_compress2")
        return out.raw[:n]
    finally:
        lib.ZSTD_freeCCtx(ctx)


def compress(kind, raw):
    if kind == XZ:
        return lzma.compress(raw, format=lzma.FORMAT_XZ,
                             check=lzma.CHECK_CRC32, preset=0)
    if kind == ZSTD:
        return zstd(raw)
    return raw


def cluster(blobs, kind=NONE, after=b""):
    """A cluster with 4-byte offsets. after: bytes after the last blob."""
    pos = 4 * (len(blobs) + 1)
    offsets = [pos]
    for b in blobs:
        pos += len(b)
        offsets.append(pos)
    raw = struct.pack("<%dI" % len(offsets), *offsets) + b"".join(blobs)
    return bytes([kind]) + compress(kind, raw + after)


def content(ns, path, title, cluster_number, blob):
    return (struct.pack("<HBcIII", 0, 0, ns, 0, cluster_number, blob)
            + path + b"\0" + title + b"\0")


def deprecated(ns, mime=0xFFFE):
    return struct.pack("<HBcI", mime, 0, ns, 0) + b"\0\0"


def archive(entries, clusters, titles=None, major=6, minor=1, main=NO_PAGE,
            pointers=()):
    """entries: the directory entries, in the order of the path pointer
    list. titles: the title pointer list, or None for no list. pointers:
    more items of the cluster pointer list, after those of clusters."""
    out = bytearray(80) + b"text/html\0\0"
    at = []
    for e in entries:
        at.append(len(out))
        out += e
    path_pos = len(out)
    out += struct.pack("<%dQ" % len(at), *at)
    title_pos = NO_TITLE_LIST
    if titles is not None:
        title_pos = len(out)
        out += struct.pack("<%dI" % len(titles), *titles)
    cluster_pos = len(out)
    where = []
    pos = cluster_pos + 8 * (len(clusters) + len(pointers))
    for c in clusters:
        where.append(pos)
        pos += len(c)
    where += pointers
    out += struct.pack("<%dQ" % len(where), *where) + b"".join(clusters)
    struct.pack_into("<IHH16sIIQQQQIIQ", out, 0, 72173914, major, minor,
                     b"u" * 16, len(entries), len(where), path_pos, title_pos,
                     cluster_pos, 80, main, NO_PAGE, len(out))
    return bytes(out) + hashlib.md5(out).digest()


def new_md5(data):
    """The archive data with the MD5 of its changed bytes at its end."""
    return data[:-16] + hashlib.md5(data[:-16]).digest()
