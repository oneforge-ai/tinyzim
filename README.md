# tinyzim

`tinyzim` is a small, read-only C library and a command-line tool for ZIM
files. ZIM is the file format of Kiwix for offline copies of Wikipedia and
of other websites.

The library opens a ZIM file, lists its entries, finds an entry by its path
or by the start of its title, and gives the content. It is C11 code, and it
needs only libzstd and liblzma.

## For whom

- You write a program in C, or in a language that can call a C library, and
  the program must read ZIM files.
- You want a small number of dependencies, for example for an e-reader.
- You want to look into a ZIM file from the command line.

If you want to read Wikipedia offline with a finished application, use
Kiwix (https://kiwix.org).

## How it differs from other readers

- [libzim](https://github.com/openzim/libzim) is the reference
  implementation of the format. It is C++ code with the licence GPL-2.0. It
  needs ICU, and it can use Xapian for a full-text search. It also writes ZIM
  files. `tinyzim` is C code with the MIT licence. It needs no ICU, no
  Xapian, and no C++. It has no full-text search, and it writes no ZIM file.
- Readers in other languages exist, for example
  [go-zim](https://github.com/dps/go-zim) in Go. Plugins in Lua for the
  e-reader program KOReader exist too, for example
  [localwiki.koplugin](https://github.com/nar-io/localwiki.koplugin).
  `tinyzim` is a library with a C interface.

We did not measure `tinyzim` against a different reader.

## Build it

You need a C compiler, GNU make, libzstd, and liblzma. On Ubuntu 24.04:

    sudo apt install gcc make libzstd-dev liblzma-dev

Then, in the folder of this repository:

    make tinyzim    # the tool: build/tinyzim
    make lib        # the static library: libtinyzim.a
    make shared     # the shared library: build/libtinyzim.so

There is no `make install`. We built and tested it only on one x86-64 system
with Ubuntu 24.04, with libzstd 1.5.5 and liblzma 5.4.5.

## Use the tool

This example downloads a small test file (42098 bytes; it needs `curl`),
lists its entries, prints one entry, and does a full check of the file:

    curl -fL -o build/small.zim https://raw.githubusercontent.com/openzim/zim-testing-suite/0.10.0/data/noTitleListingV0/small.zim
    build/tinyzim ls build/small.zim
    build/tinyzim cat build/small.zim main.html
    build/tinyzim find-article build/small.zim Test
    build/tinyzim check build/small.zim

`find-article` prints this line: the index, the namespace, the path, the
title, and the MIME type.

    1	C	main.html	Test ZIM file	text/html

`docs/tool.md` tells about each command, the exit codes, and the limits.

## Use the library

This program prints the content of one entry. Write it to
`build/example.c`:

```c
#include <stdio.h>
#include "tinyzim.h"

int main(int argc, char **argv)
{
    tz_archive *archive;
    uint32_t index;
    void *data;
    size_t size;
    tz_error error;

    if (argc != 3)
        return 64;
    error = tz_open(argv[1], &archive);
    if (error == TZ_OK)
        error = tz_find_path(archive, 'C', argv[2], &index);
    if (error == TZ_OK)
        error = tz_content_alloc(archive, index, &data, &size);
    if (error == TZ_OK) {
        fwrite(data, 1, size, stdout);
        tz_content_free(data);
    } else {
        fprintf(stderr, "%s\n", tz_strerror(error));
    }
    tz_close(archive);
    return error == TZ_OK ? 0 : 2;
}
```

Then build it and run it:

    make lib
    cc -Iinclude build/example.c libtinyzim.a -lzstd -llzma -o build/example
    build/example build/small.zim main.html

The comments of `include/tinyzim.h` tell about each function and its errors.
`docs/library.md` has an overview, and the rules of the shared library.

## Use it from Python

The folder `python/` has the module `tinyzim.reader`. It has the call names
of `libzim.reader` for the reading of entries, with no search and no writer.
It needs the packages of "Build it", and Python 3.10 or later:

    python3 -m venv build/venv
    build/venv/bin/pip install ./python
    build/venv/bin/python python/examples/list_entries.py build/small.zim

[`python/README.md`](python/README.md) tells which calls are absent, and how
the module is different from `libzim.reader`. The module is not on PyPI.

## Check it

`make check` compares the library with a second reader in Python
(`ref/zimref.py`), and it tests invalid files and changed files. It needs the
test files, and these packages:

    sudo apt install binutils curl python3 time
    export TINYZIM_DATA=$HOME/tinyzim-data
    scripts/get-data.sh
    make check

`make check-python` tests the Python module. It also needs the package
`python3-venv` and a network connection, because `pip` downloads its build
tool.

`docs/checks.md` tells about each check, the test files, and the
measurements. It also has the checks for a large file, for positions above
4 GiB, and for a 32-bit build.

## The limits

- It finds a title only by its first bytes. It does not ignore the
  difference between capital letters and small letters. It has no full-text
  search.
- It reads major versions 5 and 6 of the format. It reads clusters with no
  compression, with XZ, and with Zstandard. It does not read the older
  compressions zlib and bzip2.
- The C library keeps no cache. Each call for a content decompresses its cluster from
  the start. The cluster reader reads all contents of one cluster in one
  pass. The Python module uses it, and it keeps the last clusters.
- A handle is not safe for use by two threads at the same time.
- No check ran on a 32-bit build with the decoders, on a big-endian system,
  or on an e-reader.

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

## Contributing

This repository is a copy of a tree that changes in a different place. A
report of a defect is welcome, but we do not promise an answer. Pull requests
get no merge here.

## The licence

MIT, see `LICENSE`.
