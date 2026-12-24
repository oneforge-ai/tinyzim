# tinyzim

Read ZIM files, the format of Kiwix for offline Wikipedia, from C, from
Python, or on the command line.

Try it on Debian or Ubuntu, as root. This builds the tool and lists the
entries of a small test file:

```sh
apt-get update && apt-get install -y git gcc make libzstd-dev liblzma-dev curl
git clone https://github.com/oneforge-ai/tinyzim && cd tinyzim
make tinyzim
curl -fL -o build/small.zim https://raw.githubusercontent.com/openzim/zim-testing-suite/0.10.0/data/noTitleListingV0/small.zim
build/tinyzim ls build/small.zim
```

| I want to ... | Page |
|---------------|------|
| read a ZIM file in my C program | [Read a ZIM file in C](docs/read-a-zim-file-in-c.md) |
| look up a function of the C library, or use the shared library | [The library](docs/library.md) |
| read a ZIM file in Python | [tinyzim for Python](python/README.md) |
| convert a ZIM file to text, one line of JSON for each page | [ZIM to JSON Lines](docs/zim-to-jsonl.md) |
| write all files of a ZIM file into a folder | [Extract](docs/extract.md) |
| list, find, print, or check entries on the command line | [The command-line tool](docs/tool.md) |
| get one program file for x86-64 or ARM Linux that needs no library | [The static programs](docs/static-builds.md) |
| run the tests, or see what they cover | [The checks](docs/checks.md) |
| use `tinyzim` in the Kiwix adapter of Carry-On | [czim.h on tinyzim](contrib/carry-on/README.md) |

The library is C11 code with the MIT licence, and it needs only libzstd and
liblzma. It only reads: it writes no ZIM file. If you want to read Wikipedia
offline with a finished application, use [Kiwix](https://kiwix.org).

## How it differs from other readers

- [libzim](https://github.com/openzim/libzim) is the reference
  implementation of the format. It is C++ code with the licence GPL-2.0. It
  needs ICU, and it can use Xapian for a full-text search. It also writes ZIM
  files. `tinyzim` is C code with the MIT licence. It needs no ICU, no
  Xapian, and no C++. It has no full-text search.
- Readers in other languages exist, for example
  [go-zim](https://github.com/dps/go-zim) in Go. Plugins in Lua for the
  e-reader program KOReader exist too, for example
  [localwiki.koplugin](https://github.com/nar-io/localwiki.koplugin).
  `tinyzim` is a library with a C interface.

This page does not compare the speed of the readers.

## Build it

You need a C compiler, GNU make, libzstd, and liblzma. The first command
above installs them on Debian 13 and Ubuntu 24.04.
[The packages](docs/checks.md#the-packages) has the command for Fedora 45 and
for Alpine 3.25.

```sh
make tinyzim    # the tool: build/tinyzim
make lib        # the static library: libtinyzim.a
make shared     # the shared library: build/libtinyzim.so
```

There is no `make install`. We ran these builds and `make check` only on
x86-64, on these systems:

| System | Compiler | libzstd | liblzma | Python |
|--------|----------|---------|---------|--------|
| Debian 13 | gcc 14.2.0, and clang 19.1.7 | 1.5.7 | 5.8.1 | 3.13.5 |
| Fedora 45 | gcc 16.2.1 | 1.6.0 | 5.8.3 | 3.15.3 |
| Alpine 3.25 (musl) | gcc 15.2.0 | 1.6.0 | 5.8.5 | 3.14.11 |
| Ubuntu 24.04 | gcc 13.3.0 | 1.5.5 | 5.4.5 | 3.12.3 |

For `clang` on Debian 13, install the package `clang` too, and add `CC=clang`
to the `make` command.

`scripts/build-static.sh` builds three static programs with Docker: for
x86-64, for 64-bit ARM, and for 32-bit ARM. We tested the two ARM programs
only in QEMU, an emulator.

## Use the tool

These commands print one entry, find an article by the start of its title,
do a full check of the file, and write its files into the new folder
`build/small`:

```sh
build/tinyzim cat build/small.zim main.html
build/tinyzim find-article build/small.zim Test
build/tinyzim check build/small.zim
build/tinyzim extract build/small.zim build/small
```

`find-article` prints this line: the index, the namespace, the path, the
title, and the MIME type.

```text
1	C	main.html	Test ZIM file	text/html
```

[docs/tool.md](docs/tool.md) tells about each command, the exit codes, and the
limits. [docs/extract.md](docs/extract.md) tells about `extract`.

## Use the library

The folder `examples/` has three short programs. This one prints the path and
the title of the first 10 articles whose title starts with a text:

```sh
cc -Iinclude examples/find_title.c libtinyzim.a -lzstd -llzma -o build/find_title
build/find_title build/small.zim Test
```

[Read a ZIM file in C](docs/read-a-zim-file-in-c.md) shows the code of the
three programs. The comments of [include/tinyzim.h](include/tinyzim.h) tell
about each function and its errors.

## Use it from Python

The module `tinyzim.reader` has the call names of `libzim.reader` for the
reading of entries, with no search and no writer. It needs Python 3.10 or
later. The last command writes the text of each HTML page as one line of JSON:

```sh
apt-get install -y python3 python3-venv
python3 -m venv build/venv
build/venv/bin/pip install ./python
build/venv/bin/python python/examples/list_entries.py build/small.zim
build/venv/bin/python -m tinyzim.jsonl build/small.zim
```

[python/README.md](python/README.md) tells which calls are absent, and how
the module is different from `libzim.reader`. The module is not on PyPI.

## Check it

`make check` compares the library with a second reader in Python
(`ref/zimref.py`), and it tests invalid files and changed files:

```sh
apt-get install -y binutils time
export TINYZIM_DATA=$HOME/tinyzim-data
scripts/get-data.sh
make check
```

[docs/checks.md](docs/checks.md) tells about each check, the test files, and
the measurements. On Debian 13, Fedora 45, and Alpine 3.25, one part of the
check of the Python module fails, because the leak detector gives no report
there. That page tells why.

## The limits

- It finds a title only by its first bytes. It does not ignore the
  difference between capital letters and small letters. It has no full-text
  search.
- It reads major versions 5 and 6 of the format. It reads clusters with no
  compression, with XZ, and with Zstandard. It does not read the older
  compressions zlib and bzip2.
- The C library keeps no cache. Each call for a content decompresses its
  cluster from the start. The cluster reader reads all contents of one cluster
  in one pass. The Python module uses it, and it keeps the last clusters.
- A handle is not safe for use by two threads at the same time.
- No check ran on a big-endian system, on an ARM device, or on an e-reader.
  The ARM programs ran only in QEMU.

### The memory

`tinyzim cat` keeps one full content in memory. `tinyzim check` does not.
For a Wikipedia file of 364603062 bytes, the peak memory is 77568 KiB for
`cat` of the largest content (78571637 bytes), and 4608 KiB for `check`. The
limits of `make check-large` are 96000 KiB and 6144 KiB: at most 1.5 times
the measured values, so that a second copy of a content makes the check
fail. `docs/checks.md` has the full table. The library sets no limit for the
memory of the decoders.

## The version

This is version 0.1.0. Before 1.0, a new version can change functions and
error codes. `TZ_ABI_VERSION` increases when the binary interface changes.
The shared library has the SONAME `libtinyzim.so.<TZ_ABI_VERSION>`.

## Tell us what you use it for

[Open a new issue](https://github.com/oneforge-ai/tinyzim/issues/new), also when
all is well. Please write:

- your system, for example the device and the Linux version
- the kind of ZIM file, for example a Wikipedia file and its size
- what is absent in `tinyzim` for your work

A report of a defect is welcome too. We do not promise an answer, or a time
for an answer. This repository is a copy of a tree that changes in a different
place, so pull requests get no merge here.

## Sources

AI agents wrote the code and the tests from the specification. They read no
code of libzim.

- **The specification.** The page
  [ZIM file format](https://wiki.openzim.org/wiki/ZIM_file_format) of the
  openZIM wiki, revision 31500 of 2026-09-12, and two more pages:
  [Search indexes](https://wiki.openzim.org/wiki/Search_indexes) (revision
  31305) and [ZIM file format old namespace](https://wiki.openzim.org/wiki/ZIM_file_format_old_namespace)
  (revision 31302). Their licence is
  [CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/). This
  licence also applies to the short quotes from these pages in this
  repository.
- **The test files.** They come from
  [zim-testing-suite](https://github.com/openzim/zim-testing-suite), tag
  0.10.0. That repository shows no licence, so the files are not here. This
  repository has only their addresses, sizes, and checksums.
- **The large file.** `wikipedia_en_100_full_2026-11.zim` from
  https://download.kiwix.org. It is not here. `tests/large-cat.txt` has the
  paths and the checksums of some of its entries.
- **MD5.** Written from the algorithm in RFC 1321, and not from the code in
  it. **SHA-256** (only in the tests): written from FIPS 180-4.
- **The libraries.** libzstd has the licence BSD-3-Clause or GPL-2.0.
  liblzma is in the public domain (5.4.5) or has the licence 0BSD (5.8.5).
  Their code is not here.

## The licence

MIT, see `LICENSE`.
