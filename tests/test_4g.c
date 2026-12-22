/* test_4g: reads an archive of tests/mk-4g.c with the library, and checks
 * the reads at positions above 4 GiB (make check-4g).
 *
 *   test_4g one <folder>     # <folder>/one.zim
 *   test_4g split <folder>   # <folder>/split.zimaa, ab, ac
 *
 * It checks: the size of the archive and of each file, and the positions
 * of the header (tests/zim4g.h gives the expected values); each large blob
 * through the cluster reader (its size, zero bytes, and the known text at
 * its end), and its size through tz_content; each small content; the
 * listing X/listing/titleOrdered/v1; one entry by its path
 * (tz_find_path); one article by a prefix of its title
 * (tz_find_article_prefix); and one entry by a prefix of its title
 * (tz_find_title_prefix). It builds in the 64-bit build and in the -m32
 * build. The last line is "check-4g <build> <archive>: ok ..." (exit code
 * 0), or "check-4g <build> <archive>: FAIL ..." (exit code 1). */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "tinyzim.h"
#include "zim4g.h"

_Static_assert(sizeof(off_t) == 8, "off_t must have 64 bits");

/* The buffer of the cluster reader. */
#define BUF_SIZE (4u * 1024u * 1024u)

static int failures;
static const char *build;
static const char *label;

#define CHECK(cond, ...)                                                      \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "test_4g %s %s: ", build, label);                 \
            fprintf(stderr, __VA_ARGS__);                                     \
            fprintf(stderr, "\n");                                            \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static int all_zero(const unsigned char *p, size_t n, const unsigned char *z)
{
    while (n > 0) {
        size_t k = n < BUF_SIZE ? n : BUF_SIZE;

        if (memcmp(p, z, k) != 0)
            return 0;
        p += k;
        n -= k;
    }
    return 1;
}

/* Reads the large cluster i with the cluster reader: one blob of l->blob
 * bytes, zero bytes, and z4_text(i) at its end. */
static void check_big_cluster(const tz_archive *a, const z4_layout *l,
                              unsigned i, unsigned char *buf,
                              const unsigned char *zero)
{
    const char *text = z4_text(i);
    uint64_t tlen = strlen(text), tstart = l->blob - tlen;
    uint64_t total = 0, text_seen = 0;
    tz_cluster_reader *r = NULL;
    tz_blob_part part;
    tz_error err;
    int zero_ok = 1, text_ok = 1, wrong_part = 0;

    err = tz_cluster_open(a, i, &r);
    CHECK(err == TZ_OK, "tz_cluster_open(%u): %s", i, tz_strerror(err));
    if (err != TZ_OK)
        return;
    for (;;) {
        uint64_t off;
        size_t len;

        err = tz_cluster_next(r, buf, BUF_SIZE, &part);
        if (err != TZ_OK || part.end)
            break;
        if (part.blob != 0 || part.blob_size != l->blob
            || part.offset != total) {
            CHECK(0, "cluster %u: part of blob %llu, size %llu, offset "
                     "%llu; expected blob 0, size %llu, offset %llu", i,
                  (unsigned long long)part.blob,
                  (unsigned long long)part.blob_size,
                  (unsigned long long)part.offset,
                  (unsigned long long)l->blob, (unsigned long long)total);
            wrong_part = 1;
            break;
        }
        off = part.offset;
        len = part.length;
        if (off < tstart) {
            uint64_t z = tstart - off < len ? tstart - off : len;

            if (!all_zero(buf, (size_t)z, zero))
                zero_ok = 0;
        }
        if (off + len > tstart) {
            size_t s = off < tstart ? (size_t)(tstart - off) : 0;
            size_t k;

            for (k = s; k < len; k++) {
                if (buf[k] != (unsigned char)text[off + k - tstart])
                    text_ok = 0;
                text_seen++;
            }
        }
        total += len;
    }
    CHECK(err == TZ_OK, "tz_cluster_next on cluster %u: %s", i,
          tz_strerror(err));
    if (err == TZ_OK && !wrong_part)
        CHECK(part.end, "cluster %u: the reader did not end", i);
    CHECK(total == l->blob, "cluster %u: %llu bytes, expected %llu", i,
          (unsigned long long)total, (unsigned long long)l->blob);
    CHECK(zero_ok, "cluster %u: a byte before the known text is not 0", i);
    CHECK(text_ok && text_seen == tlen,
          "cluster %u: the known text at the end of the blob is wrong", i);
    tz_cluster_close(r);
}

int main(int argc, char **argv)
{
    z4_layout l;
    tz_archive *a = NULL;
    const tz_header_fields *h;
    unsigned char *buf, *zero;
    char name[4096];
    uint64_t sum = 0, size;
    uint32_t idx;
    unsigned i;
    tz_error err;

    build = sizeof(void *) == 8 ? "64-bit" : "-m32";
    if (argc != 3 || (strcmp(argv[1], "one") != 0
                      && strcmp(argv[1], "split") != 0)) {
        fprintf(stderr, "usage: test_4g one|split <folder>\n");
        return 2;
    }
    label = argv[1];
    z4_layout_make(strcmp(argv[1], "one") == 0 ? Z4_ONE : Z4_SPLIT, &l);

    /* The files: each chunk is below 4 GiB; the sum is the archive. */
    for (i = 0; i < l.chunks; i++) {
        struct stat st;

        z4_name(&l, i, argv[2], name, sizeof(name));
        if (stat(name, &st) != 0) {
            CHECK(0, "no file %s", name);
            continue;
        }
        CHECK((uint64_t)st.st_size == l.chunk_len[i],
              "%s has %lld bytes, expected %llu", name, (long long)st.st_size,
              (unsigned long long)l.chunk_len[i]);
        if (l.chunks > 1)
            CHECK((uint64_t)st.st_size < Z4_GIB4,
                  "the chunk %s is not below 4 GiB", name);
        sum += (uint64_t)st.st_size;
    }
    CHECK(sum > Z4_GIB4, "the archive (%llu bytes) is not above 4 GiB",
          (unsigned long long)sum);

    z4_name(&l, 0, argv[2], name, sizeof(name));
    err = tz_open(name, &a);
    CHECK(err == TZ_OK, "tz_open(%s): %s", name, tz_strerror(err));
    if (err != TZ_OK)
        goto end;

    h = tz_header(a);
    CHECK(tz_archive_size(a) == l.size, "archive size %llu, expected %llu",
          (unsigned long long)tz_archive_size(a), (unsigned long long)l.size);
    CHECK(h->entry_count == l.entries && h->cluster_count == l.clusters,
          "entryCount %u, clusterCount %u", (unsigned)h->entry_count,
          (unsigned)h->cluster_count);
    CHECK(h->path_ptr_pos == l.path_ptr && h->path_ptr_pos > Z4_GIB4,
          "pathPtrPos %llu", (unsigned long long)h->path_ptr_pos);
    CHECK(h->title_ptr_pos == l.title_ptr && h->title_ptr_pos > Z4_GIB4,
          "titlePtrPos %llu", (unsigned long long)h->title_ptr_pos);
    CHECK(h->cluster_ptr_pos == l.cluster_ptr && h->cluster_ptr_pos > Z4_GIB4,
          "clusterPtrPos %llu", (unsigned long long)h->cluster_ptr_pos);
    CHECK(tz_mime_count(a) == 3, "%u MIME types, expected 3",
          (unsigned)tz_mime_count(a));

    buf = malloc(BUF_SIZE);
    zero = calloc(1, BUF_SIZE);
    if (buf == NULL || zero == NULL) {
        CHECK(0, "no memory");
        free(buf);
        free(zero);
        goto end;
    }

    /* Each entry: its fields, and its content. */
    for (i = 0; i < l.entries; i++) {
        const z4_entry *e = l.entry[i];
        tz_entry_info info;

        err = tz_entry(a, i, &info);
        CHECK(err == TZ_OK, "tz_entry(%u): %s", i, tz_strerror(err));
        if (err != TZ_OK)
            continue;
        CHECK(info.kind == TZ_ENTRY_CONTENT && info.ns == e->ns
                  && strcmp(info.path, e->path) == 0
                  && info.cluster_number == z4_cluster(&l, e),
              "entry %u is not %c/%s in cluster %u", i, e->ns, e->path,
              (unsigned)z4_cluster(&l, e));
        tz_entry_free(&info);

        if (e->kind == Z4_BIG) {
            /* The size only: the blob is larger than a buffer of a 32-bit
             * build. */
            err = tz_content(a, i, NULL, 0, &size);
            CHECK(err == TZ_ERR_BUFFER && size == l.blob,
                  "tz_content(%s) size: %s, %llu bytes, expected %llu",
                  e->path, tz_strerror(err), (unsigned long long)size,
                  (unsigned long long)l.blob);
        } else {
            unsigned char small[512];
            const unsigned char *want;
            size_t want_len;
            unsigned char items[4 * Z4_MAX_ENTRIES];
            unsigned k;

            if (e->kind == Z4_SMALL_BLOB) {
                want = (const unsigned char *)z4_small[e->number];
                want_len = strlen(z4_small[e->number]);
            } else {
                for (k = 0; k < l.articles; k++) {
                    items[4 * k] = (unsigned char)k;
                    items[4 * k + 1] = 0;
                    items[4 * k + 2] = 0;
                    items[4 * k + 3] = 0;
                }
                want = items;
                want_len = 4u * l.articles;
            }
            err = tz_content(a, i, small, sizeof(small), &size);
            CHECK(err == TZ_OK && size == want_len
                      && memcmp(small, want, want_len) == 0,
                  "tz_content(%c/%s): %s, %llu bytes, not the content that "
                  "mk-4g wrote", e->ns, e->path, tz_strerror(err),
                  (unsigned long long)size);
        }
    }

    /* The large blobs, through the cluster reader. */
    for (i = 0; i < l.big; i++)
        check_big_cluster(a, &l, i, buf, zero);
    free(buf);
    free(zero);

    /* One entry by its path, one article and one entry by a prefix of the
     * title. Gamma is the entry l.entries - 2 (the last article). */
    err = tz_find_path(a, 'C', "Gamma", &idx);
    CHECK(err == TZ_OK && idx == l.entries - 2u,
          "tz_find_path(C/Gamma): %s, index %u", tz_strerror(err),
          (unsigned)idx);
    err = tz_find_article_prefix(a, "Gamma p", &idx);
    CHECK(err == TZ_OK && idx == l.entries - 2u,
          "tz_find_article_prefix(\"Gamma p\"): %s, index %u",
          tz_strerror(err), (unsigned)idx);
    err = tz_find_article_prefix(a, "Big b", &idx);
    CHECK(err == TZ_OK && idx == 2u,
          "tz_find_article_prefix(\"Big b\"): %s, index %u",
          tz_strerror(err), (unsigned)idx);
    err = tz_find_title_prefix(a, 'C', "Beta", &idx);
    CHECK(err == TZ_OK && idx == 1u,
          "tz_find_title_prefix(C, \"Beta\"): %s, index %u", tz_strerror(err),
          (unsigned)idx);

end:
    tz_close(a);
    if (failures == 0) {
        printf("check-4g %s %s: ok: %llu bytes in %u file(s), %u large "
               "blob(s) of %llu bytes, known text at %llu, pathPtrPos %llu, "
               "clusterPtrPos %llu\n",
               build, label, (unsigned long long)l.size, l.chunks, l.big,
               (unsigned long long)l.blob,
               (unsigned long long)l.text_pos[l.big - 1u],
               (unsigned long long)l.path_ptr,
               (unsigned long long)l.cluster_ptr);
        return 0;
    }
    printf("check-4g %s %s: FAIL: %d failed check(s)\n", build, label,
           failures);
    return 1;
}
