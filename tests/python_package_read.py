import hashlib
import sys

from tinyzim.reader import Archive

for path in sys.argv[1:]:
    zim = Archive(path)
    for index in range(zim.all_entry_count):
        entry = zim.get_entry_by_id(index)
        if entry.is_redirect:
            continue
        item = entry.get_item()
        content = bytes(item.content)
        print(entry.path, item.size, hashlib.sha256(content).hexdigest(), sep="\t")
