# czim.h on tinyzim

## Purpose

The Kiwix adapter of [Carry-On](https://github.com/Ping-2o/carry-on) reads
ZIM files through a C header, `czim.h`. Its implementation, `czim.cpp`,
links `libzim`, which has the GPL. `czim_tinyzim.c` implements the same
header with [tinyzim](../../README.md), which has the MIT licence. The header
does not change.

This folder is an offer. The Carry-On project did not ask for it and did not
review it.

## Files and licence

`czim_tinyzim.c` has the MIT licence, `LICENSE` of tinyzim. It is written
from `czim.h` and `tinyzim.h`, with no line of `czim.cpp`. The number that a
string function returns is the same as in `czim.cpp`.

`czim.h` is not in this repository. It is the file
`crates/carryon-adapter-kiwix/shim/czim.h` of Carry-On, and `czim_tinyzim.c`
is for its version at commit `3a2a36260c41c93df49842e00acabd45c6ddd347`.
`data/files-carry-on.txt` holds its address, sha256, and size.

## Build

It needs a C11 compiler, POSIX threads, `libzstd`, and `liblzma`. In the root
of tinyzim, with the test files in `$TINYZIM_DATA`:

    DATA_LIST_NAME=files-carry-on.txt scripts/get-data.sh
    make lib
    cc -std=c11 -O2 -pthread -Iinclude -I"$TINYZIM_DATA/shim" \
        -c contrib/carry-on/czim_tinyzim.c -o build/czim_tinyzim.o

In the tree of Carry-On, give the folder of its own `czim.h` to `-I`.

Link a program with `build/czim_tinyzim.o libtinyzim.a -lzstd -llzma
-pthread`. It does not need `libzim` or a C++ runtime.

`make check-carry-on` tests the file. It needs the test files
(`$TINYZIM_DATA`, `scripts/get-data.sh`) and `czim.h` (the first command
above). It stops when `czim.h` is absent or has a different sha256. It
compares each entry of each valid sample file with `ref/zimref.py`, and it
runs the tests with no sanitizer and with AddressSanitizer and
UndefinedBehaviorSanitizer.
`make check` does not run it.

## What it does

- **Paths.** In an archive with the new namespaces (version 6.1 or later), a
  path is the path in the namespace `C`, for example `index.html`. In an
  older archive, a path is `<namespace>/<path>`, for example `A/index.html`.
- **Redirects.** `czim_item_open` and `czim_main_path` follow up to 64
  redirects. A longer chain, or a loop, gives a failure.
- **Entry count.** `czim_entry_count` gives the number of entries in the
  namespace `C`. In an older archive, it gives the number of all entries.
- **Strings.** A string function returns the length of the string plus 1, for
  the zero byte at its end, as `czim.cpp` does. A call with `buf` NULL gives
  this number and writes nothing. A result that is larger than `buf_len`
  means that the string was cut.
- **Archive with no title.** `czim_title` returns 0, as `czim.h` says. An
  empty title returns 1.
- **Title of the archive.** A title with a zero byte, or of more than 1 MiB,
  gives an error.
- **Split archives.** `czim_open` takes the name of a chunk, or the logical
  name `<name>.zim` when that file does not exist.
- **Close.** An item holds its archive, so `czim_close` before
  `czim_item_close` is safe.

## What can differ from `libzim`

We did not build or run `libzim`, so we did not compare the two. These are
the limits of this file:

- **No title.** From the source of `czim.cpp`, we infer that it returns -1
  for an archive with no title. Then `info()` of the Rust code gives no title
  with `czim.cpp`, and an empty title with this file.
- **Direct access.** `czim_item_direct_access` always gives 0 ("not
  available"), as the header permits, or -1 for a NULL argument.
- **`czim_open_noxapian`** is the same as `czim_open`: tinyzim has no
  full-text search.
- **Threads.** More than one thread can use one archive, but one lock
  serializes the calls that read it. Two items of one archive do not
  decompress at the same time. The Rust code of the adapter quotes `libzim`:
  "all methods of `Archive` are threadsafe".
- **No cache between items.** Each `czim_item_open` decompresses its cluster
  from the start up to the item. A program that opens many items of one
  cluster does that work again for each.
- **Order of reads.** Reads of one item in order need one decompression of
  its cluster. A read before the last 64 KiB part that the file holds starts
  again from the start of the cluster.
- **Memory.** An open item that is larger than 64 KiB holds one decoder, its
  window, and four buffers of about 64 KiB each, until the file has read to
  the end of the item. After that, and for a smaller item, it holds one
  buffer of 64 KiB. One exception: an item that is blob
  8193 or later of its cluster is held whole in memory from
  `czim_item_open` to `czim_item_close`. Without this, tinyzim decompresses
  such a cluster more than one time.
- **Checksums.** It does not check the MD5 of the archive. As in tinyzim, a
  changed byte in a compressed cluster can give wrong content with no error,
  for an item that is not the last of its cluster.
- **Formats.** It reads major versions 5 and 6, and clusters with no
  compression, with XZ, and with Zstandard. It does not read zlib or bzip2
  clusters, or the `*.zim.embedded.multi` test files.

## What we did not test

- The Rust code of Carry-On: we did not build it, and we did not run its
  tests with this file.
- The Carry-On build script (`build.rs`). It compiles `czim.cpp` and links
  `libzim`. It must compile `czim_tinyzim.c` and the C files of tinyzim in
  `src/` (not `codec_none.c`) instead, and link `libzstd` and `liblzma`.
- macOS, iOS, Android, Windows, a 32-bit build, and a big-endian system. The
  tests ran on Linux x86-64 only. Windows has no POSIX threads by default.
- A partially downloaded (sparse) archive.
- Large archives. The largest sample file has 9 MB.
