import json
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import mkzim
from python_samples import DATA, REPOSITORY, archive_file, redirect, sha256, zimref
from tinyzim.jsonl import is_html, page_text

SMALL = DATA / "nons" / "small.zim"
CLIMATE = (
    DATA / "noTitleListingV0" / "wikipedia_en_climate_change_mini_2024-06.zim"
)
GUIDE = REPOSITORY / "docs" / "zim-to-jsonl.md"
REPLACEMENT = b"\xef\xbf\xbd".decode()

PAGES = {
    "script": (
        b"<p>before</p><script>if (a < b) { x = '<p>no</p>'; }</script><p>after</p>",
        "before\nafter",
    ),
    "script-in-a-line": (b"one<script>no</script> line", "one line"),
    "style": (b"<style>p { color: red }</style><p>text</p>", "text"),
    "template": (
        b"a<template><p>no</p><template>no</template>"
        b"<script>no</script>no</template>b</template>c",
        "abc",
    ),
    "nested-lists": (
        b"<ul><li>one<ul><li>two</li><li>three<ol><li>four</ol></li></ul></li>"
        b"\n<li>five</li></ul>",
        "one\ntwo\nthree\nfour\nfive",
    ),
    "table": (
        b"<table><caption>Sizes</caption>\n<tr> <th>name</th> <th>size</th> </tr>\n"
        b"<tr><td>ant</td><td></td><td>4  mm</td></tr></table>",
        "Sizes\nname\tsize\nant\t\t4 mm",
    ),
    "character-references": (
        b"<p>caf&eacute; &#233; &#xE9; &amp;lt; &lt;b&gt; R&D</p>",
        "caf\xe9 \xe9 \xe9 &lt; <b> R&D",
    ),
    "not-utf-8": (b"<p>caf\xe9 cr\xe8me</p>", f"caf{REPLACEMENT} cr{REPLACEMENT}me"),
    "utf-8": ("<p>caf\xe9</p>".encode(), "caf\xe9"),
    "byte-order-mark": (b"\xef\xbb\xbf<p>text</p>", "text"),
    "spaces": (b"<p>\n  a <b> bold </b>\r\n\t word\n</p>", "a bold word"),
    "line-break": (b"one<br>two<br/>three", "one\ntwo\nthree"),
    "preformatted": (
        b"<pre>def f():\n    return  1\r\n</pre> <p>a  b</p>",
        "def f():\n    return  1\na b",
    ),
    "title": (
        b"<!DOCTYPE html><html><head><title>Name</title></head>"
        b"<body><!-- no --><h1>Head</h1>text</body></html>",
        "Name\nHead\ntext",
    ),
    "marked-section": (b"<p>a<![if x]>b<![other[c]]>d<![endif]></p>", "abd"),
    "open-script": (b"<p>a</p><script>no", "a"),
    "empty": (b"", ""),
}


def export(*arguments, **options):
    return subprocess.run(
        [sys.executable, "-m", "tinyzim.jsonl", *map(str, arguments)],
        stdout=options.pop("stdout", subprocess.PIPE),
        stderr=subprocess.PIPE,
        **options,
    )


def pages_archive(pages):
    blobs = [html for _, html in sorted(pages.items())]
    entries = [
        mkzim.content(b"C", path.encode(), b"", 0, blob)
        for blob, path in enumerate(sorted(pages))
    ]
    return archive_file(entries, [mkzim.cluster(blobs, mkzim.ZSTD)])


def html_entries(file):
    return [
        line for line in zimref("list", file) if line[1] == b"C" and line[4] == b"text/html"
    ]


class JsonlTest(unittest.TestCase):
    maxDiff = None

    def articles(self, *arguments, code=0, errors=b"", **options):
        done = export(*arguments, **options)
        self.assertEqual((done.returncode, done.stderr), (code, errors))
        self.assertTrue(done.stdout == b"" or done.stdout.endswith(b"\n"))
        return [json.loads(line) for line in done.stdout.split(b"\n")[:-1]]


class SampleTest(JsonlTest):
    def test_each_html_page_gives_one_line_with_three_fields(self):
        for file in (SMALL, CLIMATE):
            with self.subTest(file.name):
                expected = [
                    (line[2].decode(), line[3].decode()) for line in html_entries(file)
                ]
                articles = self.articles(file)
                self.assertGreater(len(expected), 0)
                self.assertEqual(len(articles), len(expected))
                for article in articles:
                    self.assertEqual(list(article), ["path", "title", "text"])
                    self.assertTrue(all(type(value) is str for value in article.values()))
                self.assertEqual(
                    sorted((article["path"], article["title"]) for article in articles),
                    sorted(expected),
                )

    def test_html_gives_the_original_bytes(self):
        for file in (SMALL, CLIMATE):
            with self.subTest(file.name):
                wanted = {line[2] for line in html_entries(file)}
                expected = {
                    line[1].decode(): line[3].decode()
                    for line in zimref("dump", file)
                    if line[0] == b"C" and line[1] in wanted
                }
                found = {
                    article["path"]: sha256(article["text"].encode())
                    for article in self.articles(file, "--html")
                }
                self.assertEqual(found, expected)


class PageTest(JsonlTest):
    def test_the_text_of_made_pages(self):
        with pages_archive({path: html for path, (html, _) in PAGES.items()}) as file:
            found = {article["path"]: article["text"] for article in self.articles(file)}
        self.assertEqual(found, {path: text for path, (_, text) in PAGES.items()})

    def test_html_keeps_the_byte_order_mark(self):
        html = PAGES["byte-order-mark"][0]
        with pages_archive({"page": html}) as file:
            [article] = self.articles(file, "--html")
        self.assertEqual(article["text"].encode(), html)

    def test_a_large_page_with_open_elements_ends(self):
        self.assertEqual(page_text("<div>a" * 50000), "\n".join(["a"] * 50000))

    def test_the_mime_types_of_html(self):
        for mimetype in ("text/html", "text/html; charset=iso-8859-1", "Text/HTML ;a=b"):
            self.assertTrue(is_html(mimetype), mimetype)
        for mimetype in ("text/plain", "text/html5", "", "application/xhtml+xml"):
            self.assertFalse(is_html(mimetype), mimetype)

    def test_a_name_that_is_not_utf_8_gives_valid_unicode(self):
        entry = mkzim.content(b"C", b"caf\xe9", b"t\xe9", 0, 0)
        with archive_file([entry], [mkzim.cluster([b"x"])]) as file:
            [article] = self.articles(file)
        self.assertEqual(article["path"], f"caf{REPLACEMENT}")
        self.assertEqual(article["title"], f"t{REPLACEMENT}")

    def test_a_redirect_gives_no_line(self):
        entries = [redirect(b"C", b"a", b"", 1), mkzim.content(b"C", b"b", b"", 0, 0)]
        with archive_file(entries, [mkzim.cluster([b"x"])]) as file:
            self.assertEqual([a["path"] for a in self.articles(file)], ["b"])

    def test_the_output_is_utf_8_with_each_encoding_of_the_terminal(self):
        with pages_archive({"page": "\xe9".encode()}) as file:
            done = export(file, env={**os.environ, "PYTHONIOENCODING": "ascii"})
        self.assertEqual(done.returncode, 0)
        self.assertIn(b"\xc3\xa9", done.stdout)


class OptionTest(JsonlTest):
    def test_limit(self):
        pages = {f"p{number}": b"x" * number for number in range(5)}
        with pages_archive(pages) as file:
            for limit, expected in ((0, 0), (1, 1), (4, 4), (5, 5), (9, 5)):
                with self.subTest(limit):
                    found = self.articles(file, "--limit", limit)
                    self.assertEqual(len(found), expected)

    def test_min_chars_counts_characters_and_comes_before_limit(self):
        pages = {"a": "\xe9\xe9".encode(), "b": b"<p>x</p>", "c": b"xyz", "d": b"wxyz"}
        with pages_archive(pages) as file:
            for minimum, expected in ((0, "abcd"), (2, "acd"), (3, "cd"), (5, "")):
                with self.subTest(minimum):
                    found = self.articles(file, "--min-chars", minimum)
                    self.assertEqual("".join(a["path"] for a in found), expected)
            found = self.articles(file, "--min-chars", 3, "--limit", 1)
            self.assertEqual([a["path"] for a in found], ["c"])
            found = self.articles(file, "--min-chars", 5, "--html")
            self.assertEqual([a["path"] for a in found], ["b"])

    def test_a_wrong_use_gives_exit_code_2(self):
        for arguments in ([], [SMALL, "--limit", "-1"], [SMALL, "--min-chars", "x"]):
            with self.subTest(arguments):
                done = export(*arguments)
                self.assertEqual((done.returncode, done.stdout), (2, b""))
                self.assertIn(b"usage:", done.stderr)


class FailureTest(JsonlTest):
    def test_a_page_that_is_not_readable_does_not_stop_the_run(self):
        entries = [
            mkzim.content(b"C", b"a", b"", 0, 0),
            mkzim.content(b"C", b"b\nad", b"", 0, 9),
            mkzim.content(b"C", b"c", b"", 0, 1),
        ]
        with archive_file(entries, [mkzim.cluster([b"one", b"two"])]) as file:
            done = export(file)
        texts = [json.loads(line)["text"] for line in done.stdout.splitlines()]
        self.assertEqual((done.returncode, texts), (1, ["one", "two"]))
        self.assertEqual(done.stderr.count(b"\n"), 1)
        self.assertIn(rb"'b\nad'", done.stderr)

    def test_a_file_that_does_not_open_gives_one_line_and_exit_code_2(self):
        for file in ("/absent/file.zim", __file__):
            with self.subTest(file):
                done = export(file)
                self.assertEqual((done.returncode, done.stdout), (2, b""))
                self.assertEqual(done.stderr.count(b"\n"), 1)
                self.assertIn(file.encode(), done.stderr)

    def test_a_full_disk_gives_one_line_and_exit_code_2(self):
        for arguments in ([SMALL], [CLIMATE, "--limit", 50]):
            with self.subTest(arguments), open("/dev/full", "wb") as full:
                done = export(*arguments, stdout=full)
                self.assertEqual(done.returncode, 2)
                self.assertEqual(done.stderr.count(b"\n"), 1)
                self.assertIn(b"cannot write", done.stderr)

    def test_a_reader_that_stops_early_gives_no_text_on_stderr(self):
        command = '"$0" -m tinyzim.jsonl "$1" | head -n 1'
        done = subprocess.run(
            ["sh", "-c", command, sys.executable, CLIMATE],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        self.assertEqual((done.returncode, done.stderr), (0, b""))
        self.assertEqual(len(json.loads(done.stdout)), 3)


class GuideTest(JsonlTest):
    def test_the_sqlite_example_finds_an_article(self):
        programs = re.findall("```python\n(.*?)```", GUIDE.read_text(), re.DOTALL)
        self.assertEqual(len(programs), 2)
        with tempfile.TemporaryDirectory() as folder:
            with open(Path(folder) / "articles.jsonl", "wb") as output:
                self.assertEqual(export(CLIMATE, stdout=output).returncode, 0)
            for program, arguments in zip(programs, ([], ["milan conference 2003"])):
                done = subprocess.run(
                    [sys.executable, "-c", program, *arguments],
                    stdout=subprocess.PIPE,
                    cwd=folder,
                    check=True,
                )
        self.assertIn("2003_United_Nations_Climate_Change_Conference", done.stdout.decode())


if __name__ == "__main__":
    unittest.main()
