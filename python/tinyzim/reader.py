from operator import index as as_integer
from uuid import UUID

from tinyzim._cache import clusters as cluster_cache
from tinyzim._errors import ZimError, ZimIOError
from tinyzim._order import cluster_order
from tinyzim._store import Store

__all__ = [
    "Archive",
    "Entry",
    "Item",
    "ZimError",
    "ZimIOError",
    "get_cluster_cache_current_size",
    "get_cluster_cache_max_size",
    "set_cluster_cache_max_size",
]

ARTICLE_LIST = b"listing/titleOrdered/v1"
ARTICLE_LIST_ITEM_SIZE = 4
LONGEST_COUNT = 10
FIRST_VERSION_WITH_NEW_NAMESPACES = (6, 1)
OLD_USER_NAMESPACES = (b"A", b"I", b"J", b"-")


def get_cluster_cache_max_size():
    return cluster_cache.max_size


def get_cluster_cache_current_size():
    return cluster_cache.size


def set_cluster_cache_max_size(size_in_bytes):
    cluster_cache.max_size = as_integer(size_in_bytes)


def _to_text(data):
    return data.decode("utf-8", "surrogateescape")


def _to_bytes(text):
    try:
        return text.encode("utf-8", "surrogateescape")
    except UnicodeEncodeError:
        return None


def _has_new_namespaces(store):
    return store.version >= FIRST_VERSION_WITH_NEW_NAMESPACES


def _public_path(store, dirent):
    if _has_new_namespaces(store):
        return _to_text(dirent.path)
    return _to_text(dirent.namespace + b"/" + dirent.path)


def _split_namespace(path):
    return (path[:1], path[2:]) if path[1:2] == b"/" else None


def _count_of_mime_types(counter, prefix):
    types = []
    for piece in counter.split(b";"):
        if b"/" in piece.partition(b"=")[0]:
            types.append(piece)
        elif types and piece.strip():
            types[-1] += b";" + piece
    total = 0
    for mime_type, _, number in (item.rpartition(b"=") for item in types):
        is_count = number.isdigit() and len(number) <= LONGEST_COUNT
        if is_count and mime_type.strip().startswith(prefix):
            total += int(number)
    return total


class Item:
    __slots__ = ("_store", "_dirent")

    def __init__(self, store, dirent):
        self._store = store
        self._dirent = dirent

    @property
    def path(self):
        return _public_path(self._store, self._dirent)

    @property
    def title(self):
        return _to_text(self._dirent.title)

    @property
    def mimetype(self):
        return _to_text(self._store.mime_type(self._dirent))

    @property
    def content(self):
        return memoryview(self._store.content(self._dirent))

    @property
    def size(self):
        return self._store.content_size(self._dirent)


class Entry:
    __slots__ = ("_store", "_dirent")

    def __init__(self, store, dirent):
        self._store = store
        self._dirent = dirent

    @property
    def path(self):
        return _public_path(self._store, self._dirent)

    @property
    def title(self):
        return _to_text(self._dirent.title)

    @property
    def is_redirect(self):
        return self._dirent.is_redirect

    def get_redirect_entry(self):
        if not self.is_redirect:
            raise ZimError(f"entry {self._dirent.index}: not a redirect")
        return Entry(self._store, self._store.dirent(self._dirent.target))

    def get_item(self):
        return Item(self._store, self._store.follow_redirects(self._dirent))


class Archive:
    __slots__ = ("_store", "__weakref__")

    def __init__(self, filename):
        self._store = Store(filename)

    def __enter__(self):
        return self

    def __exit__(self, *exception):
        return None

    def __iter__(self):
        store = self._store
        for index in cluster_order(store, self._user_entries()):
            dirent = store.dirent(index)
            if not dirent.is_deprecated:
                yield Entry(store, dirent)

    @property
    def uuid(self):
        return UUID(bytes=self._store.uuid)

    @property
    def has_new_namespace_scheme(self):
        return _has_new_namespaces(self._store)

    @property
    def all_entry_count(self):
        return self._store.entry_count

    @property
    def entry_count(self):
        return len(self._user_entries())

    @property
    def article_count(self):
        store = self._store
        counter = store.find(b"M", b"Counter")
        if counter is not None:
            content = store.content(store.follow_redirects(counter))
            articles = _count_of_mime_types(content, b"text/html")
            if articles > 0:
                return articles
        listing = store.find(b"X", ARTICLE_LIST)
        if listing is not None:
            size = store.content_size(store.follow_redirects(listing))
            return size // ARTICLE_LIST_ITEM_SIZE
        if counter is not None:
            return 0
        articles = b"C" if self.has_new_namespace_scheme else b"A"
        return len(store.namespace_range(articles))

    @property
    def has_main_entry(self):
        return self._store.main_page < self._store.entry_count

    @property
    def main_entry(self):
        if not self.has_main_entry:
            raise KeyError("the archive has no main entry")
        return Entry(self._store, self._store.dirent(self._store.main_page))

    @property
    def metadata_keys(self):
        dirents = map(self._store.dirent, self._store.namespace_range(b"M"))
        return [_to_text(found.path) for found in dirents if not found.is_deprecated]

    def get_metadata(self, name):
        path = _to_bytes(name)
        found = None if path is None else self._find_metadata(path)
        if found is None:
            raise KeyError(name)
        return self._store.content(self._store.follow_redirects(found))

    def get_entry_by_id(self, entry_id):
        index = as_integer(entry_id)
        if not 0 <= index < self._store.entry_count:
            raise IndexError(f"no entry has the ID {index}")
        return Entry(self._store, self._store.dirent(index))

    _get_entry_by_id = get_entry_by_id

    def has_entry_by_path(self, path):
        return self._find_entry(path) is not None

    def get_entry_by_path(self, path):
        found = self._find_entry(path)
        if found is None:
            raise KeyError(path)
        return Entry(self._store, found)

    def _user_entries(self):
        if self.has_new_namespace_scheme:
            return self._store.namespace_range(b"C")
        return range(self._store.entry_count)

    def _find_metadata(self, path):
        found = self._store.find(b"M", path)
        if found is None and path.startswith(b"M/"):
            found = self._store.find(b"M", path[2:])
        return found

    def _find_entry(self, text):
        path = _to_bytes(text)
        if path is None:
            return None
        for namespace, name in self._places(path):
            found = self._store.find(namespace, name)
            if found is not None:
                return found
        return self._main_entry_with_path(path)

    def _places(self, path):
        with_namespace = _split_namespace(path)
        if self.has_new_namespace_scheme:
            yield b"C", path
            if with_namespace is not None:
                yield b"C", with_namespace[1]
            return
        if with_namespace is not None:
            yield with_namespace
        for namespace in OLD_USER_NAMESPACES:
            yield namespace, path

    def _main_entry_with_path(self, path):
        if not self.has_new_namespace_scheme or not self.has_main_entry:
            return None
        main = self._store.dirent(self._store.main_page)
        return main if main.path == path and not main.is_deprecated else None
