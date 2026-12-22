import ctypes
import time
import unittest

from python_samples import DATA, zimref
from tinyzim import reader
from tinyzim.reader import Archive

SAMPLE = DATA / "nons" / "wikipedia_en_climate_change_mini_2024-06.zim"
DECODERS = ctypes.CDLL(None).count_decoder_starts
DECODERS.restype = ctypes.c_ulong


def measure(read):
    before = DECODERS()
    start = time.monotonic()
    entries = read()
    return DECODERS() - before, time.monotonic() - start, entries


def in_the_order_of_the_paths():
    zim = Archive(SAMPLE)
    for index in range(zim.all_entry_count):
        entry = zim.get_entry_by_id(index)
        if not entry.is_redirect:
            bytes(entry.get_item().content)
    return zim.all_entry_count


def in_the_order_of_the_iteration():
    entries = 0
    for entry in Archive(SAMPLE):
        bytes(entry.get_item().content)
        entries += 1
    return entries


class ClusterTest(unittest.TestCase):
    def setUp(self):
        size = reader.get_cluster_cache_max_size()
        self.addCleanup(reader.set_cluster_cache_max_size, size)
        header = dict(line.split(b" ", 1) for (line,) in zimref("info", SAMPLE))
        self.clusters = int(header[b"clusterCount"])

    def report(self, name, measured):
        starts, seconds, entries = measured
        print(
            f"{name}: {entries} entries, {self.clusters} clusters, "
            f"{starts} decoder starts, {seconds:.2f} s"
        )

    def test_the_order_of_the_paths_decompresses_no_cluster_again(self):
        measured = measure(in_the_order_of_the_paths)
        self.report("path order, kept clusters", measured)
        self.assertGreater(measured[0], 0)
        self.assertLessEqual(measured[0], 2 * self.clusters)

    def test_with_no_kept_cluster_each_content_starts_a_decoder(self):
        reader.set_cluster_cache_max_size(0)
        measured = measure(in_the_order_of_the_paths)
        self.report("path order, no kept cluster", measured)
        self.assertGreater(measured[0], 2 * self.clusters)

    def test_the_iteration_reads_each_cluster_one_time_with_one_kept_cluster(self):
        reader.set_cluster_cache_max_size(3 * 1024 * 1024)
        measured = measure(in_the_order_of_the_iteration)
        self.report("iteration, 3 MiB for the kept clusters", measured)
        self.assertGreater(measured[0], 0)
        self.assertLessEqual(measured[0], self.clusters)


if __name__ == "__main__":
    unittest.main()
