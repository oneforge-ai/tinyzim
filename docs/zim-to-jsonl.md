# How do I convert a ZIM file (offline Wikipedia) to JSON Lines text?

Use this command:

    venv/bin/python -m tinyzim.jsonl wikipedia_en_100_full_2026-11.zim > articles.jsonl

It writes one line of JSON for each HTML page of the file. You can load the
lines into a search index, or prepare them for a language model. The command
needs no other Python package, and it uses no network.

## Install it

You need Python 3.10 or later, a C compiler, libzstd, and liblzma.
[`python/README.md`](../python/README.md) has the packages for Ubuntu. Then, in
the folder of this repository:

    python3 -m venv venv
    venv/bin/pip install ./python

The examples on this page use `wikipedia_en_100_full_2026-11.zim` (364603062
bytes) from https://download.kiwix.org/zim/wikipedia/. Put the file into the
same folder, or write the name of your file in the command.

## The fields

| Field | What it has |
|-------|-------------|
| `path` | the path of the page in the ZIM file, for example `Antarctica` |
| `title` | the title of the page |
| `text` | the text of the page, or its original HTML with `--html` |

The output is UTF-8. The lines are in the order of the clusters of the file,
and not in the order of the paths. A redirect of the ZIM file gives no line.

In `text`:

- The content of `script`, `style`, and `template` is absent.
- Each block, for example a paragraph, a list item, or a row of a table,
  starts a new line. There are no empty lines.
- A tab is between two cells of a row.
- A character reference is the character: `&eacute;` is `é`.

## The options

- `--limit <n>` stops after `<n>` lines. Use it for a first look:

      venv/bin/python -m tinyzim.jsonl wikipedia_en_100_full_2026-11.zim --limit 3

- `--min-chars <n>` writes only the pages with `<n>` or more characters in
  `text`.
- `--html` writes the original HTML in `text`. Use it if you have a different
  tool that gets the text from HTML.

A page that is not readable gives one line on stderr, and the command
continues. The exit codes:

| Code | Meaning |
|------|---------|
| 0 | each page was readable |
| 1 | one page or more was not readable |
| 2 | the file does not open, its list of entries has a defect, the command cannot write the output, or a wrong use |

## The time

We measured `wikipedia_en_100_full_2026-11.zim` with CPython 3.12.16 on one
x86-64 system that also did other work. The command uses one processor core.

| Command | Lines | Size of the output | Time | Peak memory |
|---------|-------|--------------------|------|-------------|
| text | 43687 | 56675870 bytes | 95 s to 109 s (3 runs) | 98044 KiB |
| `--html` | 43687 | 670661089 bytes | 9 s (1 run) | 108756 KiB |

## Example: search the lines with SQLite

The `sqlite3` module of Python usually has the full-text index FTS5. Write this
program to `load.py`:

```python
import json
import sqlite3

database = sqlite3.connect("articles.db")
database.execute("CREATE VIRTUAL TABLE articles USING fts5(path UNINDEXED, title, text)")
with open("articles.jsonl", encoding="utf-8") as lines:
    database.executemany(
        "INSERT INTO articles VALUES (:path, :title, :text)", map(json.loads, lines)
    )
database.commit()
```

Write this program to `search.py`:

```python
import sqlite3
import sys

database = sqlite3.connect("articles.db")
found = database.execute(
    "SELECT title, path FROM articles WHERE articles MATCH ? ORDER BY rank LIMIT 5",
    [sys.argv[1]],
)
for title, path in found:
    print(title, path, sep="\t")
```

Then run them:

    venv/bin/python load.py
    venv/bin/python search.py "coldest continent ice sheet"

The search prints the title and the path of at most 5 pages that have all the
words. For the file above, it prints one line:

    Antarctica	Antarctica

## The limits

- **Not each line is an article.** A ZIM file can have HTML pages that are not
  articles. In the file above, 42358 of the 43687 lines are category pages:
  their `path` starts with `Category:`. 1227 lines are short pages that only
  send the reader to a different page. `--min-chars 200` removes these
  short pages. It does not remove the category pages.
- **The text is all the text of the page.** The title of the HTML page is
  usually the first line, and the heading is the next line. Menus, notes, and
  reference lists stay in the text. For the main text only, use `--html` and a
  tool for this task.
- **Bytes that are not UTF-8** become the character U+FFFD, also in `path`,
  `title`, and the output of `--html`. The command does not use a different
  character set that a page names.
- It does not divide an article into parts, and it makes no embeddings.

## The licence of the text

The text keeps the licence of its source. For Wikipedia, this is
[CC BY-SA](https://creativecommons.org/licenses/by-sa/4.0/): name the source,
and share changed text with the same licence. Look at the licence of each ZIM
file before you publish its text. The MIT licence of `tinyzim` is only for the
code.
