/* The unit test of tinyzim: open, the header, the MIME list, and
 * the read-at function, on small archives that the test writes into a new
 * folder of $TMPDIR (or /tmp). The make targets check and check-m32 run it.
 * It prints one line for each failed check, and "test_tinyzim: ok" at the
 * end. Exit code 0 when each check passes. */
#define _POSIX_C_SOURCE 200809L

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/internal.h"
#include "tinyzim.h"

static int failures;
static int checks;
static char dir[4096];

#define CHECK(cond)                                                        \
    do {                                                                   \
        checks++;                                                          \
        if (!(cond)) {                                                     \
            failures++;                                                    \
            fprintf(stderr, "FAIL: %s:%d: %s\n", __FILE__, __LINE__,       \
                    #cond);                                                \
        }                                                                  \
    } while (0)

static void put16(unsigned char *p, uint16_t v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void put32(unsigned char *p, uint32_t v)
{
    put16(p, (uint16_t)v);
    put16(p + 2, (uint16_t)(v >> 16));
}

static void put64(unsigned char *p, uint64_t v)
{
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

static const char MIMES[] = "text/html\0image/png\0application/javascript\0";

/* A small archive: the header, the MIME list, and a 16-byte checksum.
 * Returns its length. The positions of the pointer lists are not checked
 * by open, so they hold large values that need 64 bits. */
static size_t make_zim(unsigned char *b, const char *mimes, size_t mimes_len)
{
    size_t n = 80;
    int i;

    memset(b, 0, 80);
    put32(b + 0, 72173914u);
    put16(b + 4, 6);
    put16(b + 6, 1);
    for (i = 0; i < 16; i++)
        b[8 + i] = (unsigned char)(0xa0 + i);
    put32(b + 24, 3000000000u);
    put32(b + 28, 7);
    put64(b + 32, UINT64_C(0x123456789abcdef0));
    put64(b + 40, UINT64_C(0xffffffffffffffff));
    put64(b + 48, UINT64_C(0x0000000100000000));
    put64(b + 56, 80);
    put32(b + 64, 0xffffffffu);
    put32(b + 68, 0xfffffffeu);
    memcpy(b + n, mimes, mimes_len);
    n += mimes_len;
    b[n++] = '\0';
    put64(b + 72, n);
    memset(b + n, 0x5a, 16);
    return n + 16;
}

static void path_of(char *out, size_t cap, const char *name)
{
    snprintf(out, cap, "%s/%s", dir, name);
}

static void write_file(const char *name, const void *data, size_t n)
{
    char path[4200];
    FILE *f;

    path_of(path, sizeof(path), name);
    f = fopen(path, "wb");
    if (f == NULL || fwrite(data, 1, n, f) != n || fclose(f) != 0) {
        fprintf(stderr, "FAIL: cannot write %s\n", path);
        exit(1);
    }
}

static tz_error open_name(const char *name, tz_archive **out)
{
    char path[4200];

    path_of(path, sizeof(path), name);
    return tz_open(path, out);
}

/* The header of make_zim(). */
static void check_header(const tz_archive *a, uint64_t checksum_pos)
{
    const tz_header_fields *h = tz_header(a);
    int i, uuid_ok = 1;

    CHECK(h != NULL);
    if (h == NULL)
        return;
    CHECK(h->magic_number == 72173914u);
    CHECK(h->major_version == 6);
    CHECK(h->minor_version == 1);
    for (i = 0; i < 16; i++)
        if (h->uuid[i] != (unsigned char)(0xa0 + i))
            uuid_ok = 0;
    CHECK(uuid_ok);
    CHECK(h->entry_count == 3000000000u);
    CHECK(h->cluster_count == 7);
    CHECK(h->path_ptr_pos == UINT64_C(0x123456789abcdef0));
    CHECK(h->title_ptr_pos == UINT64_C(0xffffffffffffffff));
    CHECK(h->cluster_ptr_pos == UINT64_C(0x0000000100000000));
    CHECK(h->mime_list_pos == 80);
    CHECK(h->main_page == 0xffffffffu);
    CHECK(h->layout_page == 0xfffffffeu);
    CHECK(h->checksum_pos == checksum_pos);
}

static void check_mimes(const tz_archive *a)
{
    const char *m = "x";

    CHECK(tz_mime_count(a) == 3);
    CHECK(tz_mime(a, 0, &m) == TZ_OK && strcmp(m, "text/html") == 0);
    CHECK(tz_mime(a, 1, &m) == TZ_OK && strcmp(m, "image/png") == 0);
    CHECK(tz_mime(a, 2, &m) == TZ_OK
          && strcmp(m, "application/javascript") == 0);
    CHECK(tz_mime(a, 3, &m) == TZ_ERR_RANGE && m == NULL);
    CHECK(tz_mime(a, UINT32_MAX, &m) == TZ_ERR_RANGE);
    CHECK(tz_mime(a, 0, NULL) == TZ_ERR_ARG);
}

static unsigned char zim[1024];
static size_t zim_len;

static void test_plain(void)
{
    tz_archive *a = NULL;

    write_file("plain.zim", zim, zim_len);
    CHECK(open_name("plain.zim", &a) == TZ_OK && a != NULL);
    if (a == NULL)
        return;
    check_header(a, zim_len - 16);
    check_mimes(a);
    CHECK(tz_archive_size(a) == zim_len);
    tz_close(a);
}

static void test_read_at(void)
{
    tz_archive *a = NULL;
    unsigned char buf[16];

    CHECK(open_name("plain.zim", &a) == TZ_OK);
    if (a == NULL)
        return;
    CHECK(tz__read_at(a, 0, buf, 4) == TZ_OK && memcmp(buf, zim, 4) == 0);
    CHECK(tz__read_at(a, zim_len - 16, buf, 16) == TZ_OK
          && memcmp(buf, zim + zim_len - 16, 16) == 0);
    CHECK(tz__read_at(a, zim_len - 15, buf, 16) == TZ_ERR_RANGE);
    CHECK(tz__read_at(a, zim_len, buf, 0) == TZ_OK);
    CHECK(tz__read_at(a, zim_len + 1, buf, 0) == TZ_ERR_RANGE);
    CHECK(tz__read_at(a, UINT64_MAX, buf, 1) == TZ_ERR_RANGE);
    CHECK(tz__read_at(a, UINT64_MAX - 2, buf, 4) == TZ_ERR_RANGE);
    CHECK(tz__read_at(a, 0, NULL, 1) == TZ_ERR_ARG);
    CHECK(tz__read_at(NULL, 0, buf, 1) == TZ_ERR_ARG);
    tz_close(a);
}

/* An archive after other bytes, and other bytes after it. */
static void test_embedded(size_t junk_len, const char *name)
{
    size_t n = junk_len + zim_len + 6;
    unsigned char *b = malloc(n);
    tz_archive *a = NULL;
    unsigned char buf[4];

    if (b == NULL) {
        fprintf(stderr, "FAIL: out of memory\n");
        exit(1);
    }
    memset(b, 'J', junk_len);
    memcpy(b + junk_len, zim, zim_len);
    memcpy(b + junk_len + zim_len, "ENDZIM", 6);
    write_file(name, b, n);
    free(b);
    CHECK(open_name(name, &a) == TZ_OK && a != NULL);
    if (a == NULL)
        return;
    check_header(a, zim_len - 16);
    check_mimes(a);
    CHECK(tz_archive_size(a) == zim_len + 6);
    CHECK(tz__read_at(a, 0, buf, 4) == TZ_OK && memcmp(buf, zim, 4) == 0);
    tz_close(a);
}

/* A split archive: the header is in three chunks. */
static void test_split(void)
{
    tz_archive *a = NULL;
    unsigned char buf[64];
    const char *names[] = {"split.zimaa", "split.zimab", "split.zimac"};
    int i;

    write_file("split.zimaa", zim, 30);
    write_file("split.zimab", zim + 30, 40);
    write_file("split.zimac", zim + 70, zim_len - 70);
    for (i = 0; i < 3; i++) {
        a = NULL;
        CHECK(open_name(names[i], &a) == TZ_OK && a != NULL);
        if (a == NULL)
            continue;
        check_header(a, zim_len - 16);
        check_mimes(a);
        CHECK(tz_archive_size(a) == zim_len);
        /* One read over the three chunks. */
        CHECK(tz__read_at(a, 10, buf, 64) == TZ_OK
              && memcmp(buf, zim + 10, 64) == 0);
        tz_close(a);
    }
    /* A chunk that is not in the set. */
    a = (tz_archive *)1;
    CHECK(open_name("split.zimad", &a) == TZ_ERR_IO && a == NULL);
    /* A first chunk with no magic number. */
    write_file("bad.zimaa", "JUNK", 4);
    write_file("bad.zimab", zim, zim_len);
    CHECK(open_name("bad.zimab", &a) == TZ_ERR_FORMAT && a == NULL);
}

static void test_errors(void)
{
    unsigned char b[1024];
    tz_archive *a = (tz_archive *)1;
    const char *m = "x";

    CHECK(open_name("does-not-exist.zim", &a) == TZ_ERR_IO && a == NULL);
    a = (tz_archive *)1;
    CHECK(tz_open(dir, &a) == TZ_ERR_IO && a == NULL);
    CHECK(tz_open(NULL, &a) == TZ_ERR_ARG && a == NULL);
    CHECK(tz_open("x.zim", NULL) == TZ_ERR_ARG);
    CHECK(tz_header(NULL) == NULL);
    CHECK(tz_archive_size(NULL) == 0);
    CHECK(tz_mime_count(NULL) == 0);
    CHECK(tz_mime(NULL, 0, &m) == TZ_ERR_ARG);
    tz_close(NULL);

    /* Smaller than the header. */
    write_file("short.zim", zim, 40);
    CHECK(open_name("short.zim", &a) == TZ_ERR_FORMAT && a == NULL);
    /* No magic number in the file; an empty file. */
    write_file("nomagic.zim", "hello, this is not a ZIM archive", 32);
    CHECK(open_name("nomagic.zim", &a) == TZ_ERR_FORMAT && a == NULL);
    write_file("empty.zim", "", 0);
    CHECK(open_name("empty.zim", &a) == TZ_ERR_FORMAT && a == NULL);
    /* Major version 4 and 7. */
    memcpy(b, zim, zim_len);
    put16(b + 4, 4);
    write_file("v4.zim", b, zim_len);
    CHECK(open_name("v4.zim", &a) == TZ_ERR_VERSION && a == NULL);
    put16(b + 4, 7);
    write_file("v7.zim", b, zim_len);
    CHECK(open_name("v7.zim", &a) == TZ_ERR_VERSION && a == NULL);
    /* mimeListPos inside the header, and out of the archive. */
    memcpy(b, zim, zim_len);
    put64(b + 56, 40);
    write_file("mime-in-header.zim", b, zim_len);
    CHECK(open_name("mime-in-header.zim", &a) == TZ_ERR_FORMAT && a == NULL);
    put64(b + 56, zim_len);
    write_file("mime-out.zim", b, zim_len);
    CHECK(open_name("mime-out.zim", &a) == TZ_ERR_RANGE && a == NULL);
    put64(b + 56, UINT64_MAX);
    write_file("mime-max.zim", b, zim_len);
    CHECK(open_name("mime-max.zim", &a) == TZ_ERR_RANGE && a == NULL);
    /* A MIME list with no empty string before the end of the file. */
    memcpy(b, zim, 80);
    memcpy(b + 80, "text/html\0image/png", 19);
    write_file("mime-no-end.zim", b, 99);
    CHECK(open_name("mime-no-end.zim", &a) == TZ_ERR_RANGE && a == NULL);
}

static void test_empty_mime_list(void)
{
    unsigned char b[256];
    size_t n = make_zim(b, "", 0);
    tz_archive *a = NULL;
    const char *m;

    write_file("no-mimes.zim", b, n);
    CHECK(open_name("no-mimes.zim", &a) == TZ_OK && a != NULL);
    if (a == NULL)
        return;
    CHECK(tz_mime_count(a) == 0);
    CHECK(tz_mime(a, 0, &m) == TZ_ERR_RANGE);
    tz_close(a);
}

/* A MIME list longer than TZ_MIME_LIST_MAX: open fails, and does not read
 * the whole file. */
static void test_long_mime_list(void)
{
    size_t n = 80 + TZ_MIME_LIST_MAX + 100;
    unsigned char *b = malloc(n);
    tz_archive *a = NULL;

    if (b == NULL) {
        fprintf(stderr, "FAIL: out of memory\n");
        exit(1);
    }
    memcpy(b, zim, 80);
    memset(b + 80, 'a', n - 80);
    b[n - 2] = '\0';
    b[n - 1] = '\0';
    write_file("mime-long.zim", b, n);
    free(b);
    CHECK(open_name("mime-long.zim", &a) == TZ_ERR_FORMAT && a == NULL);
}

/* The MIME list ends before a different part of the archive:
 * the path pointer list, the title pointer list, the cluster pointer list,
 * the checksum, and cluster 0. In make_zim(), the list is 80 to 124, and
 * checksumPos is 124. */
static void test_mime_list_bound(void)
{
    static const unsigned fields[4] = {32, 40, 48, 72};
    unsigned char b[512];
    size_t n = make_zim(b, MIMES, sizeof(MIMES) - 1);
    size_t end = 80 + sizeof(MIMES);
    tz_archive *a = NULL;
    char path[4200];
    unsigned i;

    CHECK(end + 16 == n);
    /* A part that starts in the list: open fails, with no MIME list. */
    for (i = 0; i < 4; i++) {
        unsigned char c[512];

        memcpy(c, b, n);
        put64(c + fields[i], 100);
        write_file("mime-bound.zim", c, n);
        a = NULL;
        CHECK(open_name("mime-bound.zim", &a) == TZ_ERR_FORMAT
              && a == NULL);
        tz_close(a);
        a = NULL;
        /* A part that starts at the end of the list. */
        put64(c + fields[i], end);
        write_file("mime-bound.zim", c, n);
        CHECK(open_name("mime-bound.zim", &a) == TZ_OK && a != NULL
              && tz_mime_count(a) == 3);
        tz_close(a);
        a = NULL;
        /* A part at mimeListPos is a different defect: open reads the
         * list to the next part. */
        put64(c + fields[i], 80);
        write_file("mime-bound.zim", c, n);
        CHECK(open_name("mime-bound.zim", &a) == TZ_OK && a != NULL
              && tz_mime_count(a) == 3);
        tz_close(a);
    }
    /* Cluster 0 starts in the list, and at the end of the list. The
     * cluster pointer list is after the checksum. */
    put64(b + 48, n);
    put64(b + n, 100);
    write_file("mime-bound.zim", b, n + 8);
    a = NULL;
    CHECK(open_name("mime-bound.zim", &a) == TZ_ERR_FORMAT
          && a == NULL);
    tz_close(a);
    a = NULL;
    put64(b + n, end);
    write_file("mime-bound.zim", b, n + 8);
    CHECK(open_name("mime-bound.zim", &a) == TZ_OK && a != NULL
          && tz_mime_count(a) == 3);
    tz_close(a);
    /* No cluster: open does not read the cluster pointer. */
    put64(b + n, 100);
    put32(b + 28, 0);
    write_file("mime-bound.zim", b, n + 8);
    a = NULL;
    CHECK(open_name("mime-bound.zim", &a) == TZ_OK && a != NULL);
    tz_close(a);
    /* A cluster pointer list that ends after the archive: open does not
     * read it. */
    put32(b + 28, 7);
    put64(b + 48, n + 4);
    write_file("mime-bound.zim", b, n + 8);
    a = NULL;
    CHECK(open_name("mime-bound.zim", &a) == TZ_OK && a != NULL);
    tz_close(a);
    path_of(path, sizeof(path), "mime-bound.zim");
    unlink(path);
}

/* A MIME list longer than TZ_MIME_LIST_MAX, with no part of the archive
 * after mimeListPos in the archive: open fails at the limit of the length
 * In test_long_mime_list, checksumPos (124) is in the list, so
 * the end of the space of the list comes before the limit. */
static void test_mime_list_max(void)
{
    size_t n = 80 + TZ_MIME_LIST_MAX + 100;
    unsigned char *b = malloc(n);
    char path[4200];
    tz_archive *a = NULL;

    if (b == NULL) {
        fprintf(stderr, "FAIL: out of memory\n");
        exit(1);
    }
    memcpy(b, zim, 80);
    put64(b + 72, UINT64_MAX);
    memset(b + 80, 'a', n - 80);
    b[n - 2] = '\0';
    b[n - 1] = '\0';
    write_file("mime-max-len.zim", b, n);
    CHECK(open_name("mime-max-len.zim", &a) == TZ_ERR_FORMAT && a == NULL);
    tz_close(a);
    /* The same list with its end in the limit: open reads it. */
    b[80 + TZ_MIME_LIST_MAX - 2] = '\0';
    b[80 + TZ_MIME_LIST_MAX - 1] = '\0';
    write_file("mime-max-len.zim", b, n);
    a = NULL;
    CHECK(open_name("mime-max-len.zim", &a) == TZ_OK && a != NULL
          && tz_mime_count(a) == 1);
    tz_close(a);
    free(b);
    path_of(path, sizeof(path), "mime-max-len.zim");
    unlink(path);
}

static void test_strerror(void)
{
    int e;

    for (e = TZ_OK; e <= TZ_ERR_RANGE; e++)
        CHECK(tz_strerror((tz_error)e) != NULL
              && strlen(tz_strerror((tz_error)e)) > 0);
    CHECK(strcmp(tz_strerror((tz_error)99), "unknown error") == 0);
}

static void remove_dir(void)
{
    static const char *names[] = {
        "plain.zim", "embedded.zim", "embedded-edge.zim", "split.zimaa",
        "split.zimab", "split.zimac", "bad.zimaa", "bad.zimab", "short.zim",
        "nomagic.zim", "empty.zim", "v4.zim", "v7.zim",
        "mime-in-header.zim", "mime-out.zim", "mime-max.zim",
        "mime-no-end.zim", "no-mimes.zim", "mime-long.zim",
    };
    char path[4200];
    size_t i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        path_of(path, sizeof(path), names[i]);
        unlink(path);
    }
    rmdir(dir);
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");

    snprintf(dir, sizeof(dir), "%s/test_tinyzim.XXXXXX",
             tmp != NULL && tmp[0] != '\0' ? tmp : "/tmp");
    if (mkdtemp(dir) == NULL) {
        fprintf(stderr, "FAIL: cannot make a folder in %s\n", dir);
        return 1;
    }
    zim_len = make_zim(zim, MIMES, sizeof(MIMES) - 1);

    test_plain();
    test_read_at();
    test_embedded(8, "embedded.zim");
    /* The magic number is over the end of the first block of the search
     * (65536 bytes). */
    test_embedded(65534, "embedded-edge.zim");
    test_split();
    test_errors();
    test_empty_mime_list();
    test_long_mime_list();
    test_mime_list_bound();
    test_mime_list_max();
    test_strerror();
    remove_dir();

    if (failures != 0) {
        fprintf(stderr, "test_tinyzim: FAIL: %d of %d checks\n", failures,
                checks);
        return 1;
    }
    printf("test_tinyzim: ok: %d checks (%u-bit pointers)\n", checks,
           (unsigned)(sizeof(void *) * 8));
    return 0;
}
