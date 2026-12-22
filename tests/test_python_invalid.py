import random
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from python_samples import DATA, TESTS, listed_files

READ_ALL = TESTS / "python_read_all.py"
FUZZ_COPIES = 60
FUZZ_COPIES_OF_ONE_RUN = 10
WHOLE_FILE_CHECK = "check"


def operations():
    lines = (TESTS / "invalid.txt").read_text().splitlines()
    rows = [line.split("\t") for line in lines if line and line[0] != "#"]
    return {name: operation for name, operation, _ in rows}


def run(paths):
    return subprocess.run(
        [sys.executable, READ_ALL, *paths],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        timeout=60,
    )


class InvalidFileTest(unittest.TestCase):
    def run_each(self, groups):
        with ThreadPoolExecutor(8) as pool:
            for group, done in zip(groups, pool.map(run, groups)):
                self.assertEqual(done.returncode, 0, (group, done.stderr[-3000:]))
                self.assertEqual(done.stderr, "", group)
                lines = done.stdout.splitlines()
                self.assertEqual(len(lines), len(group))
                yield from zip(group, lines)

    def test_each_invalid_file_gives_an_exception_and_no_signal(self):
        expected = operations()
        names = [name for name in listed_files() if "/invalid." in name]
        self.assertEqual(sorted(expected), sorted(names))
        results = self.run_each([[str(DATA / name)] for name in names])
        for name, (_, line) in zip(names, results):
            with self.subTest(name):
                if expected[name] != WHOLE_FILE_CHECK:
                    self.assertTrue(line.startswith("refused "), line)

    def test_a_cut_file_gives_no_signal(self):
        data = (DATA / "withns" / "small.zim").read_bytes()
        size = len(data)
        with tempfile.TemporaryDirectory() as folder:
            paths = []
            for keep in (0, 40, 80, size // 4, size // 2, size * 3 // 4, size - 1):
                paths.append(Path(folder) / f"{keep}.zim")
                paths[-1].write_bytes(data[:keep])
            for path, line in self.run_each([[str(path)] for path in paths]):
                if Path(path).stem != str(size - 1):
                    self.assertTrue(line.startswith("refused "), line)

    def test_a_changed_file_gives_no_signal(self):
        numbers = random.Random(1)
        with tempfile.TemporaryDirectory() as folder:
            paths = []
            for source in ("withns", "nons", "noTitleListingV0"):
                original = (DATA / source / "small.zim").read_bytes()
                for copy in range(FUZZ_COPIES):
                    changed = bytearray(original)
                    limit = 4096 if copy % 2 else len(changed)
                    for _ in range(numbers.randint(1, 4)):
                        changed[numbers.randrange(8, limit)] = numbers.randrange(256)
                    paths.append(Path(folder) / f"{source}-{copy}.zim")
                    paths[-1].write_bytes(changed)
            step = FUZZ_COPIES_OF_ONE_RUN
            groups = [
                [str(path) for path in paths[start : start + step]]
                for start in range(0, len(paths), step)
            ]
            lines = [line for _, line in self.run_each(groups)]
        self.assertEqual(len(lines), 3 * FUZZ_COPIES)
        self.assertGreater(sum(line.startswith("refused ") for line in lines), 0)


if __name__ == "__main__":
    unittest.main()
