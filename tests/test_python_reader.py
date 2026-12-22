import copy
import ctypes
import gc
import os
import pickle
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path

import mkzim
from python_samples import DATA, archive_file, redirect
from tinyzim import _native, reader
from tinyzim.reader import Archive, ZimError, ZimIOError

NEW = DATA / "nons" / "small.zim"
OLD = DATA / "withns" / "small.zim"
CLUSTER = mkzim.cluster([b"first", b"second", b""], mkzim.ZSTD)


def open_files():
    return len(os.listdir("/proc/self/fd"))


class WithDefaultCache(unittest.TestCase):
    def setUp(self):
        size = reader.get_cluster_cache_max_size()
        self.addCleanup(reader.set_cluster_cache_max_size, size)


class PathTest(unittest.TestCase):
    def test_an_absent_path_gives_key_error(self):
        for file in (NEW, OLD):
            zim = Archive(file)
            for path in ("absent", "", "A/absent", "A/", "/", "main.html\0", "\ud800"):
                with self.subTest(file=file, path=path):
                    self.assertFalse(zim.has_entry_by_path(path))
                    with self.assertRaises(KeyError):
                        zim.get_entry_by_path(path)

    def test_an_old_path_finds_the_entry_of_a_new_archive(self):
        self.assertEqual(Archive(NEW).get_entry_by_path("A/main.html").path, "main.html")

    def test_a_path_with_no_namespace_finds_the_entry_of_an_old_archive(self):
        zim = Archive(OLD)
        self.assertEqual(zim.get_entry_by_path("main.html").path, "A/main.html")
        self.assertEqual(zim.get_entry_by_path("favicon.png").path, "I/favicon.png")

    def test_a_new_archive_hides_its_metadata_from_a_path_search(self):
        zim = Archive(NEW)
        self.assertFalse(zim.has_entry_by_path("Title"))
        self.assertFalse(zim.has_entry_by_path("M/Title"))

    def test_the_full_path_wins_over_the_path_with_no_namespace(self):
        entries = [
            mkzim.content(b"C", b"A/x", b"long", 0, 0),
            mkzim.content(b"C", b"x", b"short", 0, 1),
        ]
        with archive_file(entries, [CLUSTER]) as path:
            self.assertEqual(Archive(path).get_entry_by_path("A/x").title, "long")

    def test_a_path_that_is_not_utf_8_goes_back_to_the_archive(self):
        entries = [mkzim.content(b"C", b"\xff\xfe", b"", 0, 0)]
        with archive_file(entries, [CLUSTER]) as path:
            zim = Archive(path)
            found = zim.get_entry_by_id(0).path
            self.assertEqual(bytes(zim.get_entry_by_path(found).get_item().content), b"first")

    def test_an_id_out_of_the_archive_gives_index_error(self):
        zim = Archive(NEW)
        for entry_id in (-1, zim.all_entry_count, 2**32, 2**70):
            with self.subTest(entry_id), self.assertRaises(IndexError):
                zim.get_entry_by_id(entry_id)
        self.assertEqual(zim._get_entry_by_id(1).path, "main.html")

    def test_a_deprecated_entry_is_not_an_entry_of_the_user(self):
        entries = [mkzim.deprecated(b"C"), mkzim.content(b"C", b"x", b"", 0, 0)]
        with archive_file(entries, [CLUSTER]) as path:
            zim = Archive(path)
            self.assertEqual([entry.path for entry in zim], ["x"])
            with self.assertRaises(ZimError):
                zim.get_entry_by_id(0).get_item()
        with archive_file(entries[:1], [CLUSTER]) as path:
            self.assertFalse(Archive(path).has_entry_by_path(""))


class RedirectTest(unittest.TestCase):
    ENTRIES = [
        redirect(b"C", b"a", b"", 1),
        redirect(b"C", b"b", b"", 2),
        mkzim.content(b"C", b"c", b"", 0, 1),
        redirect(b"C", b"loop1", b"", 4),
        redirect(b"C", b"loop2", b"", 3),
        redirect(b"C", b"self", b"", 5),
    ]

    def test_a_chain_goes_to_its_last_entry(self):
        with archive_file(self.ENTRIES, [CLUSTER]) as path:
            entry = Archive(path).get_entry_by_path("a")
            self.assertEqual(entry.get_redirect_entry().path, "b")
            self.assertEqual(entry.get_item().path, "c")
            self.assertEqual(bytes(entry.get_item().content), b"second")

    def test_a_loop_gives_an_exception(self):
        with archive_file(self.ENTRIES, [CLUSTER]) as path:
            zim = Archive(path)
            self.assertEqual(
                zim.get_entry_by_path("loop1").get_redirect_entry().path, "loop2"
            )
            for name in ("loop1", "loop2", "self"):
                with self.subTest(name), self.assertRaisesRegex(ZimError, "loop"):
                    zim.get_entry_by_path(name).get_item()
            self.assertEqual(len(list(zim)), len(self.ENTRIES))

    def test_an_entry_with_content_has_no_redirect_entry(self):
        with self.assertRaises(ZimError):
            Archive(NEW).get_entry_by_path("main.html").get_redirect_entry()


class ArchiveTest(unittest.TestCase):
    def test_an_archive_with_no_main_entry(self):
        entries = [mkzim.content(b"C", b"x", b"", 0, 0)]
        with archive_file(entries, [CLUSTER]) as path:
            zim = Archive(path)
            self.assertFalse(zim.has_main_entry)
            with self.assertRaises(KeyError):
                zim.main_entry
            self.assertFalse(zim.has_entry_by_path("absent"))

    def test_a_metadata_key(self):
        for file in (NEW, OLD):
            zim = Archive(file)
            self.assertIn("Title", zim.metadata_keys)
            self.assertEqual(zim.get_metadata("Title"), zim.get_metadata("M/Title"))
            self.assertIsInstance(zim.get_metadata("Title"), bytes)
            for name in ("Absent", "\ud800"):
                with self.assertRaises(KeyError):
                    zim.get_metadata(name)

    def article_count(self, entries, blobs, **options):
        with archive_file(entries, [mkzim.cluster(blobs)], **options) as path:
            return Archive(path).article_count

    def test_the_count_of_articles_comes_from_the_counter(self):
        listing = mkzim.content(b"X", b"listing/titleOrdered/v1", b"", 0, 1)
        counter = mkzim.content(b"M", b"Counter", b"", 0, 0)
        article = mkzim.content(b"C", b"x", b"", 0, 0)
        three_items = bytes(12)
        cases = [
            (b"text/html=5;image/png=2", 5),
            (b"text/html; charset=utf-8=4;text/html=1;", 5),
            (b'image/svg+xml; profile="https://a.b/1.0.0"=10;text/html=2', 2),
            (b"image/png=2", 3),
            (b"text/html=no;=;;text/html", 3),
            (b"text/html=" + b"9" * 5000, 3),
        ]
        for text, expected in cases:
            with self.subTest(text[:40]):
                found = self.article_count([counter, listing], [text, three_items])
                self.assertEqual(found, expected)
        self.assertEqual(self.article_count([counter], [b"image/png=2"]), 0)
        self.assertEqual(self.article_count([listing], [b"", three_items]), 3)
        self.assertEqual(self.article_count([article], [b""]), 1)
        self.assertEqual(self.article_count([article], [b""], minor=0), 0)

    def test_a_split_archive_opens_by_its_first_chunk_and_by_its_whole_name(self):
        names = [f"wikibooks_be_all_nopic_2017-02_splitted.zima{part}" for part in "abc"]
        whole = Archive(DATA / "nons" / "wikibooks_be_all_nopic_2017-02.zim")
        with tempfile.TemporaryDirectory() as folder:
            for name in names:
                shutil.copy(DATA / "nons" / name, folder)
            for name in (names[0], names[0].removesuffix("aa")):
                with self.subTest(name):
                    zim = Archive(Path(folder) / name)
                    self.assertEqual(zim.uuid, whole.uuid)
                    self.assertEqual(
                        [bytes(entry.get_item().content) for entry in zim],
                        [bytes(entry.get_item().content) for entry in whole],
                    )

    def test_a_file_that_does_not_open(self):
        with self.assertRaises(ZimIOError) as caught:
            Archive("/absent/file.zim")
        self.assertIsInstance(caught.exception, OSError)
        self.assertIn("/absent/file.zim", str(caught.exception))
        with self.assertRaises(ZimIOError):
            Archive(DATA)
        with self.assertRaises(ValueError):
            Archive("a\0b")
        with self.assertRaises(ZimError):
            Archive(__file__)

    def test_a_different_abi_version_gives_import_error(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "other.c"
            source.write_text("unsigned tz_abi_version(void) { return 2; }\n")
            other = source.with_suffix(".so")
            compiler = os.environ.get("CC", "cc")
            without_preload = {**os.environ, "LD_PRELOAD": ""}
            subprocess.run(
                [compiler, "-shared", "-fPIC", source, "-o", other],
                check=True,
                env=without_preload,
            )
            with self.assertRaisesRegex(ImportError, "ABI version 2"):
                _native.load(other)
        with self.assertRaises(ImportError):
            _native.load("/absent/library.so")

    def test_the_structs_are_equal_to_the_structs_of_the_header(self):
        structs = {
            "tz_header_fields": _native.HeaderFields,
            "tz_entry_info": _native.EntryInfo,
            "tz_blob_part": _native.BlobPart,
        }
        prints = []
        expected = []
        for name, struct in structs.items():
            prints.append(f'printf("%zu\\n", sizeof({name}));')
            expected.append(ctypes.sizeof(struct))
            for field, _ in struct._fields_:
                prints.append(f'printf("%zu\\n", offsetof({name}, {field}));')
                expected.append(getattr(struct, field).offset)
        code = '#include <stdio.h>\n#include "tinyzim.h"\nint main(void) {%s}\n'
        include = Path(__file__).resolve().parent.parent / "include"
        without_preload = {**os.environ, "LD_PRELOAD": ""}
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "layout.c"
            source.write_text(code % "".join(prints))
            program = source.with_suffix("")
            compiler = os.environ.get("CC", "cc")
            subprocess.run(
                [compiler, "-I", include, source, "-o", program],
                check=True,
                env=without_preload,
            )
            done = subprocess.run([program], stdout=subprocess.PIPE, check=True)
        self.assertEqual([int(line) for line in done.stdout.split()], expected)


class LifetimeTest(WithDefaultCache):
    def test_an_entry_an_item_and_a_content_outlive_the_archive(self):
        for limit in (reader.get_cluster_cache_max_size(), 0):
            with self.subTest(limit=limit):
                reader.set_cluster_cache_max_size(limit)
                zim = Archive(NEW)
                entry = zim.get_entry_by_path("main.html")
                redirected = zim.main_entry
                item = entry.get_item()
                content = item.content
                rest = iter(zim)
                expected = bytes(content)
                del zim
                gc.collect()
                self.assertEqual(entry.title, "Test ZIM file")
                self.assertEqual(redirected.get_redirect_entry().path, "main.html")
                self.assertEqual(bytes(redirected.get_item().content), expected)
                self.assertEqual(item.mimetype, "text/html")
                self.assertEqual(item.size, len(expected))
                self.assertEqual(bytes(item.content), expected)
                self.assertEqual(len(list(rest)), 2)
                del entry, redirected, item, rest
                gc.collect()
                reader.set_cluster_cache_max_size(0)
                self.assertEqual(bytes(content), expected)

    def test_the_file_closes_with_its_last_object(self):
        before = open_files()
        zim = Archive(NEW)
        item = zim.get_entry_by_path("main.html").get_item()
        self.assertGreater(len(item.content), 0)
        self.assertGreater(reader.get_cluster_cache_current_size(), 0)
        del zim
        gc.collect()
        self.assertEqual(open_files(), before + 1)
        del item
        gc.collect()
        self.assertEqual(open_files(), before)
        self.assertEqual(reader.get_cluster_cache_current_size(), 0)

    def test_an_archive_stays_open_after_its_with_block(self):
        with Archive(NEW) as zim:
            entry = zim.main_entry
        self.assertEqual(zim.entry_count, 2)
        self.assertEqual(entry.get_item().path, "main.html")

    def test_an_entry_in_a_finalizer_of_the_same_cycle_reads_no_freed_memory(self):
        results = []

        class Node:
            def __del__(self):
                try:
                    results.append(self.archive.get_entry_by_id(0).path)
                except ZimError as error:
                    results.append(type(error).__name__)

        def make_cycle(archive, node):
            node.archive = archive
            archive._store.cycle = node

        def archive_first():
            archive = Archive(NEW)
            make_cycle(archive, Node())

        def node_first():
            node = Node()
            make_cycle(Archive(NEW), node)

        archive_first()
        gc.collect()
        node_first()
        gc.collect()
        self.assertEqual(results, ["ZimError", "favicon.png"])

    def test_a_copy_of_the_handle_is_refused(self):
        zim = Archive(NEW)
        self.assertEqual(copy.copy(zim).entry_count, 2)
        for make_copy in (copy.deepcopy, pickle.dumps):
            with self.assertRaises((TypeError, ValueError)):
                make_copy(zim)
            with self.assertRaises((TypeError, ValueError)):
                make_copy(zim.main_entry)

    def test_threads_share_one_archive(self):
        reader.set_cluster_cache_max_size(300_000)
        zim = Archive(DATA / "nons" / "wikipedia_en_climate_change_mini_2024-06.zim")
        indexes = range(0, zim.entry_count, 97)

        def read_all():
            items = (zim.get_entry_by_id(index).get_item() for index in indexes)
            return [hash(bytes(item.content)) for item in items]

        expected = read_all()
        results = []
        threads = [
            threading.Thread(target=lambda: results.append(read_all())) for _ in range(4)
        ]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        self.assertEqual(results, [expected] * 4)


class CacheTest(WithDefaultCache):
    def test_the_limit_holds_for_two_archives(self):
        clusters = [mkzim.cluster([bytes([number]) * 1000]) for number in range(8)]
        entries = [mkzim.content(b"C", b"%d" % n, b"", n, 0) for n in range(8)]
        reader.set_cluster_cache_max_size(5000)
        with archive_file(entries, clusters) as path:
            for zim in (Archive(path), Archive(path)):
                for number in range(8):
                    content = zim.get_entry_by_path(str(number)).get_item().content
                    self.assertEqual(bytes(content), bytes([number]) * 1000)
                    self.assertLessEqual(reader.get_cluster_cache_current_size(), 5000)
        self.assertGreater(reader.get_cluster_cache_current_size(), 4000)
        reader.set_cluster_cache_max_size(2000)
        self.assertLessEqual(reader.get_cluster_cache_current_size(), 2000)
        self.assertGreater(reader.get_cluster_cache_current_size(), 0)

    def test_a_cluster_larger_than_the_limit_is_read_with_no_cache(self):
        entries = [mkzim.content(b"C", b"%d" % n, b"", 0, n) for n in range(3)]
        cluster = mkzim.cluster([b"a" * 600_000, b"b", b""], mkzim.ZSTD)
        with archive_file(entries, [cluster]) as path:
            for limit, kept in ((100_000, False), (0, False), (1_000_000, True)):
                with self.subTest(limit=limit):
                    reader.set_cluster_cache_max_size(limit)
                    zim = Archive(path)
                    items = [zim.get_entry_by_id(n).get_item() for n in range(3)]
                    self.assertEqual([item.size for item in items], [600_000, 1, 0])
                    self.assertEqual([len(item.content) for item in items], [600_000, 1, 0])
                    self.assertEqual(reader.get_cluster_cache_current_size() > 0, kept)

    def test_a_higher_limit_keeps_a_cluster_that_was_too_large(self):
        with archive_file([mkzim.content(b"C", b"x", b"", 0, 0)], [CLUSTER]) as path:
            zim = Archive(path)
            reader.set_cluster_cache_max_size(10)
            self.assertEqual(zim.get_entry_by_id(0).get_item().size, 5)
            self.assertEqual(reader.get_cluster_cache_current_size(), 0)
            reader.set_cluster_cache_max_size(10_000)
            self.assertEqual(zim.get_entry_by_id(0).get_item().size, 5)
            self.assertGreater(reader.get_cluster_cache_current_size(), 0)

    def test_a_blob_that_is_not_in_the_cluster(self):
        with archive_file([mkzim.content(b"C", b"x", b"", 0, 3)], [CLUSTER]) as path:
            for limit in (0, 10_000):
                reader.set_cluster_cache_max_size(limit)
                item = Archive(path).get_entry_by_id(0).get_item()
                with self.assertRaises(ZimError):
                    item.content
                with self.assertRaises(ZimError):
                    item.size

    def test_a_limit_below_0_is_refused(self):
        with self.assertRaises(ValueError):
            reader.set_cluster_cache_max_size(-1)
        with self.assertRaises(TypeError):
            reader.set_cluster_cache_max_size("1")

    def test_the_iteration_reads_a_redirect_with_the_cluster_of_its_target(self):
        clusters = [mkzim.cluster([b"0"]), mkzim.cluster([b"1"])]
        entries = [
            redirect(b"C", b"a", b"", 4),
            redirect(b"C", b"b", b"", 0),
            mkzim.content(b"C", b"c", b"", 1, 0),
            mkzim.content(b"C", b"d", b"", 0, 0),
            mkzim.content(b"C", b"e", b"", 1, 0),
            redirect(b"C", b"f", b"", 3),
        ]
        with archive_file(entries, clusters) as path:
            contents = [bytes(entry.get_item().content) for entry in Archive(path)]
        self.assertEqual(contents, [b"0", b"0", b"1", b"1", b"1", b"1"])


if __name__ == "__main__":
    unittest.main()
