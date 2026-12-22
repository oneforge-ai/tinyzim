/* The unit test of the cluster reader: tz_cluster_open,
 * tz_cluster_next, and tz_cluster_close, on a small archive that the test
 * writes into a new folder of $TMPDIR (or /tmp). The archive has no
 * entries, and clusters with no compression (0 and 1), XZ (4), and
 * Zstandard (5), with 4-byte and 8-byte (extended) offsets, clusters with
 * 20000 blobs (more than the 8192 blobs of one window of offsets), and bad
 * clusters.
 *
 * The make target check runs it with libzstd and liblzma. The make target
 * check-m32 compiles it with TZ_TEST_NO_CODECS: the library has no
 * decoders, and each compressed cluster must give TZ_ERR_UNSUPPORTED.
 *
 * It prints one line for each failed check, and "test_cluster: ok" at the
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

#include "tinyzim.h"

static int failures;
static int checks;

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

/* The blob sets of the test clusters. A blob is (length, seed): its byte
 * k is (seed * 31 + k * 7) & 0xff. */
typedef struct blob {
    size_t len;
    unsigned seed;
} blob;

#define MANY 20000u

static const blob SMALL[] = {{5, 1}, {0, 2}, {3000, 3}, {70000, 4}};
#define N_SMALL (sizeof(SMALL) / sizeof(SMALL[0]))

static blob MANY_BLOBS[MANY];

static unsigned char byte_of(const blob *b, size_t k)
{
    return (unsigned char)((b->seed * 31u + k * 7u) & 0xffu);
}

/* The uncompressed bytes of a cluster: the offsets, and the blobs. */
static bytes cluster_data(const blob *blobs, size_t count, unsigned osize)
{
    bytes b = {0};
    uint64_t off = (uint64_t)(count + 1) * osize;
    size_t i, k;

    for (i = 0; i <= count; i++) {
        add_le(&b, off, osize);
        if (i < count)
            off += blobs[i].len;
    }
    for (i = 0; i < count; i++)
        for (k = 0; k < blobs[i].len; k++) {
            unsigned char c = byte_of(&blobs[i], k);

            add(&b, &c, 1);
        }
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

/* One cluster of the test archive. raw: the bytes after the information
 * byte, when they are not a cluster of blobs. cut: keep only the first
 * half of the compressed bytes. */
struct cluster_spec {
    unsigned info;
    const blob *blobs;
    size_t count;
    const char *raw;
    size_t raw_len;
    int cut;
};

static const struct cluster_spec CLUSTERS[] = {
    /* 0 */ {0x01, SMALL, N_SMALL, NULL, 0, 0},
    /* 1 */ {0x00, SMALL, 2, NULL, 0, 0},
    /* 2 */ {0x05, SMALL, N_SMALL, NULL, 0, 0},
    /* 3 */ {0x04, SMALL, N_SMALL, NULL, 0, 0},
    /* 4 */ {0x15, SMALL, N_SMALL, NULL, 0, 0},
    /* 5 */ {0x11, SMALL, N_SMALL, NULL, 0, 0},
    /* 6 */ {0x01, MANY_BLOBS, MANY, NULL, 0, 0},
    /* 7 */ {0x05, MANY_BLOBS, MANY, NULL, 0, 0},
    /* 8 */ {0x04, MANY_BLOBS, MANY, NULL, 0, 0},
    /* 9: no blob */ {0x01, NULL, 0, NULL, 0, 0},
    /* 10: compression 9 */ {0x09, SMALL, 1, NULL, 0, 0},
    /* 11: zlib */ {0x02, SMALL, 1, NULL, 0, 0},
    /* 12: offsets 12, 20, 15 */
    {0x01, NULL, 0, "\x0c\0\0\0\x14\0\0\0\x0f\0\0\0abcdefgh", 20, 0},
    /* 13: offsets 8, 1000000 */
    {0x01, NULL, 0, "\x08\0\0\0\x40\x42\x0f\0abcd", 12, 0},
    /* 14: first offset 6 */ {0x01, NULL, 0, "\x06\0\0\0\0\0\0\0", 8, 0},
    /* 15: Zstandard, the stream cut */ {0x05, SMALL, N_SMALL, NULL, 0, 1},
    /* 16: XZ, the stream cut */ {0x04, SMALL, N_SMALL, NULL, 0, 1},
    /* 17: Zstandard, bad data */ {0x05, NULL, 0, "not Zstandard data", 18, 0},
};
#define N_CLUSTERS (sizeof(CLUSTERS) / sizeof(CLUSTERS[0]))

static char dir[4096];
static char zim_path[4200];

/* Writes the archive: the header, the MIME list, the cluster pointer
 * list, the clusters, and 16 bytes at checksumPos (not the MD5: the test
 * does not call tz_checksum). Major version 6, so that the extended
 * clusters are valid. */
static void write_zim(void)
{
    bytes zim = {0};
    size_t pos[N_CLUSTERS], i, ptr;
    FILE *f;

    need(&zim, 80);
    memset(zim.p, 0, 80);
    zim.n = 80;
    put_le(zim.p + 0, 72173914u, 4);
    put_le(zim.p + 4, 6, 2);
    put_le(zim.p + 6, 1, 2);
    put_le(zim.p + 24, 0, 4);
    put_le(zim.p + 28, N_CLUSTERS, 4);
    put_le(zim.p + 56, 80, 8);
    put_le(zim.p + 64, 0xffffffffu, 4);
    put_le(zim.p + 68, 0xffffffffu, 4);
    add(&zim, "text/plain\0", 12);
    put_le(zim.p + 32, zim.n, 8); /* an empty path pointer list */
    put_le(zim.p + 40, zim.n, 8); /* an empty title pointer list */
    ptr = zim.n;
    put_le(zim.p + 48, ptr, 8);
    for (i = 0; i < N_CLUSTERS; i++)
        add_le(&zim, 0, 8);
    for (i = 0; i < N_CLUSTERS; i++) {
        const struct cluster_spec *c = &CLUSTERS[i];
        unsigned char info = (unsigned char)c->info;

        pos[i] = zim.n;
        add(&zim, &info, 1);
        if (c->raw != NULL) {
            add(&zim, c->raw, c->raw_len);
        } else {
            unsigned osize = (c->info & 0x10u) ? 8u : 4u;
            unsigned comp = c->info & 0x0fu;
            bytes data = cluster_data(c->blobs, c->count, osize);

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
    for (i = 0; i < N_CLUSTERS; i++)
        put_le(zim.p + ptr + 8 * i, pos[i], 8);
    put_le(zim.p + 72, zim.n, 8);
    add_le(&zim, 0, 8);
    add_le(&zim, 0, 8);

    f = fopen(zim_path, "wb");
    if (f == NULL || fwrite(zim.p, 1, zim.n, f) != zim.n || fclose(f) != 0) {
        fprintf(stderr, "FAIL: cannot write %s\n", zim_path);
        exit(1);
    }
    free(zim.p);
}

/* ------------------------------------------------------------ tests */

/* Reads each blob of the cluster c with parts of part_size bytes, and
 * compares them with the blobs of the cluster. */
static void expect_blobs(tz_archive *a, uint32_t c, size_t part_size)
{
    const struct cluster_spec *spec = &CLUSTERS[c];
    tz_cluster_reader *r = NULL;
    tz_blob_part part;
    unsigned char *buf = malloc(part_size);
    size_t b = 0, have = 0, k, bad = 0, calls = 0;
    tz_error err;

    CHECK(buf != NULL);
    if (buf == NULL)
        return;
    err = tz_cluster_open(a, c, &r);
    CHECK(err == TZ_OK);
    if (err != TZ_OK) {
        fprintf(stderr, "  cluster %u: %s\n", (unsigned)c, tz_strerror(err));
        free(buf);
        return;
    }
    for (;;) {
        size_t want;

        err = tz_cluster_next(r, buf, part_size, &part);
        calls++;
        if (err != TZ_OK || part.end)
            break;
        if (b >= spec->count || part.blob != b || part.offset != have
            || part.blob_size != spec->blobs[b].len) {
            bad++;
            break;
        }
        want = spec->blobs[b].len - have < part_size
                   ? spec->blobs[b].len - have : part_size;
        if (part.length != want)
            bad++;
        for (k = 0; k < part.length; k++)
            if (buf[k] != byte_of(&spec->blobs[b], have + k))
                bad++;
        have += part.length;
        if (have == spec->blobs[b].len) {
            b++;
            have = 0;
        }
    }
    if (err != TZ_OK || bad != 0 || b != spec->count)
        fprintf(stderr, "  cluster %u, parts of %zu: %s, %zu bad, %zu of "
                "%zu blobs\n", (unsigned)c, part_size, tz_strerror(err), bad,
                b, spec->count);
    CHECK(err == TZ_OK);
    CHECK(bad == 0);
    CHECK(b == spec->count);
    CHECK(part.end == 1 && part.blob == 0 && part.length == 0);
    /* A call after the end gives the end again. */
    err = tz_cluster_next(r, buf, part_size, &part);
    CHECK(err == TZ_OK && part.end == 1);
    CHECK(tz_cluster_close(r) == TZ_OK);
    free(buf);
}

/* The result of open, and of the calls of next until an error or the end.
 * *next_err is the first error of next, or TZ_OK. */
static tz_error read_all(tz_archive *a, uint32_t c, tz_error *next_err)
{
    tz_cluster_reader *r = (tz_cluster_reader *)1;
    tz_blob_part part;
    unsigned char buf[1000];
    tz_error err = tz_cluster_open(a, c, &r);

    *next_err = TZ_OK;
    if (err != TZ_OK) {
        CHECK(r == NULL);
        return err;
    }
    do {
        *next_err = tz_cluster_next(r, buf, sizeof(buf), &part);
    } while (*next_err == TZ_OK && !part.end);
    if (*next_err != TZ_OK) {
        /* Each later call gives the same error. */
        tz_error again = tz_cluster_next(r, buf, sizeof(buf), &part);

        CHECK(again == *next_err);
        CHECK(part.end == 0 && part.length == 0);
    }
    tz_cluster_close(r);
    return TZ_OK;
}

static void test_args(tz_archive *a)
{
    tz_cluster_reader *r = (tz_cluster_reader *)1;
    tz_blob_part part;
    unsigned char buf[8];

    CHECK(tz_cluster_open(NULL, 0, &r) == TZ_ERR_ARG);
    CHECK(r == NULL);
    CHECK(tz_cluster_open(a, 0, NULL) == TZ_ERR_ARG);
    r = (tz_cluster_reader *)1;
    CHECK(tz_cluster_open(a, N_CLUSTERS, &r) == TZ_ERR_RANGE);
    CHECK(r == NULL);
    CHECK(tz_cluster_open(a, 0xffffffffu, &r) == TZ_ERR_RANGE);
    CHECK(tz_cluster_close(NULL) == TZ_OK);
    CHECK(tz_cluster_next(NULL, buf, sizeof(buf), &part) == TZ_ERR_ARG);
    CHECK(tz_cluster_open(a, 0, &r) == TZ_OK);
    CHECK(tz_cluster_next(r, NULL, sizeof(buf), &part) == TZ_ERR_ARG);
    CHECK(tz_cluster_next(r, buf, 0, &part) == TZ_ERR_ARG);
    CHECK(tz_cluster_next(r, buf, sizeof(buf), NULL) == TZ_ERR_ARG);
    /* The reader still works after the bad calls. */
    CHECK(tz_cluster_next(r, buf, sizeof(buf), &part) == TZ_OK);
    CHECK(part.blob == 0 && part.length == 5 && part.blob_size == 5);
    CHECK(tz_cluster_close(r) == TZ_OK);
}

static void test_bad(tz_archive *a)
{
    tz_error next_err;
#ifndef TZ_TEST_NO_CODECS
    uint32_t c;
#endif

    CHECK(read_all(a, 10, &next_err) == TZ_ERR_FORMAT);
    CHECK(read_all(a, 11, &next_err) == TZ_ERR_UNSUPPORTED);
    CHECK(read_all(a, 12, &next_err) == TZ_ERR_FORMAT);
    CHECK(read_all(a, 13, &next_err) == TZ_ERR_FORMAT);
    CHECK(read_all(a, 14, &next_err) == TZ_ERR_FORMAT);
#ifdef TZ_TEST_NO_CODECS
    CHECK(read_all(a, 15, &next_err) == TZ_ERR_UNSUPPORTED);
    CHECK(read_all(a, 16, &next_err) == TZ_ERR_UNSUPPORTED);
    CHECK(read_all(a, 17, &next_err) == TZ_ERR_UNSUPPORTED);
#else
    /* A cut stream: TZ_ERR_FORMAT at open when the offsets are not in the
     * first half, else at a blob that ends after the data. */
    for (c = 15; c <= 16; c++) {
        tz_error err = read_all(a, c, &next_err);

        CHECK(err == TZ_ERR_FORMAT
              || (err == TZ_OK && next_err == TZ_ERR_FORMAT));
    }
    CHECK(read_all(a, 17, &next_err) == TZ_ERR_FORMAT);
#endif
}

int main(void)
{
    const char *tmp = getenv("TMPDIR");
    tz_archive *a = NULL;
    size_t i;
    uint32_t c;

    for (i = 0; i < MANY; i++) {
        MANY_BLOBS[i].len = i % 4u;
        MANY_BLOBS[i].seed = (unsigned)i;
    }
    snprintf(dir, sizeof(dir), "%s/test_cluster.XXXXXX",
             tmp != NULL && *tmp != '\0' ? tmp : "/tmp");
    if (mkdtemp(dir) == NULL) {
        perror("mkdtemp");
        return 1;
    }
    snprintf(zim_path, sizeof(zim_path), "%s/clusters.zim", dir);
    write_zim();
    CHECK(tz_open(zim_path, &a) == TZ_OK);
    if (a != NULL) {
        test_args(a);
        for (c = 0; c <= 9; c++) {
            unsigned comp = CLUSTERS[c].info & 0x0fu;

            if (comp == 4 || comp == 5) {
#ifdef TZ_TEST_NO_CODECS
                tz_error next_err;

                CHECK(read_all(a, c, &next_err) == TZ_ERR_UNSUPPORTED);
                continue;
#endif
            }
            expect_blobs(a, c, 65536);
            expect_blobs(a, c, 4093);
            if (CLUSTERS[c].count <= N_SMALL)
                expect_blobs(a, c, 1);
        }
        test_bad(a);
        tz_close(a);
    }
    unlink(zim_path);
    rmdir(dir);
    if (failures != 0) {
        fprintf(stderr, "test_cluster: %d of %d checks failed\n", failures,
                checks);
        return 1;
    }
    printf("test_cluster: ok (%d checks)\n", checks);
    return 0;
}
