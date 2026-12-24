import argparse
import json
import os
import re
import signal
import sys
from html.parser import HTMLParser
from itertools import islice

from tinyzim.reader import Archive, ZimError

BYTE_ORDER_MARK = "\N{ZERO WIDTH NO-BREAK SPACE}"
HIDDEN = frozenset(["script", "style", "template"])
CELLS = frozenset(["td", "th"])
BLOCKS = frozenset(
    "address article aside blockquote body br caption center dd details dialog dir"
    " div dl dt fieldset figcaption figure footer form h1 h2 h3 h4 h5 h6 head header"
    " hgroup hr html legend li main menu nav ol optgroup option p pre search section"
    " select summary table tbody textarea tfoot thead title tr ul".split()
)
SPACES = re.compile("[ \t\n\r\f]+")
SPACES_AT_CELL = re.compile(" *\t *")
LINE_END = re.compile("\r\n|\r|\n")


class PageText(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self._lines = []
        self._pieces = []
        self._hidden = []
        self._open_pre = 0

    def handle_starttag(self, tag, attributes):
        if tag in HIDDEN:
            self._hidden.append(tag)
        elif self._hidden:
            return
        elif tag in CELLS:
            self._pieces.append("\t")
        elif tag in BLOCKS:
            self._end_line()
            self._open_pre += tag == "pre"

    def handle_endtag(self, tag):
        if tag in HIDDEN:
            if tag in self._hidden:
                self._hidden.remove(tag)
        elif not self._hidden and tag in BLOCKS:
            self._end_line()
            if tag == "pre" and self._open_pre:
                self._open_pre -= 1

    def handle_data(self, data):
        if self._hidden:
            return
        if not self._open_pre:
            self._pieces.append(SPACES.sub(" ", data))
            return
        first, *others = LINE_END.split(data)
        self._pieces.append(first)
        for line in others:
            self._end_line()
            self._pieces.append(line)

    def text(self):
        self._end_line()
        return "\n".join(self._lines)

    def _end_line(self):
        line = "".join(self._pieces).rstrip()
        self._pieces.clear()
        if not self._open_pre:
            line = SPACES_AT_CELL.sub("\t", re.sub("  +", " ", line)).strip()
        if line:
            self._lines.append(line)


def page_text(html):
    page = PageText()
    page.feed(html.removeprefix(BYTE_ORDER_MARK))
    page.close()
    return page.text()


def is_html(mimetype):
    return mimetype.partition(";")[0].strip().lower() == "text/html"


def valid_unicode(name):
    return name.encode("utf-8", "surrogateescape").decode("utf-8", "replace")


class Export:
    def __init__(self, archive, keep_html=False, min_chars=0):
        self._archive = archive
        self._keep_html = keep_html
        self._min_chars = min_chars
        self.unreadable = 0

    def __iter__(self):
        for entry in self._archive:
            html = None if entry.is_redirect else self._html(entry)
            if html is None:
                continue
            text = html if self._keep_html else page_text(html)
            if len(text) >= self._min_chars:
                yield {
                    "path": valid_unicode(entry.path),
                    "title": valid_unicode(entry.title),
                    "text": text,
                }

    def _html(self, entry):
        try:
            item = entry.get_item()
            if is_html(item.mimetype):
                return str(item.content, "utf-8", "replace")
        except (ZimError, MemoryError) as error:
            self.unreadable += 1
            print(f"not readable: {entry.path!r}: {error}", file=sys.stderr)
        return None


def count(text):
    if not re.fullmatch("[0-9]+", text):
        raise argparse.ArgumentTypeError(f"{text!r} is not a number of 0 or more")
    return int(text)


def parse_arguments(arguments):
    parser = argparse.ArgumentParser(
        prog="python3 -m tinyzim.jsonl",
        description="Write one JSON line (path, title, text) for each HTML page of a ZIM file.",
        epilog="Exit codes: 0 when each page was readable, 1 when a page was not"
        " readable, 2 for a file that does not open, an output that it cannot"
        " write, or a wrong use.",
    )
    parser.add_argument("file", help="the ZIM file")
    parser.add_argument(
        "--limit", type=count, metavar="<n>", help="stop after <n> lines"
    )
    parser.add_argument(
        "--min-chars",
        type=count,
        default=0,
        metavar="<n>",
        help="write only the pages with <n> or more characters in text",
    )
    parser.add_argument(
        "--html", action="store_true", help="write the original HTML as text"
    )
    return parser.parse_args(arguments)


def discard_output():
    os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())


def main():
    signal.signal(signal.SIGPIPE, signal.SIG_DFL)
    options = parse_arguments(sys.argv[1:])
    output = sys.stdout.buffer
    try:
        export = Export(Archive(options.file), options.html, options.min_chars)
        for article in islice(export, options.limit):
            output.write(json.dumps(article, ensure_ascii=False).encode() + b"\n")
        output.flush()
    except ZimError as error:
        print(f"cannot read the file: {error}", file=sys.stderr)
        return 2
    except OSError as error:
        print(f"cannot write the output: {error}", file=sys.stderr)
        discard_output()
        return 2
    return 1 if export.unreadable else 0


if __name__ == "__main__":
    sys.exit(main())
