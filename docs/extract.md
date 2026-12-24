# Write all files of a ZIM file into a folder

    make tinyzim
    build/tinyzim extract <file> <folder>

`extract` writes each page, image, and other file of the user into
`<folder>`. The folder must be empty, or it must not exist. The folder that
holds it must exist. For example:

    build/tinyzim extract wikipedia_en_100_full_2026-11.zim wikipedia

On success, the exit code is 0, and the tool prints three lines:

    files 48548
    changed names 4
    redirects 3838

## Which entries become files

One content entry gives one file. The content of the file is the content of
the entry, with no change.

| Archive | Namespaces | Path of the file |
|---------|------------|------------------|
| major version 6, minor version 1 or more | `C` | `<path>` |
| an older archive | `A` (articles), `I` and `J` (images and files), `-` (layout, for example CSS) | `<namespace>/<path>` |

The metadata, the search indexes, and the other namespaces give no file. Use
`tinyzim ls` and `tinyzim cat` for them.

When two entries have the same content in the archive, each entry gives its
own file.

## The rule for the names

A path in an archive is data from outside. Some paths cannot be the path of a
file, or they point out of the folder. The parts of a path are the texts
between the `/`. A part is **bad** when one of these lines is true:

- It is empty. A path with `/` at its start or at its end, or with `//`, has
  an empty part.
- It is `.` or `..`.
- It has more than 255 bytes.
- It starts with `_tinyzim_`. The tool keeps these names for itself.
- It is a folder, and it ends after byte 1024 of the path.

A file gets a new name when its path has a bad part, or when its path is also
the folder of a different file. This is the new name:

    <the folders before the first bad part>/_tinyzim_<index>_<last part>

`<index>` is the index of the entry, the first field of `tinyzim ls`. Two
entries have different indexes. No file keeps a path with a part that starts
with `_tinyzim_`, and the names of the two lists below have no index. So the
new name is different from each other name.

When the new last part has more than 255 bytes, the tool cuts it to 255 bytes
or less. It keeps the extension (at most 16 bytes, with the dot), and it does
not cut a UTF-8 character.

| Path in the archive | Index | Path of the file |
|---------------------|-------|------------------|
| `../x` | 4 | `_tinyzim_4_x` |
| `/etc/x` | 6 | `_tinyzim_6_x` |
| `a/../../x` | 11 | `a/_tinyzim_11_x` |
| `a//b` | 12 | `a/_tinyzim_12_b` |
| `C++`, when `C++/CLI` is a file too | 7 | `_tinyzim_7_C++` |
| `C++/CLI` | 9 | `C++/CLI` |

A redirect is not a file. So a redirect `C++/CLI` does not change the name of
`C++`.

## The two lists

The tool always writes two lists into `<folder>`. The fields have one TAB
between them. Each byte below 0x20, the byte 0x7f, and the byte `\` are
`\xNN`, as in the output of `ls`. The lists have no line with the names of
the fields. The lines are in the order of `ls`.

`_tinyzim_names.tsv` has one line for each file with a new name:

| Field | Content |
|-------|---------|
| 1 | the namespace of the entry |
| 2 | the path in the archive |
| 3 | the path of the file in `<folder>` |

`_tinyzim_redirects.tsv` has one line for each redirect of the archive, of
each namespace:

| Field | Content |
|-------|---------|
| 1, 2 | the namespace and the path of the redirect |
| 3, 4 | the namespace and the path of its target |
| 5 | the path of the file at the end of the chain of redirects |

Field 5 is empty when the chain ends at an entry that is not a file of
`<folder>`, or when no end comes in 64 steps, for example in a loop. The
main page of a new archive is often the redirect `W`, `mainPage`.

## What the tool does not do in the folder

- It makes no symbolic link.
- It follows no symbolic link in `<folder>`: it opens each folder with
  `O_NOFOLLOW`, one part at a time, from its handle of `<folder>`. When
  `<folder>` itself is a symbolic link to an empty folder, the tool uses
  that folder.
- It never writes over a file: it opens each file with `O_EXCL`.

## The exit codes

| Code | Meaning |
|------|---------|
| 0 | each file is in the folder |
| 2 | the tool cannot read the archive, cannot use the folder, or cannot write a file. One line on stderr. |
| 64 | a wrong use |

The tool reads all entries before it makes the folder. A defect in an entry,
or a path pointer list that is not in order, gives exit code 2 and no folder.
A defect in a content, or a full disk, can come later. Then the folder keeps
the files that the tool wrote before, and the last file can be incomplete.
Remove the folder before you start again.

The tool reads each cluster that has a file to its end, so it finds a wrong
checksum of a compressed cluster. It does not compare the MD5 of the archive.
`tinyzim check` does.

## The limits

- The tool does not change the links in the pages. A link to a redirect, or
  to a file with a new name, does not work in the folder. A page that has a
  new name because of its folders is also in a different folder.
- There is no filter, no ZIP or tar output, and only one thread.
- The size of the output has no limit. A small archive can give very large
  files, because its clusters are compressed. Check the free space before
  you extract an archive that you do not trust.
- On a file system that does not see the difference between `a` and `A`, two
  paths can be the same file. Then the tool ends with exit code 2.
- The names keep all their other bytes, for example a line break or bytes
  that are not UTF-8. A file system can refuse such a name. Then the tool
  ends with exit code 2.
- The tool needs a POSIX system. We tested it only on x86-64 Linux.

## The test and the measurements

`tests/check-extract.py` tests the command, and `make check` runs it. It
makes archives with the paths of the table above and with other bad paths. It
looks for changes out of the folder, and it puts a symbolic link into the
folder while the tool writes. For each valid test file, it compares each file
with the SHA-256 of `ref/zimref.py dump`.

For `wikipedia_en_100_full_2026-11.zim` (364603062 bytes) on a network file
system, one run took 22 s, and the peak memory was 3840 KiB
(`/usr/bin/time -v`). The tool keeps 12 bytes and 1 bit in memory for each
entry, and it reads and writes the contents in parts of 65536 bytes.
