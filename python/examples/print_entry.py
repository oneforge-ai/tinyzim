from tinyzim.reader import Archive

import sys

zim = Archive(sys.argv[1])
path = sys.argv[2]
if not zim.has_entry_by_path(path):
    sys.exit(f"no entry has the path {path}")
sys.stdout.buffer.write(zim.get_entry_by_path(path).get_item().content)
