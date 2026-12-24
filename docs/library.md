# The library

The public header is `include/tinyzim.h`. The code is in `src/`. Each read
of the archive goes through one read-at function, `tz__read_at` in
`src/io.c`.

    make lib        # libtinyzim.a, with no sanitizer
    make shared     # build/libtinyzim.so, see "The shared library" below

The comments of `include/tinyzim.h` give the full text for each function:
its arguments, its result, and its errors.

## The checksum and the title pointer list

For `tinyzim check` (`src/checksum.c` and `src/entry.c`): `tz_checksum` (the
checksum at `checksumPos`, and the MD5 of the archive before it),
`tz_title_index` (one item of the title pointer list), and `tz_title_list`
(the title pointer list is in the archive, absent, or out of the archive).

## The entries

The entries (`src/entry.c`): `tz_entry_count`, `tz_entry` (an entry by its
index in the path pointer list: the namespace, the path, the title, and the
MIME index or the redirect index), `tz_find_path` (a binary search in the
path pointer list), and `tz_find_title_prefix` (a binary search in the title
pointer list for the first title that starts with the exact bytes of a
prefix; it is not a search). An archive with no title pointer list in it
gives `TZ_ERR_NO_TITLE_LIST`; the files of `noTitleListingV0` (version 6.3)
have none.

## The articles

The articles (`src/entry.c`): `tz_find_article_prefix` (a binary search in
the listing `X/listing/titleOrdered/v1` for the first article whose title
starts with the exact bytes of a prefix). It keeps no copy of the listing:
the listing is in a cluster with no compression, so the library computes its
position in the archive and reads one item of 4 bytes for each step. An
archive with no entry `X/listing/titleOrdered/v1` gives
`TZ_ERR_NO_ARTICLE_LIST`. A listing that is not usable gives
`TZ_ERR_FORMAT`, with no read out of the archive: a cluster with a
compression, a size that is not a multiple of 4, a blob that ends after its
cluster, an item of `entryCount` or more, a redirect at the path of the
listing, or a result that is not in the namespace `C`.

## The list handle

The list handle (`src/entry.c`) is for a reader that shows a list of titles
while the user types. `tz_find_title_prefix` and `tz_find_article_prefix`
give one entry and no position, and each call finds the listing again. The
handle finds the list one time:

    tz_error tz_list_open(const tz_archive *archive, tz_list_kind kind,
                          tz_list **list);
    uint64_t tz_list_count(const tz_list *list);
    tz_error tz_list_item(const tz_list *list, uint64_t position,
                          uint32_t *index);
    tz_error tz_list_prefix(const tz_list *list, char ns, const char *prefix,
                            uint64_t *first, uint64_t *end);
    tz_error tz_list_close(tz_list *list);

- `tz_list_open`: `kind` is `TZ_LIST_TITLES` (the title pointer list) or
  `TZ_LIST_ARTICLES` (`X/listing/titleOrdered/v1`). It checks the list as
  `tz_find_title_prefix` or `tz_find_article_prefix` does, with the same
  error codes (`TZ_ERR_NO_TITLE_LIST`, `TZ_ERR_NO_ARTICLE_LIST`,
  `TZ_ERR_FORMAT`). It reads no item.
- `tz_list_count`: the number of items.
- `tz_list_item`: the index in the path pointer list of the item at a
  position. It reads the 4 bytes of the item and no other byte.
  `TZ_ERR_RANGE` for a position of the count or more; `TZ_ERR_FORMAT` for
  an item of `entryCount` or more.
- `tz_list_prefix`: the range `[first, end)` of the items whose title
  starts with the exact bytes of the prefix (the comparison of
  `tz_find_title_prefix`: no case folding). Two binary searches; each step
  reads one item and one entry. `TZ_ERR_NOT_FOUND` when no item has the
  prefix. For the listing of articles, `ns` must be `C`, else `TZ_ERR_ARG`.
- `tz_list_close`: frees the handle. NULL does nothing.

The handle keeps no copy of the list. Close it before `tz_close`.

## The files that the library opens

`tz_open` reads a plain archive, an archive embedded in a different file,
and a split archive (`<name>.zimaa`, `<name>.zimab`, ...). It does not read
the multipart layout of `*.embedded.multi`. A file whose name looks like a
chunk (for example `wiki.zimfr`) is one file when `<name>.zimaa` does not
exist. A chunk that exists and that cannot be opened is an error, and not
the end of the archive.

## The content

The content (`src/content.c`): `tz_content` (into a buffer of the caller;
with no buffer, it gives the size) and `tz_content_alloc` (into a new
buffer; free it with `tz_content_free`). It reads clusters with no
compression (0 and 1), XZ (4), and Zstandard (5), with 4-byte offsets and
extended clusters with 8-byte offsets (major version 6 only). There is no
cache of clusters: each call of `tz_content` or `tz_content_alloc`
decompresses the cluster from its start to the end of the blob, in blocks,
and does not keep the whole cluster in memory. To read many blobs of one
cluster, use the cluster reader below.

## The cluster reader

The cluster reader (`src/content.c`) reads the blobs of one cluster in one
pass, in order:

    tz_error tz_cluster_open(const tz_archive *archive, uint32_t cluster,
                             tz_cluster_reader **reader);
    tz_error tz_cluster_next(tz_cluster_reader *reader, void *buf,
                             size_t buf_size, tz_blob_part *part);
    tz_error tz_cluster_close(tz_cluster_reader *reader);

`tz_cluster_open` reads and checks each blob offset of the cluster, as
`tz_content` does. Each `tz_cluster_next` gives the next part of at most
`buf_size` bytes in `buf`, and `part` gives the blob number, the size of
the blob, the position of the part in the blob, and its length; a part
with the position 0 starts a new blob. After the last blob, `part->end` is
1. The reader keeps one decoder and buffers of a fixed size: no buffer for
the whole cluster, and no buffer whose size comes from a blob offset. It
keeps at most 8193 blob offsets at a time. For a compressed cluster with
more than 8192 blobs, it decompresses the cluster again from its start for
each next 8192 blobs. `tinyzim check` uses it.

## The shared library

    make shared        # build/libtinyzim.so (-O2, -fPIC, the warnings of LIB_CFLAGS)
    make check-shared  # the exported names, and the test with ctypes

A program in a different language (for example Python with `ctypes`, or Lua
in KOReader) loads `build/libtinyzim.so`. The library exports only the
functions of `include/tinyzim.h`: the code builds with
`-fvisibility=hidden`, and the header sets the visibility `default` for its
own declarations (`#pragma GCC visibility push(default)`). The internal
functions (`tz__*`, `src/internal.h`) are not exported.

The ABI number: `TZ_ABI_VERSION` in the header (now 1), and
`tz_abi_version()` in the library. A caller writes the structs and the
signatures of the header again, so it compares `tz_abi_version()` with the
number that its copy was written for. The number increases by 1 when:

- a struct of the header changes (a field, its type, or its order);
- the signature of a function, or the value of an enum constant, changes;
- a function goes away.

A new function, a new enum constant, and a new `#define` do not increase it.

The Python module in `python/` is such a caller. `python/tinyzim/_native.py`
has its copy of the structs and of the signatures. The import fails when
`tz_abi_version()` is not the number of that copy. A change of the ABI number
needs a change of that file too. `pip` builds the C code into the package, so
the module does not use `build/libtinyzim.so`.

The SONAME of the library is `libtinyzim.so.<TZ_ABI_VERSION>`, now
`libtinyzim.so.1`. `make shared` also makes the link
`build/libtinyzim.so.1`, so that a program that you link with
`-Lbuild -ltinyzim` finds the library with `LD_LIBRARY_PATH=build`. There is
no `make install`.

The libraries that the file needs (`readelf -d build/libtinyzim.so`, the
lines `NEEDED`, on Ubuntu 24.04, amd64): `libzstd.so.1`, `liblzma.so.5`, and
`libc.so.6`. A KOReader release for Linux (v2026.07.1) has a file
`libzstd.so.1` and no `liblzma` file. So a plugin must bring its own
liblzma, or link it into the library (this repository does not do it).

`docs/checks.md` tells how the checks test each part of the library.
[Read a ZIM file in C](read-a-zim-file-in-c.md) has three programs to copy.
