/* mk-blobs4g: writes the sparse archive of make check-4g-blobs
 * into a folder: blobs.zim, one extended cluster whose blob offsets cross
 * 4 GiB. tests/blobs4g.h gives the layout. It does not use the library: it
 * writes the bytes of the specification ("Header", "Directory Entries",
 * "Clusters") itself.
 *
 *   mk-blobs4g <folder>
 *
 * It writes only the bytes that are not zero, and sets the length of the
 * file with ftruncate, so a file system with sparse files (ext4 of /tmp)
 * keeps the zero bytes of the large blobs as holes. It checks the offsets
 * of tests/blobs4g.h (b4_check_layout) and the size of the file, and prints
 * them. Exit code 0: the archive is written and each check passed; 1: a
 * check failed; 2: the file could not be written. */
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

#include "blobs4g.h"

_Static_assert(sizeof(off_t) == 8, "off_t must have 64 bits");

static int bad_write;

static void put_le(unsigned char *p, uint64_t v, unsigned size)
{
    unsigned i;

    for (i = 0; i < size; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

static void put(int fd, uint64_t pos, const void *data, size_t n)
{
    if (pwrite(fd, data, n, (off_t)pos) != (ssize_t)n) {
        perror("mk-blobs4g: pwrite");
        bad_write = 1;
    }
}

int main(int argc, char **argv)
{
    b4_layout l;
    unsigned char b[80];
    char name[4096];
    struct stat st;
    unsigned i;
    int fd, result = 0;

    if (argc != 2) {
        fprintf(stderr, "usage: mk-blobs4g <folder>\n");
        return 2;
    }
    b4_layout_make(&l);
    printf("mk-blobs4g: blobs.zim, %llu bytes, %u entries, 1 cluster\n",
           (unsigned long long)l.size, B4_BLOBS);
    if (b4_check_layout(&l, stdout) != 0) {
        fprintf(stderr, "mk-blobs4g: an offset check failed\n");
        result = 1;
    }

    b4_name(argv[1], name, sizeof(name));
    fd = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        perror(name);
        return 2;
    }

    /* The header. */
    memset(b, 0, sizeof(b));
    put_le(b + 0, 72173914u, 4);
    put_le(b + 4, 6, 2);
    put_le(b + 6, 1, 2);
    memcpy(b + 8, "tinyzim-4gblobs.", 16);
    put_le(b + 24, B4_BLOBS, 4);
    put_le(b + 28, 1, 4);
    put_le(b + 32, l.path_ptr, 8);
    put_le(b + 40, l.title_ptr, 8);
    put_le(b + 48, l.cluster_ptr, 8);
    put_le(b + 56, B4_HEADER, 8);
    put_le(b + 64, 0xffffffffu, 4);
    put_le(b + 68, 0xffffffffu, 4);
    put_le(b + 72, l.checksum, 8);
    put(fd, 0, b, B4_HEADER);
    put(fd, B4_HEADER, b4_mimes, B4_MIMES_LEN);

    /* Cluster 0: the information byte (0x01: no compression; 0x10:
     * extended), the blob offsets, and the blobs. The other bytes of the
     * large blobs are holes: zero bytes. */
    b[0] = 0x11;
    put(fd, l.cluster_pos, b, 1);
    for (i = 0; i <= B4_BLOBS; i++) {
        put_le(b, l.offset[i], B4_OSIZE);
        put(fd, l.cluster_pos + 1u + (uint64_t)i * B4_OSIZE, b, B4_OSIZE);
    }
    for (i = 0; i < 2u; i++) {
        put(fd, l.blob_pos[i], b4_head(i), strlen(b4_head(i)));
        put(fd, l.blob_pos[i] + l.blob_size[i] - strlen(b4_tail(i)),
            b4_tail(i), strlen(b4_tail(i)));
    }
    put(fd, l.blob_pos[2], b4_small, strlen(b4_small));

    /* The entries (MIME type 0, namespace C, cluster 0, blob i, the path,
     * an empty title), and the three pointer lists. */
    for (i = 0; i < B4_BLOBS; i++) {
        unsigned char d[64];
        size_t pl = strlen(b4_path[i]);

        memset(d, 0, sizeof(d));
        put_le(d + 0, 0, 2);
        d[3] = 'C';
        put_le(d + 8, 0, 4);
        put_le(d + 12, i, 4);
        memcpy(d + 16, b4_path[i], pl);
        put(fd, l.dirent_pos[i], d, (size_t)b4_dirent_len(i));
        put_le(b, l.dirent_pos[i], 8);
        put(fd, l.path_ptr + 8u * i, b, 8);
        put_le(b, i, 4);
        put(fd, l.title_ptr + 4u * i, b, 4);
    }
    put_le(b, l.cluster_pos, 8);
    put(fd, l.cluster_ptr, b, 8);
    /* The checksum: 16 zero bytes, a hole at the end of the file. */

    if (ftruncate(fd, (off_t)l.size) != 0 || fstat(fd, &st) != 0
        || close(fd) != 0) {
        perror(name);
        return 2;
    }
    if (bad_write)
        return 2;
    if ((uint64_t)st.st_size != l.size) {
        fprintf(stderr, "mk-blobs4g: %s has %lld bytes, not %llu\n", name,
                (long long)st.st_size, (unsigned long long)l.size);
        result = 1;
    }
    printf("  file blobs.zim: %llu bytes, %llu bytes on the disk\n",
           (unsigned long long)st.st_size,
           (unsigned long long)st.st_blocks * 512u);
    return result;
}
