import sys

from tinyzim import reader
from tinyzim.reader import Archive

CACHE_SIZES = (reader.get_cluster_cache_max_size(), 0)


def read_all(path):
    zim = Archive(path)
    metadata = {key: zim.get_metadata(key) for key in zim.metadata_keys}
    counts = (zim.article_count, zim.entry_count, zim.uuid)
    if zim.has_main_entry:
        zim.main_entry.get_item()
    for entry in zim:
        entry.get_item()
    size = 0
    for index in range(zim.all_entry_count):
        entry = zim.get_entry_by_id(index)
        zim.has_entry_by_path(entry.path)
        if not entry.is_redirect:
            item = entry.get_item()
            size += len(item.content) + item.size + len(item.mimetype)
    return metadata, counts, size


def error_of_read(path, cache_size):
    reader.set_cluster_cache_max_size(cache_size)
    try:
        read_all(path)
    except (RuntimeError, KeyError, MemoryError) as error:
        return repr(error)
    return None


for path in sys.argv[1:]:
    errors = [error_of_read(path, cache_size) for cache_size in CACHE_SIZES]
    word = "read" if errors == [None, None] else "refused" if all(errors) else "mixed"
    print(word, path, *errors)
