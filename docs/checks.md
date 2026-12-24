# The checks

`make check` is the main check of the library and of the tool. Each target
below ends with exit code 0 when each of its tests passes.

| Target | What it tests | What it needs |
|--------|---------------|---------------|
| `make check` | the library and the tool: `check-ref`, `check-lib`, `check-shared`, the two change tests, and each part of this page that names `make check` | the test files |
| `make check-ref` | the reference reader (`make check` runs it) | the test files |
| `make check-shared` | the shared library (`make check` runs it) | the test files |
| `make check-lib` | the rules of the library with `nm` (`make check` runs them): no exit, no abort, no print, no global data | nothing |
| `make check-m32` | a compile with `-m32`, and a run of the unit tests | a 32-bit C library |
| `make check-fuzz` | copies of a test file with random changes | the test files |
| `make check-fuzz-articles` | the same for the listings of titles | the test files |
| `make check-large` | the tool on a file of 364603062 bytes | the large file |
| `make check-python` | the Python module in `python/` | the test files, `python3-venv`, and a network connection |
| `make check-carry-on` | `contrib/carry-on/czim_tinyzim.c` ([its page](../contrib/carry-on/README.md)) | the test files, and `czim.h` of Carry-On |
| `make check-4g` | positions above 4 GiB | a 32-bit C library |
| `make check-4g-blobs` | blob offsets above 4 GiB | a 32-bit C library |
| `make check-4g-window` | a new window of blob offsets above 4 GiB | a 32-bit C library |

The 64-bit test programs use the sanitizers for addresses and for undefined
behavior. The `-m32` build does not use them.

No target runs these scripts. Run them in the folder of this repository:

| Script | What it tests | What it needs |
|--------|---------------|---------------|
| `tests/check-docs.py` | each relative link and each file name in the pages, and that `README.md` has a link to each page | nothing |
| `tests/check-examples.sh` | the programs of `examples/` and the page [Read a ZIM file in C](read-a-zim-file-in-c.md): the programs and the outputs on the page, and a comparison with `ref/zimref.py` | the test files |
| `tests/check-python-jsonl.sh` | the command `python -m tinyzim.jsonl` (`tests/test_python_jsonl.py`), and the example of [its page](zim-to-jsonl.md) | the test files |
| `tests/check-python-more-calls.sh` | the calls of the Python module from `get_metadata_item` to `has_fulltext_index` (`tests/test_python_more_calls.py`), and the lists of calls in `python/README.md` | the test files |
| `tests/compare_python_more_calls.py <folder>` | the same calls in `tinyzim` and in `libzim`, for each ZIM file of the folder | the two Python packages |
| `tests/check-static.sh <folder>` | the three static programs, compared with the normal build ([its page](static-builds.md)) | Docker, the test files, and a network connection |
| `tests/check-python-packages.sh <folder>` | the source package and the wheels that `scripts/build-python-packages.sh` makes | Docker, the test files, and a network connection |

`tests/check-docs.py commands` prints the commands of `README.md`, so that you
can run them in a new container.

## The packages

Run the command for your system as root. It installs what the build,
`make check`, and `make check-python` need. `README.md` has the versions of the
packages.

Debian 13 and Ubuntu 24.04:

    apt-get update && apt-get install -y gcc make libzstd-dev liblzma-dev binutils curl python3 python3-venv time

Fedora 45:

    dnf install -y gcc make libzstd-devel xz-devel binutils curl python3 time diffutils libasan libubsan

Alpine 3.25:

    apk add gcc make musl-dev zstd-dev xz-dev bash binutils curl python3 time grep

To build the library and the tool only, you need no more than `gcc`, `make`,
and the two packages of libzstd and liblzma, and on Alpine also `musl-dev`.
`make check` needs `curl` too, because it tests `scripts/get-data.sh`. On
Ubuntu 24.04, a target that needs a 32-bit C library needs the package
`gcc-multilib`.

The runs with a date on this page used these versions of the two libraries
(Ubuntu 24.04, amd64):

- libzstd 1.5.5 (package `libzstd-dev 1.5.5+dfsg2-2build1.1`)
- liblzma 5.4.5 (package `liblzma-dev 5.6.1+really5.4.5-1ubuntu0.4`; the
  package name says 5.6.1, but the code in it is 5.4.5)

No check ran with a version that is older than these, so the lowest version
that the code needs is not known.

The system of these runs had no 32-bit libzstd and liblzma. So the `-m32`
build has `src/codec_none.c` in place of `src/codec.c`, and a compressed
cluster gives `TZ_ERR_UNSUPPORTED` there. A 32-bit build with the decoders is
the static ARM program: `tests/check-static.sh` tests it in QEMU, an emulator.

## The test files

The test files are not in this repository. `data/files.txt` holds the
address, the sha256, and the size of each file. Put the files into a folder
out of the repository, and name that folder with `TINYZIM_DATA`:

    export TINYZIM_DATA=$HOME/tinyzim-data
    scripts/get-data.sh
    make check

`make check` fails, and does not skip, when `TINYZIM_DATA` is not set or a
file is absent.

## The reference reader

`ref/zimref.py` is a second reader in Python, written from the ZIM
specification only (https://wiki.openzim.org/wiki/ZIM_file_format, revision
of 2026-09-12). The checks compare the C reader with it. It needs Python 3,
the standard library, and the system `libzstd.so.1`.

    python3 ref/zimref.py info <file>   # the header, and the MD5 check
    python3 ref/zimref.py list <file>   # one line for each entry
    python3 ref/zimref.py dump <file>   # size and sha256 of each content

Exit code 2, with one line on stderr: a file that it cannot read. The
comment at the top of `ref/zimref.py` gives the output format.

`make check-ref` runs its self-test and its run on each file of
`$TINYZIM_DATA`. `make check` runs it too.

## The library

`make check` tests the rules of the library with `nm`, runs the unit tests,
and compares the header, the entries, and the content with `zimref.py`.

**The entries.** `make check` compares each entry with `zimref.py list`
(`tests/check-entries.sh`), and `tests/test_entries.c` tests the errors.

**The articles.** `tests/test_articles.c` tests each error of
`tz_find_article_prefix` that `docs/library.md` names, on small archives
that it writes.

**The list handle.** `make check` runs `tests/test_lists.c` (the ranges and
each error, on small archives that it writes; also in `make check-m32`) and
`tests/check-lists.py`. The script reads the bytes of each list with
`zimref.py` (the title pointer list at `titlePtrPos`, and the blob of the
listing), and compares them with `tz_list_count` and `tz_list_item`
(`tests/tz-lists.c`). Then it compares `tz_list_prefix` for the first 1, 2,
and 3 bytes and the full title of each item with the ranges that it computes
from the bytes: for each start of each title, the lowest and the highest
position of the items with that start. It prints the number of prefixes for
each file and each kind of list. It also runs `find-article` with a `<max>`
on each file with the listing, and compares the lines with `zimref.py list`.
`tests/check-find-max.sh` runs `find-article` with a `<max>` of `0`, `-1`,
and `x`, and with a prefix that an article title starts with: each run must
end with exit code 2, no output on stdout, and one line on stderr that names
`<max>`.

**The content.** `make check` compares the size and the sha256 of each
content with `zimref.py dump` (`tests/check-content.sh`, with
`tests/tz-dump.c` and the SHA-256 of `tests/sha256.c`), and
`tests/test_content.c` tests each kind of cluster and the errors on small
archives that it writes.

**The cluster reader.** `make check` compares each content through the
reader with `zimref.py dump` (`tests/check-clusters.sh`, with
`tests/tz-clusters.c`, in parts of 65536, 4093, and 1 bytes),
`tests/test_cluster.c` tests the kinds of clusters and the errors, and
`tests/check-big-cluster.sh` measures the peak RSS of `build/tinyzim check`
on one Zstandard cluster of 64 MiB in 16384 blobs (`tests/mk-big-cluster.c`;
the limit is 16000000 bytes).

## The tool

`make check` tests the tool with `tests/check-cli.sh` (the compare with
`zimref.py`, the exit codes, and copies of a test file with one defect each)
and `tests/test_check.c` (MD5, `tz_checksum`, and `tz_title_index`). For the
listings: `tests/check-articles.sh` (the answers of `tz_find_article_prefix`
for the prefixes of the title of each item of `v1`, against the content of
`v1` that `zimref.py` reads, and `find-article` on each valid file) and
`tests/check-listings.py` (copies with a defect in `v0` or `v1` and a
correct MD5: `check` ends with exit code 2). For the list handle and
`find-article` with a `<max>`: `tests/check-lists.py` (see "The library"
above).

`tests/check-defects.py` has one case for each defect that a review of the
code found, on archives that `tests/mkzim.py` makes: the checksum of a
compressed stream, a deprecated entry in a list, a pipe, a chunk that `open`
refuses, a file whose name looks like a chunk, the three checks of
`tinyzim check` for `mimeListPos`, for `mainPage`, and for the clusters
(`docs/tool.md`), and the promises of the header for the handles
(`tests/test_handles.c`). To run one case:
`python3 tests/check-defects.py build/asan d2`.

`tests/check-extract.py` tests `tinyzim extract` with the sanitizer build and
with the normal build. [The page about `extract`](extract.md) tells what it
does.

## Invalid and changed files

"Fails cleanly": exit code 2, no signal, no sanitizer report, one line on
stderr, within 10 s.

- `tests/invalid.txt` has one line for each `invalid.*` file of
  `data/files.txt`: the file, the operation that must fail (`info`, `ls`,
  `cat <path>`, or `check`), and the reason from the ZIM specification.
  `tests/check-invalid.sh` runs each line with the sanitizer build, and
  checks "fails cleanly". It also runs `check` on copies of
  `withns/small.zim` cut to 0, 40, and 80 bytes, a quarter, a half, three
  quarters of the size, and the size less 1 byte.
- `make check-fuzz SEED=<n> N=<count>` makes `<count>` copies of
  `withns/small.zim` with 1 to 4 random changes each, from the seed
  (`tests/check-fuzz.py`). For each copy, `tinyzim check` must end with
  exit code 2 (the MD5 is of each byte), and `tinyzim ls` with exit code 0,
  1, or 2; each run ends with no signal, no sanitizer report, at most one
  line on stderr, within 10 s. A copy that fails stays in
  `build/fuzz-fail/<seed>-<copy>.zim`. The same seed and count give the
  same copies.
- `make check-fuzz-articles SEED=<n> N=<count>` makes `<count>` copies of
  `noTitleListingV0/small.zim` and `<count>` copies of `nons/small.zim`,
  with 1 to 4 random changes each; the changes go more often into the
  bytes of the listings (`tests/check-fuzz-articles.py`). For each copy,
  `tinyzim check` must end with exit code 2, and `find-article` (the
  prefixes "", "Test", and "M") and `find-title` (the prefix "Test") with
  exit code 0, 1, or 2; each run fails cleanly or gives a result. A copy
  that fails stays in `build/fuzz-fail/articles-<seed>-<folder>-<copy>.zim`.

`make check` runs all three, the change tests with `SEED=1 N=100`.

In an earlier version, two kinds of `invalid.*` file failed only by the MD5
in `check`. Now the library finds the defect before the MD5:

- The title pointer list of `invalid.outofbounds_titleptrpos.zim` is out
  of the archive. `tz_title_list` gives `TZ_ERR_RANGE` for it, and
  `check` fails at the title pointer list. `TZ_ERR_NO_TITLE_LIST` is only
  for `titlePtrPos` 0xffffffffffffffff, the value of the files of version
  6.3. The specification gives no value for "no title pointer list".
- The MIME type list of `invalid.bad_mimetype_list.zim` has no zero byte
  up to the first cluster. The list follows directly after the header, so
  `tz_open` ends the list at the first part of the archive after
  `mimeListPos`: the path pointer list, the title pointer list, the
  cluster pointer list, the checksum, or cluster 0. A list with no end
  before that part gives `TZ_ERR_FORMAT`, and `info` fails.

`tests/check-fixed-md5.py` (in `make check`) writes the correct MD5 into a
copy of each of these 3 files, and `check` must fail cleanly with a message
that does not name the MD5. Its control: copies of the 3 `small.zim` files
with the same rewrite of the MD5 pass `check`.

## The large file: make check-large

`make check` does not need the large file. `make check-large` tests the
release build `build/tinyzim` on the file of `data/files-large.txt`:
`wikipedia_en_100_full_2026-11.zim`, the "top 100" English Wikipedia of
Kiwix (364603062 bytes, 52402 entries, 379 clusters). Put it into a
different folder, and name that folder with `TINYZIM_DATA_LARGE`:

    export TINYZIM_DATA_LARGE=$HOME/tinyzim-data-large
    scripts/get-data.sh --large   # into $TINYZIM_DATA_LARGE/wikipedia/
    make check-large

`tests/check-large.sh` checks, in this order:

1. The file has the sha256 and the size of `data/files-large.txt`.
2. `tinyzim check` ends with exit code 0, a line `checksum equal`, and
   `ok`.
3. `tinyzim ls` gives `entryCount` lines, and is equal to `zimref.py list`.
4. The sample `tests/large-cat.txt` (729 entries: for each of the 379
   clusters with content, the content entries with the lowest and the
   highest blob number; `tests/mk-large-sample.py` wrote it): the sha256
   of `tinyzim cat` is equal to the sha256 of the line and to that of
   `zimref.py dump`, and each cluster with content has an entry in the
   sample (`tests/check-large-sample.py`).
5. `scripts/zim-split.py` makes a split copy in 4 chunks
   (`<name>.zimaa` to `<name>.zimad`) in a temporary folder. It cuts the
   file at the start of a cluster only (the ZIM specification, "Split ZIM
   archives in chunks"). `tests/check-chunks.py` checks the cuts, and
   `tinyzim ls` and `tinyzim check` on the copy give the same output as
   on the whole file.
6. The memory limits (`tests/check-large-memory.sh`): the peak RSS of
   `tinyzim cat` of the largest content is below `MEM_LIMIT_CAT_KB`
   (96000 KiB), and the peak RSS of `tinyzim check` is
   below `MEM_LIMIT_CHECK_KB` (6144 KiB). See "The memory" below.

It fails, and does not skip, when `TINYZIM_DATA_LARGE` is not set or the
file is absent; the message names the variable or the file. The variables of
the controls: `LARGE_SAMPLE=<a changed copy of tests/large-cat.txt>` (a
different sample) and `SPLIT_DROP=ab` (the split copy has no chunk `ab`);
both make the check fail. `SPLIT_CHUNKS=<n>` (3 or more) sets the number of
chunks. `MEM_LIMIT_CAT_KB=1024` or `MEM_LIMIT_CHECK_KB=1024` makes the
memory check fail.

One run on one x86-64 system with Ubuntu 24.04 (2026-12-21, the file in the
page cache): 10.26 s. `make check` runs `tests/test-large-scripts.sh`, the
self-test of these scripts, with no large file.

## The memory

The peak of `cat` is the decoder window, one content, and a constant; the
file sets the first two. So a number for one file is not the number of the
library. The table gives the numbers for
`wikipedia_en_100_full_2026-11.zim`.

The facts of the file (`python3 tests/zim-facts.py <file>`; the script reads
the file with `ref/zimref.py`, not with tinyzim):

| Fact | Value |
|------|-------|
| Clusters for each compression | 311 Zstandard, 68 with no compression, 0 XZ (379 in all) |
| Decoder window | 8 MiB (8388608 bytes) in each of the 311 Zstandard clusters (the frame header; `zstd -lv` gives the same) |
| Largest content | 78571637 bytes: entry 47679, `C/_assets_/0c70a452f799bfe840676ee341124611/The_March_(1964_film).webm.240p.vp9.webm`, in cluster 331 (no compression) |
| Largest content in a Zstandard cluster | 1469198 bytes: entry 44885, `C/Lady_Gaga`, in cluster 159 |
| Largest decompressed cluster | 78571645 bytes: cluster 331 (no compression, 1 blob) |
| Largest decompressed Zstandard cluster | 2097148 bytes: cluster 102 (158 blobs) |

The peak RSS (`/usr/bin/time -f "%M"`, in KiB) of the release build
`build/tinyzim` (`make tinyzim`, `-O2`), with the output to `/dev/null`.
Measured on 2026-12-21, on one x86-64 system with Ubuntu 24.04, with libzstd
1.5.5. Each command ran 5 times, and the 5 values were equal. `<file>` is
`$TINYZIM_DATA_LARGE/wikipedia/wikipedia_en_100_full_2026-11.zim`.

| Command | Peak RSS (KiB) | Exit code |
|---------|---------------:|----------:|
| `build/tinyzim info <file>` | 1536 | 0 |
| `build/tinyzim ls <file>` | 1536 | 0 |
| `build/tinyzim find-title <file> "Albino li"` | 1536 | 2 (the file has no title pointer list) |
| `build/tinyzim find-article <file> "Albino li"` | 1536 | 0 |
| `build/tinyzim cat <file> "C/_assets_/0c70a452f799bfe840676ee341124611/The_March_(1964_film).webm.240p.vp9.webm"` (the largest content, no compression) | 77568 | 0 |
| `build/tinyzim cat <file> C/Lady_Gaga` (the largest content in a Zstandard cluster) | 4608 | 0 |
| `build/tinyzim check <file>` | 4608 | 0 |

`cat` keeps the whole content in memory (`tz_content_alloc`), so the largest
content sets its peak: 78571637 bytes are 76730 KiB of the 77568 KiB.
`check` reads each cluster with the cluster reader in parts of a fixed size,
so no content size is in its peak. The peak of `check` also has 18 bytes for
each entry: the arrays `kind` (1), `target` (4), `state` (1), and `refs`
(12) of `cli/tinyzim.c`, for `entryCount + 1` entries, about 943 KB for
52402 entries. This part grows with the count of entries, not with the
window. The decoder can allocate a buffer of the window size (8 MiB here),
but the peak RSS counts only the pages that the decoder writes, and the
largest Zstandard cluster has 2097148 bytes. The file has no XZ cluster, so
no number here is for the XZ decoder. The library sets no cap on the decoder
memory (`src/codec.c`; the default window limit of libzstd, and no
`memlimit` of XZ).

The limits of `make check-large` (step 6 above):

| Limit | Value (KiB) | Measured (KiB) | Ratio |
|-------|------------:|---------------:|------:|
| `MEM_LIMIT_CAT_KB`: `cat` of the largest content | 96000 | 77568 | 1.24 |
| `MEM_LIMIT_CHECK_KB`: `check` | 6144 | 4608 | 1.33 |

The reason of the limits: each limit is at most 1.5 times the measured
value, so a second copy of the largest content in `cat`, or a buffer of one
cluster in `check` (the peak of `check` was 90864 KiB before it used the
cluster reader), makes the check fail. The margin is for a different libc,
kernel, or decoder version. On a different machine, measure again before you
change a limit.

## The reads of find-article

In the large file, 41 articles have a title that starts with "Al".
`tinyzim find-article <file> "Al" 20` makes 95 more `pread64` calls than
`tinyzim find-article <file> "Al" 1` (`strace -f -e trace=pread64`).

## Positions above 4 GiB: make check-4g

A full Wikipedia has more than 4 GiB, and on a FAT32 device it is in chunks
below 4 GiB. `make check-4g` tests reads at positions above 4 GiB. It needs
no test file:

    make check-4g

1. `tests/mk-4g.c` writes two sparse archives into a new folder of
   `${TMPDIR:-/tmp}`, with no use of the library (`tests/zim4g.h` gives
   the layout):
   - `one.zim`, one file of 4296016476 bytes: cluster 0 is an extended
     cluster with no compression and one blob of 4 GiB + 1 MiB (zero
     bytes and a known text at its end). The second cluster (3 small
     contents), the listing `X/listing/titleOrdered/v1`, the entries, and
     the three pointer lists start above 4 GiB.
   - `split.zimaa` to `split.zimac`, one archive of 4831838875 bytes in 3
     chunks, each below 4 GiB: two clusters with no compression and one
     blob of 2.25 GiB each, then the small contents, the listing, the
     entries, and the lists in the last chunk. Each cut is at the start of
     a cluster.
   It checks these positions and prints them.
2. `tests/test_4g.c` opens each archive, in the 64-bit build (with the
   sanitizers) and in the `-m32` build: 4 runs, one line `check-4g <build>
   <archive>: ok` each. It reads each large blob with the cluster reader
   (its size, the zero bytes, and the known text), the size of each large
   blob with `tz_content`, each small content, the listing, one entry by
   its path, and one entry by a prefix of its title (`find-article` and
   `find-title`).
3. `tests/check-4g.sh` removes the archives and the folder at its end,
   also when a run fails.

The archives use some KiB on an ext4 file system, which keeps the zero bytes
as holes. On a file system with no sparse files, they use 9127855351 bytes
(8.5 GiB). Each cluster has no compression, because the `-m32` build has no
decoder. One run on one x86-64 system with Ubuntu 24.04 (2026-12-22, the
build included): 8.21 s.

## Blob offsets above 4 GiB: make check-4g-blobs

In `make check-4g`, the extended cluster has one blob, so its offsets are 16
and 4296015888. A reader that cuts the second offset to 32 bits gets
1048592, which is still in order. `make check-4g-blobs` has an archive where
such a cut breaks the order of the offsets. It needs no test file:

    make check-4g-blobs

1. `tests/mk-blobs4g.c` writes the sparse archive `blobs.zim` (5368709465
   bytes) into a new folder of `${TMPDIR:-/tmp}`, with no use of the
   library (`tests/blobs4g.h` gives the layout). Cluster 0 is an extended
   cluster with no compression and three blobs: 3 GiB and 2 GiB (zero
   bytes, and a known text at the start and at the end of each), and a
   small text of 63 bytes. Its blob offsets are 32, 3221225504,
   5368709152, and 5368709215. Cut to 32 bits, the last two are
   1073741856 and 1073741919, which are less than 3221225504. It checks
   these offsets and prints them.
2. `tests/test_blobs4g.c` opens the archive, in the 64-bit build (with the
   sanitizers) and in the `-m32` build: 2 runs, one line `check-4g-blobs
   <build>: ok` each. It reads each blob to its end with the cluster
   reader (the blob number, size, and offset of each part, the known
   texts, and the zero bytes), and the size of each blob with
   `tz_content` (and the small text).
3. `tests/check-4g-blobs.sh` removes the archive and the folder at its
   end, also when a run fails.

One run on one x86-64 system with Ubuntu 24.04 (2026-12-22, the build
included): 5.1 s.

## A new window of blob offsets above 4 GiB: make check-4g-window

The cluster reader keeps 8192 blob offsets at a time (`TZ_WINDOW` in
`src/content.c`). For the next offsets, it goes back to the start of the
cluster, and then returns to its position. `make check-4g-window` tests this
return at a position above 4 GiB. It needs no test file:

    make check-4g-window

1. `tests/mk-window4g.c` writes the sparse archive `window.zim` (4296284949
   bytes) into a new folder of `${TMPDIR:-/tmp}`, with no use of the library
   (`tests/window4g.h` gives the layout). Cluster 0 is an extended cluster
   with no compression: a blob of 4 GiB + 1 MiB, then 20000 small blobs.
   Each small blob is its number as text. The reader needs two new windows.
   If `TZ_WINDOW` becomes too large for this, the check fails.
2. `tests/test_window4g.c` reads each blob with the cluster reader and
   compares its bytes, in the 64-bit build (with the sanitizers) and in the
   `-m32` build: 2 runs, one line `check-4g-window <build>: ok` each.
3. `tests/check-4g-window.sh` removes the archive and the folder at its
   end, also when a run fails.

One run on one x86-64 system with Ubuntu 24.04 (2026-12-22, the build
included): 6.2 s.

## The shared library: make check-shared

`make check-shared` (`make check` runs it too). Before the commands below,
`tests/test_check_shared.py` tests how the script finds the structs of a
header:

1. `tests/check-shared.py exports`: the sorted names of the functions of
   `nm -D --defined-only build/libtinyzim.so` are equal to the sorted names
   of the functions that the header declares. It prints the count. An
   extra symbol, for example a `tz__` function, fails, and the message
   names it.
2. `tests/check-shared.py run`: it loads the library with `ctypes`, and
   loads each file `tests/shared_*.py` as one part, in the order of the
   names. For each valid file of `data/files.txt` (as for
   `tests/check-content.sh`), `tests/shared_core.py` compares each entry
   with `zimref.py list`, and the size and the sha256 of each content
   (`tz_content_alloc`, `tz_content`, and the cluster reader) with
   `zimref.py dump`. It prints the two counts for each file. When a part
   records the `ctypes` copy of a struct (`t.struct`), before a call uses
   it, the script compares the fields, the size, and the offset of each
   field with the values of a small C program that it writes and compiles
   with `$(CC)`. Each struct of the header must have a copy. The script
   reads the forms `typedef struct <tag> { ... } <name>;`,
   `typedef struct { ... } <name>;`, and
   `typedef enum <tag> { ... } <name>;`. One rule covers all other forms:
   each `{` of the header, with no comments and no preprocessor lines, must
   belong to `extern "C"`, or to a struct or an enum that the script reads.
   For each other `{`, for example of `struct <tag> { ... };`, of a union,
   of an enum with no tag, or of a function with a body, both commands
   fail, and the message has the text around it. The script does not expand
   macros: it does not see a `{` that only a `#define` has. Last, `run`
   fails when a function of the header was not called by a part.
3. `tests/check-soname.sh`: the SONAME of the library is
   `libtinyzim.so.<TZ_ABI_VERSION>`. A small program that is linked with the
   library runs. In a copy of the source with the next ABI number, the
   SONAME has that number.

The rule of the parts: the check of the called functions uses the calls of
all parts together. A change that adds a function, or a struct, to the
header adds a new part `tests/shared_<name>.py` with a function `run(t)`.
The part declares each function that it calls with
`t.fn(name, restype, argtypes)`, and each new struct with
`t.struct(cls, "<C name>")`. It can import the ctypes copies of an earlier
part (`from shared_core import EntryInfo`). It changes no earlier part.
`tests/shared_lists.py` is the part of the list handle.

## The Python module: make check-python

`tests/check-python.sh` runs these parts at the same time. The parts
"samples", "reader", "invalid", and "examples" run two times: with the normal
C library, and with a C library that has the sanitizers for addresses and for
undefined behavior.

- **samples** (`tests/test_python_samples.py`): for each valid file of
  `data/files.txt`, the module and `ref/zimref.py` give the same path, title,
  MIME type, redirect target, size, and SHA-256 for each entry.
- **reader** (`tests/test_python_reader.py`): paths of the two kinds of
  namespaces, absent paths, redirects, metadata, split archives, the kept
  clusters, threads, and objects that live longer than their archive. It also
  compares the structs of the module with the structs of the header.
- **invalid** (`tests/test_python_invalid.py`): each file of
  `tests/invalid.txt`, cut files, and 180 files with random changes. A
  different process reads each file, with and without kept clusters. It must
  end with exit code 0 and with no text on stderr. A file with a defect that
  `tinyzim info`, `ls`, or `cat` finds must give an exception. The module
  computes the MD5 only in `check`, and this part does not call `check`. So
  the module can read a file with a defect that only `tinyzim check` finds.
- **examples** (`tests/test_python_examples.py`): the programs of
  `python/examples/` run, and they use only the names of `libzim.reader`.
- **large-content** (`tests/test_python_large_content.py`): contents of
  2147483658, 4294967295, and 4294967301 bytes have the correct size and
  SHA-256. Each archive is smaller than 256 KiB, because its Zstandard frame
  has only blocks that repeat one byte. This part runs only with the
  sanitizers. It needs approximately 10 GB of memory and one minute.
- **default-memory** (`tests/test_python_default_memory.py`): a new process
  reads the size of a content of 2147483658 bytes with the default limit of
  the cluster cache. The peak memory of that process must be less than
  256 MiB. A reader that copies the content into memory needs about 4 GiB.
- **clusters** (`tests/test_python_clusters.py`): `tests/count-decoders.c`
  counts each start of a decoder of libzstd and liblzma. In the order of the
  paths, the count is not more than 2 times the number of clusters. In the
  iteration over an archive, it is not more than the number of clusters, also
  with a limit of 3 MiB.
- **leaks** (`tests/check-python-leaks.sh`): LeakSanitizer gives no memory of
  the C library after the module read 5 files. As proof that the detector ran,
  the part needs a report about memory of Python itself. Python 3.13 on Debian 13,
  Python 3.15 on Fedora 45, and Python 3.14 on Alpine 3.25 give the detector
  nothing to report. So this part fails there, and `make check-python` fails
  too. On Ubuntu 24.04, with Python 3.12, all 13 parts pass.
- **install** (`tests/check-python-install.sh`): `pip` installs the module
  into a new virtual environment, and the module reads a file there.
