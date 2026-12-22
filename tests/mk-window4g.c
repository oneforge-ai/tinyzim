/* mk-window4g: writes the sparse archive of make check-4g-window
 * into a folder: window.zim, one extended cluster with a first blob above
 * 4 GiB and 20000 small blobs after it. tests/window4g.h gives the layout.
 * It does not use the library: it writes the bytes of the specification
 * ("Header", "Directory Entries", "Clusters") itself.
 *
 *   mk-window4g <folder> <window>
 *
 * <window> is the number of blob offsets that the cluster reader keeps
 * (TZ_WINDOW of src/content.c). The archive must have more than 2 windows
 * of blobs, or the test does not test a new window: then mk-window4g fails.
 *
 * It writes only the bytes that are not zero, and sets the length of the
 * file with ftruncate, so a file system with sparse files keeps the zero
 * bytes of blob 0 as a hole. Exit code 0: the archive is written; 1: a
 * check failed; 2: a wrong use, or the file could not be written. */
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

#include "window4g.h"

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
        perror("mk-window4g: pwrite");
        bad_write = 1;
    }
}

int main(int argc, char **argv)
{
    /* The blob offsets, and the bytes of the small blobs. */
    static unsigned char offsets[(W4_BLOBS + 1u) * W4_OSIZE];
    static char small[W4_BLOBS * W4_SMALL_MAX];
    w4_layout l;
    unsigned char b[W4_HEADER];
    char name[4096];
    struct stat st;
    size_t used = 0;
    unsigned long window;
    uint32_t k;
    int fd;

    window = argc == 3 ? strtoul(argv[2], NULL, 10) : 0;
    if (window == 0) {
        fprintf(stderr, "usage: mk-window4g <folder> <window>\n");
        return 2;
    }
    if (W4_BLOBS / 2u <= window) {
        fprintf(stderr, "mk-window4g: %u blobs are not more than 2 windows "
                        "of %lu blob offsets: change W4_BLOBS of "
                        "tests/window4g.h\n", W4_BLOBS, window);
        return 1;
    }
    w4_layout_make(&l);

    w4_name(argv[1], name, sizeof(name));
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
    memcpy(b + 8, "tinyzim-4gwindow", 16);
    put_le(b + 24, 1, 4);
    put_le(b + 28, 1, 4);
    put_le(b + 32, l.path_ptr, 8);
    put_le(b + 40, l.title_ptr, 8);
    put_le(b + 48, l.cluster_ptr, 8);
    put_le(b + 56, W4_HEADER, 8);
    put_le(b + 64, 0xffffffffu, 4);
    put_le(b + 68, 0xffffffffu, 4);
    put_le(b + 72, l.checksum, 8);
    put(fd, 0, b, W4_HEADER);
    put(fd, W4_HEADER, w4_mimes, W4_MIMES_LEN);

    /* Cluster 0: the information byte (0x01: no compression; 0x10:
     * extended), the blob offsets, and the blobs. The other bytes of blob 0
     * are a hole: zero bytes. */
    b[0] = 0x11;
    put(fd, l.cluster_pos, b, 1);
    put_le(offsets, l.first, W4_OSIZE);
    put_le(offsets + W4_OSIZE, l.small, W4_OSIZE);
    for (k = 1; k < W4_BLOBS; k++) {
        used += w4_small(k, small + used);
        put_le(offsets + (size_t)(k + 1u) * W4_OSIZE, l.small + used,
               W4_OSIZE);
    }
    put(fd, l.cluster_pos + 1u, offsets, sizeof(offsets));
    put(fd, l.cluster_pos + 1u + l.small - W4_TAIL_LEN, w4_tail, W4_TAIL_LEN);
    put(fd, l.cluster_pos + 1u + l.small, small, used);

    /* The entry (MIME type 0, namespace C, cluster 0, blob 0, the path, an
     * empty title), and the three pointer lists. The title pointer list is
     * the number 0. */
    memset(b, 0, sizeof(b));
    b[3] = 'C';
    memcpy(b + 16, w4_path, sizeof(w4_path));
    put(fd, l.dirent_pos, b, W4_DIRENT_LEN);
    put_le(b, l.dirent_pos, 8);
    put(fd, l.path_ptr, b, 8);
    put_le(b, 0, 4);
    put(fd, l.title_ptr, b, 4);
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
    printf("mk-window4g: window.zim, %llu bytes, %llu bytes on the disk, 1 "
           "cluster, %u blobs, a window of %lu blob offsets\n",
           (unsigned long long)st.st_size,
           (unsigned long long)st.st_blocks * 512u, W4_BLOBS, window);
    return 0;
}
