#define _POSIX_C_SOURCE 200809L

#include <inttypes.h>
#include <lzma.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zstd.h>

#include "czim.h"
#include "sha256.h"

#define CHUNK 4096u
#define CALLER_BUFFER 128u
#define UUID_TEXT "75757575-7575-7575-7575-757575757575"
#define MEBIBYTE (1024u * 1024u)
#define THREADS 4
#define THREAD_ROUNDS 3
#define OPEN_ROUNDS 20000

static int failures;
static const char *folder;
static const char *called[64];
static size_t called_count;
static pthread_mutex_t called_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_ulong decoder_starts;

static void note(const char *name)
{
    size_t i;

    pthread_mutex_lock(&called_lock);
    for (i = 0; i < called_count; i++) {
        if (strcmp(called[i], name) == 0)
            break;
    }
    if (i == called_count && called_count < sizeof(called) / sizeof(called[0]))
        called[called_count++] = name;
    pthread_mutex_unlock(&called_lock);
}

#define czim_open(...) (note("czim_open"), czim_open(__VA_ARGS__))
#define czim_open_noxapian(...) \
    (note("czim_open_noxapian"), czim_open_noxapian(__VA_ARGS__))
#define czim_close(...) (note("czim_close"), czim_close(__VA_ARGS__))
#define czim_uuid(...) (note("czim_uuid"), czim_uuid(__VA_ARGS__))
#define czim_title(...) (note("czim_title"), czim_title(__VA_ARGS__))
#define czim_filesize(...) (note("czim_filesize"), czim_filesize(__VA_ARGS__))
#define czim_entry_count(...) \
    (note("czim_entry_count"), czim_entry_count(__VA_ARGS__))
#define czim_main_path(...) \
    (note("czim_main_path"), czim_main_path(__VA_ARGS__))
#define czim_item_open(...) \
    (note("czim_item_open"), czim_item_open(__VA_ARGS__))
#define czim_item_close(...) \
    (note("czim_item_close"), czim_item_close(__VA_ARGS__))
#define czim_item_size(...) \
    (note("czim_item_size"), czim_item_size(__VA_ARGS__))
#define czim_item_mimetype(...) \
    (note("czim_item_mimetype"), czim_item_mimetype(__VA_ARGS__))
#define czim_item_path(...) \
    (note("czim_item_path"), czim_item_path(__VA_ARGS__))
#define czim_item_title(...) \
    (note("czim_item_title"), czim_item_title(__VA_ARGS__))
#define czim_item_read(...) \
    (note("czim_item_read"), czim_item_read(__VA_ARGS__))
#define czim_item_direct_access(...) \
    (note("czim_item_direct_access"), czim_item_direct_access(__VA_ARGS__))

ZSTD_DStream *__real_ZSTD_createDStream(void);
ZSTD_DStream *__wrap_ZSTD_createDStream(void);
lzma_ret __real_lzma_stream_decoder(lzma_stream *stream, uint64_t memlimit,
                                    uint32_t flags);
lzma_ret __wrap_lzma_stream_decoder(lzma_stream *stream, uint64_t memlimit,
                                    uint32_t flags);

ZSTD_DStream *__wrap_ZSTD_createDStream(void)
{
    atomic_fetch_add(&decoder_starts, 1);
    return __real_ZSTD_createDStream();
}

lzma_ret __wrap_lzma_stream_decoder(lzma_stream *stream, uint64_t memlimit,
                                    uint32_t flags)
{
    atomic_fetch_add(&decoder_starts, 1);
    return __real_lzma_stream_decoder(stream, memlimit, flags);
}

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__,       \
                    #cond);                                                \
        }                                                                  \
    } while (0)

static void *need(void *pointer)
{
    if (pointer == NULL) {
        fprintf(stderr, "test_czim: no memory, or a fixture is not usable\n");
        exit(1);
    }
    return pointer;
}

static unsigned char *read_file(const char *path, size_t *size)
{
    FILE *f = need(fopen(path, "rb"));
    unsigned char *data = NULL;
    size_t have = 0, room = 0, got;

    do {
        if (have == room) {
            room = room * 2 + 65536;
            data = need(realloc(data, room + 1));
        }
        got = fread(data + have, 1, room - have, f);
        have += got;
    } while (got != 0);
    fclose(f);
    data[have] = 0;
    *size = have;
    return data;
}

static const char *fixture(const char *name)
{
    static char path[4096];

    snprintf(path, sizeof(path), "%s/%s", folder, name);
    return path;
}

typedef int32_t (*archive_string)(czim_archive *, char *, uint32_t);
typedef int32_t (*item_string)(czim_item *, char *, uint32_t);

static int32_t uuid_of(czim_archive *a, char *buf, uint32_t n)
{
    return czim_uuid(a, buf, n);
}

static int32_t title_of(czim_archive *a, char *buf, uint32_t n)
{
    return czim_title(a, buf, n);
}

static int32_t main_path_of(czim_archive *a, char *buf, uint32_t n)
{
    return czim_main_path(a, buf, n);
}

static int32_t mimetype_of(czim_item *i, char *buf, uint32_t n)
{
    return czim_item_mimetype(i, buf, n);
}

static int32_t path_of(czim_item *i, char *buf, uint32_t n)
{
    return czim_item_path(i, buf, n);
}

static int32_t item_title_of(czim_item *i, char *buf, uint32_t n)
{
    return czim_item_title(i, buf, n);
}

static char *archive_text(archive_string get, czim_archive *arch)
{
    int32_t length = get(arch, NULL, 0);
    char *text;

    if (length < 0)
        return NULL;
    text = need(calloc((size_t)length + 1, 1));
    CHECK(get(arch, text, (uint32_t)length) == length);
    CHECK(length == 0 || strlen(text) + 1 == (size_t)length);
    return text;
}

static char *item_text(item_string get, czim_item *item)
{
    int32_t length = get(item, NULL, 0);
    char *text;

    if (length < 0)
        return NULL;
    text = need(calloc((size_t)length + 1, 1));
    CHECK(get(item, text, (uint32_t)length) == length);
    CHECK(length == 0 || strlen(text) + 1 == (size_t)length);
    return text;
}

static void check_item_text(item_string get, czim_item *item,
                            const char *expected)
{
    char *text = item_text(get, item);

    CHECK(text != NULL && strcmp(text, expected) == 0);
    free(text);
}

static void check_archive_text(archive_string get, czim_archive *arch,
                               const char *expected)
{
    char *text = archive_text(get, arch);

    CHECK(text != NULL && strcmp(text, expected) == 0);
    free(text);
}

static int64_t read_all(czim_item *item, unsigned char *out, uint64_t size,
                        uint64_t chunk)
{
    unsigned char *part = need(malloc((size_t)chunk));
    uint64_t done = 0;
    int64_t got;

    while ((got = czim_item_read(item, done, chunk, part)) > 0) {
        if (done + (uint64_t)got > size) {
            got = -1;
            break;
        }
        memcpy(out + done, part, (size_t)got);
        done += (uint64_t)got;
    }
    free(part);
    return got < 0 ? -1 : (int64_t)done;
}

static void check_content(czim_item *item, const unsigned char *expected,
                          size_t size, uint64_t chunk)
{
    unsigned char *out = need(malloc(size + 1));

    CHECK(czim_item_size(item) == size);
    CHECK(read_all(item, out, size, chunk) == (int64_t)size);
    CHECK(memcmp(out, expected, size) == 0);
    free(out);
}

static void compare(const char *archive_path, const char *records_path)
{
    size_t size, at = 0, field_count = 0, i;
    char *records = (char *)read_file(records_path, &size);
    char **fields = need(malloc((size + 1) * sizeof(*fields)));
    czim_archive *arch = czim_open(archive_path);
    unsigned char part[CHUNK];
    char *text;

    while (at < size) {
        fields[field_count++] = records + at;
        at += strlen(records + at) + 1;
    }
    CHECK(arch != NULL && field_count >= 7 && (field_count - 7) % 6 == 0);
    if (failures != 0)
        exit(1);
    check_archive_text(uuid_of, arch, fields[0]);
    CHECK(czim_filesize(arch) == strtoull(fields[1], NULL, 10));
    CHECK(czim_entry_count(arch) == strtoull(fields[2], NULL, 10));
    check_archive_text(title_of, arch, fields[4]);
    CHECK((czim_title(arch, NULL, 0) != 0) == (fields[3][0] == '1'));
    text = archive_text(main_path_of, arch);
    if (fields[5][0] == '1')
        CHECK(text != NULL && strcmp(text, fields[6]) == 0);
    else
        CHECK(text == NULL);
    free(text);
    for (i = 7; i + 5 < field_count; i += 6) {
        czim_item *item = czim_item_open(arch, fields[i]);
        sha256_ctx sha;
        unsigned char digest[32];
        char hex[65], path[16];
        uint64_t done = 0, offset = 0;
        int64_t got;
        int before = failures;
        size_t j;

        CHECK(item != NULL);
        if (item == NULL) {
            fprintf(stderr, "  at the path %s\n", fields[i]);
            continue;
        }
        check_item_text(path_of, item, fields[i + 1]);
        check_item_text(item_title_of, item, fields[i + 2]);
        check_item_text(mimetype_of, item, fields[i + 3]);
        CHECK(czim_item_size(item) == strtoull(fields[i + 4], NULL, 10));
        sha256_init(&sha);
        while ((got = czim_item_read(item, done, CHUNK, part)) > 0) {
            sha256_update(&sha, part, (size_t)got);
            done += (uint64_t)got;
        }
        CHECK(got == 0);
        CHECK(done == czim_item_size(item));
        sha256_final(&sha, digest);
        for (j = 0; j < 32; j++)
            snprintf(hex + 2 * j, 3, "%02x", digest[j]);
        CHECK(strcmp(hex, fields[i + 5]) == 0);
        CHECK(czim_item_direct_access(item, path, sizeof(path), &offset) == 0);
        czim_item_close(item);
        if (failures != before)
            fprintf(stderr, "  at the path %s\n", fields[i]);
    }
    czim_close(arch);
    printf("compared %zu\n", (field_count - 7) / 6);
    free(fields);
    free(records);
}

static void walk_item(czim_item *item)
{
    unsigned char part[CHUNK];
    char text[64], path[16];
    uint64_t done = 0, offset = 0;
    int64_t got;

    czim_item_path(item, text, sizeof(text));
    czim_item_title(item, text, sizeof(text));
    czim_item_mimetype(item, text, sizeof(text));
    czim_item_direct_access(item, path, sizeof(path), &offset);
    while (done < 64u * MEBIBYTE
           && (got = czim_item_read(item, done, CHUNK, part)) > 0)
        done += (uint64_t)got;
    if (czim_item_size(item) != 0)
        czim_item_read(item, 0, 1, part);
}

static void walk(int count, char **archives, const char *paths_path)
{
    size_t size;
    char *paths = (char *)read_file(paths_path, &size);
    size_t opened = 0;
    int i;

    for (i = 0; i < count; i++) {
        czim_archive *arch = czim_open(archives[i]);
        char text[64];
        size_t at;

        if (arch == NULL)
            continue;
        czim_uuid(arch, text, sizeof(text));
        czim_title(arch, text, sizeof(text));
        czim_main_path(arch, text, sizeof(text));
        czim_filesize(arch);
        czim_entry_count(arch);
        for (at = 0; at < size; at += strlen(paths + at) + 1) {
            czim_item *item = czim_item_open(arch, paths + at);

            if (item == NULL)
                continue;
            opened++;
            walk_item(item);
            czim_item_close(item);
        }
        czim_close(arch);
    }
    printf("walked %d archives, opened %zu items\n", count, opened);
    free(paths);
}

static void test_null_arguments(czim_archive *arch, czim_item *item)
{
    char buf[64], path[16];
    uint8_t byte;
    uint64_t offset;

    CHECK(czim_open(NULL) == NULL);
    CHECK(czim_open_noxapian(NULL) == NULL);
    czim_close(NULL);
    CHECK(czim_uuid(NULL, buf, sizeof(buf)) < 0);
    CHECK(czim_uuid(arch, NULL, sizeof(buf)) == sizeof(UUID_TEXT));
    CHECK(czim_title(NULL, buf, sizeof(buf)) < 0);
    CHECK(czim_title(arch, NULL, sizeof(buf))
          == sizeof("Test archive title"));
    CHECK(czim_filesize(NULL) == 0);
    CHECK(czim_entry_count(NULL) == 0);
    CHECK(czim_main_path(NULL, buf, sizeof(buf)) < 0);
    CHECK(czim_main_path(arch, NULL, sizeof(buf)) == sizeof("page"));
    CHECK(czim_item_open(NULL, "page") == NULL);
    CHECK(czim_item_open(arch, NULL) == NULL);
    czim_item_close(NULL);
    CHECK(czim_item_size(NULL) == 0);
    CHECK(czim_item_mimetype(NULL, buf, sizeof(buf)) < 0);
    CHECK(czim_item_mimetype(item, NULL, sizeof(buf)) == sizeof("text/html"));
    CHECK(czim_item_path(NULL, buf, sizeof(buf)) < 0);
    CHECK(czim_item_path(item, NULL, sizeof(buf)) == sizeof("page"));
    CHECK(czim_item_title(NULL, buf, sizeof(buf)) < 0);
    CHECK(czim_item_title(item, NULL, sizeof(buf)) == sizeof("The page"));
    CHECK(czim_item_read(NULL, 0, 1, &byte) == -1);
    CHECK(czim_item_read(item, 0, 1, NULL) == -1);
    CHECK(czim_item_direct_access(NULL, path, sizeof(path), &offset) == -1);
    CHECK(czim_item_direct_access(item, NULL, sizeof(path), &offset) == -1);
    CHECK(czim_item_direct_access(item, path, sizeof(path), NULL) == -1);
}

static void check_small_buffer(const char *full, int32_t length,
                               const char *buf, uint32_t buf_len)
{
    CHECK(length == (int32_t)strlen(full) + 1);
    CHECK(memcmp(buf, full, buf_len - 1) == 0);
    CHECK(buf[buf_len - 1] == '\0');
    CHECK((unsigned char)buf[buf_len] == 0xaa);
}

static void test_small_buffers(czim_archive *arch, czim_item *item)
{
    archive_string of_archive[] = {uuid_of, title_of, main_path_of};
    item_string of_item[] = {mimetype_of, path_of, item_title_of};
    size_t i, k;

    for (i = 0; i < 3; i++) {
        char *full = need(archive_text(of_archive[i], arch));
        uint32_t lengths[] = {1, 3, (uint32_t)strlen(full)};

        for (k = 0; k < 3; k++) {
            char buf[128];
            int32_t got;

            memset(buf, 0xaa, sizeof(buf));
            got = of_archive[i](arch, buf, lengths[k]);
            check_small_buffer(full, got, buf, lengths[k]);
        }
        free(full);
    }
    for (i = 0; i < 3; i++) {
        char *full = need(item_text(of_item[i], item));
        uint32_t lengths[] = {1, 3, (uint32_t)strlen(full)};

        for (k = 0; k < 3; k++) {
            char buf[128];
            int32_t got;

            memset(buf, 0xaa, sizeof(buf));
            got = of_item[i](item, buf, lengths[k]);
            check_small_buffer(full, got, buf, lengths[k]);
        }
        free(full);
    }
}

static void test_redirects_and_absent_paths(czim_archive *arch,
                                            const unsigned char *page,
                                            size_t page_size)
{
    const char *redirects[] = {"redirect", "redirect2"};
    const char *absent[] = {"nope", "", "pag", "page/", "C/page", "M/Title",
                            "Title", "mainPage", "loop1", "loop2", "badblob"};
    size_t i;

    for (i = 0; i < sizeof(redirects) / sizeof(redirects[0]); i++) {
        czim_item *item = czim_item_open(arch, redirects[i]);

        CHECK(item != NULL);
        if (item == NULL)
            continue;
        check_item_text(path_of, item, "page");
        check_item_text(item_title_of, item, "The page");
        check_content(item, page, page_size, CHUNK);
        czim_item_close(item);
    }
    for (i = 0; i < sizeof(absent) / sizeof(absent[0]); i++) {
        czim_item *item = czim_item_open(arch, absent[i]);

        CHECK(item == NULL);
        if (item != NULL) {
            fprintf(stderr, "  at the path \"%s\"\n", absent[i]);
            czim_item_close(item);
        }
    }
}

static void test_read_positions(czim_archive *arch, const char *name,
                                const unsigned char *expected, size_t size)
{
    czim_item *item = czim_item_open(arch, name);
    size_t offsets[] = {0, size - 1, size / 2, 0, 65535, 65536, 65537,
                        size - 70000, 1, size / 3};
    unsigned char *buf = need(malloc(size));
    size_t i;

    CHECK(item != NULL);
    if (item == NULL) {
        free(buf);
        return;
    }
    CHECK(czim_item_read(item, size, 10, buf) == 0);
    CHECK(czim_item_read(item, (uint64_t)size + 100, 10, buf) == 0);
    CHECK(czim_item_read(item, UINT64_MAX, 10, buf) == 0);
    CHECK(czim_item_read(item, 0, 0, buf) == 0);
    for (i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        size_t at = offsets[i];
        size_t length = size - at < 150000 ? size - at : 150000;

        CHECK(czim_item_read(item, at, length, buf) == (int64_t)length);
        CHECK(memcmp(buf, expected + at, length) == 0);
    }
    CHECK(czim_item_read(item, size - 1, UINT64_MAX, buf) == 1);
    CHECK(buf[0] == expected[size - 1]);
    CHECK(czim_item_read(item, 0, UINT64_MAX, buf) == (int64_t)size);
    CHECK(memcmp(buf, expected, size) == 0);
    check_content(item, expected, size, 1000);
    check_content(item, expected, size, 100000);
    czim_item_close(item);
    free(buf);
}

static void test_one_decompression(const char *archive_name,
                                   const char *path,
                                   const char *content_name)
{
    size_t size;
    unsigned char *expected = read_file(fixture(content_name), &size);
    czim_archive *arch = czim_open(fixture(archive_name));
    czim_item *item;
    unsigned long starts;

    CHECK(size >= MEBIBYTE);
    CHECK(arch != NULL);
    atomic_store(&decoder_starts, 0);
    item = czim_item_open(arch, path);
    CHECK(item != NULL);
    if (item != NULL) {
        check_content(item, expected, size, CHUNK);
        czim_item_close(item);
    }
    starts = atomic_load(&decoder_starts);
    printf("%s %s: %zu bytes in parts of %u: %lu decompression(s)\n",
           archive_name, path, size, CHUNK, starts);
    CHECK(starts == 1);
    czim_close(arch);
    free(expected);
}

static void test_failed_read(const char *archive_name)
{
    czim_archive *arch = czim_open(fixture(archive_name));
    czim_item *item;
    unsigned char part[CHUNK];
    uint64_t done = 0;
    int64_t got;

    CHECK(arch != NULL);
    item = czim_item_open(arch, "a");
    CHECK(item != NULL);
    if (item != NULL) {
        while ((got = czim_item_read(item, done, CHUNK, part)) > 0)
            done += (uint64_t)got;
        CHECK(got == -1);
        CHECK(done > 0 && done < czim_item_size(item));
        CHECK(czim_item_read(item, 0, 1, part) == -1);
        CHECK(czim_item_read(item, done, 1, part) == -1);
        check_item_text(path_of, item, "a");
        czim_item_close(item);
    }
    czim_close(arch);
}

static void write_file(const char *path, const unsigned char *data,
                       size_t size)
{
    FILE *f = need(fopen(path, "wb"));

    CHECK(fwrite(data, 1, size, f) == size);
    CHECK(fclose(f) == 0);
}

static void test_file_that_changes_under_an_item(void)
{
    size_t before_size, after_size;
    unsigned char *before = read_file(fixture("before.zim"), &before_size);
    unsigned char *after = read_file(fixture("after.zim"), &after_size);
    unsigned char part[CHUNK];
    czim_archive *arch;
    czim_item *item;
    uint64_t done = 0;
    int64_t got;

    CHECK(before_size == after_size);
    write_file(fixture("work.zim"), before, before_size);
    arch = czim_open(fixture("work.zim"));
    CHECK(arch != NULL);
    item = czim_item_open(arch, "a");
    CHECK(item != NULL);
    if (item != NULL) {
        while ((got = czim_item_read(item, done, CHUNK, part)) > 0)
            done += (uint64_t)got;
        CHECK(got == 0 && done == czim_item_size(item));
        write_file(fixture("work.zim"), after, after_size);
        CHECK(czim_item_read(item, 0, 1, part) == -1);
        CHECK(czim_item_size(item) == done);
        czim_item_close(item);
    }
    czim_close(arch);
    free(before);
    free(after);
}

static void test_no_main_page_and_no_title(void)
{
    czim_archive *arch = czim_open(fixture("nomain.zim"));
    char buf[16];

    CHECK(arch != NULL);
    memset(buf, 'x', sizeof(buf));
    CHECK(czim_main_path(arch, buf, sizeof(buf)) < 0);
    CHECK(buf[0] == '\0');
    memset(buf, 'x', sizeof(buf));
    CHECK(czim_title(arch, buf, sizeof(buf)) == 0);
    CHECK(buf[0] == '\0');
    CHECK(czim_title(arch, NULL, 0) == 0);
    czim_close(arch);

    arch = czim_open(fixture("wmain.zim"));
    CHECK(arch != NULL);
    check_archive_text(main_path_of, arch, "page");
    czim_close(arch);
}

static void test_old_namespaces(void)
{
    czim_archive *arch = czim_open(fixture("old.zim"));
    const char *absent[] = {"page", "A", "A/", "A/nope", "I/page", "", "/page"};
    czim_item *item;
    size_t i;

    CHECK(arch != NULL);
    CHECK(czim_entry_count(arch) == 3);
    check_archive_text(main_path_of, arch, "A/page");
    item = czim_item_open(arch, "A/redirect");
    CHECK(item != NULL);
    if (item != NULL) {
        check_item_text(path_of, item, "A/page");
        check_item_text(item_title_of, item, "page");
        czim_item_close(item);
    }
    for (i = 0; i < sizeof(absent) / sizeof(absent[0]); i++)
        CHECK(czim_item_open(arch, absent[i]) == NULL);
    czim_close(arch);
}

static void test_open_failures(void)
{
    CHECK(czim_open(fixture("absent.zim")) == NULL);
    CHECK(czim_open(fixture("absent")) == NULL);
    CHECK(czim_open(folder) == NULL);
    CHECK(czim_open(fixture("big.bin")) == NULL);
    CHECK(czim_open_noxapian(fixture("absent.zim")) == NULL);
}

struct shared {
    czim_archive *arch;
    const unsigned char *big;
    size_t big_size;
    int failed;
};

static void *read_in_thread(void *argument)
{
    struct shared *shared = argument;
    unsigned char *out = need(malloc(shared->big_size));
    int round;

    for (round = 0; round < THREAD_ROUNDS; round++) {
        czim_item *item = czim_item_open(shared->arch, "big");
        char buf[64];

        if (item == NULL
            || read_all(item, out, shared->big_size, CHUNK)
                   != (int64_t)shared->big_size
            || memcmp(out, shared->big, shared->big_size) != 0
            || czim_item_mimetype(item, buf, sizeof(buf)) != 10
            || czim_title(shared->arch, buf, sizeof(buf)) <= 0
            || czim_main_path(shared->arch, buf, sizeof(buf)) != 5)
            shared->failed = 1;
        czim_item_close(item);
    }
    free(out);
    return NULL;
}

static void *open_and_close_in_thread(void *argument)
{
    struct shared *shared = argument;
    int round;

    for (round = 0; round < OPEN_ROUNDS; round++) {
        czim_item *item = czim_item_open(shared->arch, "empty");

        if (item == NULL)
            shared->failed = 1;
        czim_item_close(item);
    }
    return NULL;
}

static void run_in_threads(czim_archive *arch, void *(*work)(void *),
                           const unsigned char *big, size_t big_size)
{
    struct shared shared[THREADS];
    pthread_t threads[THREADS];
    int i;

    for (i = 0; i < THREADS; i++) {
        shared[i] = (struct shared){arch, big, big_size, 0};
        CHECK(pthread_create(&threads[i], NULL, work, &shared[i]) == 0);
    }
    for (i = 0; i < THREADS; i++) {
        pthread_join(threads[i], NULL);
        CHECK(shared[i].failed == 0);
    }
}

static void test_threads(const unsigned char *big, size_t big_size)
{
    czim_archive *arch = czim_open(fixture("new.zim"));

    CHECK(arch != NULL);
    run_in_threads(arch, read_in_thread, big, big_size);
    run_in_threads(arch, open_and_close_in_thread, big, big_size);
    czim_close(arch);
}

static void test_items_after_close(const unsigned char *big, size_t big_size)
{
    czim_archive *arch = czim_open(fixture("new.zim"));
    czim_item *first, *second;

    CHECK(arch != NULL);
    first = czim_item_open(arch, "big");
    second = czim_item_open(arch, "page");
    czim_close(arch);
    CHECK(first != NULL && second != NULL);
    if (first != NULL)
        check_content(first, big, big_size, CHUNK);
    czim_item_close(second);
    czim_item_close(first);
}

static char *take_caller_string(int32_t needed, const char *first)
{
    if (needed < 0 || (uint32_t)needed > CALLER_BUFFER)
        return NULL;
    return strcpy(need(malloc(strlen(first) + 1)), first);
}

static char *caller_archive_string(archive_string get, czim_archive *arch)
{
    char first[CALLER_BUFFER] = {0};
    int32_t needed = get(arch, first, sizeof(first));
    char *big;

    CHECK(needed == get(arch, NULL, 0));
    if (needed <= (int32_t)CALLER_BUFFER)
        return take_caller_string(needed, first);
    big = need(calloc((size_t)needed + 1, 1));
    CHECK(get(arch, big, (uint32_t)needed + 1) == needed);
    return big;
}

static char *caller_item_string(item_string get, czim_item *item)
{
    char first[CALLER_BUFFER] = {0};
    int32_t needed = get(item, first, sizeof(first));
    char *big;

    CHECK(needed == get(item, NULL, 0));
    if (needed <= (int32_t)CALLER_BUFFER)
        return take_caller_string(needed, first);
    big = need(calloc((size_t)needed + 1, 1));
    CHECK(get(item, big, (uint32_t)needed + 1) == needed);
    return big;
}

static void check_string(int32_t number, char *got, char letter, size_t length)
{
    char *expected = need(calloc(length + 1, 1));

    memset(expected, letter, length);
    CHECK(number == (int32_t)length + 1);
    CHECK(got != NULL && strcmp(got, expected) == 0);
    free(expected);
    free(got);
}

static void test_string_lengths(size_t length)
{
    char name[32], path[256] = {0};
    czim_archive *arch;
    czim_item *item;

    snprintf(name, sizeof(name), "strings%zu.zim", length);
    memset(path, 'p', length);
    arch = czim_open(fixture(name));
    CHECK(arch != NULL);
    item = czim_item_open(arch, path);
    CHECK(item != NULL);
    if (item == NULL) {
        czim_close(arch);
        return;
    }
    check_string(czim_title(arch, NULL, 0),
                 caller_archive_string(title_of, arch), 'T', length);
    check_string(czim_main_path(arch, NULL, 0),
                 caller_archive_string(main_path_of, arch), 'p', length);
    check_string(czim_item_mimetype(item, NULL, 0),
                 caller_item_string(mimetype_of, item), 'm', length);
    check_string(czim_item_path(item, NULL, 0),
                 caller_item_string(path_of, item), 'p', length);
    check_string(czim_item_title(item, NULL, 0),
                 caller_item_string(item_title_of, item), 't', length);
    czim_item_close(item);
    czim_close(arch);
}

static void test_caller_of_the_strings(void)
{
    size_t lengths[] = {1, 127, 128, 129};
    czim_archive *arch;
    char *text;
    size_t i;

    for (i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++)
        test_string_lengths(lengths[i]);

    arch = czim_open(fixture("emptytitle.zim"));
    CHECK(arch != NULL);
    CHECK(czim_title(arch, NULL, 0) == 1);
    text = caller_archive_string(title_of, arch);
    CHECK(text != NULL && text[0] == '\0');
    free(text);
    CHECK(czim_uuid(arch, NULL, 0) == sizeof(UUID_TEXT));
    text = caller_archive_string(uuid_of, arch);
    CHECK(text != NULL && strcmp(text, UUID_TEXT) == 0);
    free(text);
    czim_close(arch);
}

static void cases(void)
{
    size_t page_size, big_size, xz_size, i;
    unsigned char *page = read_file(fixture("page.bin"), &page_size);
    unsigned char *big = read_file(fixture("big.bin"), &big_size);
    unsigned char *xz = read_file(fixture("bigxz.bin"), &xz_size);
    czim_archive *arch = czim_open(fixture("new.zim"));
    czim_archive *second = czim_open_noxapian(fixture("new.zim"));
    czim_item *item;

    CHECK(arch != NULL && second != NULL);
    CHECK(czim_entry_count(arch) == 10);
    CHECK(czim_entry_count(second) == 10);
    check_archive_text(title_of, arch, "Test archive title");
    check_archive_text(main_path_of, arch, "page");
    check_archive_text(uuid_of, arch, UUID_TEXT);
    czim_close(second);

    item = czim_item_open(arch, "page");
    CHECK(item != NULL);
    if (item != NULL) {
        check_item_text(mimetype_of, item, "text/html");
        check_content(item, page, page_size, CHUNK);
        test_null_arguments(arch, item);
        test_small_buffers(arch, item);
        czim_item_close(item);
    }
    item = czim_item_open(arch, "empty");
    CHECK(item != NULL);
    if (item != NULL) {
        uint8_t byte;

        CHECK(czim_item_size(item) == 0);
        CHECK(czim_item_read(item, 0, 1, &byte) == 0);
        check_item_text(item_title_of, item, "empty");
        czim_item_close(item);
    }
    test_redirects_and_absent_paths(arch, page, page_size);
    test_read_positions(arch, "big", big, big_size);
    test_read_positions(arch, "bigxz", xz, xz_size);
    czim_close(arch);

    test_one_decompression("new.zim", "big", "big.bin");
    test_one_decompression("new.zim", "bigxz", "bigxz.bin");
    test_one_decompression("many.zim", "edge", "edge.bin");
    test_one_decompression("many.zim", "next", "next.bin");
    test_one_decompression("many.zim", "tail", "tail.bin");
    test_failed_read("cut.zim");
    test_failed_read("checksum.zim");
    test_file_that_changes_under_an_item();
    test_no_main_page_and_no_title();
    test_old_namespaces();
    test_open_failures();
    test_caller_of_the_strings();
    test_threads(big, big_size);
    test_items_after_close(big, big_size);

    for (i = 0; i < called_count; i++)
        printf("called %s\n", called[i]);
    free(page);
    free(big);
    free(xz);
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "cases") == 0) {
        folder = argv[2];
        cases();
    } else if (argc == 4 && strcmp(argv[1], "compare") == 0) {
        compare(argv[2], argv[3]);
    } else if (argc >= 4 && strcmp(argv[1], "walk") == 0) {
        walk(argc - 3, argv + 3, argv[2]);
    } else {
        fprintf(stderr, "usage: test_czim cases <folder> | compare <archive> "
                        "<records> | walk <paths> <archive>...\n");
        return 1;
    }
    if (failures != 0) {
        fprintf(stderr, "test_czim: %d failed check(s)\n", failures);
        return 1;
    }
    return 0;
}
