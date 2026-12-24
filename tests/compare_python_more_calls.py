import hashlib
import importlib
import sys
import warnings
from collections import Counter
from importlib.metadata import version
from pathlib import Path

READERS = ("tinyzim", "libzim")
ATTRIBUTES = (
    "checksum",
    "filename",
    "filesize",
    "has_checksum",
    "has_fulltext_index",
    "has_title_index",
    "is_multipart",
    "media_count",
)
SIZES = (0, 16, 32, 48, 64, 96, 128, 256, 512)
ILLUSTRATIONS = (
    (),
    (48, 48),
    (48, 48, 1),
    (48, 48, 1.0),
    (48, 48, 2.0),
    (48, 48, 1.5),
    (48, 96),
    (48, None, 2.0),
    (None, 48),
    (None, None, 2.0),
)
ABSENT = ("no such name", "", "A/", "M/Title", "a\0b")


def reader_module(name):
    return importlib.import_module(f"{name}.reader")


def described(value):
    kind = type(value).__name__
    if kind == "Item":
        digest = hashlib.sha256(value.content).hexdigest()
        return kind, value.path, value.title, value.mimetype, value.size, digest
    if kind == "Entry":
        return kind, value.path, value.title, value.is_redirect
    if isinstance(value, Path):
        return "Path", str(value)
    return kind, value


def answer(archive, name, arguments):
    try:
        found = getattr(archive, name)
        return described(found(*arguments) if callable(found) else found)
    except Exception as error:
        return error


def is_same(ours, theirs):
    if isinstance(theirs, Exception):
        return isinstance(ours, type(theirs))
    return ours == theirs


def titles_to_find(titles):
    for title in titles:
        yield title
        yield title[:-1]
        yield title + "x"
        yield title.swapcase()
    yield from ABSENT


def questions(archive):
    for name in ATTRIBUTES:
        yield name, ()
    yield "check", ()
    yield "get_illustration_sizes", ()
    yield "has_illustration", ()
    for size in SIZES:
        yield "has_illustration", (size,)
        yield "get_illustration_item", (size,)
    for arguments in ILLUSTRATIONS:
        yield "get_illustration_item", arguments
    for name in (*archive.metadata_keys, *ABSENT):
        yield "get_metadata_item", (name,)
    entries = map(archive.get_entry_by_id, range(archive.all_entry_count))
    for title in dict.fromkeys(titles_to_find({entry.title for entry in entries})):
        yield "has_entry_by_title", (title,)
        yield "get_entry_by_title", (title,)


def opened(name, path):
    try:
        return reader_module(name).Archive(path)
    except RuntimeError as error:
        return error


def compare(path):
    ours, theirs = (opened(name, path) for name in READERS)
    if isinstance(theirs, Exception):
        return None, [f"libzim does not open it: {theirs}"]
    answers = Counter()
    different = []
    for name, arguments in questions(ours):
        pair = [answer(archive, name, arguments) for archive in (ours, theirs)]
        answers[name] += 1
        if not is_same(*pair):
            different.append(f"{name}{arguments}: {pair[0]!r}, {pair[1]!r}")
    return answers, different


def main(folder):
    warnings.simplefilter("ignore", DeprecationWarning)
    print(", ".join(f"{name} {version(name)}" for name in READERS))
    total = Counter()
    differences = 0
    for path in sorted(path for path in folder.rglob("*") if path.is_file()):
        answers, different = compare(path)
        print(f"{path.relative_to(folder)}: ", end="")
        if answers is None:
            print(f"0 answers; {different[0]}")
            continue
        print(f"{answers.total()} answers, {len(different)} different")
        print("".join(f"    {line}\n" for line in different[:20]), end="")
        total += answers
        differences += len(different)
    print("\n".join(f"{name}: {count}" for name, count in sorted(total.items())))
    print(f"all files: {total.total()} answers, {differences} different")
    return 1 if differences or not total else 0


if __name__ == "__main__":
    sys.exit(main(Path(sys.argv[1])))
