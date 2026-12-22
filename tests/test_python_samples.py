import unittest

from python_samples import DATA, sha256, valid_files, zimref
from tinyzim.reader import Archive

ESCAPED = {byte: b"\\x%02x" % byte for byte in [*range(0x20), 0x5C, 0x7F]}


def escaped(text):
    data = text.encode("utf-8", "surrogateescape")
    return b"".join(ESCAPED.get(byte, bytes([byte])) for byte in data)


class SampleTest(unittest.TestCase):
    def compare(self, name):
        path = DATA / name
        header = {key: value for (line,) in zimref("info", path) for key, value in [line.split(b" ", 1)]}
        listed = zimref("list", path)
        contents = {tuple(line[:2]): line[2:] for line in zimref("dump", path)}
        zim = Archive(path)
        new = zim.has_new_namespace_scheme
        self.assertEqual(new, (header[b"majorVersion"], header[b"minorVersion"]) >= (b"6", b"1"))
        self.assertEqual(zim.uuid.hex, header[b"uuid"].decode())
        self.assertEqual(zim.all_entry_count, len(listed))

        def public(namespace, entry_path):
            return entry_path if new else namespace + b"/" + entry_path

        user_paths = []
        for index, (_, namespace, entry_path, title, kind) in enumerate(listed):
            entry = zim.get_entry_by_id(index)
            self.assertEqual(escaped(entry.path), public(namespace, entry_path))
            self.assertEqual(escaped(entry.title), title)
            self.assertEqual(entry.is_redirect, kind.startswith(b"-> "))
            if namespace == b"C" or not new:
                user_paths.append(entry.path)
                self.assertTrue(zim.has_entry_by_path(entry.path))
                self.assertEqual(zim.get_entry_by_path(entry.path).title, entry.title)
            if entry.is_redirect:
                target = listed[int(kind[3:])]
                found = entry.get_redirect_entry()
                self.assertEqual(escaped(found.path), public(target[1], target[2]))
                self.assertEqual(escaped(found.title), target[3])
                continue
            item = entry.get_item()
            size, digest = contents.pop((namespace, entry_path))
            self.assertEqual(item.path, entry.path)
            self.assertEqual(item.title, entry.title)
            self.assertEqual(escaped(item.mimetype), kind)
            self.assertEqual(item.size, int(size))
            self.assertEqual(item.content.nbytes, int(size))
            self.assertEqual(sha256(item.content), digest.decode())
        self.assertEqual(contents, {})
        self.assertEqual(zim.entry_count, len(user_paths))
        self.assertEqual(sorted(entry.path for entry in zim), sorted(user_paths))
        self.compare_metadata(zim, listed, zimref("dump", path))
        html = sum(
            line[1] == (b"C" if new else b"A") and line[4].startswith(b"text/html")
            for line in listed
        )
        self.assertEqual(zim.article_count, html)
        main = listed[int(header[b"mainPage"])]
        self.assertTrue(zim.has_main_entry)
        self.assertEqual(escaped(zim.main_entry.path), public(main[1], main[2]))
        self.assertEqual(
            zim.get_entry_by_path(zim.main_entry.path).title, zim.main_entry.title
        )
        return len(listed)

    def compare_metadata(self, zim, listed, dumped):
        keys = [line[2] for line in listed if line[1] == b"M"]
        self.assertEqual([escaped(key) for key in zim.metadata_keys], keys)
        digests = {line[1]: line[3].decode() for line in dumped if line[0] == b"M"}
        found = {escaped(key): sha256(zim.get_metadata(key)) for key in zim.metadata_keys}
        self.assertEqual(found, digests)

    def test_each_valid_file_is_equal_to_the_reference_reader(self):
        names = valid_files()
        self.assertGreater(len(names), 0)
        for name in names:
            with self.subTest(name):
                print(f"{name}: {self.compare(name)} entries")

    def test_the_samples_have_old_and_new_namespaces_and_split_archives(self):
        names = valid_files()
        schemes = {Archive(DATA / name).has_new_namespace_scheme for name in names}
        self.assertEqual(schemes, {False, True})
        self.assertTrue(any(name.endswith(".zimaa") for name in names))


if __name__ == "__main__":
    unittest.main()
