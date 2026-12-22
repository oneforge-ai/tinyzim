import hashlib
import struct
import unittest

import mkzim
from python_samples import archive_file
from tinyzim import reader
from tinyzim.reader import Archive

SIZES = (2147483658, 4294967295, 4294967301)
LARGEST_ARCHIVE = 256 * 1024
KEEP_NO_CLUSTER = 0
KEEP_EACH_CLUSTER = 5 * 1024**3
DEFAULT_LIMIT = 64 * 1024**2

EXTENDED_ZSTD_CLUSTER = bytes([0x10 | mkzim.ZSTD])
ZSTD_MAGIC = bytes.fromhex("28b52ffd")
ZSTD_HEADER_WITH_WINDOW_OF_128_KIB = bytes([0x00, 0x38])
RAW_BLOCK, REPEATED_BYTE_BLOCK = 0, 1
BLOCK_SIZE = 128 * 1024


def runs_of_one_byte(size):
    for number, start in enumerate(range(0, size, BLOCK_SIZE)):
        yield bytes([number % 251 + 1]), min(BLOCK_SIZE, size - start)


def zstd_block(kind, size, data, last=False):
    return (last | kind << 1 | size << 3).to_bytes(3, "little") + data


def cluster_with_one_blob(size):
    offsets = struct.pack("<2Q", 16, 16 + size)
    blocks = [zstd_block(RAW_BLOCK, len(offsets), offsets)]
    for byte, length in runs_of_one_byte(size):
        blocks.append(zstd_block(REPEATED_BYTE_BLOCK, length, byte))
    blocks.append(zstd_block(RAW_BLOCK, 0, b"", last=True))
    frame = ZSTD_MAGIC + ZSTD_HEADER_WITH_WINDOW_OF_128_KIB + b"".join(blocks)
    return EXTENDED_ZSTD_CLUSTER + frame


def expected_sha256(size):
    digest = hashlib.sha256()
    for byte, length in runs_of_one_byte(size):
        digest.update(byte * length)
    return digest.hexdigest()


class LargeContentTest(unittest.TestCase):
    def setUp(self):
        limit = reader.get_cluster_cache_max_size()
        self.addCleanup(reader.set_cluster_cache_max_size, limit)

    def check_content(self, size, is_kept):
        entries = [mkzim.content(b"C", b"large", b"", 0, 0)]
        with archive_file(entries, [cluster_with_one_blob(size)]) as path:
            self.assertLess(path.stat().st_size, LARGEST_ARCHIVE)
            item = Archive(path).get_entry_by_path("large").get_item()
            self.assertEqual(item.size, size)
            content = item.content
            self.assertEqual(len(content), size)
            found = hashlib.sha256(content).hexdigest()
            self.assertEqual(found, expected_sha256(size))
            self.assertEqual(reader.get_cluster_cache_current_size() > 0, is_kept)

    def test_each_large_content_with_no_kept_cluster(self):
        reader.set_cluster_cache_max_size(KEEP_NO_CLUSTER)
        for size in SIZES:
            with self.subTest(size):
                self.check_content(size, is_kept=False)

    def test_the_largest_content_with_a_kept_cluster(self):
        reader.set_cluster_cache_max_size(KEEP_EACH_CLUSTER)
        self.check_content(max(SIZES), is_kept=True)

    def kept_bytes_after_size(self, size):
        entries = [mkzim.content(b"C", b"large", b"", 0, 0)]
        with archive_file(entries, [cluster_with_one_blob(size)]) as path:
            zim = Archive(path)
            self.assertEqual(zim.get_entry_by_path("large").get_item().size, size)
            return reader.get_cluster_cache_current_size()

    def test_size_keeps_no_large_cluster_with_the_default_limit(self):
        self.assertEqual(reader.get_cluster_cache_max_size(), DEFAULT_LIMIT)
        self.assertEqual(self.kept_bytes_after_size(min(SIZES)), 0)

    def test_size_keeps_a_large_cluster_that_fits_in_the_limit(self):
        reader.set_cluster_cache_max_size(KEEP_EACH_CLUSTER)
        self.assertGreater(self.kept_bytes_after_size(min(SIZES)), min(SIZES))


if __name__ == "__main__":
    unittest.main()
