/* tz-clusters: the content of each entry of an archive through the cluster
 * reader (tz_cluster_open, tz_cluster_next, tz_cluster_close), for the
 * compare with "ref/zimref.py dump". It uses only the public
 * header, and tests/sha256.c.
 *
 *   tz-clusters dump <file> <part size>
 *       Reads each blob of each cluster (0 to clusterCount - 1), in
 *       parts of at most <part size> bytes, to the end of the cluster.
 *       Then one line for each content entry, in the order of the path
 *       pointer list: namespace, path, size, and the sha256 of the content,
 *       as "tz-dump dump" and "zimref.py dump" write them.
 *
 * It also checks the parts: the blobs come in order from 0, the parts of a
 * blob are in order and have no gap, each part has the length
 * min(<part size>, the bytes of the blob that are left), and a call after
 * the end gives the end again.
 *
 * Exit codes: 0 when each call succeeds; 1 for a bad command line; 2 when
 * a call fails or a check of the parts fails, with one line on stderr. */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sha256.h"
#include "tinyzim.h"

/* The place of the content of one content entry. */
typedef struct ref {
    uint32_t cluster, blob, index;
} ref;

static int compare_ref(const void *x, const void *y)
{
    const ref *p = x, *q = y;

    if (p->cluster != q->cluster)
        return p->cluster < q->cluster ? -1 : 1;
    if (p->blob != q->blob)
        return p->blob < q->blob ? -1 : 1;
    return p->index < q->index ? -1 : p->index > q->index;
}

static void put_escaped(const char *s, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];

        if (c < 0x20 || c == 0x7f || c == '\\')
            printf("\\x%02x", (unsigned)c);
        else
            putchar(c);
    }
}

static void to_hex(const unsigned char d[32], char out[65])
{
    static const char HEX[] = "0123456789abcdef";
    unsigned i;

    for (i = 0; i < 32; i++) {
        out[2 * i] = HEX[d[i] >> 4];
        out[2 * i + 1] = HEX[d[i] & 15];
    }
    out[64] = '\0';
}

/* The results of the entries: the size and the sha256 of each content
 * entry, by the index of the entry. */
typedef struct results {
    uint64_t *size;
    unsigned char (*sha)[32];
    unsigned char *done;
} results;

/* Reads each blob of the cluster c. refs[*j] onwards are the entries of the
 * cluster c and of the clusters after it. */
static int read_cluster(tz_archive *a, const char *file, uint32_t c,
                        unsigned char *buf, size_t part_size, const ref *refs,
                        uint32_t nrefs, uint32_t *j, results *res)
{
    tz_cluster_reader *r;
    tz_blob_part part;
    tz_error err = tz_cluster_open(a, c, &r);
    uint64_t blob = 0, have = 0;
    sha256_ctx ctx;
    int in_blob = 0;

    if (err != TZ_OK) {
        fprintf(stderr, "tz-clusters: %s: tz_cluster_open of cluster %" PRIu32
                ": %s\n", file, c, tz_strerror(err));
        return 2;
    }
    for (;;) {
        size_t want;

        err = tz_cluster_next(r, buf, part_size, &part);
        if (err != TZ_OK) {
            fprintf(stderr, "tz-clusters: %s: tz_cluster_next in cluster %"
                    PRIu32 " after blob %" PRIu64 ": %s\n", file, c, blob,
                    tz_strerror(err));
            tz_cluster_close(r);
            return 2;
        }
        if (part.end) {
            if (in_blob || part.blob != 0 || part.blob_size != 0
                || part.offset != 0 || part.length != 0)
                break; /* the check below fails */
            err = tz_cluster_next(r, buf, part_size, &part);
            tz_cluster_close(r);
            if (err != TZ_OK || !part.end) {
                fprintf(stderr, "tz-clusters: %s: cluster %" PRIu32 ": a "
                        "call after the end does not give the end\n", file,
                        c);
                return 2;
            }
            if (*j < nrefs && refs[*j].cluster == c) {
                fprintf(stderr, "tz-clusters: %s: the entry %" PRIu32
                        ": blob %" PRIu32 " is not in cluster %" PRIu32
                        "\n", file, refs[*j].index, refs[*j].blob, c);
                return 2;
            }
            return 0;
        }
        if (!in_blob) {
            /* The start of the next blob. */
            if (part.blob != blob || part.offset != 0)
                break;
            sha256_init(&ctx);
            have = 0;
            in_blob = 1;
        } else if (part.blob != blob || part.offset != have) {
            break;
        }
        want = part.blob_size - have < part_size
                   ? (size_t)(part.blob_size - have) : part_size;
        if (part.length != want)
            break;
        sha256_update(&ctx, buf, part.length);
        have += part.length;
        if (have == part.blob_size) {
            unsigned char d[32];

            sha256_final(&ctx, d);
            while (*j < nrefs && refs[*j].cluster == c
                   && refs[*j].blob == blob) {
                uint32_t i = refs[*j].index;

                res->size[i] = part.blob_size;
                memcpy(res->sha[i], d, 32);
                res->done[i] = 1;
                (*j)++;
            }
            in_blob = 0;
            blob++;
        }
    }
    tz_cluster_close(r);
    fprintf(stderr, "tz-clusters: %s: cluster %" PRIu32 ": a bad part: blob "
            "%" PRIu64 " offset %" PRIu64 " length %zu size %" PRIu64
            " end %d, expected blob %" PRIu64 " offset %" PRIu64 "\n", file,
            c, part.blob, part.offset, part.length, part.blob_size, part.end,
            blob, have);
    return 2;
}

static int dump(const char *file, size_t part_size)
{
    tz_archive *a = NULL;
    tz_error err = tz_open(file, &a);
    uint32_t i, n, nrefs = 0, j = 0, c, clusters;
    unsigned char *buf;
    ref *refs;
    results res;
    int code = 0;

    if (err != TZ_OK) {
        fprintf(stderr, "tz-clusters: %s: tz_open: %s\n", file,
                tz_strerror(err));
        return 2;
    }
    n = tz_entry_count(a);
    clusters = tz_header(a)->cluster_count;
    refs = malloc(((size_t)n + 1) * sizeof(*refs));
    res.size = calloc((size_t)n + 1, sizeof(*res.size));
    res.sha = calloc((size_t)n + 1, sizeof(*res.sha));
    res.done = calloc((size_t)n + 1, 1);
    buf = malloc(part_size);
    if (refs == NULL || res.size == NULL || res.sha == NULL
        || res.done == NULL || buf == NULL) {
        fprintf(stderr, "tz-clusters: %s: no memory\n", file);
        code = 2;
    }
    for (i = 0; code == 0 && i < n; i++) {
        tz_entry_info e;

        err = tz_entry(a, i, &e);
        if (err != TZ_OK) {
            fprintf(stderr, "tz-clusters: %s: tz_entry %" PRIu32 ": %s\n",
                    file, i, tz_strerror(err));
            code = 2;
            break;
        }
        if (e.kind == TZ_ENTRY_CONTENT) {
            refs[nrefs].cluster = e.cluster_number;
            refs[nrefs].blob = e.blob_number;
            refs[nrefs].index = i;
            nrefs++;
        }
        tz_entry_free(&e);
    }
    if (code == 0)
        qsort(refs, nrefs, sizeof(*refs), compare_ref);
    for (c = 0; code == 0 && c < clusters; c++)
        code = read_cluster(a, file, c, buf, part_size, refs, nrefs, &j,
                            &res);
    for (i = 0; code == 0 && i < n; i++) {
        tz_entry_info e;
        char hex[65];

        err = tz_entry(a, i, &e);
        if (err != TZ_OK) {
            fprintf(stderr, "tz-clusters: %s: tz_entry %" PRIu32 ": %s\n",
                    file, i, tz_strerror(err));
            code = 2;
            break;
        }
        if (e.kind == TZ_ENTRY_CONTENT) {
            if (!res.done[i]) {
                fprintf(stderr, "tz-clusters: %s: the entry %" PRIu32
                        " has no content\n", file, i);
                code = 2;
            } else {
                to_hex(res.sha[i], hex);
                put_escaped(&e.ns, 1);
                putchar('\t');
                put_escaped(e.path, e.path_len);
                printf("\t%" PRIu64 "\t%s\n", res.size[i], hex);
            }
        }
        tz_entry_free(&e);
    }
    free(refs);
    free(res.size);
    free(res.sha);
    free(res.done);
    free(buf);
    tz_close(a);
    return code;
}

int main(int argc, char **argv)
{
    char *end;
    unsigned long part;

    if (argc == 4 && strcmp(argv[1], "dump") == 0) {
        part = strtoul(argv[3], &end, 10);
        if (*argv[3] != '\0' && *end == '\0' && part > 0
            && part <= 64ul * 1024 * 1024)
            return dump(argv[2], (size_t)part);
    }
    fprintf(stderr, "usage: tz-clusters dump <file> <part size>\n");
    return 1;
}
