import ctypes
from ctypes import (
    POINTER,
    c_char,
    c_char_p,
    c_int,
    c_size_t,
    c_ssize_t,
    c_uint8,
    c_uint16,
    c_uint32,
    c_uint64,
    c_void_p,
    py_object,
)
from pathlib import Path

ABI_VERSION = 1

OK = 0
ERR_IO = 2
ERR_NOMEM = 3
ERR_FORMAT = 4
ERR_NOT_FOUND = 7
ERR_BUFFER = 10

KIND_REDIRECT = 1
KIND_DEPRECATED = 2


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


SIGNATURES = {
    "tz_open": (c_int, [c_char_p, POINTER(c_void_p)]),
    "tz_close": (None, [c_void_p]),
    "tz_header": (POINTER(HeaderFields), [c_void_p]),
    "tz_archive_size": (c_uint64, [c_void_p]),
    "tz_mime": (c_int, [c_void_p, c_uint32, POINTER(c_char_p)]),
    "tz_entry": (c_int, [c_void_p, c_uint32, POINTER(EntryInfo)]),
    "tz_entry_free": (None, [POINTER(EntryInfo)]),
    "tz_find_path": (c_int, [c_void_p, c_char, c_char_p, POINTER(c_uint32)]),
    "tz_find_title_prefix": (
        c_int,
        [c_void_p, c_char, c_char_p, POINTER(c_uint32)],
    ),
    "tz_find_article_prefix": (c_int, [c_void_p, c_char_p, POINTER(c_uint32)]),
    "tz_checksum": (c_int, [c_void_p, POINTER(c_uint8), POINTER(c_uint8)]),
    "tz_content": (
        c_int,
        [c_void_p, c_uint32, c_void_p, c_size_t, POINTER(c_uint64)],
    ),
    "tz_content_alloc": (
        c_int,
        [c_void_p, c_uint32, POINTER(c_void_p), POINTER(c_size_t)],
    ),
    "tz_content_free": (None, [c_void_p]),
    "tz_cluster_open": (c_int, [c_void_p, c_uint32, POINTER(c_void_p)]),
    "tz_cluster_next": (
        c_int,
        [c_void_p, c_void_p, c_size_t, POINTER(BlobPart)],
    ),
    "tz_cluster_close": (c_int, [c_void_p]),
    "tz_strerror": (c_char_p, [c_int]),
}


copy_bytes = ctypes.PYFUNCTYPE(py_object, c_void_p, c_ssize_t)(
    ("PyBytes_FromStringAndSize", ctypes.pythonapi)
)


def load(path):
    try:
        loaded = ctypes.CDLL(str(path))
    except OSError as error:
        raise ImportError(f"cannot load the C library of tinyzim: {error}") from error
    loaded.tz_abi_version.restype = c_uint32
    loaded.tz_abi_version.argtypes = []
    found = loaded.tz_abi_version()
    if found != ABI_VERSION:
        raise ImportError(
            f"{path} has the ABI version {found}, "
            f"and this module needs the version {ABI_VERSION}"
        )
    for name, (restype, argtypes) in SIGNATURES.items():
        function = getattr(loaded, name)
        function.restype = restype
        function.argtypes = argtypes
    return loaded


library = load(Path(__file__).with_name("_libtinyzim.so"))
