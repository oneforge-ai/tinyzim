/* The layout of the archive of make check-4g-blobs.
 * tests/mk-blobs4g.c writes it, and tests/test_blobs4g.c reads it with the
 * library: both compute the places of the parts with b4_layout_make, so the
 * test knows each position and each blob offset that the writer used. No
 * code of the library is in this file.
 *
 * The archive blobs.zim (major version 6, minor version 1; the
 * specification, "Header", "Directory Entries", "Clusters"): one file.
 * Cluster 0 is an extended cluster (8-byte offsets) with no compression and
 * B4_BLOBS blobs:
 *
 *   blob 0: 3 GiB. Zero bytes, a known text at its start and at its end.
 *   blob 1: 2 GiB. The same.
 *   blob 2: a small text. It starts above 4 GiB.
 *
 * So the blob offsets are 32, 32 + 3 GiB, 32 + 5 GiB, and the end of blob
 * 2. The last two are above 4 GiB. Cut to 32 bits, they are 32 + 1 GiB and
 * a bit more, which are less than 32 + 3 GiB: the cut offsets are not in
 * increasing order (b4_check_layout checks this). After the cluster come
 * the entries C/Blob_0, C/Blob_1, C/Blob_2 (one for each blob), the path
 * pointer list, the title pointer list, the cluster pointer list, and the
 * checksum (16 zero bytes: no check computes the MD5 of this archive). */
#ifndef TINYZIM_BLOBS4G_H
#define TINYZIM_BLOBS4G_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define B4_GIB UINT64_C(1073741824)
#define B4_GIB4 (4u * B4_GIB)
#define B4_BLOBS 3u
#define B4_HEADER 80u
/* The offset size of the extended cluster. */
#define B4_OSIZE 8u

/* The MIME type list: two strings and the empty string. */
static const char b4_mimes[] = "text/plain\0application/octet-stream\0";
#define B4_MIMES_LEN (sizeof(b4_mimes))

static const char *const b4_path[B4_BLOBS] = {"Blob_0", "Blob_1", "Blob_2"};

/* The small text of blob 2. */
static const char b4_small[] =
    "tinyzim check-4g-blobs: blob 2, after the offsets above 4 GiB.\n";

/* The known texts at the start and at the end of the large blobs 0 and 1. */
static inline const char *b4_head(unsigned i)
{
    return i == 0 ? "tinyzim check-4g-blobs: the start of blob 0.\n"
                  : "tinyzim check-4g-blobs: the start of blob 1.\n";
}

static inline const char *b4_tail(unsigned i)
{
    return i == 0 ? "tinyzim check-4g-blobs: the end of blob 0.\n"
                  : "tinyzim check-4g-blobs: the end of blob 1.\n";
}

typedef struct b4_layout {
    uint64_t blob_size[B4_BLOBS];
    uint64_t offset[B4_BLOBS + 1u];  /* the blob offsets of cluster 0 */
    uint64_t cluster_pos;            /* the start of cluster 0 */
    uint64_t blob_pos[B4_BLOBS];     /* the start of each blob */
    uint64_t dirent_pos[B4_BLOBS];
    uint64_t path_ptr, title_ptr, cluster_ptr, checksum, size;
} b4_layout;

static inline uint64_t b4_dirent_len(unsigned i)
{
    /* The fixed fields, the path, its 0 byte, and an empty title. */
    return 16u + strlen(b4_path[i]) + 1u + 1u;
}

static inline void b4_layout_make(b4_layout *l)
{
    uint64_t pos;
    unsigned i;

    memset(l, 0, sizeof(*l));
    l->blob_size[0] = 3u * B4_GIB;
    l->blob_size[1] = 2u * B4_GIB;
    l->blob_size[2] = strlen(b4_small);
    l->offset[0] = (B4_BLOBS + 1u) * B4_OSIZE;
    for (i = 0; i < B4_BLOBS; i++)
        l->offset[i + 1u] = l->offset[i] + l->blob_size[i];

    l->cluster_pos = B4_HEADER + B4_MIMES_LEN;
    /* The information byte, then the offsets and the blobs. */
    for (i = 0; i < B4_BLOBS; i++)
        l->blob_pos[i] = l->cluster_pos + 1u + l->offset[i];
    pos = l->cluster_pos + 1u + l->offset[B4_BLOBS];
    for (i = 0; i < B4_BLOBS; i++) {
        l->dirent_pos[i] = pos;
        pos += b4_dirent_len(i);
    }
    l->path_ptr = pos;
    pos += (uint64_t)B4_BLOBS * 8u;
    l->title_ptr = pos;
    pos += (uint64_t)B4_BLOBS * 4u;
    l->cluster_ptr = pos;
    pos += 8u;
    l->checksum = pos;
    l->size = pos + 16u;
}

/* Checks the offsets that make check-4g-blobs must have, and prints them.
 * It gives the number of failed checks. */
static inline int b4_check_layout(const b4_layout *l, FILE *out)
{
    int bad = 0, above = 0, cut_order = 1;
    unsigned i;

    for (i = 0; i <= B4_BLOBS; i++) {
        uint32_t cut = (uint32_t)l->offset[i];

        fprintf(out, "  offset %u: %14llu, cut to 32 bits: %10lu%s\n", i,
                (unsigned long long)l->offset[i], (unsigned long)cut,
                l->offset[i] > B4_GIB4 ? " (above 4 GiB)" : "");
        above += l->offset[i] > B4_GIB4;
        if (i > 0 && cut < (uint32_t)l->offset[i - 1u])
            cut_order = 0;
        if (i > 0 && l->offset[i] < l->offset[i - 1u]) {
            fprintf(out, "  the offsets are not in increasing order\n");
            bad++;
        }
    }
    if (above == 0 || l->offset[0] > B4_GIB4) {
        fprintf(out, "  the offsets do not cross 4 GiB\n");
        bad++;
    }
    if (cut_order) {
        fprintf(out, "  the offsets cut to 32 bits are in increasing order: "
                     "a cut is not seen\n");
        bad++;
    } else {
        fprintf(out, "  the offsets cut to 32 bits are not in increasing "
                     "order\n");
    }
    if (l->blob_pos[2] <= B4_GIB4) {
        fprintf(out, "  blob 2 does not start above 4 GiB\n");
        bad++;
    }
    return bad;
}

/* The name of the archive in folder. */
static inline void b4_name(const char *folder, char *out, size_t size)
{
    snprintf(out, size, "%s/blobs.zim", folder);
}

#endif
