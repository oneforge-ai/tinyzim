import os
import subprocess
import sys
import unittest

import mkzim
from python_samples import archive_file
from test_python_large_content import SIZES, cluster_with_one_blob

PEAK_LIMIT_KIB = 256 * 1024
CHILD = """
import resource
import sys
from tinyzim.reader import Archive

size = Archive(sys.argv[1]).get_entry_by_path("large").get_item().size
print(size, resource.getrusage(resource.RUSAGE_SELF).ru_maxrss)
"""


class DefaultLimitMemoryTest(unittest.TestCase):
    def test_size_of_a_large_content_needs_little_memory_with_the_default_limit(self):
        size = min(SIZES)
        entries = [mkzim.content(b"C", b"large", b"", 0, 0)]
        with archive_file(entries, [cluster_with_one_blob(size)]) as path:
            done = subprocess.run(
                [sys.executable, "-c", CHILD, str(path)],
                capture_output=True,
                text=True,
                timeout=600,
                env=os.environ.copy(),
            )
        self.assertEqual(done.returncode, 0, done.stderr)
        found_size, peak_kib = map(int, done.stdout.split())
        self.assertEqual(found_size, size)
        self.assertLess(peak_kib, PEAK_LIMIT_KIB)


if __name__ == "__main__":
    unittest.main()
