from tinyzim.reader import Archive

import sys

zim = Archive(sys.argv[1])
if not zim.has_main_entry:
    sys.exit("the archive has no main entry")
entry = zim.main_entry
if entry.is_redirect:
    print("the main entry is a redirect to", entry.get_redirect_entry().path)
item = entry.get_item()
print(item.path, item.title, item.mimetype, item.size, sep="\t")
print(bytes(item.content).decode("utf-8", "replace"))
