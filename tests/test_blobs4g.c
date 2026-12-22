/* test_blobs4g: reads the archive of tests/mk-blobs4g.c with the library
 * (make check-4g-blobs). Its cluster 0 is an extended cluster
 * whose blob offsets cross 4 GiB (tests/blobs4g.h).
 *
 *   test_blobs4g <folder>     # <folder>/blobs.zim
 *
 * It checks: the size of the file and of the archive; each blob of cluster
 * 0 to its end, with tz_cluster_open and tz_cluster_next (the blob number,
 * the size, and the offset of each part, the known texts at the start and
 * at the end of the large blobs, the zero bytes between them, and the small
 * text of blob 2), and that the reader ends after blob 2; and the size of
 * each blob through tz_content (and the small text of blob 2). It builds in
 * the 64-bit build and in the -m32 build. The last line is
 * "check-4g-blobs <build>: ok ..." (exit code 0), or
 * "check-4g-blobs <build>: FAIL ..." (exit code 1). */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "tinyzim.h"
#include "blobs4g.h"

_Static_assert(sizeof(off_t) == 8, "off_t must have 64 bits");

/* The buffer of the cluster reader. */
#define BUF_SIZE (4u * 1024u * 1024u)

static int failures;
static const char *build;

#define CHECK(cond, ...)                                                      \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "test_blobs4g %s: ", build);                      \
            fprintf(stderr, __VA_ARGS__);                                     \
            fprintf(stderr, "\n");                                            \
            failures++;                                                       \
        }                                                                     \
    } while (0)

/* The byte at the position p of the blob i. */
static unsigned char expected_byte(const b4_layout *l, unsigned i, uint64_t p)
{
    uint64_t size = l->blob_size[i], hlen, tlen;

    if (i == 2u)
        return (unsigned char)b4_small[p];
    hlen = strlen(b4_head(i));
    tlen = strlen(b4_tail(i));
    if (p < hlen)
        return (unsigned char)b4_head(i)[p];
    if (p >= size - tlen)
        return (unsigned char)b4_tail(i)[p - (size - tlen)];
    return 0;
}

/* Checks the bytes of one part: the bytes near a known text one by one,
 * the zero bytes between them with memcmp. Gives 1 when they are
 * correct. */
static int part_ok(const b4_layout *l, unsigned i, uint64_t off,
                   const unsigned char *buf, size_t len,
                   const unsigned char *zero)
{
    uint64_t size = l->blob_size[i], zs, ze, p;

    if (i == 2u) {
        zs = 0;
        ze = 0;
    } else {
        zs = strlen(b4_head(i));
        ze = size - strlen(b4_tail(i));
    }
    for (p = off; p < off + len; p++) {
        if (p >= zs && p < ze) {
            /* The zero bytes, to the end of the part or to the tail. */
            uint64_t end = off + len < ze ? off + len : ze;

            if (memcmp(buf + (p - off), zero, (size_t)(end - p)) != 0)
                return 0;
            p = end - 1u;
            continue;
        }
        if (buf[p - off] != expected_byte(l, i, p))
            return 0;
    }
    return 1;
}

/* Reads cluster 0 with the cluster reader: each blob to its end. */
static void check_cluster(const tz_archive *a, const b4_layout *l,
                          unsigned char *buf, const unsigned char *zero)
{
    uint64_t total[B4_BLOBS] = {0, 0, 0};
    uint64_t blob = 0, pos = 0;
    tz_cluster_reader *r = NULL;
    tz_blob_part part;
    tz_error err;
    int bytes_ok = 1, order_ok = 1;
    unsigned i;

    err = tz_cluster_open(a, 0, &r);
    CHECK(err == TZ_OK, "tz_cluster_open(0): %s", tz_strerror(err));
    if (err != TZ_OK)
        return;
    for (;;) {
        err = tz_cluster_next(r, buf, BUF_SIZE, &part);
        if (err != TZ_OK || part.end)
            break;
        /* The next part is the next bytes of this blob, or the start of
         * the next blob. */
        if (part.offset == 0 && pos == l->blob_size[blob]
            && blob + 1u < B4_BLOBS && part.blob == blob + 1u) {
            blob++;
            pos = 0;
        }
        if (part.blob != blob || part.blob_size != l->blob_size[blob]
            || part.offset != pos
            || part.length > l->blob_size[blob] - pos) {
            CHECK(0, "a part of blob %llu, size %llu, offset %llu, length "
                     "%llu; expected blob %llu, size %llu, offset %llu",
                  (unsigned long long)part.blob,
                  (unsigned long long)part.blob_size,
                  (unsigned long long)part.offset,
                  (unsigned long long)part.length, (unsigned long long)blob,
                  (unsigned long long)l->blob_size[blob],
                  (unsigned long long)pos);
            order_ok = 0;
            break;
        }
        if (!part_ok(l, (unsigned)blob, part.offset, buf, part.length, zero)
            && bytes_ok) {
            CHECK(0, "blob %llu: a byte of the part at offset %llu is not "
                     "the byte that mk-blobs4g wrote",
                  (unsigned long long)blob, (unsigned long long)part.offset);
            bytes_ok = 0;
        }
        pos += part.length;
        total[blob] += part.length;
    }
    CHECK(err == TZ_OK, "tz_cluster_next: %s", tz_strerror(err));
    if (err == TZ_OK && order_ok)
        CHECK(part.end, "the reader did not end");
    for (i = 0; i < B4_BLOBS; i++)
        CHECK(total[i] == l->blob_size[i],
              "blob %u: the reader gave %llu bytes, expected %llu", i,
              (unsigned long long)total[i],
              (unsigned long long)l->blob_size[i]);
    tz_cluster_close(r);
}

int main(int argc, char **argv)
{
    b4_layout l;
    tz_archive *a = NULL;
    unsigned char *buf = NULL, *zero = NULL;
    char name[4096];
    struct stat st;
    uint64_t size;
    unsigned i;
    tz_error err;

    build = sizeof(void *) == 8 ? "64-bit" : "-m32";
    if (argc != 2) {
        fprintf(stderr, "usage: test_blobs4g <folder>\n");
        return 2;
    }
    b4_layout_make(&l);
    b4_name(argv[1], name, sizeof(name));
    if (stat(name, &st) != 0)
        CHECK(0, "no file %s", name);
    else
        CHECK((uint64_t)st.st_size == l.size,
              "%s has %lld bytes, expected %llu", name, (long long)st.st_size,
              (unsigned long long)l.size);

    err = tz_open(name, &a);
    CHECK(err == TZ_OK, "tz_open(%s): %s", name, tz_strerror(err));
    if (err != TZ_OK)
        goto end;
    CHECK(tz_archive_size(a) == l.size, "archive size %llu, expected %llu",
          (unsigned long long)tz_archive_size(a), (unsigned long long)l.size);
    CHECK(tz_header(a)->entry_count == B4_BLOBS
              && tz_header(a)->cluster_count == 1u,
          "entryCount %u, clusterCount %u",
          (unsigned)tz_header(a)->entry_count,
          (unsigned)tz_header(a)->cluster_count);

    buf = malloc(BUF_SIZE);
    zero = calloc(1, BUF_SIZE);
    if (buf == NULL || zero == NULL) {
        CHECK(0, "no memory");
        goto end;
    }

    /* Each blob through the cluster reader. */
    check_cluster(a, &l, buf, zero);

    /* The size of each blob through tz_content: the entry i is the blob i
     * (the path order is Blob_0, Blob_1, Blob_2). */
    for (i = 0; i < B4_BLOBS; i++) {
        tz_entry_info info;

        err = tz_entry(a, i, &info);
        CHECK(err == TZ_OK, "tz_entry(%u): %s", i, tz_strerror(err));
        if (err != TZ_OK)
            continue;
        CHECK(info.kind == TZ_ENTRY_CONTENT && info.ns == 'C'
                  && strcmp(info.path, b4_path[i]) == 0
                  && info.cluster_number == 0u && info.blob_number == i,
              "entry %u is not C/%s in cluster 0, blob %u", i, b4_path[i],
              i);
        tz_entry_free(&info);

        if (i < 2u) {
            /* The size only: the blob is larger than a buffer of a 32-bit
             * build. */
            size = 0;
            err = tz_content(a, i, NULL, 0, &size);
            CHECK(err == TZ_ERR_BUFFER && size == l.blob_size[i],
                  "tz_content(C/%s) size: %s, %llu bytes, expected %llu",
                  b4_path[i], tz_strerror(err), (unsigned long long)size,
                  (unsigned long long)l.blob_size[i]);
        } else {
            unsigned char small[256];

            size = 0;
            err = tz_content(a, i, small, sizeof(small), &size);
            CHECK(err == TZ_OK && size == l.blob_size[i]
                      && memcmp(small, b4_small, strlen(b4_small)) == 0,
                  "tz_content(C/%s): %s, %llu bytes, not the text that "
                  "mk-blobs4g wrote", b4_path[i], tz_strerror(err),
                  (unsigned long long)size);
        }
    }

end:
    free(buf);
    free(zero);
    tz_close(a);
    if (failures == 0) {
        printf("check-4g-blobs %s: ok: %llu bytes, 1 extended cluster with "
               "%u blobs of %llu, %llu, and %llu bytes, blob offsets %llu, "
               "%llu, %llu, %llu\n",
               build, (unsigned long long)l.size, B4_BLOBS,
               (unsigned long long)l.blob_size[0],
               (unsigned long long)l.blob_size[1],
               (unsigned long long)l.blob_size[2],
               (unsigned long long)l.offset[0],
               (unsigned long long)l.offset[1],
               (unsigned long long)l.offset[2],
               (unsigned long long)l.offset[3]);
        return 0;
    }
    printf("check-4g-blobs %s: FAIL: %d failed check(s)\n", build, failures);
    return 1;
}
