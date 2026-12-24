#!/usr/bin/env python3
import collections
import os
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                "..", "ref"))
import zimref

CODECS = {0: "plain", 1: "plain", 4: "xz", 5: "zstd"}


def codecs_of_content(path):
    archive = zimref.Archive(zimref.open_source(path))
    clusters = {entry.cluster for entry in archive.entries()
                if entry.cluster is not None}
    pointers = archive.cluster_ptrs()
    return collections.Counter(
        CODECS[archive.src.read_exact(pointers[cluster], 1, "a cluster")[0]
               & 15]
        for cluster in clusters)


for name in sys.argv[1:]:
    counts = codecs_of_content(name)
    print(name, *("%s=%d" % (codec, counts[codec])
                  for codec in ("plain", "xz", "zstd")))
