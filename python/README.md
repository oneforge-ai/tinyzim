# tinyzim for Python

The module `tinyzim.reader` reads ZIM files, for example offline copies of
Wikipedia. It has the call names of `libzim.reader`, and it has the MIT
licence.

**It only reads.** It has nothing for `libzim.search`, `libzim.suggestion`,
or `libzim.writer`: no full-text search, no suggestions, and no writer. If
your program needs one of them, use
[libzim](https://pypi.org/project/libzim/).

A program that uses only the calls below changes one line:

```python
from tinyzim.reader import Archive

zim = Archive("wiki.zim")
print(zim.main_entry.get_item().path)
entry = zim.get_entry_by_path("main.html")
print(entry.title, entry.get_item().size)
print(bytes(entry.get_item().content).decode())
for entry in zim:
    print(entry.path, entry.title)
```

`examples/` has four short programs.

## Install it

The module is not on PyPI. You need a C compiler, libzstd, and liblzma. On
Ubuntu 24.04:

    sudo apt install gcc git libzstd-dev liblzma-dev python3-venv

Run `pip` in a virtual environment. If you have no copy of the repository, use
this line. It needs `git`:

    pip install "git+https://github.com/oneforge-ai/tinyzim#subdirectory=python"

If you have a copy of the repository, use this line:

    pip install <the folder of the repository>/python

`pip` builds the C code of `src/` into the package. It downloads setuptools
for the build. At run time, the module needs no other Python package.

The module reads the files that the C library reads: major versions 5 and 6,
split archives, and archives in a different file (`docs/library.md`).

We tested it only with CPython 3.12 on one x86-64 system with Ubuntu 24.04.

## The calls

- The module: `Archive`, `Entry`, `Item`, `get_cluster_cache_max_size`,
  `set_cluster_cache_max_size`, `get_cluster_cache_current_size`.
- `Archive`: `get_entry_by_path`, `has_entry_by_path`, `get_entry_by_id`,
  `_get_entry_by_id`, `all_entry_count`, `entry_count`, `article_count`,
  `main_entry`, `has_main_entry`, `get_metadata`, `metadata_keys`, `uuid`,
  `has_new_namespace_scheme`, `for entry in archive`, and `with`.
- `Entry`: `path`, `title`, `is_redirect`, `get_redirect_entry`, `get_item`.
- `Item`: `path`, `title`, `mimetype`, `content`, `size`.

## The calls that are absent

These names of libzim 4.1.0 are not here. A use of an absent name of
`Archive` gives `AttributeError`. An import of an absent module, for example
`import tinyzim.search`, gives `ModuleNotFoundError`.

- `Archive`, methods: `check`, `find_by_path`, `find_by_title`,
  `get_entry_by_title`, `get_illustration_item`,
  `get_illustration_item_info`, `get_illustration_sizes`,
  `get_illustrations_info`, `get_metadata_item`, `get_random_entry`,
  `has_entry_by_title`, `has_illustration`, `iter_by_path`,
  `iter_by_title`, `iter_efficient`.
- `Archive`, attributes: `checksum`, `dirent_cache_current_size`,
  `dirent_cache_max_size`, `filename`, `filesize`, `has_checksum`,
  `has_fulltext_index`, `has_title_index`, `is_multipart`, `media_count`.
- The modules `libzim.illustration`, `libzim.search`, `libzim.suggestion`,
  `libzim.version`, and `libzim.writer`.

## The differences from the public pages

We wrote the module from the ZIM specification and from the public pages of
[python-libzim](https://python-libzim.readthedocs.io/en/latest/api_reference/libzim.reader/)
and [libzim](https://libzim.readthedocs.io/en/latest/api/classzim_1_1Archive.html).
We did not read the code of libzim, and we did not run the module against it.

The pages do not agree in some places. Here the module does not do what one
of the pages says:

- **`article_count`.** The two pages give different rules. The module uses
  the rule of the C++ page: the number of `text/html` entries in the metadata
  `Counter`. If there is none, it uses the number of items in
  `listing/titleOrdered/v1`, and then the number of entries in the namespace
  of the articles. The Python page gives only the last two.
- **`get_item` of a redirect.** It gives the item of the last entry of the
  chain. The C++ page says that `getItem` refuses a redirect. But the
  example on the first page of python-libzim calls `main_entry.get_item()`,
  and the main entry is usually a redirect.
- **`_get_entry_by_id`.** libzim 4.0 removed this name. The module has it and
  `get_entry_by_id`, for programs that use an older version.
- **`get_entry_by_path` with the path of the main entry.** In an archive with
  the new namespaces, the main entry is usually `mainPage`, and it is not an
  entry of the user. The C++ page says that a path finds only entries of the
  user. An example of the Python page uses
  `get_entry_by_path(main_entry.path)`, so the module finds this one entry.

Here the pages do not say what happens, and we made a choice:

- **Exceptions.** An absent path, an absent metadata key, and an absent main
  entry give `KeyError`. An ID that is out of the archive gives `IndexError`.
  A defect of the file, a loop of redirects, and `get_redirect_entry` of an
  entry that is not a redirect give `ZimError`, which is a `RuntimeError`. A
  file that does not open gives `ZimIOError`, which is a `ZimError` and an
  `OSError`. Too little memory gives `MemoryError`.
- **The end of a `with` block** does not close the file. The file closes when
  the archive and each of its entries, items, and iterators are gone. So an
  entry or an item stays valid after its archive is gone. A content is a copy,
  and it stays valid too.
- **An entry that is not of the user**, for example metadata in an archive
  with the new namespaces: `get_entry_by_id` gives it, and its `path` has no
  namespace. Two entries can then have the same path.
- **A path or a title that is not UTF-8** has surrogate characters
  (`surrogateescape`). `get_entry_by_path` finds such a path again, but
  `print` can refuse it.
- **A deprecated entry** is not in the iteration. `get_entry_by_id` gives it
  with no title, and its `get_item` gives `ZimError`.
- **Threads** can share an archive. Only one thread at a time reads it.
- **`get_metadata`** also takes the path `M/<name>`.
- **A large content.** A content can have more than 4 GiB. `content` and
  `get_metadata` give all of its bytes in memory, and the read needs
  approximately two times the size of the content. If there is not sufficient
  memory, they give `MemoryError`. A small file can hold a very large content,
  so look at `size` first if you do not know the file. `size` reads and keeps
  a cluster that fits in the limit of the kept clusters (see below). With the
  default limit of 64 MiB, `size` does not need the memory of a very large
  content. With a limit that is larger than the content, `size` can need as
  much memory as `content`.
- **A damaged cluster.** When the module cannot read a part of a cluster, each
  content of this cluster gives `ZimError`. This is not so for a cluster that
  the module does not keep (see below).

The module does not compare the checksum of the file. `tinyzim check`, the
command-line tool of the repository, does it.

## The kept clusters

The contents of a ZIM file are in compressed clusters. The module keeps the
last clusters that it read, for all archives together. The limit is 64 MiB,
and the pages give no default for libzim. Change it with
`set_cluster_cache_max_size(<bytes>)`; 0 keeps no cluster. Each content counts
as its size and 64 bytes. While the module reads a cluster, it can use up to
the limit one more time. It does not keep a cluster that is larger than the
limit.

**To read all contents of a large file, use `for entry in archive`.** It gives
the entries in the order of the clusters, so the module decompresses each
cluster one time. Before the first entry, it reads the list of all entries.

The order of the paths is slow for a file whose contents are much larger than
the limit, because the next path is often in a different cluster. We measured
`wikipedia_en_100_full_2026-11.zim` (379 clusters, 52402 entries):

| Order | Limit | Decompressed clusters | Time |
|-------|-------|-----------------------|------|
| `for entry in archive` | 64 MiB | 311 | 1.8 s |
| the order of the paths | 64 MiB | 37916 | 36.2 s |
| the order of the paths | 256 MiB | 24291 | 24.5 s |

## The licence

MIT, see `LICENSE`. libzstd and liblzma have their own licences.
