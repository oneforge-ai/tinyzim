"""The part of tests/check-shared.py for each
function of include/tinyzim.h on the main of 2026-12-22, and tz_abi_version.

For each valid file of data/files.txt it compares:
  * each entry (tz_entry, tz_mime) with "zimref.py list";
  * the size and the sha256 of each content (tz_content_alloc, and
    tz_content into a buffer of the caller) with "zimref.py dump";
  * the size and the sha256 of each blob of the cluster reader
    (tz_cluster_open, tz_cluster_next, tz_cluster_close) with "zimref.py
    dump", for each content entry;
  * the header (tz_header) and the checksum (tz_checksum) with "zimref.py
    info";
  * tz_find_path for the path of each entry, the title pointer list
    (tz_title_list, tz_title_index, tz_find_title_prefix), and
    tz_find_article_prefix.
A later issue adds a new part tests/shared_<name>.py for its functions; it
can use the ctypes copies of this part ("from shared_core import
EntryInfo").
"""
import ctypes
import hashlib
from ctypes import (POINTER, byref, c_char, c_char_p, c_int, c_size_t,
                    c_uint8, c_uint16, c_uint32, c_uint64, c_void_p)


class HeaderFields(ctypes.Structure):
    _fields_ = [
        ("magic_number", c_uint32),
        ("major_version", c_uint16),
        ("minor_version", c_uint16),
        ("uuid", c_uint8 * 16),
        ("entry_count", c_uint32),
        ("cluster_count", c_uint32),
        ("path_ptr_pos", c_uint64),
        ("title_ptr_pos", c_uint64),
        ("cluster_ptr_pos", c_uint64),
        ("mime_list_pos", c_uint64),
        ("main_page", c_uint32),
        ("layout_page", c_uint32),
        ("checksum_pos", c_uint64),
    ]


class EntryInfo(ctypes.Structure):
    _fields_ = [
        ("index", c_uint32),
        ("kind", c_int),
        ("mime_field", c_uint16),
        ("ns", c_char),
        ("redirect_index", c_uint32),
        ("cluster_number", c_uint32),
        ("blob_number", c_uint32),
        ("path", c_void_p),
        ("path_len", c_uint32),
        ("title", c_void_p),
        ("title_len", c_uint32),
    ]


class BlobPart(ctypes.Structure):
    _fields_ = [
        ("blob", c_uint64),
        ("blob_size", c_uint64),
        ("offset", c_uint64),
        ("length", c_size_t),
        ("end", c_int),
    ]


# The names of "zimref.py info" for the fields of tz_header_fields.
INFO_NAMES = [
    ("magicNumber", "magic_number"), ("majorVersion", "major_version"),
    ("minorVersion", "minor_version"), ("uuid", "uuid"),
    ("entryCount", "entry_count"), ("clusterCount", "cluster_count"),
    ("pathPtrPos", "path_ptr_pos"), ("titlePtrPos", "title_ptr_pos"),
    ("clusterPtrPos", "cluster_ptr_pos"), ("mimeListPos", "mime_list_pos"),
    ("mainPage", "main_page"), ("layoutPage", "layout_page"),
    ("checksumPos", "checksum_pos"),
]

ESCAPE = {b: b"\\x%02x" % b for b in list(range(0x20)) + [0x5C, 0x7F]}


def esc(data):
    """The escapes of zimref.py."""
    return b"".join(ESCAPE.get(b, bytes((b,))) for b in data)


class Lib:
    """The functions of this part, declared with t.fn."""

    def __init__(self, t):
        t.struct(HeaderFields, "tz_header_fields")
        t.struct(EntryInfo, "tz_entry_info")
        t.struct(BlobPart, "tz_blob_part")
        u32p = POINTER(c_uint32)
        f = t.fn
        self.abi_version = f("tz_abi_version", c_uint32, [])
        self.open = f("tz_open", c_int, [c_char_p, POINTER(c_void_p)])
        self.close = f("tz_close", None, [c_void_p])
        self.header = f("tz_header", POINTER(HeaderFields), [c_void_p])
        self.archive_size = f("tz_archive_size", c_uint64, [c_void_p])
        self.mime_count = f("tz_mime_count", c_uint32, [c_void_p])
        self.mime = f("tz_mime", c_int, [c_void_p, c_uint32, POINTER(c_char_p)])
        self.entry_count = f("tz_entry_count", c_uint32, [c_void_p])
        self.entry = f("tz_entry", c_int, [c_void_p, c_uint32, POINTER(EntryInfo)])
        self.entry_free = f("tz_entry_free", None, [POINTER(EntryInfo)])
        self.find_path = f("tz_find_path", c_int, [c_void_p, c_char, c_char_p, u32p])
        self.find_title_prefix = f("tz_find_title_prefix", c_int,
                                   [c_void_p, c_char, c_char_p, u32p])
        self.title_index = f("tz_title_index", c_int, [c_void_p, c_uint32, u32p])
        self.title_list = f("tz_title_list", c_int, [c_void_p])
        self.find_article_prefix = f("tz_find_article_prefix", c_int,
                                     [c_void_p, c_char_p, u32p])
        self.checksum = f("tz_checksum", c_int,
                          [c_void_p, POINTER(c_uint8), POINTER(c_uint8)])
        self.content = f("tz_content", c_int,
                         [c_void_p, c_uint32, c_void_p, c_size_t, POINTER(c_uint64)])
        self.content_alloc = f("tz_content_alloc", c_int,
                               [c_void_p, c_uint32, POINTER(c_void_p), POINTER(c_size_t)])
        self.content_free = f("tz_content_free", None, [c_void_p])
        self.cluster_open = f("tz_cluster_open", c_int,
                              [c_void_p, c_uint32, POINTER(c_void_p)])
        self.cluster_next = f("tz_cluster_next", c_int,
                              [c_void_p, c_void_p, c_size_t, POINTER(BlobPart)])
        self.cluster_close = f("tz_cluster_close", c_int, [c_void_p])
        self.strerror = f("tz_strerror", c_char_p, [c_int])


def entry(lib, a, index):
    """(err, a dict of the entry) of tz_entry; it frees the entry."""
    e = EntryInfo()
    err = lib.entry(a, index, byref(e))
    if err != 0:
        return err, None
    d = {
        "index": e.index, "kind": e.kind, "mime_field": e.mime_field,
        "ns": e.ns, "redirect_index": e.redirect_index,
        "cluster": e.cluster_number, "blob": e.blob_number,
        "path": ctypes.string_at(e.path, e.path_len),
        "title": ctypes.string_at(e.title, e.title_len),
    }
    lib.entry_free(byref(e))
    return 0, d


def check_file(t, lib, rel, path):
    K = t.const
    a = c_void_p()
    err = lib.open(path.encode(), byref(a))
    if err != K["TZ_OK"] or not a.value:
        t.fail("%s: tz_open: %s" % (rel, lib.strerror(err).decode()))
        return
    try:
        check_archive(t, lib, K, rel, path, a)
    finally:
        lib.close(a)


def check_archive(t, lib, K, rel, path, a):
    fails = t.fails
    # The header and the checksum, with "zimref.py info".
    info = t.zimref("info", path)
    if info is None:
        return
    info = dict(line.decode().split(" ", 1) for line in info)
    h = lib.header(a).contents
    for ref_name, c_name in INFO_NAMES:
        value = getattr(h, c_name)
        value = bytes(value).hex() if c_name == "uuid" else str(value)
        if value != info.get(ref_name):
            t.fail("%s: tz_header %s is %s; zimref.py info: %s"
                   % (rel, c_name, value, info.get(ref_name)))
    if lib.archive_size(a) < h.checksum_pos + 16:
        t.fail("%s: tz_archive_size %d is less than checksumPos + 16"
               % (rel, lib.archive_size(a)))
    stored, computed = (c_uint8 * 16)(), (c_uint8 * 16)()
    err = lib.checksum(a, stored, computed)
    md5 = bytes(computed).hex()
    if err != K["TZ_OK"] or bytes(stored) != bytes(computed) \
            or info.get("checksum") != "equal " + md5:
        t.fail("%s: tz_checksum: %s, stored %s, computed %s; zimref.py info: "
               "%s" % (rel, lib.strerror(err).decode(), bytes(stored).hex(),
                       md5, info.get("checksum")))

    # The MIME type list.
    mimes = []
    for i in range(lib.mime_count(a)):
        m = c_char_p()
        err = lib.mime(a, i, byref(m))
        if err != K["TZ_OK"]:
            t.fail("%s: tz_mime %d: %s" % (rel, i, lib.strerror(err).decode()))
            return
        mimes.append(m.value)
    m = c_char_p()
    err = lib.mime(a, len(mimes), byref(m))
    if err != K["TZ_ERR_RANGE"]:
        t.fail("%s: tz_mime %d (the count): %s, expected TZ_ERR_RANGE"
               % (rel, len(mimes), lib.strerror(err).decode()))

    # The entries, with "zimref.py list".
    ref = t.zimref("list", path)
    if ref is None:
        return
    count = lib.entry_count(a)
    entries, lines = [], []
    for i in range(count):
        err, e = entry(lib, a, i)
        if err != K["TZ_OK"]:
            t.fail("%s: tz_entry %d: %s" % (rel, i, lib.strerror(err).decode()))
            return
        if e["kind"] == K["TZ_ENTRY_REDIRECT"]:
            kind = b"-> %d" % e["redirect_index"]
        elif e["kind"] == K["TZ_ENTRY_DEPRECATED"]:
            kind = b"deprecated %#06x" % e["mime_field"]
        else:
            kind = esc(mimes[e["mime_field"]])
        lines.append(b"%d\t%s\t%s\t%s\t%s" % (e["index"], esc(e["ns"]),
                                              esc(e["path"]), esc(e["title"]),
                                              kind))
        entries.append(e)
    if lines != ref:
        diff = [(x, y) for x, y in zip(lines, ref) if x != y][:3]
        t.fail("%s: tz_entry: %d lines, zimref.py list: %d lines; first "
               "differences: %s" % (rel, len(lines), len(ref), diff))
        return
    n_entries = len(lines)

    # tz_find_path for the path of each entry that is not deprecated.
    index = c_uint32()
    for e in entries:
        if e["kind"] == K["TZ_ENTRY_DEPRECATED"]:
            continue
        err = lib.find_path(a, e["ns"], e["path"], byref(index))
        if err != K["TZ_OK"] or index.value != e["index"]:
            t.fail("%s: tz_find_path %r %r: %s, index %d, expected %d"
                   % (rel, e["ns"], e["path"], lib.strerror(err).decode(),
                      index.value, e["index"]))
            break
    err = lib.find_path(a, b"C", b"\x7fno such path", byref(index))
    if err != K["TZ_ERR_NOT_FOUND"]:
        t.fail("%s: tz_find_path of an absent path: %s"
               % (rel, lib.strerror(err).decode()))

    # The title pointer list.
    state = lib.title_list(a)
    if state == K["TZ_OK"]:
        order = []
        for pos in range(count):
            err = lib.title_index(a, pos, byref(index))
            if err != K["TZ_OK"]:
                t.fail("%s: tz_title_index %d: %s"
                       % (rel, pos, lib.strerror(err).decode()))
                break
            order.append(index.value)
        keys = [entries[i]["ns"] + entries[i]["title"] for i in order]
        if sorted(order) != list(range(count)) or keys != sorted(keys):
            t.fail("%s: tz_title_index does not give each entry, in the "
                   "order of the titles" % rel)
        for e in entries:
            if e["kind"] == K["TZ_ENTRY_DEPRECATED"]:
                continue
            err = lib.find_title_prefix(a, e["ns"], e["title"], byref(index))
            got = entries[index.value] if err == K["TZ_OK"] else None
            if got is None or (got["ns"], got["title"]) != (e["ns"], e["title"]):
                t.fail("%s: tz_find_title_prefix %r %r: %s"
                       % (rel, e["ns"], e["title"], lib.strerror(err).decode()))
                break
        titles = "%d titles" % count
    elif state in (K["TZ_ERR_NO_TITLE_LIST"], K["TZ_ERR_RANGE"]):
        err = lib.find_title_prefix(a, b"C", b"", byref(index))
        err2 = lib.title_index(a, 0, byref(index))
        if err != K["TZ_ERR_NO_TITLE_LIST"] or err2 != K["TZ_ERR_NO_TITLE_LIST"]:
            t.fail("%s: no title list, but tz_find_title_prefix gives %s and "
                   "tz_title_index gives %s" % (rel, lib.strerror(err).decode(),
                                                lib.strerror(err2).decode()))
        titles = "no title list"
    else:
        t.fail("%s: tz_title_list: %s" % (rel, lib.strerror(state).decode()))
        titles = "?"

    # The listing of articles.
    has_listing = any(e["ns"] == b"X" and e["path"] == b"listing/titleOrdered/v1"
                      for e in entries)
    err = lib.find_article_prefix(a, b"", byref(index))
    if has_listing:
        if err != K["TZ_OK"] or entries[index.value]["ns"] != b"C":
            t.fail("%s: tz_find_article_prefix \"\": %s"
                   % (rel, lib.strerror(err).decode()))
    elif err != K["TZ_ERR_NO_ARTICLE_LIST"]:
        t.fail("%s: tz_find_article_prefix with no listing: %s"
               % (rel, lib.strerror(err).decode()))

    # The content, with "zimref.py dump".
    ref = t.zimref("dump", path)
    if ref is None:
        return
    lines = []
    blobs = {}
    data = c_void_p()
    size = c_size_t()
    got = c_uint64()
    for e in entries:
        if e["kind"] != K["TZ_ENTRY_CONTENT"]:
            continue
        i = e["index"]
        err = lib.content_alloc(a, i, byref(data), byref(size))
        if err != K["TZ_OK"]:
            t.fail("%s: tz_content_alloc %d: %s"
                   % (rel, i, lib.strerror(err).decode()))
            return
        body = ctypes.string_at(data, size.value)
        lib.content_free(data)
        sha = hashlib.sha256(body).hexdigest()
        lines.append(b"%s\t%s\t%d\t%s" % (esc(e["ns"]), esc(e["path"]),
                                          len(body), sha.encode()))
        blobs[(e["cluster"], e["blob"])] = (len(body), sha)
        # tz_content: first the size with no buffer, then into a buffer.
        err = lib.content(a, i, None, 0, byref(got))
        want = K["TZ_OK"] if len(body) == 0 else K["TZ_ERR_BUFFER"]
        if err != want or got.value != len(body):
            t.fail("%s: tz_content %d with no buffer: %s, size %d, expected %d"
                   % (rel, i, lib.strerror(err).decode(), got.value, len(body)))
            continue
        buf = ctypes.create_string_buffer(max(len(body), 1))
        err = lib.content(a, i, buf, len(body), byref(got))
        if err != K["TZ_OK"] or buf.raw[:len(body)] != body:
            t.fail("%s: tz_content %d into a buffer: %s"
                   % (rel, i, lib.strerror(err).decode()))
    if lines != ref:
        diff = [(x, y) for x, y in zip(lines, ref) if x != y][:3]
        t.fail("%s: tz_content_alloc: %d lines, zimref.py dump: %d lines; "
               "first differences: %s" % (rel, len(lines), len(ref), diff))
        return
    n_contents = len(lines)

    # The cluster reader: each blob of each cluster.
    buf = ctypes.create_string_buffer(65536)
    part = BlobPart()
    seen = 0
    for c in range(h.cluster_count):
        reader = c_void_p()
        err = lib.cluster_open(a, c, byref(reader))
        if err != K["TZ_OK"]:
            t.fail("%s: tz_cluster_open %d: %s"
                   % (rel, c, lib.strerror(err).decode()))
            return
        sha, n, blob = None, 0, None
        while True:
            err = lib.cluster_next(reader, buf, len(buf), byref(part))
            if err != K["TZ_OK"]:
                t.fail("%s: tz_cluster_next of cluster %d: %s"
                       % (rel, c, lib.strerror(err).decode()))
                break
            if part.end or part.offset == 0:
                if blob is not None and (c, blob) in blobs:
                    seen += 1
                    if blobs[(c, blob)] != (n, sha.hexdigest()):
                        t.fail("%s: the cluster reader: blob %d of cluster %d "
                               "differs from tz_content_alloc" % (rel, blob, c))
                if part.end:
                    break
                sha, n, blob = hashlib.sha256(), 0, part.blob
            sha.update(buf.raw[:part.length])
            n += part.length
        if lib.cluster_close(reader) != K["TZ_OK"]:
            t.fail("%s: tz_cluster_close %d" % (rel, c))
    if seen != len(blobs):
        t.fail("%s: the cluster reader gave %d of the %d blobs of the content "
               "entries" % (rel, seen, len(blobs)))

    if t.fails == fails:
        t.note("%s: %d entries equal to zimref.py list, %d contents equal to "
               "zimref.py dump (tz_content_alloc, tz_content, and the cluster "
               "reader), %s" % (rel, n_entries, n_contents, titles))


def run(t):
    lib = Lib(t)
    K = t.const
    if lib.abi_version() != K["TZ_ABI_VERSION"]:
        t.fail("tz_abi_version() is %d; TZ_ABI_VERSION of the header is %d"
               % (lib.abi_version(), K["TZ_ABI_VERSION"]))
    errors = [n for n in t.header.enums["tz_error"]]
    texts = [lib.strerror(K[n]) for n in errors]
    if not all(texts) or len(set(texts)) != len(texts):
        t.fail("tz_strerror does not give a different text for each of the "
               "%d codes of tz_error" % len(errors))
    a = c_void_p(1)
    err = lib.open(b"/nonexistent/tinyzim/no.zim", byref(a))
    if err != K["TZ_ERR_IO"] or a.value:
        t.fail("tz_open of an absent file: %s, handle %r"
               % (lib.strerror(err).decode(), a.value))
    lib.close(None)
    for rel, path in t.valid_files():
        check_file(t, lib, rel, path)
