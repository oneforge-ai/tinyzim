from tinyzim.reader import Archive

import sys

for entry in Archive(sys.argv[1]):
    print(entry.path, entry.title, sep="\t")
