/* The files of an archive, and the read-at function. */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "internal.h"

_Static_assert(sizeof(off_t) == 8, "off_t must have 64 bits");

/* The largest position that pread can take. */
#define TZ_OFF_MAX ((uint64_t)INT64_MAX)
/* The length of one block of the search for an embedded archive. */
#define TZ_SCAN_BLOCK 65536u
/* The most chunks of a split archive: "aa" to "zz". */
#define TZ_MAX_CHUNKS (26u * 26u)

uint16_t tz__le16(const unsigned char *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

uint32_t tz__le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
           | ((uint32_t)p[3] << 24);
}

uint64_t tz__le64(const unsigned char *p)
{
    return (uint64_t)tz__le32(p) | ((uint64_t)tz__le32(p + 4) << 32);
}

tz_error tz__read_at(const tz_archive *archive, uint64_t pos, void *buf,
                     size_t n)
{
    unsigned char *out = buf;
    uint64_t want = n;
    size_t i;

    if (archive == NULL || (buf == NULL && n != 0))
        return TZ_ERR_ARG;
    if (pos > archive->size || want > archive->size - pos)
        return TZ_ERR_RANGE;
    for (i = 0; i < archive->part_count && want > 0; i++) {
        const tz_part *part = &archive->parts[i];
        uint64_t inner, take, file_pos;

        if (pos >= part->base + part->length)
            continue;
        inner = pos - part->base;
        take = part->length - inner;
        if (take > want)
            take = want;
        file_pos = part->skip + inner;
        while (take > 0) {
            size_t chunk = take > (uint64_t)SSIZE_MAX ? (size_t)SSIZE_MAX
                                                      : (size_t)take;
            ssize_t got;

            if (file_pos > TZ_OFF_MAX)
                return TZ_ERR_RANGE;
            got = pread(part->fd, out, chunk, (off_t)file_pos);
            if (got < 0 && errno == EINTR)
                continue;
            if (got <= 0)
                return TZ_ERR_IO;
            out += got;
            file_pos += (uint64_t)got;
            pos += (uint64_t)got;
            take -= (uint64_t)got;
            want -= (uint64_t)got;
        }
    }
    return want == 0 ? TZ_OK : TZ_ERR_IO;
}

/* Opens a file for reading. O_NONBLOCK: open returns at once for a pipe with
 * no writer, and add_part refuses the pipe; the flag has no effect on the
 * reads of a regular file. O_CLOEXEC: a program that the caller starts does
 * not get the file. */
static int open_file(const char *name)
{
    return open(name, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
}

/* Adds the open file fd as the next part, with its whole length. */
static tz_error add_part(tz_archive *archive, int fd)
{
    struct stat st;
    tz_part *parts;

    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) {
        close(fd);
        return TZ_ERR_IO;
    }
    parts = realloc(archive->parts,
                    (archive->part_count + 1) * sizeof(*parts));
    if (parts == NULL) {
        close(fd);
        return TZ_ERR_NOMEM;
    }
    archive->parts = parts;
    parts[archive->part_count].fd = fd;
    parts[archive->part_count].base = archive->size;
    parts[archive->part_count].length = (uint64_t)st.st_size;
    parts[archive->part_count].skip = 0;
    archive->part_count++;
    if ((uint64_t)st.st_size > TZ_OFF_MAX - archive->size)
        return TZ_ERR_RANGE;
    archive->size += (uint64_t)st.st_size;
    return TZ_OK;
}

/* 1 when path ends with ".zim" and two letters from 'a' to 'z'. */
static int is_chunk_name(const char *path, size_t len)
{
    return len >= 6 && memcmp(path + len - 6, ".zim", 4) == 0
           && path[len - 2] >= 'a' && path[len - 2] <= 'z'
           && path[len - 1] >= 'a' && path[len - 1] <= 'z';
}

/* Opens "<name>.zimaa", "<name>.zimab", ... while they exist. A chunk is
 * absent only when open gives ENOENT: a chunk that exists and that open
 * refuses is TZ_ERR_IO, and not the end of the archive. *absent is 1, with
 * TZ_OK and no part, when the first chunk is absent: path is then not a
 * chunk. */
static tz_error open_chunks(tz_archive *archive, const char *path, size_t len,
                            int *absent)
{
    unsigned self = (unsigned)(path[len - 2] - 'a') * 26u
                    + (unsigned)(path[len - 1] - 'a');
    char *name = malloc(len + 1);
    tz_error err = TZ_OK;
    unsigned k;

    *absent = 0;
    if (name == NULL)
        return TZ_ERR_NOMEM;
    memcpy(name, path, len + 1);
    for (k = 0; k < TZ_MAX_CHUNKS; k++) {
        int fd;

        name[len - 2] = (char)('a' + k / 26u);
        name[len - 1] = (char)('a' + k % 26u);
        fd = open_file(name);
        if (fd < 0) {
            if (errno != ENOENT)
                err = TZ_ERR_IO;
            break;
        }
        err = add_part(archive, fd);
        if (err != TZ_OK)
            break;
    }
    free(name);
    if (err != TZ_OK)
        return err;
    if (archive->part_count == 0) {
        *absent = 1;
        return TZ_OK;
    }
    /* The chunk at path must be one of the set. */
    return self < archive->part_count ? TZ_OK : TZ_ERR_IO;
}

/* The position of the first magic number in the archive, which is one
 * file here. */
static tz_error find_magic(tz_archive *archive, uint64_t *found)
{
    unsigned char block[TZ_SCAN_BLOCK + 3];
    unsigned char magic[4];
    size_t carry = 0;
    uint64_t pos = 0;

    magic[0] = (unsigned char)(TZ_MAGIC & 0xffu);
    magic[1] = (unsigned char)((TZ_MAGIC >> 8) & 0xffu);
    magic[2] = (unsigned char)((TZ_MAGIC >> 16) & 0xffu);
    magic[3] = (unsigned char)((TZ_MAGIC >> 24) & 0xffu);
    while (pos < archive->size) {
        uint64_t left = archive->size - pos;
        size_t n = left < TZ_SCAN_BLOCK ? (size_t)left : TZ_SCAN_BLOCK;
        size_t have, i;
        tz_error err = tz__read_at(archive, pos, block + carry, n);

        if (err != TZ_OK)
            return err;
        have = carry + n;
        for (i = 0; i + 4 <= have; i++) {
            if (memcmp(block + i, magic, 4) == 0) {
                *found = pos - carry + i;
                return TZ_OK;
            }
        }
        pos += n;
        carry = have < 3 ? have : 3;
        memmove(block, block + have - carry, carry);
    }
    return TZ_ERR_FORMAT;
}

tz_error tz__open_parts(tz_archive *archive, const char *path)
{
    size_t len = strlen(path);
    unsigned char first[4];
    uint64_t start = 0;
    tz_error err;
    int fd;

    if (is_chunk_name(path, len)) {
        int absent;

        err = open_chunks(archive, path, len, &absent);
        if (err != TZ_OK || !absent)
            return err;
        /* No first chunk: the file at path is one file. */
    }
    fd = open_file(path);
    if (fd < 0)
        return TZ_ERR_IO;
    err = add_part(archive, fd);
    if (err != TZ_OK)
        return err;
    if (archive->size >= 4) {
        err = tz__read_at(archive, 0, first, 4);
        if (err != TZ_OK)
            return err;
        if (tz__le32(first) == TZ_MAGIC)
            return TZ_OK;
    }
    /* An embedded archive: "the start of the ZIM header is the offset 0". */
    err = find_magic(archive, &start);
    if (err != TZ_OK)
        return err;
    archive->parts[0].skip = start;
    archive->parts[0].length -= start;
    archive->size -= start;
    return TZ_OK;
}

void tz__close_parts(tz_archive *archive)
{
    size_t i;

    for (i = 0; i < archive->part_count; i++)
        close(archive->parts[i].fd);
    free(archive->parts);
    archive->parts = NULL;
    archive->part_count = 0;
    archive->size = 0;
}
