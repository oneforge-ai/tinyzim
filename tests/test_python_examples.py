import ast
import subprocess
import sys
import unittest

from python_samples import DATA, REPOSITORY, sha256, zimref

EXAMPLES = REPOSITORY / "python" / "examples"
IMPORT_LINE = "from tinyzim.reader import Archive"
SAMPLES = [DATA / "nons" / "small.zim", DATA / "withns" / "small.zim"]
PUBLIC_NAMES = {
    "all_entry_count",
    "article_count",
    "content",
    "entry_count",
    "get_entry_by_path",
    "get_item",
    "get_metadata",
    "get_redirect_entry",
    "has_entry_by_path",
    "has_main_entry",
    "has_new_namespace_scheme",
    "is_redirect",
    "main_entry",
    "metadata_keys",
    "mimetype",
    "path",
    "size",
    "title",
    "uuid",
}
NAMES_OF_PYTHON = {"argv", "buffer", "decode", "exit", "stdout", "write"}


def run(name, *arguments):
    done = subprocess.run(
        [sys.executable, EXAMPLES / name, *arguments], stdout=subprocess.PIPE, check=True
    )
    return done.stdout


class ExampleTest(unittest.TestCase):
    def test_the_examples_use_only_the_public_names_of_libzim_reader(self):
        files = sorted(EXAMPLES.glob("*.py"))
        self.assertEqual(len(files), 4)
        for file in files:
            with self.subTest(file.name):
                code = file.read_text()
                self.assertEqual(code.splitlines()[0], IMPORT_LINE)
                self.assertEqual(code.count("tinyzim"), 1)
                nodes = ast.walk(ast.parse(code))
                used = {node.attr for node in nodes if isinstance(node, ast.Attribute)}
                self.assertEqual(used - PUBLIC_NAMES - NAMES_OF_PYTHON, set())

    def test_the_examples_run(self):
        for sample in SAMPLES:
            with self.subTest(sample):
                listed = zimref("list", sample)
                lines = run("list_entries.py", sample).splitlines()
                user = [line for line in listed if line[1] == b"C"] or listed
                self.assertEqual(len(lines), len(user))
                self.assertIn(b"main.html\tTest ZIM file", b"\n".join(lines))
                dumped = {line[1]: line for line in zimref("dump", sample)}
                page = run("print_entry.py", sample, "main.html")
                self.assertEqual(sha256(page), dumped[b"main.html"][3].decode())
                metadata = run("print_metadata.py", sample)
                self.assertIn(b"Title %d bytes" % int(dumped[b"Title"][2]), metadata)
                self.assertIn(page.strip(), run("print_main_page.py", sample))


if __name__ == "__main__":
    unittest.main()
