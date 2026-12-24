import hashlib
import importlib.util
import keyword
import os
import re
import shutil
import struct
import tempfile
import unittest
from pathlib import Path

import mkzim
from python_samples import DATA, REPOSITORY, archive_file, redirect, valid_files, zimref
from tinyzim import reader
from tinyzim.reader import Archive, ZimError

MORE_CALLS = (
    "get_metadata_item",
    "has_illustration",
    "get_illustration_item",
    "get_illustration_sizes",
    "get_entry_by_title",
    "has_entry_by_title",
    "get_random_entry",
    "has_checksum",
    "checksum",
    "check",
    "media_count",
    "filename",
    "filesize",
    "is_multipart",
    "has_title_index",
    "has_fulltext_index",
)
MAGIC = struct.pack("<I", 72173914)
OLD = {"major": 5, "minor": 0}
MEDIA = (b"image/", b"video/", b"audio/")
ARTICLE_LIST = b"listing/titleOrdered/v1"
SPLIT = "wikibooks_be_all_nopic_2017-02_splitted.zim"
SURROGATE = chr(0xD800)


def files_of(path):
    if re.search(r"\.zim[a-z]{2}$", path.name):
        return sorted(path.parent.glob(path.name[:-2] + "??"))
    return [path]


def archive_bytes(path):
    data = b"".join(file.read_bytes() for file in files_of(path))
    return data[data.index(MAGIC) :]


def numbers(data):
    return struct.unpack(f"<{len(data) // 4}I", data)


def title_list(data, count):
    start = struct.unpack_from("<Q", data, 40)[0]
    return numbers(data[start : start + 4 * count])


def made(*files, titles=True, **options):
    files = sorted((*file, b"")[:3] for file in files)
    entries = [
        mkzim.content(name[:1], name[1:], title, 0, blob)
        for blob, (name, title, _) in enumerate(files)
    ]
    if titles:
        keys = [(name[:1], title or name[1:]) for name, title, _ in files]
        options["titles"] = sorted(range(len(files)), key=keys.__getitem__)
    return archive_file(entries, [mkzim.cluster([data for *_, data in files])], **options)


class SampleTest(unittest.TestCase):
    def test_each_new_call_on_each_valid_file(self):
        for name in valid_files():
            with self.subTest(name):
                path = DATA / name
                listed = zimref("list", path)
                zim = Archive(path)
                self.compare_file(zim, path)
                self.compare_indexes(zim, listed)
                self.compare_metadata(zim)
                print(f"{name}: {self.compare_titles(zim, path, listed)} titles")

    def compare_file(self, zim, path):
        data = archive_bytes(path)
        position = struct.unpack_from("<Q", data, 72)[0]
        stored = data[position : position + 16]
        self.assertEqual(hashlib.md5(data[:position]).digest(), stored)
        self.assertIs(zim.has_checksum, True)
        self.assertEqual(zim.checksum, stored.hex())
        self.assertIs(zim.check(), True)
        self.assertEqual(zim.filesize, len(data))
        self.assertEqual(zim.filename, files_of(path)[0])
        self.assertIs(zim.is_multipart, len(files_of(path)) > 1)

    def compare_indexes(self, zim, listed):
        paths = {(line[1], line[2]) for line in listed}
        self.assertIs(zim.has_title_index, (b"X", b"title/xapian") in paths)
        self.assertIs(zim.has_fulltext_index, (b"X", b"fulltext/xapian") in paths)
        user = b"C" if zim.has_new_namespace_scheme else b"-AIJ"
        media = sum(line[1] in user and line[4].startswith(MEDIA) for line in listed)
        self.assertEqual(zim.media_count, media)

    def compare_metadata(self, zim):
        for key in zim.metadata_keys:
            item = zim.get_metadata_item(key)
            self.assertEqual(item.path.removeprefix("M/"), key)
            self.assertEqual(bytes(item.content), zim.get_metadata(key))
        self.assertEqual(zim.get_illustration_sizes(), {48})
        self.assertIs(zim.has_illustration(), True)
        self.assertIs(zim.has_illustration(48), True)
        self.assertIs(zim.has_illustration(96), False)
        item = zim.get_illustration_item()
        self.assertEqual(item.mimetype, "image/png")
        self.assertEqual(bytes(item.content[1:4]), b"PNG")
        for arguments in ((48,), (48, 48), (48, 48, 1.0)):
            self.assertEqual(zim.get_illustration_item(*arguments).path, item.path)

    def articles(self, zim, path, listed):
        lists = [int(line[0]) for line in listed if line[2] == ARTICLE_LIST]
        if lists:
            found = numbers(zim.get_entry_by_id(lists[0]).get_item().content)
            return found, found
        by_namespace = {namespace: [] for namespace in (b"A", b"I", b"J", b"-")}
        for index in title_list(archive_bytes(path), len(listed)):
            by_namespace.setdefault(listed[index][1], []).append(index)
        in_order = [i for name in (b"A", b"I", b"J", b"-") for i in by_namespace[name]]
        return in_order, by_namespace[b"A"]

    def compare_titles(self, zim, path, listed):
        in_order, articles = self.articles(zim, path, listed)
        first = {}
        for index in in_order:
            first.setdefault(listed[index][3], index)
        for index, line in enumerate(listed):
            title = zim.get_entry_by_id(index).title
            expected = first.get(line[3])
            self.assertIs(zim.has_entry_by_title(title), expected is not None)
            if expected is None:
                with self.assertRaises(KeyError):
                    zim.get_entry_by_title(title)
            else:
                found = zim.get_entry_by_title(title)
                self.assertEqual(found.path, zim.get_entry_by_id(expected).path)
        paths = {zim.get_entry_by_id(index).path for index in articles}
        for _ in range(20):
            self.assertIn(zim.get_random_entry().path, paths)
        return len(first)


class FileTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        self.small = (DATA / "nons" / "small.zim").read_bytes()

    def write(self, data):
        path = self.folder / "written.zim"
        path.write_bytes(data)
        return path

    def split(self, *cuts):
        ends = [cut % len(self.small) for cut in cuts] + [len(self.small)]
        for letter, start, end in zip("abcdefgh", [0, *ends], ends):
            (self.folder / f"x.zima{letter}").write_bytes(self.small[start:end])
        return self.folder / "x.zimaa"

    def test_each_name_of_a_split_archive_gives_the_first_file(self):
        for file in files_of(DATA / "nons" / f"{SPLIT}aa"):
            shutil.copy(file, self.folder)
        for ending in ("", "aa", "ab", "ac"):
            with self.subTest(ending):
                zim = Archive(self.folder / f"{SPLIT}{ending}")
                self.assertEqual(zim.filename, self.folder / f"{SPLIT}aa")
                self.assertIs(zim.is_multipart, True)

    def test_one_chunk_is_not_a_split_archive(self):
        zim = Archive(self.split())
        self.assertIs(zim.is_multipart, False)
        self.assertIs(zim.check(), True)

    def test_the_checksum_can_be_in_more_than_one_chunk(self):
        for cuts in ((-16,), (-17,), (-5,), (-10, -4), (100, -15, -14)):
            with self.subTest(cuts):
                zim = Archive(self.split(*cuts))
                self.assertEqual(zim.checksum, self.small[-16:].hex())
                self.assertEqual(zim.filesize, len(self.small))
                self.assertIs(zim.check(), True)

    def test_a_changed_byte_fails_the_check(self):
        for position in (10, len(self.small) // 2, len(self.small) - 1):
            with self.subTest(position):
                changed = bytearray(self.small)
                changed[position] ^= 1
                zim = Archive(self.write(changed))
                self.assertIs(zim.has_checksum, True)
                self.assertIs(zim.check(), False)

    def test_an_archive_with_no_checksum(self):
        with made((b"Ca", b"")) as path:
            data = path.read_bytes()
        for position in (0, 79, len(data) - 15, 2**64 - 1):
            with self.subTest(position):
                changed = data[:72] + struct.pack("<Q", position) + data[80:]
                zim = Archive(self.write(changed))
                self.assertIs(zim.has_checksum, False)
                self.assertEqual(zim.checksum, "")
                self.assertIs(zim.check(), False)

    def test_the_answers_stay_after_the_file_is_gone(self):
        path = self.write(self.small)
        zim = Archive(path)
        path.unlink()
        self.assertEqual(zim.checksum, self.small[-16:].hex())
        self.assertEqual(zim.filesize, len(self.small))
        self.assertIs(zim.check(), True)

    def test_an_archive_opens_one_file(self):
        before = len(os.listdir("/proc/self/fd"))
        zim = Archive(DATA / "nons" / "small.zim")
        self.assertIs(zim.check(), True)
        self.assertEqual(len(os.listdir("/proc/self/fd")), before + 1)


class IllustrationTest(unittest.TestCase):
    NAMES = (b"48x48@1", b"48x48@2", b"96x96@1", b"48x96@1", b"64x64@1.5", b"010x010@1", b"7x7@1x")
    FAVICONS = (b"-favicon", b"-favicon.png", b"Ifavicon", b"Ifavicon.png")

    def test_the_name_has_the_width_the_height_and_the_scale(self):
        files = [(b"MIllustration_" + name, b"", name) for name in self.NAMES]
        for options in ({}, OLD):
            with self.subTest(options), made((b"Ca", b""), *files, **options) as path:
                zim = Archive(path)
                self.assertEqual(zim.get_illustration_sizes(), {48, 96})
                for arguments, name in (
                    ((), b"48x48@1"),
                    ((96,), b"96x96@1"),
                    ((48, 48, 2), b"48x48@2"),
                    ((48, None, 2.0), b"48x48@2"),
                    ((48, 96), b"48x96@1"),
                    ((64, 64, 1.5), b"64x64@1.5"),
                ):
                    item = zim.get_illustration_item(*arguments)
                    self.assertEqual(bytes(item.content), name)
                self.assertIs(zim.has_illustration(96), True)
                for size in (0, 7, 10, 64):
                    self.assertIs(zim.has_illustration(size), False)
                    with self.assertRaises(KeyError):
                        zim.get_illustration_item(size)

    def test_a_height_or_a_scale_needs_a_width(self):
        zim = Archive(DATA / "nons" / "small.zim")
        for arguments in ((None, 48), (None, None, 2.0)):
            with self.subTest(arguments), self.assertRaises(ValueError):
                zim.get_illustration_item(*arguments)

    def test_the_favicon_is_the_illustration_of_48(self):
        for start, first in enumerate(self.FAVICONS):
            files = [(name, b"", name) for name in self.FAVICONS[start:]]
            with self.subTest(first), made((b"Aa", b""), *files, **OLD) as path:
                zim = Archive(path)
                self.assertEqual(bytes(zim.get_illustration_item().content), first)
                self.assertEqual(zim.get_illustration_sizes(), {48})
                self.assertIs(zim.has_illustration(96), False)
                for arguments in ((48, 48, 2.0), (48, 96), (96, 48), (96,)):
                    with self.assertRaises(KeyError):
                        zim.get_illustration_item(*arguments)

    def test_the_illustration_wins_over_the_favicon(self):
        files = [(b"MIllustration_48x48@1", b"", b"new"), (b"-favicon", b"", b"old")]
        with made((b"Aa", b""), *files, **OLD) as path:
            self.assertEqual(bytes(Archive(path).get_illustration_item().content), b"new")

    def test_a_favicon_of_the_user_is_no_illustration(self):
        for name, options in ((b"Cfavicon", {}), (b"Afavicon", OLD), (b"Jfavicon", OLD)):
            with self.subTest(name), made((name, b""), **options) as path:
                zim = Archive(path)
                self.assertIs(zim.has_illustration(), False)
                self.assertEqual(zim.get_illustration_sizes(), set())
                with self.assertRaises(KeyError):
                    zim.get_illustration_item()


class MetadataTest(unittest.TestCase):
    def test_an_absent_name_gives_the_two_kinds_of_exceptions(self):
        zim = Archive(DATA / "nons" / "small.zim")
        for name in ("absent", "", "M/Title", "Title\0", SURROGATE):
            for kind in (KeyError, RuntimeError, ZimError):
                with self.subTest(name=name, kind=kind), self.assertRaises(kind):
                    zim.get_metadata_item(name)

    def test_a_redirect_gives_the_item_of_its_target(self):
        entries = [mkzim.content(b"M", b"Name", b"", 0, 0), redirect(b"M", b"Red", b"", 0)]
        with archive_file(entries, [mkzim.cluster([b"x"])]) as path:
            self.assertEqual(Archive(path).get_metadata_item("Red").path, "Name")

    def test_media_count_reads_the_counter(self):
        for counter, count in (
            (b"text/html=3;image/png=4;video/webm=6;audio/ogg=7;application/ogg=5", 17),
            (b"image/svg+xml;charset=utf-8=2;image/png=3", 5),
            (b"text/html=3", 0),
            (b"", 0),
        ):
            files = [(b"MCounter", b"", counter), (b"Ix", b"")]
            with self.subTest(counter), made((b"Aa", b""), *files, **OLD) as path:
                self.assertEqual(Archive(path).media_count, count)

    def test_media_count_with_no_counter(self):
        files = [(b"-a", b""), (b"Aa", b""), (b"Ab", b""), (b"Mx", b"")]
        files += [(b"I%d" % number, b"") for number in range(4)]
        files += [(b"J%d" % number, b"") for number in range(8)]
        with made(*files, **OLD) as path:
            self.assertEqual(Archive(path).media_count, 12)
        with made((b"Ca", b"")) as path:
            self.assertEqual(Archive(path).media_count, 0)

    def test_the_indexes(self):
        for name, options, has_title, has_fulltext in (
            (b"Xtitle/xapian", {}, True, False),
            (b"Xfulltext/xapian", {}, False, True),
            (b"Ctitle/xapian", {}, False, False),
            (b"Cfulltext/xapian", {}, False, False),
            (b"Z/fulltextIndex/xapian", OLD, False, True),
            (b"X/fulltextIndex/xapian", OLD, False, False),
        ):
            with self.subTest(name), made((b"Aa", b""), (name, b""), **options) as path:
                zim = Archive(path)
                self.assertIs(zim.has_title_index, has_title)
                self.assertIs(zim.has_fulltext_index, has_fulltext)


class TitleTest(unittest.TestCase):
    def test_a_new_archive_uses_its_list_of_articles(self):
        titles = [b"Same", b"Same", b"Sam", b"Same thing", b"", b"Not listed"]
        files = [(b"C%d" % number, title) for number, title in enumerate(titles)]
        files.append((b"X" + ARTICLE_LIST, b"", struct.pack("<5I", 4, 2, 1, 0, 3)))
        with made(*files) as path:
            zim = Archive(path)
            for title, found in (("Same", "1"), ("Sam", "2"), ("Same thing", "3"), ("4", "4")):
                self.assertEqual(zim.get_entry_by_title(title).path, found)
            for title in ("Not listed", "Sa", "same", "", "Same\0", SURROGATE, "C/Same"):
                with self.subTest(title):
                    self.assertIs(zim.has_entry_by_title(title), False)
                    with self.assertRaises(KeyError):
                        zim.get_entry_by_title(title)
            seen = {zim.get_random_entry().path for _ in range(300)}
            self.assertEqual(seen, {"0", "1", "2", "3", "4"})

    def test_a_new_archive_with_no_list_of_articles_uses_the_entries_of_the_user(self):
        with made((b"Ca", b"One"), (b"Cb", b"Two"), (b"MTitle", b"Three")) as path:
            zim = Archive(path)
            self.assertEqual(zim.get_entry_by_title("Two").path, "b")
            self.assertIs(zim.has_entry_by_title("Three"), False)
            self.assertEqual({zim.get_random_entry().path for _ in range(100)}, {"a", "b"})

    def test_an_old_archive_looks_in_its_namespaces_in_order(self):
        namespaces = (b"A", b"I", b"J", b"-")
        for start, first in enumerate(namespaces):
            files = [(name + b"x", b"Same") for name in namespaces[start:]]
            with self.subTest(first), made(*files, (b"Mx", b"Meta"), **OLD) as path:
                zim = Archive(path)
                found = zim.get_entry_by_title("Same").path
                self.assertEqual(found, f"{first.decode()}/x")
                self.assertIs(zim.has_entry_by_title("Meta"), False)

    def test_a_random_entry_of_an_old_archive_is_an_article(self):
        with made((b"Aa", b""), (b"Ab", b""), (b"Ix", b""), (b"-s", b""), **OLD) as path:
            seen = {Archive(path).get_random_entry().path for _ in range(100)}
            self.assertEqual(seen, {"A/a", "A/b"})
        with made((b"Ix", b""), **OLD) as path, self.assertRaises(KeyError):
            Archive(path).get_random_entry()

    def test_an_empty_list_of_articles_has_no_random_entry(self):
        with made((b"Ca", b"One"), (b"X" + ARTICLE_LIST, b"")) as path:
            with self.assertRaises(KeyError):
                Archive(path).get_random_entry()
            self.assertIs(Archive(path).has_entry_by_title("One"), False)

    def test_a_deprecated_entry_is_not_a_random_entry(self):
        cluster = mkzim.cluster([b"x"])
        entries = [mkzim.deprecated(b"C"), mkzim.deprecated(b"C")]
        with archive_file(entries, [cluster]) as path, self.assertRaises(KeyError):
            Archive(path).get_random_entry()
        entries.append(mkzim.content(b"C", b"x", b"", 0, 0))
        with archive_file(entries, [cluster]) as path:
            seen = {Archive(path).get_random_entry().path for _ in range(20)}
            self.assertEqual(seen, {"x"})

    def test_an_archive_with_no_list_of_titles_says_so(self):
        with made((b"Ca", b"One"), titles=False) as path, self.assertRaises(ZimError):
            Archive(path).has_entry_by_title("One")


class ReadmeTest(unittest.TestCase):
    OWNERS = {
        "The module": reader,
        "`Archive`": Archive,
        "`Archive`, methods": Archive,
        "`Archive`, attributes": Archive,
        "`Entry`": reader.Entry,
        "`Item`": reader.Item,
    }

    def lists(self, title):
        text = (REPOSITORY / "python" / "README.md").read_text()
        section = text.split(f"\n## {title}\n")[1].split("\n## ")[0]
        items = re.findall(r"^- (.*(?:\n  .*)*)", section, re.MULTILINE)
        return [item for item in items if not item.startswith("**")]

    def names(self, title):
        for item in self.lists(title):
            owner, colon, listed = item.partition(":")
            if colon:
                for name in re.findall(r"`(\w+)`", listed):
                    if not keyword.iskeyword(name):
                        yield self.OWNERS[owner], name

    def test_each_name_of_the_calls_exists(self):
        listed = set(self.names("The calls"))
        for owner, name in listed:
            with self.subTest(name):
                self.assertTrue(hasattr(owner, name))
        self.assertLessEqual({(Archive, name) for name in MORE_CALLS}, listed)

    def test_each_public_name_of_an_archive_is_in_the_calls(self):
        listed = {name for owner, name in self.names("The calls") if owner is Archive}
        public = {name for name in vars(Archive) if not name.startswith("_")}
        self.assertEqual(public - listed, set())

    def test_no_absent_name_exists(self):
        listed = list(self.names("The calls that are absent"))
        self.assertEqual(len(listed), 9)
        for owner, name in listed:
            with self.subTest(name):
                self.assertFalse(hasattr(owner, name))

    def test_no_absent_module_exists(self):
        modules = re.findall(r"`libzim\.(\w+)`", self.lists("The calls that are absent")[-1])
        self.assertEqual(len(modules), 5)
        for name in modules:
            with self.subTest(name):
                self.assertIsNone(importlib.util.find_spec(f"tinyzim.{name}"))


if __name__ == "__main__":
    unittest.main()
