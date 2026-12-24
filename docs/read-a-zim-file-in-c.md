# Read a ZIM file in C

To read a ZIM file in C, you can use `tinyzim`, a small C11 library with the
MIT licence. ZIM is the file format of Kiwix for offline copies of Wikipedia
and of other websites. The library needs only libzstd and liblzma: no ICU, no
Xapian, and no C++. On Debian or Ubuntu, install these packages as root:

```sh
apt-get update
apt-get install -y gcc make libzstd-dev liblzma-dev curl
```

Then get the [repository](https://github.com/oneforge-ai/tinyzim). In its
folder, one command builds the library and a first program:

```sh
make lib && cc -Iinclude examples/list_articles.c libtinyzim.a -lzstd -llzma -o build/list_articles
```

This page has three programs that you can copy: a list of all articles, a
search by the start of a title, and a read of all contents. Each program is
also a file in `examples/`.

## Get a ZIM file for a test

This file has articles of the English Wikipedia about climate change. It has
8896329 bytes, and it comes from the
[test files of openZIM](https://github.com/openzim/zim-testing-suite):

```sh
curl -fsSL -o build/climate.zim https://raw.githubusercontent.com/openzim/zim-testing-suite/0.10.0/data/noTitleListingV0/wikipedia_en_climate_change_mini_2024-06.zim
```

For other files, see the [library of Kiwix](https://library.kiwix.org).

## The parts of a ZIM file

- An **entry** has a path and a title. It has a content, for example an HTML
  page or an image, or it is a redirect to a different entry. You get an
  entry by its index, from 0 to `tz_entry_count() - 1`.
- A **namespace** is one letter that groups the entries. In a new file, `C`
  has the articles, the images, and the style sheets, `M` has the metadata,
  `W` has the link to the main page, and `X` has the lists and the search
  indexes. A file of version 6.0 or older has its articles in `A`.
- A **cluster** is a block that holds the contents of one or more entries. It
  can be compressed. Then a reader must decompress it from its start to read
  one content.

The [ZIM specification](https://wiki.openzim.org/wiki/ZIM_file_format) has
all the details.

## List all articles

`examples/list_articles.c` prints the path and the title of each article, in
the order of the titles:

```c
#include <stdio.h>
#include "tinyzim.h"

static tz_error print_entry(const tz_archive *archive, uint32_t index)
{
    tz_entry_info entry;
    tz_error error = tz_entry(archive, index, &entry);

    if (error != TZ_OK)
        return error;
    printf("%s\t%s\n", entry.path, entry.title);
    tz_entry_free(&entry);
    return TZ_OK;
}

static tz_error print_articles(const tz_archive *archive)
{
    tz_list *list;
    uint64_t position;
    uint32_t index;
    tz_error error = tz_list_open(archive, TZ_LIST_ARTICLES, &list);

    if (error != TZ_OK)
        return error;
    for (position = 0; position < tz_list_count(list); position++) {
        error = tz_list_item(list, position, &index);
        if (error == TZ_OK)
            error = print_entry(archive, index);
        if (error != TZ_OK)
            break;
    }
    tz_list_close(list);
    return error;
}

int main(int argc, char **argv)
{
    tz_archive *archive;
    tz_error error;

    if (argc != 2) {
        fprintf(stderr, "usage: list_articles <file>\n");
        return 64;
    }
    error = tz_open(argv[1], &archive);
    if (error == TZ_OK) {
        error = print_articles(archive);
        tz_close(archive);
    }
    if (error != TZ_OK) {
        fprintf(stderr, "list_articles: %s: %s\n", argv[1], tz_strerror(error));
        return 2;
    }
    if (fflush(stdout) != 0 || ferror(stdout)) {
        perror("list_articles: stdout");
        return 2;
    }
    return 0;
}
```

You built this program with the first command. Run it:

```sh
build/list_articles build/climate.zim | head -n 4
```

```text
100%_renewable_energy	100% renewable energy
100,000-year_problem	100,000-year problem
100-year_flood	100-year flood
12_Characters_in_Search_of_an_Apocalypse:_On_the_Road	12 Characters in Search of an Apocalypse: On the Road
```

The creator of the file decides which entries are in the list of articles.
The list can have redirects.

An old file has no list of articles. Then this program and the next program
end with exit code 2 and this message:

```text
the archive has no article listing (X/listing/titleOrdered/v1)
```

Fault 3 below tells what to do for an old file.

## Find an article by the start of its title

`examples/find_title.c` prints the first 10 articles whose title starts with
a text. It uses a binary search, so it does not read the full list:

```c
#include <stdio.h>
#include "tinyzim.h"

#define MAX_RESULTS 10

static tz_error print_entry(const tz_archive *archive, uint32_t index)
{
    tz_entry_info entry;
    tz_error error = tz_entry(archive, index, &entry);

    if (error != TZ_OK)
        return error;
    printf("%s\t%s\n", entry.path, entry.title);
    tz_entry_free(&entry);
    return TZ_OK;
}

static tz_error print_matches(const tz_archive *archive, const char *start)
{
    tz_list *list;
    uint64_t position, end;
    uint32_t index;
    tz_error error = tz_list_open(archive, TZ_LIST_ARTICLES, &list);

    if (error != TZ_OK)
        return error;
    error = tz_list_prefix(list, 'C', start, &position, &end);
    if (error == TZ_OK && end - position > MAX_RESULTS)
        end = position + MAX_RESULTS;
    while (error == TZ_OK && position < end) {
        error = tz_list_item(list, position++, &index);
        if (error == TZ_OK)
            error = print_entry(archive, index);
    }
    tz_list_close(list);
    return error;
}

int main(int argc, char **argv)
{
    tz_archive *archive;
    tz_error error;

    if (argc != 3) {
        fprintf(stderr, "usage: find_title <file> <start of a title>\n");
        return 64;
    }
    error = tz_open(argv[1], &archive);
    if (error == TZ_OK) {
        error = print_matches(archive, argv[2]);
        tz_close(archive);
    }
    if (error == TZ_ERR_NOT_FOUND) {
        fprintf(stderr, "find_title: no title starts with \"%s\"\n", argv[2]);
        return 1;
    }
    if (error != TZ_OK) {
        fprintf(stderr, "find_title: %s: %s\n", argv[1], tz_strerror(error));
        return 2;
    }
    if (fflush(stdout) != 0 || ferror(stdout)) {
        perror("find_title: stdout");
        return 2;
    }
    return 0;
}
```

Build it and run it:

```sh
cc -Iinclude examples/find_title.c libtinyzim.a -lzstd -llzma -o build/find_title
build/find_title build/climate.zim "Climate change"
```

```text
Climate_change	Climate change
Climate_change_acronyms	Climate change acronyms
Climate_change_adaptation	Climate change adaptation
Climate_change_adaptation_in_Ghana	Climate change adaptation in Ghana
Climate_change_adaptation_strategies_on_the_German_coast	Climate change adaptation strategies on the German coast
Climate_change_and_agriculture	Climate change and agriculture
Climate_change_and_agriculture_in_the_United_States	Climate change and agriculture in the United States
Climate_change_and_birds	Climate change and birds
Climate_change_and_children	Climate change and children
Climate_change_and_cities	Climate change and cities
```

The program compares the exact bytes. The text `climate change`, with a small
`c`, finds nothing in this file. If no title starts with the text, the exit
code is 1.

## Read all contents

`examples/read_all.c` counts the contents and their bytes. It reads all
contents of a cluster in one pass:

```c
#include <inttypes.h>
#include <stdio.h>
#include "tinyzim.h"

static tz_error read_cluster(const tz_archive *archive, uint32_t cluster,
                             uint64_t *contents, uint64_t *bytes)
{
    static unsigned char buffer[65536];
    tz_cluster_reader *reader;
    tz_blob_part part;
    tz_error error = tz_cluster_open(archive, cluster, &reader);

    if (error != TZ_OK)
        return error;
    for (;;) {
        error = tz_cluster_next(reader, buffer, sizeof buffer, &part);
        if (error != TZ_OK || part.end)
            break;
        if (part.offset == 0)
            ++*contents;
        *bytes += part.length;
    }
    tz_cluster_close(reader);
    return error;
}

int main(int argc, char **argv)
{
    tz_archive *archive;
    uint64_t contents = 0, bytes = 0;
    uint32_t cluster, count;
    tz_error error;

    if (argc != 2) {
        fprintf(stderr, "usage: read_all <file>\n");
        return 64;
    }
    error = tz_open(argv[1], &archive);
    if (error == TZ_OK) {
        count = tz_header(archive)->cluster_count;
        for (cluster = 0; error == TZ_OK && cluster < count; cluster++)
            error = read_cluster(archive, cluster, &contents, &bytes);
        tz_close(archive);
    }
    if (error != TZ_OK) {
        fprintf(stderr, "read_all: %s: %s\n", argv[1], tz_strerror(error));
        return 2;
    }
    printf("%" PRIu64 " contents, %" PRIu64 " bytes\n", contents, bytes);
    if (fflush(stdout) != 0 || ferror(stdout)) {
        perror("read_all: stdout");
        return 2;
    }
    return 0;
}
```

Build it and run it:

```sh
cc -Iinclude examples/read_all.c libtinyzim.a -lzstd -llzma -o build/read_all
build/read_all build/climate.zim
```

```text
4000 contents, 34125568 bytes
```

These are all contents: also the images, the metadata, and the search
indexes. After each call of `tz_cluster_next` that does not give the end,
`buffer` has `part.length` bytes of the content number `part.blob` of the
cluster. An entry with a content has the same two numbers in
`cluster_number` and `blob_number`, so you can find the path of each content.

## Four faults that are easy to make

1. **You ask for the content of a redirect.** A redirect has no content, and
   `tz_content_alloc` gives `TZ_ERR_NOT_CONTENT`. In the test file, 16567 of
   the 20567 entries are redirects. Read the entry with `tz_entry`. If its
   `kind` is `TZ_ENTRY_REDIRECT`, continue with the entry
   `redirect_index`. This entry can be a redirect too, so set a limit for the
   number of steps.
2. **You write the namespace into the path, or you use the title as the
   path.** The namespace is a different argument:
   `tz_find_path(archive, 'C', "Climate_change", &index)`. The paths
   `C/Climate_change` and `Climate change` give `TZ_ERR_NOT_FOUND`.
3. **You expect a list of articles in each file.** A file of version 6.0 or
   older has none, and `tz_list_open` gives `TZ_ERR_NO_ARTICLE_LIST`. Then
   open the list `TZ_LIST_TITLES`, and call `tz_list_prefix` with the
   namespace `'A'`. The text `""` gives all entries of this namespace.
4. **You call `tz_content_alloc` for each entry of the file.** The library
   keeps no cache, so each call decompresses the cluster from its start
   again. For many contents, use the cluster reader, as `read_all.c` does. We
   measured the two ways on one x86-64 machine with the test file: about 3 s
   with `tz_content_alloc`, and less than 0.1 s with `read_all`.

## When libzim is the better choice

[libzim](https://github.com/openzim/libzim) is the reference implementation
of the format. Use it in place of `tinyzim` in these cases:

- You need a full-text search. `tinyzim` finds a title only by its first
  bytes.
- You want to write ZIM files. `tinyzim` only reads them.
- Your program is in C++, and the dependencies of libzim and its licence,
  GPL-2.0, are no problem for you.

## More

The comments of [`include/tinyzim.h`](../include/tinyzim.h) tell about each
function and its errors. [`docs/library.md`](library.md) has an overview, and
[`docs/tool.md`](tool.md) tells about the command-line tool.
