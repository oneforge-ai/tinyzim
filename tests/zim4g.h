/* The layout of the two archives of make check-4g. tests/mk-4g.c
 * writes them, and tests/test_4g.c reads them with the library: both
 * compute the places of the parts with z4_layout, so the test knows each
 * position that the writer used. No code of the library is in this file.
 *
 * The archives (major version 6, minor version 1; the specification,
 * "Header", "Directory Entries", "Clusters", and "Split ZIM archives in
 * chunks"):
 *
 *   one.zim (Z4_ONE): one file. Cluster 0 is an extended cluster (8-byte
 *     offsets) with no compression and one blob of Z4_BLOB_ONE bytes (more
 *     than 4 GiB): zero bytes, and the known text z4_text(0) at its end.
 *     After it come the small cluster (3 small contents), the listing
 *     cluster (X/listing/titleOrdered/v1), the entries, the path pointer
 *     list, the title pointer list, the cluster pointer list, and the
 *     checksum. So each of these starts above 4 GiB.
 *
 *   split.zimaa, split.zimab, split.zimac (Z4_SPLIT): one archive in 3
 *     chunks. Clusters 0 and 1 have 4-byte offsets, no compression, and one
 *     blob of Z4_BLOB_SPLIT bytes each (below 4 GiB): zero bytes, and the
 *     known text z4_text(i) at the end of blob i. The small cluster, the
 *     listing cluster, the entries, and the lists come last. The chunks
 *     start at 0, at cluster 1, and at the small cluster: each cut is at the
 *     start of a cluster, each chunk is below 4 GiB, and the sum is above
 *     4 GiB.
 *
 * The checksum (16 bytes at checksumPos) is zero: no check of make check-4g
 * computes the MD5 of these archives. */
#ifndef TINYZIM_ZIM4G_H
#define TINYZIM_ZIM4G_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define Z4_GIB4 UINT64_C(4294967296)
/* The blob of one.zim: 4 GiB and 1 MiB. */
#define Z4_BLOB_ONE (Z4_GIB4 + UINT64_C(1048576))
/* The blob of each large cluster of the split archive: 2.25 GiB. */
#define Z4_BLOB_SPLIT UINT64_C(0x90000000)
#define Z4_MAX_BIG 2u
#define Z4_MAX_ENTRIES 6u
#define Z4_SMALL 3u
#define Z4_HEADER 80u

enum { Z4_ONE = 0, Z4_SPLIT = 1 };

/* What an entry points to. */
enum { Z4_BIG = 0, Z4_SMALL_BLOB = 1, Z4_LISTING = 2 };

typedef struct z4_entry {
    char ns;
    const char *path;
    const char *title;   /* "" : the title is the path */
    unsigned mime;       /* the index in z4_mimes */
    int kind;            /* Z4_BIG, Z4_SMALL_BLOB, Z4_LISTING */
    unsigned number;     /* the big cluster, or the small blob */
} z4_entry;

/* The MIME type list: three strings and the empty string. */
static const char z4_mimes[] = "text/html\0text/plain\0application/octet-stream\0";
#define Z4_MIMES_LEN (sizeof(z4_mimes))

/* The entries in the order of the path pointer list ("<namespace><path>").
 * The order of the titles is the same, so the title pointer list and the
 * listing are 0, 1, 2, ... Big_blob_2 is only in the split archive. */
static const z4_entry z4_all[Z4_MAX_ENTRIES] = {
    {'C', "Alpha", "Alpha page", 0, Z4_SMALL_BLOB, 0},
    {'C', "Beta", "Beta page", 0, Z4_SMALL_BLOB, 1},
    {'C', "Big_blob", "Big blob", 1, Z4_BIG, 0},
    {'C', "Big_blob_2", "Big blob 2", 1, Z4_BIG, 1},
    {'C', "Gamma", "Gamma page", 0, Z4_SMALL_BLOB, 2},
    {'X', "listing/titleOrdered/v1", "", 2, Z4_LISTING, 0},
};

static const char *const z4_small[Z4_SMALL] = {
    "<p>Alpha: a small content after the large cluster.</p>\n",
    "<p>Beta: the second small content.</p>\n",
    "<p>Gamma: the third small content, above 4 GiB.</p>\n",
};

/* The known text at the end of the blob of the large cluster i. */
static inline const char *z4_text(unsigned i)
{
    return i == 0 ? "tinyzim check-4g: the end of the large blob 0.\n"
                  : "tinyzim check-4g: the end of the large blob 1.\n";
}

typedef struct z4_layout {
    int kind;
    unsigned big;                    /* the number of large clusters */
    unsigned osize;                  /* the offset size of a large cluster */
    uint64_t blob;                   /* the size of each large blob */
    uint64_t big_pos[Z4_MAX_BIG];    /* the start of each large cluster */
    uint64_t text_pos[Z4_MAX_BIG];   /* the position of each known text */
    uint64_t small_pos;              /* the small cluster */
    uint64_t small_off[Z4_SMALL + 1u]; /* its blob offsets */
    uint64_t listing_pos;            /* the listing cluster */
    uint64_t listing_data;           /* the first item of the listing */
    unsigned entries;
    const z4_entry *entry[Z4_MAX_ENTRIES];
    uint64_t dirent_pos[Z4_MAX_ENTRIES];
    uint32_t articles;               /* the items of the listing */
    uint32_t clusters;
    uint64_t path_ptr, title_ptr, cluster_ptr, checksum, size;
    unsigned chunks;
    uint64_t chunk_start[3], chunk_len[3];
} z4_layout;

static inline uint64_t z4_dirent_len(const z4_entry *e)
{
    return 16u + strlen(e->path) + 1u + strlen(e->title) + 1u;
}

/* The cluster of an entry. */
static inline uint32_t z4_cluster(const z4_layout *l, const z4_entry *e)
{
    if (e->kind == Z4_BIG)
        return e->number;
    return e->kind == Z4_SMALL_BLOB ? l->big : l->big + 1u;
}

static inline void z4_layout_make(int kind, z4_layout *l)
{
    uint64_t pos;
    unsigned i;

    memset(l, 0, sizeof(*l));
    l->kind = kind;
    l->big = kind == Z4_ONE ? 1u : 2u;
    l->osize = kind == Z4_ONE ? 8u : 4u;
    l->blob = kind == Z4_ONE ? Z4_BLOB_ONE : Z4_BLOB_SPLIT;
    for (i = 0; i < Z4_MAX_ENTRIES; i++) {
        const z4_entry *e = &z4_all[i];

        if (e->kind == Z4_BIG && e->number >= l->big)
            continue;
        l->entry[l->entries++] = e;
        if (e->ns == 'C')
            l->articles++;
    }
    l->clusters = l->big + 2u;

    pos = Z4_HEADER + Z4_MIMES_LEN;
    for (i = 0; i < l->big; i++) {
        /* The information byte, two offsets, and the blob. */
        l->big_pos[i] = pos;
        pos += 1u + 2u * l->osize + l->blob;
        l->text_pos[i] = pos - strlen(z4_text(i));
    }
    l->small_pos = pos;
    l->small_off[0] = (Z4_SMALL + 1u) * 4u;
    for (i = 0; i < Z4_SMALL; i++)
        l->small_off[i + 1u] = l->small_off[i] + strlen(z4_small[i]);
    pos += 1u + l->small_off[Z4_SMALL];
    l->listing_pos = pos;
    l->listing_data = pos + 1u + 8u;
    pos = l->listing_data + (uint64_t)l->articles * 4u;
    for (i = 0; i < l->entries; i++) {
        l->dirent_pos[i] = pos;
        pos += z4_dirent_len(l->entry[i]);
    }
    l->path_ptr = pos;
    pos += (uint64_t)l->entries * 8u;
    l->title_ptr = pos;
    pos += (uint64_t)l->entries * 4u;
    l->cluster_ptr = pos;
    pos += (uint64_t)l->clusters * 8u;
    l->checksum = pos;
    l->size = pos + 16u;

    if (kind == Z4_ONE) {
        l->chunks = 1;
        l->chunk_start[0] = 0;
    } else {
        l->chunks = 3;
        l->chunk_start[0] = 0;
        l->chunk_start[1] = l->big_pos[1];
        l->chunk_start[2] = l->small_pos;
    }
    for (i = 0; i < l->chunks; i++) {
        uint64_t end = i + 1u < l->chunks ? l->chunk_start[i + 1u] : l->size;

        l->chunk_len[i] = end - l->chunk_start[i];
    }
}

/* The name of the chunk i (or of the one file) in folder: "one.zim",
 * "split.zimaa", ... */
static inline void z4_name(const z4_layout *l, unsigned i, const char *folder,
                           char *out, size_t size)
{
    if (l->kind == Z4_ONE)
        snprintf(out, size, "%s/one.zim", folder);
    else
        snprintf(out, size, "%s/split.zima%c", folder, (char)('a' + i));
}

/* Checks the positions that make check-4g must have, and prints them. It
 * gives the number of failed checks. */
static inline int z4_check_layout(const z4_layout *l, FILE *out)
{
    int bad = 0;
    unsigned i;
    uint64_t sum = 0;

#define Z4_ABOVE(name, v)                                                     \
    do {                                                                      \
        int ok_ = (v) > Z4_GIB4;                                              \
        fprintf(out, "  %-28s %14llu %s\n", name, (unsigned long long)(v),    \
                ok_ ? "above 4 GiB" : "NOT above 4 GiB");                     \
        bad += !ok_;                                                          \
    } while (0)

    if (l->kind == Z4_ONE) {
        Z4_ABOVE("second cluster", l->small_pos);
        Z4_ABOVE("known text", l->text_pos[0]);
        Z4_ABOVE("listing content", l->listing_data);
        Z4_ABOVE("path pointer list", l->path_ptr);
        Z4_ABOVE("title pointer list", l->title_ptr);
        Z4_ABOVE("cluster pointer list", l->cluster_ptr);
        if (l->blob <= Z4_GIB4) {
            fprintf(out, "  the large blob is not above 4 GiB\n");
            bad++;
        }
    } else {
        Z4_ABOVE("known text of cluster 1", l->text_pos[1]);
        Z4_ABOVE("small cluster", l->small_pos);
        Z4_ABOVE("listing content", l->listing_data);
        Z4_ABOVE("path pointer list", l->path_ptr);
        Z4_ABOVE("cluster pointer list", l->cluster_ptr);
        for (i = 0; i < l->chunks; i++) {
            int ok = l->chunk_len[i] < Z4_GIB4;

            fprintf(out, "  chunk %u: start %llu, %llu bytes %s\n", i,
                    (unsigned long long)l->chunk_start[i],
                    (unsigned long long)l->chunk_len[i],
                    ok ? "below 4 GiB" : "NOT below 4 GiB");
            bad += !ok;
            sum += l->chunk_len[i];
        }
        Z4_ABOVE("sum of the chunks", sum);
        /* Each cut is at the start of a cluster. */
        if (l->chunk_start[1] != l->big_pos[1]
            || l->chunk_start[2] != l->small_pos) {
            fprintf(out, "  a cut is not at the start of a cluster\n");
            bad++;
        }
    }
#undef Z4_ABOVE
    return bad;
}

#endif
