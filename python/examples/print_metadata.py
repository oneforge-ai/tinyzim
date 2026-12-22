from tinyzim.reader import Archive

import sys

with Archive(sys.argv[1]) as zim:
    print("uuid", zim.uuid)
    print("entries", zim.entry_count, "of", zim.all_entry_count)
    print("articles", zim.article_count)
    print("new namespaces", zim.has_new_namespace_scheme)
    for key in zim.metadata_keys:
        print(key, len(zim.get_metadata(key)), "bytes")
