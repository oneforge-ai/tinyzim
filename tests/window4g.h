/* The layout of the archive of make check-4g-window.
 * tests/mk-window4g.c writes it, and tests/test_window4g.c reads it with
 * the library: both take the positions and the blobs from this file. No
 * code of the library is in this file.
 *
 * The archive window.zim (major version 6, minor version 1; the
 * specification, "Header", "Directory Entries", "Clusters"): one file.
 * Cluster 0 is an extended cluster (8-byte offsets) with no compression and
 * W4_BLOBS blobs:
 *
 *   blob 0: 4 GiB + 1 MiB. Zero bytes, and a known text at its end.
 *   blob k, 1 to W4_BLOBS - 1: the number k as text and a newline
 *   ("1\n", "2\n", ...), 2 to 6 bytes, so no two blobs are equal.
 *
 * The cluster reader of the library keeps a window of 8192 blob offsets
 * (TZ_WINDOW of src/content.c). So it reads a new window before blob 8192
 * and before blob 16384, and goes back to its position in the cluster,
 * which is above 4 GiB. That position cut to 32 bits is in the zero bytes
 * of blob 0. After the cluster come one entry (C/Blob_0), the three pointer
 * lists, and the checksum (16 zero bytes: no check computes the MD5). */
#ifndef TINYZIM_WINDOW4G_H
#define TINYZIM_WINDOW4G_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define W4_GIB4 UINT64_C(4294967296)
#define W4_BIG (W4_GIB4 + UINT64_C(1048576))
#define W4_BLOBS 20001u
#define W4_HEADER 80u
/* The offset size of the extended cluster. */
#define W4_OSIZE 8u

/* The MIME type list: one string and the empty string. */
static const char w4_mimes[] = "application/octet-stream\0";
#define W4_MIMES_LEN (sizeof(w4_mimes))

static const char w4_path[] = "Blob_0";
/* The fixed fields, the path, its 0 byte, and an empty title. */
#define W4_DIRENT_LEN (16u + sizeof(w4_path) + 1u)

/* The known text at the end of blob 0. */
static const char w4_tail[] = "tinyzim check-4g-window: the end of blob 0.\n";
#define W4_TAIL_LEN (sizeof(w4_tail) - 1u)

/* The bytes of the small blob k (1 to W4_BLOBS - 1). It gives the length. */
#define W4_SMALL_MAX 16u
static inline size_t w4_small(uint32_t k, char out[W4_SMALL_MAX])
{
    return (size_t)snprintf(out, W4_SMALL_MAX, "%lu\n", (unsigned long)k);
}

typedef struct w4_layout {
    uint64_t cluster_pos;   /* the start of cluster 0 */
    uint64_t first;         /* the first blob offset: the start of blob 0 */
    uint64_t small;         /* the blob offset of blob 1 */
    uint64_t cluster_len;   /* the last blob offset: the end of the blobs */
    uint64_t dirent_pos, path_ptr, title_ptr, cluster_ptr, checksum, size;
} w4_layout;

static inline void w4_layout_make(w4_layout *l)
{
    char text[W4_SMALL_MAX];
    uint32_t k;

    l->cluster_pos = W4_HEADER + W4_MIMES_LEN;
    l->first = (uint64_t)(W4_BLOBS + 1u) * W4_OSIZE;
    l->small = l->first + W4_BIG;
    l->cluster_len = l->small;
    for (k = 1; k < W4_BLOBS; k++)
        l->cluster_len += w4_small(k, text);
    l->dirent_pos = l->cluster_pos + 1u + l->cluster_len;
    l->path_ptr = l->dirent_pos + W4_DIRENT_LEN;
    l->title_ptr = l->path_ptr + 8u;
    l->cluster_ptr = l->title_ptr + 4u;
    l->checksum = l->cluster_ptr + 8u;
    l->size = l->checksum + 16u;
}

/* The name of the archive in folder. */
static inline void w4_name(const char *folder, char *out, size_t size)
{
    snprintf(out, size, "%s/window.zim", folder);
}

#endif
