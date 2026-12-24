# The command-line tool

    make tinyzim                          # build/tinyzim, with no sanitizer
    build/tinyzim info <file>             # the header, the size, the MIME types
    build/tinyzim ls <file>               # one line for each entry
    build/tinyzim cat <file> <path>       # the content of an entry, to stdout
    build/tinyzim find-title <file> <prefix>
    build/tinyzim find-article <file> <prefix> [<max>]
    build/tinyzim check <file>            # a full scan of the archive
    build/tinyzim extract <file> <folder> # each file of the archive, into a folder

The tool is `cli/tinyzim.c`. It uses only the public header
`include/tinyzim.h`.

- `info`: the 13 fields of the header in the format of `zimref.py info`,
  then `archiveSize <bytes>`, then `mimeType <index> <type>` for each MIME
  type. It does not compute the MD5; `check` does.
- `ls`: the format of `zimref.py list`: index, namespace, path, title, and
  the MIME type, `-> <index>` for a redirect, or `deprecated 0x<mimetype>`,
  separated by one TAB. Each byte below 0x20, the byte 0x7f, and the byte
  `\` are written as `\xNN`.
- `cat`: the bytes of the content. For a redirect, the content of the
  target (at most 64 redirects in a chain).
- `find-title`: one line in the format of `ls`, for the first entry, in the
  order of the title pointer list, whose title starts with the prefix.
- `find-article`: one line in the format of `ls`, for the first article, in
  the order of the listing `X/listing/titleOrdered/v1`, whose title starts
  with the prefix. The whole `<prefix>` is a title in the namespace `C`: it
  has no namespace part. For example, `find-article <file> "Albino li"`
  on `wikipedia_en_100_full_2026-11.zim` prints the entry "Albino lion".
  With `<max>` (a number of 1 or more): one line for each article
  whose title starts with the prefix, at most `<max>` lines, in the order
  of the listing. The first line is the line of `find-article` with no
  `<max>`. For example, `find-article <file> "Al" 20` on
  `wikipedia_en_100_full_2026-11.zim` prints 20 of the 41 articles whose
  title starts with "Al". The tool finds the listing and the range of the
  prefix one time (`tz_list_open`, `tz_list_prefix`), then reads one item
  and one entry for each line: on that file, 95 more `pread64` calls for a
  `<max>` of 20 than for a `<max>` of 1 (`strace -f -e trace=pread64`).
  A `<max>` of `0`, `-1`, or `x` ends with exit code 2 and one line on
  stderr, before the tool opens the file.
- `check`: each entry, each content (decompressed), each chain of
  redirects (no loop, and the end is a content entry), the order of the
  path pointer list and of the title pointer list (each entry one time in
  the title pointer list), the listings of titles (see below), and the MD5
  of the archive against the checksum in it. Deprecated entries are not in
  the order checks. The last line is `ok`.
  The header: `mimeListPos` must be 80, and `mainPage` must be
  0xffffffff or less than `entryCount`. The clusters: each cluster of the
  cluster pointer list must open (its pointer, its information byte, and
  its blob offsets), also a cluster that no entry uses. The other commands
  still read a file with one of these defects.
  The listings: when `X/listing/titleOrdered/v0` and the title pointer list
  are both in the archive, they must have the same items. When
  `X/listing/titleOrdered/v1` is in the archive, the library must be able to
  read it (as `find-article`), and each item must be less than
  `entryCount`, in the namespace `C`, and in the order of `<title>`. These
  checks print no line.

- `extract`: writes each file of the user into `<folder>`, which must be empty
  or absent. [Its page](extract.md) tells about the names of the files, the
  redirects, and the limits.

## The lists of titles

The lists of titles hold different entries:

| List | Entries | Order | Read by |
|------|---------|-------|---------|
| the title pointer list (`titlePtrPos`) | each entry, of each namespace | `<namespace><title>` | `find-title`, `tz_find_title_prefix`, `tz_list_open` with `TZ_LIST_TITLES` |
| `X/listing/titleOrdered/v0` | each entry: the same items as the title pointer list | `<namespace><title>` | `check` only |
| `X/listing/titleOrdered/v1` | the "article entries" only (they can be redirects), all in the namespace `C`; the archive creator chooses them | `<title>` | `find-article`, `tz_find_article_prefix`, `tz_list_open` with `TZ_LIST_ARTICLES` |

So `find-title` can give a resource (for example a style sheet whose path is
its title), and `find-article` gives only articles. The format of the
listings is on the page "Search indexes"
(https://wiki.openzim.org/wiki/Search_indexes). The files of
`noTitleListingV0` (version 6.3) and `wikipedia_en_100_full_2026-11.zim`
(version 6.3) have `v1` and no title pointer list; the files of `nons`
(versions 6.1 and 6.2) have the title pointer list, `v0`, and `v1`; the
files of `withns` (version 6.0) have only the title pointer list.

For each command but `find-article`, a `<path>` or a `<prefix>` is
`<namespace>/<text>` or `<text>`, for example `A/main.html` or `main.html`.
For `<namespace>/<text>`, the tool first looks in that namespace. When it
finds nothing there, or for `<text>`, it looks for the whole argument in the
default namespace: `C` for an archive of major version 6 and minor version 1
or more, and `A` for a different archive.

## The exit codes

| Code | Meaning |
|------|---------|
| 0 | a result |
| 1 | not found: no entry has the path, or no title starts with the prefix |
| 2 | a file that the tool cannot read: also a defect that `check` finds, an archive with no title pointer list for `find-title`, an archive with no listing `X/listing/titleOrdered/v1` for `find-article`, a `<max>` of `find-article` that is not a number of 1 or more, a `<folder>` that `extract` cannot use, and an output that it cannot write. One line on stderr. |
| 64 | a wrong use: no command, an unknown command, or a wrong number of arguments |

## The limits

- `find-title` and `find-article` compare the exact bytes of the prefix
  with the start of the title: no case folding, no Unicode normalization,
  and no ICU. A prefix in small letters does not find a title in capital
  letters.
- There is no search: no full-text search, and no read of the Xapian
  indexes in the archive.
- `find-title` uses the title pointer list (`titlePtrPos`) only. An archive
  of major version 6, minor version 3 or more, can have no title pointer
  list; then `find-title` ends with exit code 2, and `find-article` is the
  command for that archive. `find-title` does not read the entry
  `X/listing/titleOrdered/v0`; `check` compares it with the title pointer
  list.
- `cat` decompresses the cluster from its start to the blob, with no
  cache. `check` reads each cluster that has a content entry one time,
  with the cluster reader of the library (`tz_cluster_open`), in the order
  (cluster, blob). It opens each other cluster, and reads no blob
  of it.
- The checksum at the end of a compressed cluster: the reader compares it
  after the last blob of the cluster. For `cat` of a different blob, the
  reader stops at the end of the blob, before the checksum. `check` finds a
  changed byte there with the MD5.
- The tool does not read the multipart layout of `*.embedded.multi`.

`docs/checks.md` tells how `make check` tests the tool.
