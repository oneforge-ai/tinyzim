/* mk-4g: writes the two sparse archives of make check-4g into a
 * folder: one.zim (one file, above 4 GiB) and split.zimaa to split.zimac
 * (one archive in 3 chunks, each below 4 GiB). tests/zim4g.h gives the
 * layout. It does not use the library: it writes the bytes of the
 * specification ("Header", "Directory Entries", "Clusters") itself.
 *
 *   mk-4g <folder>
 *
 * It writes only the bytes that are not zero, and sets the length of each
 * file with ftruncate, so a file system with sparse files (ext4 of /tmp)
 * keeps the zero bytes of the large blobs as holes. It checks the
 * positions of tests/zim4g.h (z4_check_layout) and the size of each file,
 * and prints them. Exit code 0: the archives are written and each check
 * passed; 1: a check failed; 2: a file could not be written. */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "zim4g.h"

_Static_assert(sizeof(off_t) == 8, "off_t must have 64 bits");

static void put_le(unsigned char *p, uint64_t v, unsigned size)
{
    unsigned i;

    for (i = 0; i < size; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

typedef struct writer {
    const z4_layout *l;
    int fd[3];
    int bad;
} writer;

/* Writes n bytes at the position pos of the archive, into the chunk that
 * holds them. A write that crosses a cut is a defect of the layout. */
static void put(writer *w, uint64_t pos, const void *data, size_t n)
{
    const z4_layout *l = w->l;
    unsigned i;

    for (i = 0; i < l->chunks; i++) {
        uint64_t start = l->chunk_start[i], len = l->chunk_len[i];

        if (pos < start || pos >= start + len)
            continue;
        if (n > start + len - pos) {
            fprintf(stderr, "mk-4g: a write at %llu crosses the end of "
                            "chunk %u\n", (unsigned long long)pos, i);
            w->bad = 1;
            return;
        }
        if (pwrite(w->fd[i], data, n, (off_t)(pos - start)) != (ssize_t)n) {
            perror("mk-4g: pwrite");
            w->bad = 1;
        }
        return;
    }
    fprintf(stderr, "mk-4g: the position %llu is in no chunk\n",
            (unsigned long long)pos);
    w->bad = 1;
}

static int write_archive(const z4_layout *l, const char *folder)
{
    writer w;
    unsigned char b[80];
    char name[4096];
    unsigned i;
    int bad = 0;

    memset(&w, 0, sizeof(w));
    w.l = l;
    for (i = 0; i < l->chunks; i++) {
        z4_name(l, i, folder, name, sizeof(name));
        w.fd[i] = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (w.fd[i] < 0) {
            perror(name);
            return 2;
        }
    }

    /* The header. */
    memset(b, 0, sizeof(b));
    put_le(b + 0, 72173914u, 4);
    put_le(b + 4, 6, 2);
    put_le(b + 6, 1, 2);
    memcpy(b + 8, l->kind == Z4_ONE ? "tinyzim-4g-one.." : "tinyzim-4g-split",
           16);
    put_le(b + 24, l->entries, 4);
    put_le(b + 28, l->clusters, 4);
    put_le(b + 32, l->path_ptr, 8);
    put_le(b + 40, l->title_ptr, 8);
    put_le(b + 48, l->cluster_ptr, 8);
    put_le(b + 56, Z4_HEADER, 8);
    put_le(b + 64, 0xffffffffu, 4);
    put_le(b + 68, 0xffffffffu, 4);
    put_le(b + 72, l->checksum, 8);
    put(&w, 0, b, Z4_HEADER);
    put(&w, Z4_HEADER, z4_mimes, Z4_MIMES_LEN);

    /* The large clusters: the information byte (1: no compression; 0x10:
     * extended), two offsets, and the known text at the end of the blob.
     * The other bytes of the blob are holes: zero bytes. */
    for (i = 0; i < l->big; i++) {
        uint64_t pos = l->big_pos[i];

        b[0] = (unsigned char)(l->osize == 8u ? 0x11u : 0x01u);
        put_le(b + 1, 2u * l->osize, l->osize);
        put_le(b + 1 + l->osize, 2u * l->osize + l->blob, l->osize);
        put(&w, pos, b, 1u + 2u * l->osize);
        put(&w, l->text_pos[i], z4_text(i), strlen(z4_text(i)));
    }

    /* The small cluster: 4-byte offsets and the small contents. */
    b[0] = 0x01;
    put(&w, l->small_pos, b, 1);
    for (i = 0; i <= Z4_SMALL; i++) {
        put_le(b, l->small_off[i], 4);
        put(&w, l->small_pos + 1u + 4u * i, b, 4);
    }
    for (i = 0; i < Z4_SMALL; i++)
        put(&w, l->small_pos + 1u + l->small_off[i], z4_small[i],
            strlen(z4_small[i]));

    /* The listing cluster: one blob, the article entries 0, 1, ... */
    b[0] = 0x01;
    put_le(b + 1, 8, 4);
    put_le(b + 5, 8u + l->articles * 4u, 4);
    put(&w, l->listing_pos, b, 9);
    for (i = 0; i < l->articles; i++) {
        put_le(b, i, 4);
        put(&w, l->listing_data + 4u * i, b, 4);
    }

    /* The entries, and the three pointer lists. */
    for (i = 0; i < l->entries; i++) {
        const z4_entry *e = l->entry[i];
        unsigned char d[128];
        size_t pl = strlen(e->path), tl = strlen(e->title);
        uint32_t blob = e->kind == Z4_SMALL_BLOB ? e->number : 0u;

        memset(d, 0, sizeof(d));
        put_le(d + 0, e->mime, 2);
        d[3] = (unsigned char)e->ns;
        put_le(d + 8, z4_cluster(l, e), 4);
        put_le(d + 12, blob, 4);
        memcpy(d + 16, e->path, pl);
        memcpy(d + 16 + pl + 1, e->title, tl);
        put(&w, l->dirent_pos[i], d, (size_t)z4_dirent_len(e));
        put_le(b, l->dirent_pos[i], 8);
        put(&w, l->path_ptr + 8u * i, b, 8);
        put_le(b, i, 4);
        put(&w, l->title_ptr + 4u * i, b, 4);
    }
    for (i = 0; i < l->clusters; i++) {
        uint64_t pos = i < l->big ? l->big_pos[i]
                       : i == l->big ? l->small_pos : l->listing_pos;

        put_le(b, pos, 8);
        put(&w, l->cluster_ptr + 8u * i, b, 8);
    }
    /* The checksum: 16 zero bytes, a hole at the end of the last file. */

    for (i = 0; i < l->chunks; i++) {
        struct stat st;

        z4_name(l, i, folder, name, sizeof(name));
        if (ftruncate(w.fd[i], (off_t)l->chunk_len[i]) != 0
            || fstat(w.fd[i], &st) != 0 || close(w.fd[i]) != 0) {
            perror(name);
            return 2;
        }
        if ((uint64_t)st.st_size != l->chunk_len[i]) {
            fprintf(stderr, "mk-4g: %s has %lld bytes, not %llu\n", name,
                    (long long)st.st_size,
                    (unsigned long long)l->chunk_len[i]);
            bad = 1;
        }
        printf("  file %s: %llu bytes, %llu bytes on the disk\n",
               strrchr(name, '/') + 1, (unsigned long long)st.st_size,
               (unsigned long long)st.st_blocks * 512u);
    }
    if (w.bad)
        return 2;
    return bad;
}

int main(int argc, char **argv)
{
    int kind, result = 0;

    if (argc != 2) {
        fprintf(stderr, "usage: mk-4g <folder>\n");
        return 2;
    }
    for (kind = Z4_ONE; kind <= Z4_SPLIT; kind++) {
        z4_layout l;
        int r;

        z4_layout_make(kind, &l);
        printf("mk-4g: %s, %llu bytes, %u entries, %u clusters\n",
               kind == Z4_ONE ? "one.zim" : "split.zimaa to split.zimac",
               (unsigned long long)l.size, l.entries, l.clusters);
        if (z4_check_layout(&l, stdout) != 0) {
            fprintf(stderr, "mk-4g: a position check failed\n");
            result = result > 1 ? result : 1;
        }
        r = write_archive(&l, argv[1]);
        if (r > result)
            result = r;
    }
    return result;
}
