/* test_window4g: reads the archive of tests/mk-window4g.c with the library
 * (make check-4g-window). Its cluster 0 has more blobs than one
 * window of blob offsets of the cluster reader, and each new window is read
 * at a position above 4 GiB (tests/window4g.h).
 *
 *   test_window4g <folder>     # <folder>/window.zim
 *
 * It reads each blob of cluster 0 to its end with tz_cluster_open and
 * tz_cluster_next, and compares the number and the size of the blob, the
 * offset of each part, and each byte. It builds in the 64-bit build and in
 * the -m32 build. The last line is "check-4g-window <build>: ok ..." (exit
 * code 0), or "check-4g-window <build>: FAIL ..." (exit code 1). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tinyzim.h"
#include "window4g.h"

/* The buffer of the cluster reader. */
#define BUF_SIZE (4u * 1024u * 1024u)

/* Checks the n bytes at the offset off of blob 0: zero bytes, then the
 * known text at the end. zero has BUF_SIZE zero bytes. */
static int big_ok(uint64_t off, const unsigned char *buf, size_t n,
                  const unsigned char *zero)
{
    uint64_t tail = W4_BIG - W4_TAIL_LEN;
    size_t z = off >= tail ? 0 : tail - off < n ? (size_t)(tail - off) : n;

    return memcmp(buf, zero, z) == 0
           && (z == n
               || memcmp(buf + z, w4_tail + (off + z - tail), n - z) == 0);
}

/* Reads the blob k to its end. It gives 1 when each byte is correct, 0 when
 * a byte is wrong, and -1 (with a message) when the reader gives an error, a
 * wrong blob, a wrong size, or a wrong offset. */
static int read_blob(tz_cluster_reader *r, uint32_t k, unsigned char *buf,
                     const unsigned char *zero)
{
    char text[W4_SMALL_MAX];
    uint64_t size = k == 0 ? W4_BIG : w4_small(k, text), pos = 0;
    int ok = 1;

    while (pos < size) {
        tz_blob_part part;
        tz_error err = tz_cluster_next(r, buf, BUF_SIZE, &part);

        if (err != TZ_OK || part.end || part.blob != k
            || part.blob_size != size || part.offset != pos
            || part.length == 0 || part.length > size - pos) {
            fprintf(stderr,
                    "test_window4g: blob %lu at %llu, size %llu: %s, end %d, "
                    "blob %llu, size %llu, offset %llu, length %llu\n",
                    (unsigned long)k, (unsigned long long)pos,
                    (unsigned long long)size, tz_strerror(err), part.end,
                    (unsigned long long)part.blob,
                    (unsigned long long)part.blob_size,
                    (unsigned long long)part.offset,
                    (unsigned long long)part.length);
            return -1;
        }
        if (k == 0 ? !big_ok(pos, buf, part.length, zero)
                   : memcmp(buf, text + pos, part.length) != 0)
            ok = 0;
        pos += part.length;
    }
    return ok;
}

int main(int argc, char **argv)
{
    const char *build = sizeof(void *) == 8 ? "64-bit" : "-m32";
    unsigned char *buf = NULL, *zero = NULL;
    tz_cluster_reader *r = NULL;
    tz_archive *a = NULL;
    tz_blob_part part;
    w4_layout l;
    char name[4096];
    uint32_t k, wrong = 0, first_wrong = 0;
    tz_error err;
    int ok = 0;

    if (argc != 2) {
        fprintf(stderr, "usage: test_window4g <folder>\n");
        return 2;
    }
    w4_layout_make(&l);
    w4_name(argv[1], name, sizeof(name));
    buf = malloc(BUF_SIZE);
    zero = calloc(1, BUF_SIZE);
    if (buf == NULL || zero == NULL) {
        fprintf(stderr, "test_window4g: no memory\n");
        goto end;
    }
    err = tz_open(name, &a);
    if (err == TZ_OK)
        err = tz_cluster_open(a, 0, &r);
    if (err != TZ_OK) {
        fprintf(stderr, "test_window4g: open %s and cluster 0: %s\n", name,
                tz_strerror(err));
        goto end;
    }
    for (k = 0; k < W4_BLOBS; k++) {
        int result = read_blob(r, k, buf, zero);

        if (result < 0)
            goto end;
        if (result == 0 && wrong++ == 0)
            first_wrong = k;
    }
    if (wrong > 0) {
        fprintf(stderr, "test_window4g: %lu of %u blobs have wrong bytes, "
                        "the first is blob %lu\n",
                (unsigned long)wrong, W4_BLOBS, (unsigned long)first_wrong);
        goto end;
    }
    err = tz_cluster_next(r, buf, BUF_SIZE, &part);
    if (err != TZ_OK || !part.end) {
        fprintf(stderr, "test_window4g: no end after the last blob: %s\n",
                tz_strerror(err));
        goto end;
    }
    ok = 1;

end:
    tz_cluster_close(r);
    tz_close(a);
    free(buf);
    free(zero);
    if (ok)
        printf("check-4g-window %s: ok: %u blobs of 1 extended cluster, blob "
               "1 starts at %llu in the cluster\n",
               build, W4_BLOBS, (unsigned long long)l.small);
    else
        printf("check-4g-window %s: FAIL\n", build);
    return ok ? 0 : 1;
}
