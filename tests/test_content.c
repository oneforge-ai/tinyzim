/* The unit test of the content of tinyzim: tz_content,
 * tz_content_alloc, and tz_content_free, on small archives that the test
 * writes into a new folder of $TMPDIR (or /tmp). The archives have
 * clusters with no compression (0 and 1), XZ (4), and Zstandard (5), with
 * 4-byte and 8-byte (extended) offsets, and bad clusters. It also checks
 * tests/sha256.c with the examples of FIPS 180-2.
 *
 * The make target check runs it with libzstd and liblzma. The make target
 * check-m32 compiles it with TZ_TEST_NO_CODECS: the library has no
 * decoders, and each compressed cluster must give TZ_ERR_UNSUPPORTED.
 *
 * It prints one line for each failed check, and "test_content: ok" at the
 * end. Exit code 0 when each check passes. */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef TZ_TEST_NO_CODECS
#include <lzma.h>
#include <zstd.h>
#endif

#include "sha256.h"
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

/* ------------------------------------------------------------ bytes */

typedef struct bytes {
    unsigned char *p;
    size_t n, cap;
} bytes;

static void need(bytes *b, size_t more)
{
    if (b->n + more <= b->cap)
        return;
    while (b->n + more > b->cap)
        b->cap = b->cap == 0 ? 4096 : b->cap * 2;
    b->p = realloc(b->p, b->cap);
    if (b->p == NULL) {
        fprintf(stderr, "FAIL: out of memory\n");
        exit(1);
    }
}

static void add(bytes *b, const void *data, size_t n)
{
    need(b, n);
    if (n > 0)
        memcpy(b->p + b->n, data, n);
    b->n += n;
}

static void add_le(bytes *b, uint64_t v, unsigned size)
{
    unsigned char t[8];
    unsigned i;

    for (i = 0; i < size; i++)
        t[i] = (unsigned char)(v >> (8 * i));
    add(b, t, size);
}

static void put_le(unsigned char *p, uint64_t v, unsigned size)
{
    unsigned i;

    for (i = 0; i < size; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

/* ------------------------------------------------------------ blobs */

enum { B_EMPTY, B_HELLO, B_MID, B_BIG, N_BLOBS };

#define MID_LEN 3000u
#define BIG_LEN 200000u /* more than the blocks of 65536 bytes of the reader */

static bytes BLOB[N_BLOBS];

static void make_blobs(void)
{
    uint32_t x = 12345;
    size_t i;

    add(&BLOB[B_HELLO], "hello", 5);
    for (i = 0; i < MID_LEN; i++) {
        unsigned char c = (unsigned char)(i * 7u + 3u);
        add(&BLOB[B_MID], &c, 1);
    }
    /* Half text, half bytes of a generator: a part that compresses well,
     * and a part that does not. */
    for (i = 0; i < BIG_LEN; i++) {
        unsigned char c;

        x = x * 1103515245u + 12345u;
        c = i < BIG_LEN / 2 ? (unsigned char)("tinyzim "[i % 8])
                            : (unsigned char)(x >> 16);
        add(&BLOB[B_BIG], &c, 1);
    }
}

/* The uncompressed bytes of a cluster: the offsets, and the blobs. */
static bytes cluster_data(const int *blobs, size_t count, unsigned osize)
{
    bytes b = {0};
    uint64_t off = (uint64_t)(count + 1) * osize;
    size_t i;

    for (i = 0; i <= count; i++) {
        add_le(&b, off, osize);
        if (i < count)
            off += BLOB[blobs[i]].n;
    }
    for (i = 0; i < count; i++)
        add(&b, BLOB[blobs[i]].p, BLOB[blobs[i]].n);
    return b;
}

/* Compresses data with the compression 4 or 5. In a build with no codecs,
 * the bytes stay as they are: the library must not read them. */
static bytes compress(int compression, const bytes *data)
{
    bytes out = {0};

#ifdef TZ_TEST_NO_CODECS
    (void)compression;
    add(&out, data->p, data->n);
#else
    if (compression == 5) {
        size_t bound = ZSTD_compressBound(data->n), r;

        need(&out, bound);
        r = ZSTD_compress(out.p, bound, data->p, data->n, 3);
        if (ZSTD_isError(r)) {
            fprintf(stderr, "FAIL: ZSTD_compress\n");
            exit(1);
        }
        out.n = r;
    } else {
        size_t bound = lzma_stream_buffer_bound(data->n), pos = 0;

        need(&out, bound);
        if (lzma_easy_buffer_encode(6, LZMA_CHECK_CRC64, NULL, data->p,
                                    data->n, out.p, &pos, bound)
            != LZMA_OK) {
            fprintf(stderr, "FAIL: lzma_easy_buffer_encode\n");
            exit(1);
        }
        out.n = pos;
    }
#endif
    return out;
}

/* ------------------------------------------------------------ archive */

#define MAX_BLOBS 4

/* One cluster of the test archive. raw: the bytes after the information
 * byte, when they are not a cluster of blobs. cut: keep only the first
 * half of the compressed bytes. */
struct cluster_spec {
    unsigned info;
    int blobs[MAX_BLOBS];
    size_t count;
    const char *raw;
    size_t raw_len;
    int cut;
};

static const struct cluster_spec CLUSTERS[] = {
    /* 0 */ {0x01, {B_HELLO, B_EMPTY, B_MID}, 3, NULL, 0, 0},
    /* 1 */ {0x00, {B_MID, B_HELLO}, 2, NULL, 0, 0},
    /* 2 */ {0x11, {B_HELLO, B_BIG, B_MID}, 3, NULL, 0, 0},
    /* 3 */ {0x05, {B_BIG, B_HELLO, B_EMPTY, B_MID}, 4, NULL, 0, 0},
    /* 4 */ {0x04, {B_BIG, B_MID, B_HELLO}, 3, NULL, 0, 0},
    /* 5 */ {0x15, {B_MID, B_BIG}, 2, NULL, 0, 0},
    /* 6 */ {0x14, {B_HELLO, B_BIG}, 2, NULL, 0, 0},
    /* 7 */ {0x10, {B_EMPTY}, 1, NULL, 0, 0},
    /* 8: zlib */ {0x02, {B_HELLO}, 1, NULL, 0, 0},
    /* 9: bzip2 */ {0x03, {B_HELLO}, 1, NULL, 0, 0},
    /* 10 */ {0x09, {B_HELLO}, 1, NULL, 0, 0},
    /* 11 */ {0x16, {B_HELLO}, 1, NULL, 0, 0},
    /* 12: Zstandard, the stream cut */ {0x05, {B_BIG, B_HELLO}, 2, NULL, 0, 1},
    /* 13: XZ, the stream cut */ {0x04, {B_BIG, B_HELLO}, 2, NULL, 0, 1},
    /* 14: first offset 6 */ {0x01, {0}, 0, "\x06\0\0\0\0\0\0\0", 8, 0},
    /* 15: first offset 0 */ {0x01, {0}, 0, "\0\0\0\0\0\0\0\0", 8, 0},
    /* 16: offsets 12, 20, 15 */
    {0x01, {0}, 0, "\x0c\0\0\0\x14\0\0\0\x0f\0\0\0abcdefgh", 20, 0},
    /* 17: offsets 8, 1000000 */
    {0x01, {0}, 0, "\x08\0\0\0\x40\x42\x0f\0abcd", 12, 0},
    /* 18: XZ, bad data */ {0x04, {0}, 0, "this is not XZ data", 19, 0},
    /* 19: Zstandard, bad data */ {0x05, {0}, 0, "not Zstandard data", 18, 0},
    /* 20 */ {0x01, {B_HELLO}, 1, NULL, 0, 0},
    /* 21: first offset 8, and the checksum after 4 bytes */
    {0x01, {0}, 0, "\x08\0\0\0", 4, 0},
};
#define N_CLUSTERS (sizeof(CLUSTERS) / sizeof(CLUSTERS[0]))

/* The results that the test expects. */
#define OK_ TZ_OK
#ifdef TZ_TEST_NO_CODECS
#define CODEC(err) TZ_ERR_UNSUPPORTED
#else
#define CODEC(err) (err)
#endif

/* One content entry: its cluster and blob, the blob that the content must
 * be (when the result is TZ_OK), and the result. */
struct entry_spec {
    uint32_t cluster, blob;
    int want;
    tz_error result;
};

static const struct entry_spec ENTRIES[] = {
    {0, 0, B_HELLO, OK_},
    {0, 1, B_EMPTY, OK_},
    {0, 2, B_MID, OK_},
    {1, 0, B_MID, OK_},
    {1, 1, B_HELLO, OK_},
    {2, 0, B_HELLO, OK_},
    {2, 1, B_BIG, OK_},
    {2, 2, B_MID, OK_},
    {3, 0, B_BIG, CODEC(OK_)},
    {3, 1, B_HELLO, CODEC(OK_)},
    {3, 2, B_EMPTY, CODEC(OK_)},
    {3, 3, B_MID, CODEC(OK_)},
    {4, 0, B_BIG, CODEC(OK_)},
    {4, 1, B_MID, CODEC(OK_)},
    {4, 2, B_HELLO, CODEC(OK_)},
    {5, 0, B_MID, CODEC(OK_)},
    {5, 1, B_BIG, CODEC(OK_)},
    {6, 0, B_HELLO, CODEC(OK_)},
    {6, 1, B_BIG, CODEC(OK_)},
    {7, 0, B_EMPTY, OK_},
    {8, 0, -1, TZ_ERR_UNSUPPORTED},
    {9, 0, -1, TZ_ERR_UNSUPPORTED},
    {10, 0, -1, TZ_ERR_FORMAT},
    {11, 0, -1, TZ_ERR_FORMAT},
    {12, 1, -1, CODEC(TZ_ERR_FORMAT)},
    {13, 1, -1, CODEC(TZ_ERR_FORMAT)},
    {14, 0, -1, TZ_ERR_FORMAT},
    {15, 0, -1, TZ_ERR_FORMAT},
    {16, 0, -1, TZ_ERR_FORMAT}, /* each offset is checked */
    {16, 1, -1, TZ_ERR_FORMAT},
    {17, 0, -1, TZ_ERR_FORMAT},
    {18, 0, -1, CODEC(TZ_ERR_FORMAT)},
    {19, 0, -1, CODEC(TZ_ERR_FORMAT)},
    {20, 1, -1, TZ_ERR_FORMAT}, /* the cluster has 1 blob */
    {20, 7, -1, TZ_ERR_FORMAT},
    {21, 0, -1, TZ_ERR_FORMAT},
    {20, 0, B_HELLO, OK_}, /* test_next_cluster_bound uses it */
};
#define N_CONTENT (sizeof(ENTRIES) / sizeof(ENTRIES[0]))
/* After the content entries: a redirect, and a deprecated entry. */
#define REDIRECT_INDEX ((uint32_t)N_CONTENT)
#define DEPRECATED_INDEX ((uint32_t)N_CONTENT + 1u)
#define N_ENTRIES ((uint32_t)N_CONTENT + 2u)

static bytes zim;
static size_t cluster_ptr_pos;
static size_t cluster_pos[N_CLUSTERS];

static void make_zim(void)
{
    size_t dirent[N_ENTRIES], i;
    char path[16];

    zim.n = 0;
    need(&zim, 80);
    memset(zim.p, 0, 80);
    zim.n = 80;
    put_le(zim.p + 0, 72173914u, 4);
    put_le(zim.p + 4, 6, 2);
    put_le(zim.p + 6, 1, 2);
    put_le(zim.p + 24, N_ENTRIES, 4);
    put_le(zim.p + 28, N_CLUSTERS, 4);
    put_le(zim.p + 56, 80, 8);
    put_le(zim.p + 64, 0xffffffffu, 4);
    put_le(zim.p + 68, 0xffffffffu, 4);
    add(&zim, "text/plain\0", 12);

    /* The entries "C/c00", "C/c01", ..., "C/r" (a redirect), "Z/" (a
     * deprecated entry): in the order of "<namespace><path>". */
    for (i = 0; i < N_CONTENT; i++) {
        dirent[i] = zim.n;
        add_le(&zim, 0, 2);         /* mimetype */
        add_le(&zim, 0, 1);         /* parameter len */
        add_le(&zim, 'C', 1);
        add_le(&zim, 0, 4);         /* revision */
        add_le(&zim, ENTRIES[i].cluster, 4);
        add_le(&zim, ENTRIES[i].blob, 4);
        snprintf(path, sizeof(path), "c%02u", (unsigned)i);
        add(&zim, path, strlen(path) + 1);
        add(&zim, "", 1);
    }
    dirent[REDIRECT_INDEX] = zim.n;
    add_le(&zim, 0xffff, 2);
    add_le(&zim, 0, 1);
    add_le(&zim, 'C', 1);
    add_le(&zim, 0, 4);
    add_le(&zim, 0, 4);             /* the target */
    add(&zim, "r\0", 3);
    dirent[DEPRECATED_INDEX] = zim.n;
    add_le(&zim, 0xfffe, 2);
    add_le(&zim, 0, 1);
    add_le(&zim, 'Z', 1);
    add_le(&zim, 0, 4);

    put_le(zim.p + 32, zim.n, 8);
    for (i = 0; i < N_ENTRIES; i++)
        add_le(&zim, dirent[i], 8);
    put_le(zim.p + 40, zim.n, 8);
    for (i = 0; i < N_ENTRIES; i++)
        add_le(&zim, i, 4);
    cluster_ptr_pos = zim.n;
    put_le(zim.p + 48, zim.n, 8);
    for (i = 0; i < N_CLUSTERS; i++)
        add_le(&zim, 0, 8);         /* written below */

    for (i = 0; i < N_CLUSTERS; i++) {
        const struct cluster_spec *c = &CLUSTERS[i];
        unsigned char info = (unsigned char)c->info;
        unsigned comp = c->info & 0x0fu;

        cluster_pos[i] = zim.n;
        put_le(zim.p + cluster_ptr_pos + 8 * i, zim.n, 8);
        add(&zim, &info, 1);
        if (c->raw != NULL) {
            add(&zim, c->raw, c->raw_len);
        } else {
            bytes data = cluster_data(c->blobs, c->count,
                                      (c->info & 0x10u) ? 8u : 4u);

            if (comp == 4 || comp == 5) {
                bytes z = compress((int)comp, &data);

                add(&zim, z.p, c->cut ? z.n / 2 : z.n);
                free(z.p);
            } else {
                add(&zim, data.p, data.n);
            }
            free(data.p);
        }
    }
    put_le(zim.p + 72, zim.n, 8);
    need(&zim, 16);
    memset(zim.p + zim.n, 0x5a, 16);
    zim.n += 16;
}

static tz_archive *open_bytes(const char *name, const bytes *b)
{
    char path[4200];
    tz_archive *a = NULL;
    FILE *f;

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    f = fopen(path, "wb");
    if (f == NULL || fwrite(b->p, 1, b->n, f) != b->n || fclose(f) != 0) {
        fprintf(stderr, "FAIL: cannot write %s\n", path);
        exit(1);
    }
    CHECK(tz_open(path, &a) == TZ_OK && a != NULL);
    return a;
}

/* ------------------------------------------------------------ tests */

/* Checks the content of entry i, which must be the bytes want[0, n). */
static void check_ok(tz_archive *a, uint32_t i, const unsigned char *want,
                     size_t n)
{
    unsigned char *buf = malloc(n + 16);
    uint64_t size = 99;
    void *data = NULL;
    size_t got = 99;
    tz_error err;

    if (buf == NULL)
        exit(1);
    /* The size, with no buffer. */
    err = tz_content(a, i, NULL, 0, &size);
    CHECK(err == (n == 0 ? TZ_OK : TZ_ERR_BUFFER) && size == n);
    /* A buffer that is 1 byte too small: not changed. */
    if (n > 0) {
        memset(buf, 0xee, n + 16);
        size = 99;
        CHECK(tz_content(a, i, buf, n - 1, &size) == TZ_ERR_BUFFER
              && size == n);
        CHECK(buf[0] == 0xee && buf[n - 1] == 0xee);
    }
    /* A buffer that is 16 bytes too large: the bytes after the content
     * are not changed. */
    memset(buf, 0xee, n + 16);
    size = 99;
    CHECK(tz_content(a, i, buf, n + 16, &size) == TZ_OK && size == n);
    CHECK(n == 0 || memcmp(buf, want, n) == 0);
    CHECK(buf[n] == 0xee && buf[n + 15] == 0xee);
    /* The exact size. */
    if (n > 0) {
        memset(buf, 0, n);
        CHECK(tz_content(a, i, buf, n, &size) == TZ_OK && size == n
              && memcmp(buf, want, n) == 0);
    }
    free(buf);
    CHECK(tz_content_alloc(a, i, &data, &got) == TZ_OK && data != NULL
          && got == n);
    if (data != NULL && got == n)
        CHECK(n == 0 || memcmp(data, want, n) == 0);
    tz_content_free(data);
}

static void check_error(tz_archive *a, uint32_t i, tz_error result)
{
    static unsigned char buf[2000000];
    uint64_t size = 99;
    void *data = &size;
    size_t got = 99;

    CHECK(tz_content(a, i, buf, sizeof(buf), &size) == result && size == 0);
    CHECK(tz_content_alloc(a, i, &data, &got) == result && data == NULL
          && got == 0);
    if (data != &size)
        tz_content_free(data); /* a wrong TZ_OK: no leak report */
}

static void test_content(tz_archive *a)
{
    uint32_t i;

    CHECK(tz_entry_count(a) == N_ENTRIES);
    for (i = 0; i < N_CONTENT; i++) {
        const struct entry_spec *e = &ENTRIES[i];
        size_t before = (size_t)checks, failed = (size_t)failures;

        if (e->result != TZ_OK)
            check_error(a, i, e->result);
        else if (e->want >= 0)
            check_ok(a, i, BLOB[e->want].p, BLOB[e->want].n);
        else
            check_ok(a, i, (const unsigned char *)"abcdefgh", 8);
        if ((size_t)failures != failed)
            fprintf(stderr, "  (the entry %u: cluster %u, blob %u; checks "
                    "%zu to %d)\n", (unsigned)i, (unsigned)e->cluster,
                    (unsigned)e->blob, before + 1, checks);
    }
}

static void test_errors(tz_archive *a)
{
    unsigned char buf[16];
    uint64_t size = 99;
    void *data = buf;
    size_t got = 99;

    check_error(a, REDIRECT_INDEX, TZ_ERR_NOT_CONTENT);
    check_error(a, DEPRECATED_INDEX, TZ_ERR_NOT_CONTENT);
    check_error(a, N_ENTRIES, TZ_ERR_RANGE);
    check_error(a, UINT32_MAX, TZ_ERR_RANGE);

    CHECK(tz_content(NULL, 0, buf, sizeof(buf), &size) == TZ_ERR_ARG
          && size == 0);
    CHECK(tz_content(a, 0, buf, sizeof(buf), NULL) == TZ_ERR_ARG);
    size = 99;
    CHECK(tz_content(a, 0, NULL, 4, &size) == TZ_ERR_ARG && size == 0);
    CHECK(tz_content_alloc(NULL, 0, &data, &got) == TZ_ERR_ARG
          && data == NULL && got == 0);
    CHECK(tz_content_alloc(a, 0, NULL, &got) == TZ_ERR_ARG);
    CHECK(tz_content_alloc(a, 0, &data, NULL) == TZ_ERR_ARG && data == NULL);
    tz_content_free(NULL);

    CHECK(strcmp(tz_strerror(TZ_ERR_NOT_CONTENT), "unknown error") != 0);
    CHECK(strcmp(tz_strerror(TZ_ERR_BUFFER), "unknown error") != 0);
    CHECK(strcmp(tz_strerror(TZ_ERR_UNSUPPORTED), "unknown error") != 0);
    CHECK(strcmp(tz_strerror(TZ_ERR_BUFFER),
                 tz_strerror(TZ_ERR_UNSUPPORTED)) != 0);
}

/* Major version 5: "A cluster can be extended only if the zim major
 * version is 6." */
static void test_version5(void)
{
    bytes b = {0};
    tz_archive *a;

    add(&b, zim.p, zim.n);
    put_le(b.p + 4, 5, 2);
    a = open_bytes("v5.zim", &b);
    if (a != NULL) {
        check_ok(a, 0, BLOB[B_HELLO].p, BLOB[B_HELLO].n);  /* cluster 0 */
        check_error(a, 5, TZ_ERR_FORMAT);                 /* cluster 2 */
        check_error(a, 16, TZ_ERR_FORMAT);                /* cluster 5 */
        check_error(a, 19, TZ_ERR_FORMAT);                /* cluster 7 */
        tz_close(a);
    }
    free(b.p);
}

/* A cluster pointer out of the archive, and a cluster pointer list out of
 * the archive. */
static void test_pointers(void)
{
    bytes b = {0};
    tz_archive *a;

    add(&b, zim.p, zim.n);
    put_le(b.p + cluster_ptr_pos, zim.n, 8);
    a = open_bytes("ptr.zim", &b);
    if (a != NULL) {
        check_error(a, 0, TZ_ERR_RANGE);
        check_ok(a, 3, BLOB[B_MID].p, BLOB[B_MID].n);  /* cluster 1 */
        tz_close(a);
    }
    put_le(b.p + 48, UINT64_MAX - 4, 8);
    a = open_bytes("list.zim", &b);
    if (a != NULL) {
        check_error(a, 0, TZ_ERR_RANGE);
        tz_close(a);
    }
    free(b.p);
}

/* The next cluster ends a cluster. Cluster 20 is 1 + 13 bytes: the
 * offsets 8 and 13, and "hello". Cluster 21 (1 + 4 bytes) starts after it,
 * and the checksum after cluster 21. Here, the last offset of cluster 20
 * is 18: the blob ends 5 bytes after the cluster. With the bound, the
 * result is TZ_ERR_FORMAT. With the checksum as the bound, the blob would
 * be "hello" and the 5 bytes of cluster 21. */
static void test_next_cluster_bound(void)
{
    bytes b = {0};
    tz_archive *a;
    uint64_t size = 99;

    add(&b, zim.p, zim.n);
    CHECK(zim.p[cluster_pos[20]] == 0x01
          && cluster_pos[21] == cluster_pos[20] + 1 + 8 + 5
          && zim.n - 16 == cluster_pos[21] + 5);
    CHECK(ENTRIES[36].cluster == 20 && ENTRIES[36].blob == 0);
    put_le(b.p + cluster_pos[20] + 1 + 4, 18, 4);
    a = open_bytes("bound.zim", &b);
    if (a != NULL) {
        CHECK(tz_content(a, 36, NULL, 0, &size) == TZ_ERR_FORMAT
              && size == 0);
        check_error(a, 36, TZ_ERR_FORMAT);
        tz_close(a);
    }
    free(b.p);
}

static void test_sha256(void)
{
    char hex[65];
    char *million = malloc(1000000);

    sha256_hex("", 0, hex);
    CHECK(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);
    sha256_hex("abc", 3, hex);
    CHECK(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);
    sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56,
               hex);
    CHECK(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0);
    if (million != NULL) {
        memset(million, 'a', 1000000);
        sha256_hex(million, 1000000, hex);
        CHECK(strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0);
        free(million);
    }
}

static void remove_dir(void)
{
    static const char *const NAMES[] = {"a.zim", "v5.zim", "ptr.zim",
                                        "list.zim", "bound.zim"};
    char path[4200];
    size_t i;

    for (i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
        snprintf(path, sizeof(path), "%s/%s", dir, NAMES[i]);
        unlink(path);
    }
    rmdir(dir);
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");
    tz_archive *a;
    size_t i;

    snprintf(dir, sizeof(dir), "%s/test_content.XXXXXX",
             tmp != NULL && tmp[0] != '\0' ? tmp : "/tmp");
    if (mkdtemp(dir) == NULL) {
        fprintf(stderr, "FAIL: mkdtemp %s\n", dir);
        return 1;
    }
    make_blobs();
    make_zim();
    test_sha256();
    a = open_bytes("a.zim", &zim);
    if (a != NULL) {
        test_content(a);
        test_errors(a);
        tz_close(a);
    }
    test_version5();
    test_pointers();
    test_next_cluster_bound();
    remove_dir();
    free(zim.p);
    for (i = 0; i < N_BLOBS; i++)
        free(BLOB[i].p);
    if (failures != 0) {
        fprintf(stderr, "test_content: FAIL: %d of %d checks failed\n",
                failures, checks);
        return 1;
    }
    printf("test_content: ok: %d checks (%zu-bit pointers, %s)\n", checks,
           sizeof(void *) * 8,
#ifdef TZ_TEST_NO_CODECS
           "no codecs: compressed clusters give TZ_ERR_UNSUPPORTED"
#else
           "Zstandard and XZ"
#endif
    );
    return 0;
}
