/* Clusters and the content of entries (the specification, "Cluster
 * Pointer List" and "Clusters"). Each read goes through tz__read_at. The
 * reader keeps no cache: for each call, it reads the cluster from its
 * start to the end of the blob, through a stream that decompresses in
 * blocks. It does not keep the whole cluster in memory. */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

/* The length of one read of compressed bytes. */
#define TZ_IN_BLOCK 65536u
/* The length of the buffer for decompressed bytes that the reader skips. */
#define TZ_SKIP_BLOCK 65536u
/* The first size of the buffer of tz_content_alloc for a compressed
 * cluster. The buffer grows when the data comes, so that a bad blob
 * offset cannot make a large allocation. */
#define TZ_ALLOC_FIRST (1024u * 1024u)
/* The length of one read of blob offsets: a multiple of 4 and of 8. */
#define TZ_OFFSET_BLOCK 4096u

/* The bytes of one cluster after its information byte: the uncompressed
 * cluster. */
typedef struct cstream {
    const tz_archive *archive;
    uint64_t pos;          /* the next byte of the archive to read */
    uint64_t end;          /* the end of the cluster in the archive */
    uint64_t data;         /* the byte after the information byte */
    uint64_t upos;         /* the position in the uncompressed cluster */
    unsigned compression;
    tz_codec *codec;       /* NULL: no compression */
    unsigned char *in;     /* compressed bytes: [in_pos, in_len) not used */
    size_t in_len, in_pos;
    unsigned char *skip;   /* the output of bytes that the reader skips */
    int ended;             /* the compressed stream is at its end */
    int last;              /* no data of the cluster is after the blob
                            * (open_blob) */
} cstream;

static void cs_close(cstream *s)
{
    tz__codec_close(s->codec);
    free(s->in);
    free(s->skip);
    memset(s, 0, sizeof(*s));
}

/* Starts the stream after the information byte at start, with the end
 * bound end. */
static tz_error cs_open(cstream *s, const tz_archive *archive,
                        unsigned compression, uint64_t start, uint64_t end)
{
    tz_error err;

    memset(s, 0, sizeof(*s));
    s->archive = archive;
    s->pos = start + 1;
    s->data = start + 1;
    s->end = end;
    s->compression = compression;
    if (compression == TZ_COMP_NONE || compression == TZ_COMP_NONE_OLD)
        return TZ_OK;
    err = tz__codec_open(compression, &s->codec);
    if (err != TZ_OK)
        return err;
    s->in = malloc(TZ_IN_BLOCK);
    s->skip = malloc(TZ_SKIP_BLOCK);
    if (s->in == NULL || s->skip == NULL) {
        cs_close(s);
        return TZ_ERR_NOMEM;
    }
    return TZ_OK;
}

/* Reads the next compressed bytes when each byte of s->in is used. */
static tz_error cs_fill(cstream *s)
{
    uint64_t left = s->end - s->pos;
    size_t n;
    tz_error err;

    if (s->in_pos < s->in_len || left == 0)
        return TZ_OK;
    n = left < TZ_IN_BLOCK ? (size_t)left : TZ_IN_BLOCK;
    err = tz__read_at(s->archive, s->pos, s->in, n);
    if (err != TZ_OK)
        return err;
    s->pos += n;
    s->in_len = n;
    s->in_pos = 0;
    return TZ_OK;
}

/* Reads the next n bytes of the uncompressed cluster into dst, or skips
 * them when dst is NULL. When dst is not NULL, n is at most SIZE_MAX.
 * TZ_ERR_FORMAT when the cluster ends before the n bytes. */
static tz_error cs_read(cstream *s, unsigned char *dst, uint64_t n)
{
    if (s->codec == NULL) {
        tz_error err;

        if (n > s->end - s->pos)
            return TZ_ERR_FORMAT;
        if (dst != NULL) {
            err = tz__read_at(s->archive, s->pos, dst, (size_t)n);
            if (err != TZ_OK)
                return err;
        }
        s->pos += n;
        s->upos += n;
        return TZ_OK;
    }
    while (n > 0) {
        unsigned char *out = dst != NULL ? dst : s->skip;
        size_t cap, made = 0, before;
        tz_error err;

        if (s->ended)
            return TZ_ERR_FORMAT;
        if (dst != NULL)
            cap = (size_t)n;
        else
            cap = n < TZ_SKIP_BLOCK ? (size_t)n : TZ_SKIP_BLOCK;
        err = cs_fill(s);
        if (err != TZ_OK)
            return err;
        before = s->in_pos;
        err = tz__codec_run(s->codec, s->in, s->in_len, &s->in_pos, out, cap,
                            &made, &s->ended);
        if (err != TZ_OK)
            return err;
        /* No progress: the compressed bytes of the cluster are at their
         * end, and the stream is not. */
        if (made == 0 && s->in_pos == before && !s->ended)
            return TZ_ERR_FORMAT;
        if (dst != NULL)
            dst += made;
        n -= made;
        s->upos += made;
    }
    return TZ_OK;
}

/* Reads a compressed stream to its end, after the last blob: the decoder
 * then compares the checksum of the stream with the data. The bytes after
 * the last blob, if there are some, are skipped. TZ_ERR_FORMAT for bad
 * data, for a checksum that is different, and when the cluster ends before
 * the stream. A stream with no compression has no checksum. */
static tz_error cs_finish(cstream *s)
{
    while (s->codec != NULL && !s->ended) {
        size_t made = 0, before;
        tz_error err = cs_fill(s);

        if (err != TZ_OK)
            return err;
        before = s->in_pos;
        err = tz__codec_run(s->codec, s->in, s->in_len, &s->in_pos, s->skip,
                            TZ_SKIP_BLOCK, &made, &s->ended);
        if (err != TZ_OK)
            return err;
        if (made == 0 && s->in_pos == before && !s->ended)
            return TZ_ERR_FORMAT;
        s->upos += made;
    }
    return TZ_OK;
}

/* Moves the stream to the position target of the uncompressed cluster. A
 * stream with no compression moves at once. A compressed stream skips the
 * bytes to a later position; to an earlier position, it starts the decoder
 * again at the start of the cluster, and skips target bytes. The caller
 * gives a target that it read before, so target is in the cluster. */
static tz_error cs_seek(cstream *s, uint64_t target)
{
    tz_error err;

    if (s->codec == NULL) {
        s->pos = s->data + target;
        s->upos = target;
        return TZ_OK;
    }
    if (target < s->upos) {
        tz__codec_close(s->codec);
        s->codec = NULL;
        err = tz__codec_open(s->compression, &s->codec);
        if (err != TZ_OK)
            return err;
        s->pos = s->data;
        s->upos = 0;
        s->in_len = 0;
        s->in_pos = 0;
        s->ended = 0;
    }
    return cs_read(s, NULL, target - s->upos);
}

/* Reads one blob offset of size osize (4 or 8). */
static tz_error cs_offset(cstream *s, unsigned osize, uint64_t *value)
{
    unsigned char b[8];
    tz_error err = cs_read(s, b, osize);

    if (err != TZ_OK)
        return err;
    *value = osize == 8 ? tz__le64(b) : tz__le32(b);
    return TZ_OK;
}

/* Reads the 8-byte pointer of a cluster from the cluster pointer list. */
static tz_error cluster_pointer(const tz_archive *archive, uint32_t number,
                                uint64_t *pos)
{
    uint64_t at = (uint64_t)number * 8u;
    unsigned char b[8];
    tz_error err;

    if (archive->header.cluster_ptr_pos > UINT64_MAX - at)
        return TZ_ERR_RANGE;
    err = tz__read_at(archive, archive->header.cluster_ptr_pos + at, b, 8);
    if (err != TZ_OK)
        return err;
    *pos = tz__le64(b);
    return TZ_OK;
}

/* The end of the cluster number that starts at start: the first of the
 * next cluster, checksumPos, and the end of the archive that is after
 * start. Clusters do not overlap, so the next cluster in the list, when it
 * is after start, is a bound too. */
static tz_error cluster_end(const tz_archive *archive, uint32_t number,
                            uint64_t start, uint64_t *end)
{
    uint64_t bound = archive->size, next;
    tz_error err;

    if (archive->header.checksum_pos > start
        && archive->header.checksum_pos < bound)
        bound = archive->header.checksum_pos;
    if (number + 1u < archive->header.cluster_count) {
        err = cluster_pointer(archive, number + 1u, &next);
        if (err != TZ_OK)
            return err;
        if (next > start && next < bound)
            bound = next;
    }
    *end = bound;
    return TZ_OK;
}

/* Reads the blob offsets after the first offset: count - 1 offsets of
 * osize bytes. Each offset must not be less than the offset before it.
 * *a and *b are the offsets blob and blob + 1; *last is the last offset. */
static tz_error read_offsets(cstream *s, unsigned osize, uint64_t first,
                             uint64_t count, uint32_t blob, uint64_t *a,
                             uint64_t *b, uint64_t *last)
{
    unsigned char block[TZ_OFFSET_BLOCK];
    uint64_t left = (count - 1u) * osize, k = 1, prev = first;
    tz_error err;

    *a = first;
    *b = first;
    while (left > 0) {
        size_t n = left < sizeof(block) ? (size_t)left : sizeof(block);
        size_t j;

        err = cs_read(s, block, n);
        if (err != TZ_OK)
            return err;
        for (j = 0; j < n; j += osize, k++) {
            uint64_t v = osize == 8u ? tz__le64(block + j)
                                     : tz__le32(block + j);

            if (v < prev)
                return TZ_ERR_FORMAT;
            if (k == blob)
                *a = v;
            if (k == (uint64_t)blob + 1u)
                *b = v;
            prev = v;
        }
        left -= n;
    }
    *last = prev;
    return TZ_OK;
}

/* Opens a stream on the cluster number, and reads its first blob offset.
 * On TZ_OK, the stream is after the first offset; *osize is the size of an
 * offset (4 or 8), *first is the first offset, and *count is the number of
 * offsets (first / osize, 2 or more for one blob or more). With raw set, a
 * cluster with a compression gives TZ_ERR_FORMAT before the reader
 * decompresses a byte of it. */
static tz_error open_cluster(const tz_archive *archive, uint32_t cluster,
                             int raw, cstream *s, unsigned *osize,
                             uint64_t *first, uint64_t *count)
{
    uint64_t start, end;
    unsigned char info;
    unsigned compression;
    tz_error err;

    err = cluster_pointer(archive, cluster, &start);
    if (err != TZ_OK)
        return err;
    if (start >= archive->size)
        return TZ_ERR_RANGE;
    err = cluster_end(archive, cluster, start, &end);
    if (err != TZ_OK)
        return err;
    err = tz__read_at(archive, start, &info, 1);
    if (err != TZ_OK)
        return err;
    compression = info & 0x0fu;
    /* "A cluster can be extended only if the zim major version is 6." */
    *osize = (info & 0x10u) ? 8u : 4u;
    if (*osize == 8u && archive->header.major_version != 6)
        return TZ_ERR_FORMAT;
    if (raw && compression != TZ_COMP_NONE && compression != TZ_COMP_NONE_OLD)
        return TZ_ERR_FORMAT;
    switch (compression) {
    case TZ_COMP_NONE_OLD:
    case TZ_COMP_NONE:
    case TZ_COMP_XZ:
    case TZ_COMP_ZSTD:
        break;
    case TZ_COMP_ZLIB:
    case TZ_COMP_BZIP2:
        return TZ_ERR_UNSUPPORTED;
    default:
        return TZ_ERR_FORMAT;
    }
    err = cs_open(s, archive, compression, start, end);
    if (err != TZ_OK)
        return err;

    /* "the number of offsets can be determined by dividing this offset by
     * OFFSET_SIZE"; there is one more offset than blobs. In a cluster with
     * no compression, the length of the data is known: the first and the
     * last offset must be in it. In a compressed cluster, a blob that ends
     * after the data gives TZ_ERR_FORMAT when the reader reads it. */
    err = cs_offset(s, *osize, first);
    if (err == TZ_OK && (*first < *osize || *first % *osize != 0))
        err = TZ_ERR_FORMAT;
    if (err == TZ_OK && s->codec == NULL && *first > end - (start + 1u))
        err = TZ_ERR_FORMAT;
    if (err != TZ_OK) {
        cs_close(s);
        return err;
    }
    *count = *first / *osize;
    return TZ_OK;
}

/* The place of the content of an entry: an open stream after the blob
 * offsets, the number of bytes from there to the blob (*skip), and the
 * size of the blob. A caller that needs only the size does not decompress
 * the bytes after the offsets. With raw set, a cluster with a compression
 * gives TZ_ERR_FORMAT before the reader decompresses a byte of it. */
static tz_error open_blob(const tz_archive *archive, uint32_t index, int raw,
                          cstream *s, uint64_t *skip, uint64_t *size)
{
    tz_entry_info e;
    uint32_t cluster, blob;
    uint64_t first, count, a, b, last;
    unsigned osize;
    tz_error err;

    err = tz_entry(archive, index, &e);
    if (err != TZ_OK)
        return err;
    cluster = e.cluster_number;
    blob = e.blob_number;
    if (e.kind != TZ_ENTRY_CONTENT) {
        tz_entry_free(&e);
        return TZ_ERR_NOT_CONTENT;
    }
    tz_entry_free(&e);

    err = open_cluster(archive, cluster, raw, s, &osize, &first, &count);
    if (err != TZ_OK)
        return err;
    if (blob >= count - 1u)
        err = TZ_ERR_FORMAT;
    if (err == TZ_OK)
        err = read_offsets(s, osize, first, count, blob, &a, &b, &last);
    if (err == TZ_OK && s->codec == NULL && last > s->end - s->data)
        err = TZ_ERR_FORMAT;
    if (err != TZ_OK) {
        cs_close(s);
        return err;
    }
    /* The stream is at the offset first of the data, and first <= a. */
    *skip = a - first;
    *size = b - a;
    s->last = b == last;
    return TZ_OK;
}

tz_error tz_content(const tz_archive *archive, uint32_t index, void *buf,
                    size_t buf_size, uint64_t *size)
{
    cstream s;
    uint64_t skip, n;
    tz_error err;

    if (size != NULL)
        *size = 0;
    if (archive == NULL || size == NULL || (buf == NULL && buf_size != 0))
        return TZ_ERR_ARG;
    err = open_blob(archive, index, 0, &s, &skip, &n);
    if (err != TZ_OK)
        return err;
    if (n > buf_size) {
        cs_close(&s);
        *size = n;
        return TZ_ERR_BUFFER;
    }
    err = cs_read(&s, NULL, skip);
    if (err == TZ_OK)
        err = cs_read(&s, buf, n);
    if (err == TZ_OK && s.last)
        err = cs_finish(&s);
    cs_close(&s);
    if (err == TZ_OK)
        *size = n;
    return err;
}

tz_error tz_content_alloc(const tz_archive *archive, uint32_t index,
                          void **data, size_t *size)
{
    cstream s;
    uint64_t skip, n;
    unsigned char *buf;
    size_t cap, have;
    tz_error err;

    if (data != NULL)
        *data = NULL;
    if (size != NULL)
        *size = 0;
    if (archive == NULL || data == NULL || size == NULL)
        return TZ_ERR_ARG;
    err = open_blob(archive, index, 0, &s, &skip, &n);
    if (err == TZ_OK && n > SIZE_MAX) {
        cs_close(&s);
        err = TZ_ERR_NOMEM;
    }
    if (err == TZ_OK) {
        err = cs_read(&s, NULL, skip);
        if (err != TZ_OK)
            cs_close(&s);
    }
    if (err != TZ_OK)
        return err;
    if (s.codec == NULL) {
        /* The bytes are in the archive: check that they are in the cluster
         * before the allocation. */
        cap = n > 0 ? (size_t)n : 1u;
        if (n > s.end - s.pos) {
            cs_close(&s);
            return TZ_ERR_FORMAT;
        }
    } else {
        cap = n > TZ_ALLOC_FIRST ? TZ_ALLOC_FIRST : (n > 0 ? (size_t)n : 1u);
    }
    buf = malloc(cap);
    if (buf == NULL) {
        cs_close(&s);
        return TZ_ERR_NOMEM;
    }
    have = 0;
    while (err == TZ_OK && have < n) {
        size_t want = cap < n ? cap : (size_t)n;

        if (have == cap) {
            unsigned char *grown;

            cap = cap > (size_t)n / 2u ? (size_t)n : cap * 2u;
            grown = realloc(buf, cap);
            if (grown == NULL) {
                err = TZ_ERR_NOMEM;
                break;
            }
            buf = grown;
            want = cap;
        }
        err = cs_read(&s, buf + have, want - have);
        if (err == TZ_OK)
            have = want;
    }
    if (err == TZ_OK && s.last)
        err = cs_finish(&s);
    cs_close(&s);
    if (err != TZ_OK) {
        free(buf);
        return err;
    }
    *data = buf;
    *size = (size_t)n;
    return TZ_OK;
}

tz_error tz__raw_blob(const tz_archive *archive, uint32_t index,
                      uint64_t *pos, uint64_t *size)
{
    cstream s;
    uint64_t skip, n;
    tz_error err;

    err = open_blob(archive, index, 1, &s, &skip, &n);
    if (err != TZ_OK)
        return err;
    /* The cluster has no compression: s.pos is the position in the archive
     * of the byte after the blob offsets (the offset "first" of the
     * cluster), the blob starts skip bytes after it, and s.end is the end
     * of the cluster. The blob must end in the cluster. */
    if (skip > s.end - s.pos || n > s.end - s.pos - skip)
        err = TZ_ERR_FORMAT;
    if (err == TZ_OK) {
        *pos = s.pos + skip;
        *size = n;
    }
    cs_close(&s);
    return err;
}

void tz_content_free(void *data)
{
    free(data);
}

/* ------------------------------------------------------- cluster reader */

/* The reader keeps at most TZ_WINDOW + 1 blob offsets (a window) in a
 * buffer of a fixed size. A cluster with more blobs needs a new window for
 * each next TZ_WINDOW blobs: the reader reads the offsets again with
 * cs_seek, and comes back to the blob. In a compressed cluster, this
 * decompresses the cluster again from its start to the blob. */
#define TZ_WINDOW 8192u

struct tz_cluster_reader {
    cstream s;
    unsigned osize;
    uint64_t count;      /* the number of offsets: the blobs + 1 */
    uint64_t win_first;  /* the number of the first offset in win */
    uint64_t win_n;      /* the number of offsets in win */
    uint64_t blob;       /* the current blob */
    uint64_t blob_size;  /* the size of the current blob */
    uint64_t blob_done;  /* the bytes of the current blob given so far */
    int started;         /* 1 after the first blob */
    int at_end;          /* 1 after the last blob */
    tz_error failed;     /* the first error of tz_cluster_next */
    unsigned char win[(TZ_WINDOW + 1u) * 8u];
};

static uint64_t win_offset(const tz_cluster_reader *r, uint64_t k)
{
    const unsigned char *p = r->win + (size_t)(k - r->win_first) * r->osize;

    return r->osize == 8u ? tz__le64(p) : tz__le32(p);
}

/* Reads the offsets after the first offset: each offset must not be less
 * than the offset before it. Keeps the first offsets in the window. *last
 * is the last offset. */
static tz_error scan_offsets(tz_cluster_reader *r, uint64_t first,
                             uint64_t *last)
{
    unsigned char block[TZ_OFFSET_BLOCK];
    uint64_t left = (r->count - 1u) * r->osize, k = 1, prev = first;
    size_t keep;
    unsigned i;
    tz_error err;

    r->win_first = 0;
    r->win_n = r->count < TZ_WINDOW + 1u ? r->count : TZ_WINDOW + 1u;
    keep = (size_t)r->win_n * r->osize;
    for (i = 0; i < r->osize; i++)
        r->win[i] = (unsigned char)(first >> (8u * i));
    while (left > 0) {
        size_t n = left < sizeof(block) ? (size_t)left : sizeof(block);
        size_t j;

        err = cs_read(&r->s, block, n);
        if (err != TZ_OK)
            return err;
        for (j = 0; j < n; j += r->osize, k++) {
            uint64_t v = r->osize == 8u ? tz__le64(block + j)
                                        : tz__le32(block + j);

            if (v < prev)
                return TZ_ERR_FORMAT;
            if (k * r->osize < keep)
                memcpy(r->win + (size_t)k * r->osize, block + j, r->osize);
            prev = v;
        }
        left -= n;
    }
    *last = prev;
    return TZ_OK;
}

/* A new window that starts at the offset k: the reader reads the offsets
 * again, and comes back to its position. The offsets were checked when the
 * reader was opened. */
static tz_error refill(tz_cluster_reader *r, uint64_t k)
{
    uint64_t back = r->s.upos;
    uint64_t n = r->count - k < TZ_WINDOW + 1u ? r->count - k
                                               : TZ_WINDOW + 1u;
    tz_error err;

    err = cs_seek(&r->s, k * r->osize);
    if (err == TZ_OK)
        err = cs_read(&r->s, r->win, n * r->osize);
    if (err == TZ_OK)
        err = cs_seek(&r->s, back);
    if (err != TZ_OK)
        return err;
    r->win_first = k;
    r->win_n = n;
    return TZ_OK;
}

tz_error tz_cluster_open(const tz_archive *archive, uint32_t cluster,
                         tz_cluster_reader **reader)
{
    tz_cluster_reader *r;
    uint64_t first, last;
    tz_error err;

    if (reader != NULL)
        *reader = NULL;
    if (archive == NULL || reader == NULL)
        return TZ_ERR_ARG;
    if (cluster >= archive->header.cluster_count)
        return TZ_ERR_RANGE;
    r = calloc(1, sizeof(*r));
    if (r == NULL)
        return TZ_ERR_NOMEM;
    err = open_cluster(archive, cluster, 0, &r->s, &r->osize, &first,
                       &r->count);
    if (err != TZ_OK) {
        free(r);
        return err;
    }
    err = scan_offsets(r, first, &last);
    if (err == TZ_OK && r->s.codec == NULL && last > r->s.end - r->s.data)
        err = TZ_ERR_FORMAT;
    if (err != TZ_OK) {
        cs_close(&r->s);
        free(r);
        return err;
    }
    *reader = r;
    return TZ_OK;
}

tz_error tz_cluster_next(tz_cluster_reader *reader, void *buf,
                         size_t buf_size, tz_blob_part *part)
{
    tz_cluster_reader *r = reader;
    uint64_t left;
    size_t n;
    tz_error err;

    if (part != NULL)
        memset(part, 0, sizeof(*part));
    if (r == NULL || buf == NULL || buf_size == 0 || part == NULL)
        return TZ_ERR_ARG;
    if (r->failed != TZ_OK)
        return r->failed;
    if (r->at_end) {
        part->end = 1;
        return TZ_OK;
    }
    if (!r->started || r->blob_done == r->blob_size) {
        uint64_t next = r->started ? r->blob + 1u : 0u;

        if (next >= r->count - 1u) {
            /* A cluster with no blob: its stream was not read to its end. */
            err = cs_finish(&r->s);
            if (err != TZ_OK) {
                r->failed = err;
                return err;
            }
            r->at_end = 1;
            part->end = 1;
            return TZ_OK;
        }
        if (next < r->win_first || next + 1u >= r->win_first + r->win_n) {
            err = refill(r, next);
            if (err != TZ_OK) {
                r->failed = err;
                return err;
            }
        }
        r->blob = next;
        r->blob_size = win_offset(r, next + 1u) - win_offset(r, next);
        r->blob_done = 0;
        r->started = 1;
    }
    left = r->blob_size - r->blob_done;
    n = left < buf_size ? (size_t)left : buf_size;
    err = cs_read(&r->s, buf, n);
    /* The last part of the last blob. */
    if (err == TZ_OK && n == left && r->blob + 2u == r->count)
        err = cs_finish(&r->s);
    if (err != TZ_OK) {
        r->failed = err;
        return err;
    }
    part->blob = r->blob;
    part->blob_size = r->blob_size;
    part->offset = r->blob_done;
    part->length = n;
    r->blob_done += n;
    return TZ_OK;
}

tz_error tz_cluster_close(tz_cluster_reader *reader)
{
    if (reader == NULL)
        return TZ_OK;
    cs_close(&reader->s);
    free(reader);
    return TZ_OK;
}
