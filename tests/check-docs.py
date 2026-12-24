#!/usr/bin/env python3
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
README = ROOT / "README.md"
LINK = re.compile(r"\]\(([^)\s]+)\)")
NAMED_FILE = re.compile(
    r"`((?:cli|contrib|data|docs|examples|include|python|ref|scripts|src|tests)"
    r"/[\w./-]+)`"
)
FENCED_BLOCK = re.compile(r"^```(\w*)\n(.*?)^```$", re.MULTILINE | re.DOTALL)
HEADING = re.compile(r"^#+ (.+)$", re.MULTILINE)


def pages():
    return [
        README,
        ROOT / "python" / "README.md",
        ROOT / "contrib" / "carry-on" / "README.md",
        *sorted((ROOT / "docs").iterdir()),
    ]


def text_of(page):
    return page.read_text(encoding="utf-8")


def prose_of(page):
    return FENCED_BLOCK.sub("", text_of(page))


def anchors(page):
    return {
        re.sub(r"[^\w -]", "", heading.lower()).replace(" ", "-")
        for heading in HEADING.findall(prose_of(page))
    }


def relative_links(page):
    for link in LINK.findall(prose_of(page)):
        if "://" not in link:
            name, _, anchor = link.partition("#")
            yield link, (page.parent / name).resolve() if name else page, anchor


def faults_of(page):
    for link, target, anchor in relative_links(page):
        if not target.is_relative_to(ROOT) or not target.is_file():
            yield f"the link {link} names no file"
        elif anchor and anchor not in anchors(target):
            yield f"the link {link} names no heading"
    for name in NAMED_FILE.findall(prose_of(page)):
        if not (ROOT / name).exists():
            yield f"the text names {name}, and it does not exist"


def pages_without_link():
    linked = {target for _, target, _ in relative_links(README)}
    return [page for page in pages() if page != README and page not in linked]


def check():
    faults = 0
    for page in pages():
        found = list(faults_of(page))
        faults += len(found)
        links = len(list(relative_links(page)))
        print(f"{page.relative_to(ROOT)}: {links} relative links, {len(found)} faults")
        for fault in found:
            print(f"FAIL: {page.relative_to(ROOT)}: {fault}", file=sys.stderr)
    for page in pages_without_link():
        faults += 1
        print(f"FAIL: README.md has no link to {page.relative_to(ROOT)}", file=sys.stderr)
    if faults:
        print(f"check-docs: FAIL: {faults} faults", file=sys.stderr)
        return 1
    print(f"check-docs: ok: README.md has a link to each of the {len(pages()) - 1} other pages")
    return 0


def print_commands():
    for kind, block in FENCED_BLOCK.findall(text_of(README)):
        if kind == "sh":
            print(block, end="")
    return 0


if __name__ == "__main__":
    if sys.argv[1:] == []:
        sys.exit(check())
    if sys.argv[1:] == ["commands"]:
        sys.exit(print_commands())
    print("usage: tests/check-docs.py [commands]", file=sys.stderr)
    sys.exit(64)
