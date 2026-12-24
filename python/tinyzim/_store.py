import os
from bisect import bisect_left, bisect_right
from ctypes import byref, c_char_p, c_size_t, c_uint8, c_uint32, c_uint64, c_void_p
from ctypes import create_string_buffer
from itertools import count
from threading import RLock
from typing import NamedTuple

from tinyzim._cache import clusters as cluster_cache
from tinyzim._errors import ZimError, check
from tinyzim._files import files_of_archive, read_before_end
from tinyzim._native import (
    ERR_BUFFER,
    ERR_NOT_FOUND,
    KIND_DEPRECATED,
    KIND_REDIRECT,
    BlobPart,
    EntryInfo,
    copy_bytes,
    library,
)

PART_SIZE = 256 * 1024
MEMORY_PER_BLOB = 64
HEADER_SIZE = 80
CHECKSUM_SIZE = 16

_archive_numbers = count()


class Dirent(NamedTuple):
    index: int
    kind: int
    namespace: bytes
    path: bytes
    title: bytes
    mime: int
    target: int
    cluster: int
    blob: int

    @property
    def is_redirect(self):
        return self.kind == KIND_REDIRECT

    @property
    def is_deprecated(self):
        return self.kind == KIND_DEPRECATED


def existing_file(filename):
    first_chunk = filename + b"aa"
    if not os.path.exists(filename) and os.path.exists(first_chunk):
        return first_chunk
    return filename


class Store:
    _handle = None

    def __init__(self, filename):
        name = os.fsencode(filename)
        if b"\0" in name:
            raise ValueError("the file name has a zero byte")
        self._lock = RLock()
        self._number = next(_archive_numbers)
        self._too_large = {}
        handle = c_void_p()
        file = existing_file(name)
        check(library.tz_open(file, byref(handle)), os.fsdecode(name))
        self._handle = handle
        header = library.tz_header(handle).contents
        self.version = (header.major_version, header.minor_version)
        self.uuid = bytes(header.uuid)
        self.entry_count = header.entry_count
        self.main_page = header.main_page
        self.files = files_of_archive(file)
        self.size = library.tz_archive_size(handle)
        self.checksum = self._stored_checksum(header.checksum_pos)

    def __del__(self, close=library.tz_close, forget=cluster_cache.forget_archive):
        handle, self._handle = self._handle, None
        if handle is not None:
            close(handle)
            forget(self._number)

    def dirent(self, index):
        info = EntryInfo()
        with self._lock:
            check(
                library.tz_entry(self._handle, index, byref(info)), f"entry {index}"
            )
        try:
            return Dirent(
                info.index,
                info.kind,
                info.ns,
                copy_bytes(info.path, info.path_len),
                copy_bytes(info.title, info.title_len),
                info.mime_field,
                info.redirect_index,
                info.cluster_number,
                info.blob_number,
            )
        finally:
            library.tz_entry_free(byref(info))

    def find(self, namespace, path):
        if b"\0" in path:
            return None
        index = c_uint32()
        with self._lock:
            code = library.tz_find_path(self._handle, namespace, path, byref(index))
        if code == ERR_NOT_FOUND:
            return None
        check(code, "the search of a path")
        found = self.dirent(index.value)
        return None if found.is_deprecated else found

    def find_title(self, namespace, title):
        return self._first_with_title(title, library.tz_find_title_prefix, namespace)

    def find_article_title(self, title):
        return self._first_with_title(title, library.tz_find_article_prefix)

    def _first_with_title(self, title, search, *namespace):
        index = c_uint32()
        with self._lock:
            code = search(self._handle, *namespace, title, byref(index))
        if code == ERR_NOT_FOUND:
            return None
        check(code, "the search of a title")
        found = self.dirent(index.value)
        return None if found.is_deprecated or found.title != title else found

    def has_correct_checksum(self):
        if not self.checksum:
            return False
        stored = (c_uint8 * CHECKSUM_SIZE)()
        computed = (c_uint8 * CHECKSUM_SIZE)()
        with self._lock:
            check(library.tz_checksum(self._handle, stored, computed), "the checksum")
        return bytes(stored) == bytes(computed)

    def _stored_checksum(self, position):
        distance = self.size - position
        if position < HEADER_SIZE or distance < CHECKSUM_SIZE:
            return b""
        return read_before_end(self.files, distance, CHECKSUM_SIZE)

    def namespace_range(self, namespace):
        indexes = range(self.entry_count)

        def namespace_of(index):
            return self.dirent(index).namespace

        first = bisect_left(indexes, namespace, key=namespace_of)
        end = bisect_right(indexes, namespace, lo=first, key=namespace_of)
        return range(first, end)

    def mime_type(self, dirent):
        mime = c_char_p()
        with self._lock:
            check(
                library.tz_mime(self._handle, dirent.mime, byref(mime)),
                f"the MIME type of entry {dirent.index}",
            )
            return mime.value

    def follow_redirects(self, dirent):
        visited = set()
        while dirent.is_redirect:
            if dirent.index in visited:
                raise ZimError(f"entry {dirent.index}: a loop of redirects")
            visited.add(dirent.index)
            dirent = self.dirent(dirent.target)
        if dirent.is_deprecated:
            raise ZimError(f"entry {dirent.index}: a deprecated entry has no content")
        return dirent

    def content(self, dirent):
        with self._lock:
            kept = self._from_kept_cluster(dirent)
            return self._read_content(dirent) if kept is None else kept

    def content_size(self, dirent):
        with self._lock:
            kept = self._from_kept_cluster(dirent)
            return self._read_content_size(dirent) if kept is None else len(kept)

    def _from_kept_cluster(self, dirent):
        blobs = cluster_cache.get(self._number, dirent.cluster)
        if blobs is None:
            blobs = self._keep_cluster(dirent.cluster)
        if blobs is None:
            return None
        if dirent.blob >= len(blobs):
            raise ZimError(
                f"entry {dirent.index}: cluster {dirent.cluster} "
                f"has no blob {dirent.blob}"
            )
        return blobs[dirent.blob]

    def _keep_cluster(self, number):
        limit = cluster_cache.max_size
        if self._too_large.get(number, 1) > limit:
            return None
        reader = c_void_p()
        subject = f"cluster {number}"
        check(library.tz_cluster_open(self._handle, number, byref(reader)), subject)
        try:
            blobs, size = self._read_blobs(reader, limit, subject)
        finally:
            library.tz_cluster_close(reader)
        if size > limit:
            self._too_large[number] = size
            return None
        cluster_cache.put(self._number, number, blobs, size)
        return blobs

    def _read_blobs(self, reader, limit, subject):
        buffer = create_string_buffer(PART_SIZE)
        view = memoryview(buffer)
        part = BlobPart()
        blobs = []
        pieces = []
        size = 0
        while True:
            check(
                library.tz_cluster_next(reader, buffer, PART_SIZE, byref(part)),
                subject,
            )
            if part.end:
                return blobs, size
            if part.offset == 0:
                size += part.blob_size + MEMORY_PER_BLOB
                if size > limit:
                    return [], size
            pieces.append(view[: part.length].tobytes())
            if part.offset + part.length == part.blob_size:
                blobs.append(b"".join(pieces))
                pieces.clear()

    def _read_content(self, dirent):
        data = c_void_p()
        size = c_size_t()
        check(
            library.tz_content_alloc(
                self._handle, dirent.index, byref(data), byref(size)
            ),
            f"the content of entry {dirent.index}",
        )
        try:
            return copy_bytes(data, size.value)
        finally:
            library.tz_content_free(data)

    def _read_content_size(self, dirent):
        size = c_uint64()
        code = library.tz_content(self._handle, dirent.index, None, 0, byref(size))
        if code != ERR_BUFFER:
            check(code, f"the size of entry {dirent.index}")
        return size.value
