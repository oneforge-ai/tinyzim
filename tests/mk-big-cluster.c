/* mk-big-cluster: writes a ZIM archive with one Zstandard cluster of 64 MiB
 * of equal bytes in many blobs, for tests/check-big-cluster.sh.
 * It does not use the library: it writes the bytes of the specification
 * ("Header", "Directory Entries", "Clusters") itself.
 *
 *   mk-big-cluster <output file>
 *
 * The archive: major version 6, minor version 1; one MIME type
 * "text/plain"; BLOBS content entries "C/b00000", "C/b00001", ... with an
 * empty title, each in the cluster 0, blob i; a path pointer list; a title
 * pointer list (the order of the paths, because each title is the path);
 * one cluster: the information byte 0x05, and the Zstandard frame (level 3)
 * of the BLOBS + 1 offsets of 4 bytes and BLOBS blobs of BLOB_LEN bytes
 * 'z'. The last 16 bytes, at checksumPos, are zero: the script writes the
 * MD5 there. It prints one line: the number of blobs, the size of the
 * uncompressed cluster, and the size of the frame. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zstd.h>

#define BLOBS 16384u
#define BLOB_LEN 4096u /* BLOBS * BLOB_LEN = 64 MiB */

static void put_le(unsigned char *p, uint64_t v, unsigned size)
{
    unsigned i;

    for (i = 0; i < size; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

static int put(FILE *f, const void *p, size_t n)
{
    return fwrite(p, 1, n, f) == n ? 0 : -1;
}

int main(int argc, char **argv)
{
    size_t offsets = (size_t)(BLOBS + 1u) * 4u;
    size_t raw_len = offsets + (size_t)BLOBS * BLOB_LEN;
    unsigned char *raw, *zst, hdr[80], d[48];
    size_t bound, zlen, i;
    uint64_t pos, dirent_pos, path_ptr, title_ptr, cluster_ptr, cluster_pos;
    uint64_t checksum_pos;
    static const char mime[] = "text/plain\0";
    FILE *f;
    int bad = 0;

    if (argc != 2) {
        fprintf(stderr, "usage: mk-big-cluster <output file>\n");
        return 1;
    }
    raw = malloc(raw_len);
    bound = ZSTD_compressBound(raw_len);
    zst = malloc(bound);
    if (raw == NULL || zst == NULL) {
        fprintf(stderr, "mk-big-cluster: no memory\n");
        return 2;
    }
    for (i = 0; i <= BLOBS; i++)
        put_le(raw + 4 * i, offsets + (uint64_t)i * BLOB_LEN, 4);
    memset(raw + offsets, 'z', raw_len - offsets);
    zlen = ZSTD_compress(zst, bound, raw, raw_len, 3);
    if (ZSTD_isError(zlen)) {
        fprintf(stderr, "mk-big-cluster: ZSTD_compress\n");
        return 2;
    }

    /* The places of the parts. Each dirent: 16 bytes, the path "bNNNNN"
     * and its zero byte (7 bytes), and an empty title (1 byte). */
    dirent_pos = 80u + sizeof(mime);
    path_ptr = dirent_pos + (uint64_t)BLOBS * 24u;
    title_ptr = path_ptr + (uint64_t)BLOBS * 8u;
    cluster_ptr = title_ptr + (uint64_t)BLOBS * 4u;
    cluster_pos = cluster_ptr + 8u;
    checksum_pos = cluster_pos + 1u + zlen;

    memset(hdr, 0, sizeof(hdr));
    put_le(hdr + 0, 72173914u, 4);
    put_le(hdr + 4, 6, 2);
    put_le(hdr + 6, 1, 2);
    put_le(hdr + 24, BLOBS, 4);
    put_le(hdr + 28, 1, 4);
    put_le(hdr + 32, path_ptr, 8);
    put_le(hdr + 40, title_ptr, 8);
    put_le(hdr + 48, cluster_ptr, 8);
    put_le(hdr + 56, 80, 8);
    put_le(hdr + 64, 0xffffffffu, 4);
    put_le(hdr + 68, 0xffffffffu, 4);
    put_le(hdr + 72, checksum_pos, 8);

    f = fopen(argv[1], "wb");
    if (f == NULL) {
        perror(argv[1]);
        return 2;
    }
    bad |= put(f, hdr, sizeof(hdr));
    bad |= put(f, mime, sizeof(mime));
    for (i = 0; i < BLOBS; i++) {
        memset(d, 0, sizeof(d));
        put_le(d + 0, 0, 2);   /* mimetype */
        d[3] = 'C';            /* namespace; parameter len 0, revision 0 */
        put_le(d + 8, 0, 4);   /* cluster */
        put_le(d + 12, i, 4);  /* blob */
        snprintf((char *)d + 16, 7, "b%05u", (unsigned)i);
        bad |= put(f, d, 24);  /* the path, its zero byte, the empty title */
    }
    for (i = 0, pos = dirent_pos; i < BLOBS; i++, pos += 24u) {
        put_le(d, pos, 8);
        bad |= put(f, d, 8);
    }
    for (i = 0; i < BLOBS; i++) {
        put_le(d, i, 4);
        bad |= put(f, d, 4);
    }
    put_le(d, cluster_pos, 8);
    bad |= put(f, d, 8);
    d[0] = 0x05;
    bad |= put(f, d, 1);
    bad |= put(f, zst, zlen);
    memset(d, 0, 16);
    bad |= put(f, d, 16);
    if (fclose(f) != 0 || bad) {
        fprintf(stderr, "mk-big-cluster: cannot write %s\n", argv[1]);
        return 2;
    }
    printf("blobs %u cluster %zu bytes frame %zu bytes\n", BLOBS, raw_len,
           zlen);
    free(raw);
    free(zst);
    return 0;
}
