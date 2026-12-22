/* The parts of tinyzim that are not in the public header. */
#ifndef TINYZIM_INTERNAL_H
#define TINYZIM_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include "tinyzim.h"

/* The length of the header (the specification, "Header"). */
#define TZ_HEADER_SIZE 80u
/* The magic number, the first 4 bytes of an archive. */
#define TZ_MAGIC 72173914u

/* One file of the archive. The bytes [base, base + length) of the archive
 * are the bytes [skip, skip + length) of the file. */
typedef struct tz_part {
    int fd;
    uint64_t base;
    uint64_t length;
    uint64_t skip;
} tz_part;

struct tz_archive {
    tz_part *parts;
    size_t part_count;
    uint64_t size;           /* the sum of the lengths of the parts */
    tz_header_fields header;
    char *mime_data;         /* the MIME type list, with its zero bytes */
    uint32_t *mime_start;    /* the start of each MIME type in mime_data */
    uint32_t mime_count;
};

/* The read-at function: each read of the archive goes through it. It reads
 * n bytes at the position pos of the archive into buf. TZ_ERR_RANGE when
 * [pos, pos + n) is not in the archive; TZ_ERR_IO when a file read fails or
 * ends early. */
tz_error tz__read_at(const tz_archive *archive, uint64_t pos, void *buf,
                     size_t n);

/* Opens the files of the archive at path into archive->parts, and sets
 * archive->size. The first part starts at the magic number. */
tz_error tz__open_parts(tz_archive *archive, const char *path);

/* Closes the files of archive->parts, and frees the list. */
void tz__close_parts(tz_archive *archive);

/* The compression values of the cluster information byte (the
 * specification, "Clusters"). */
#define TZ_COMP_NONE_OLD 0u
#define TZ_COMP_NONE 1u
#define TZ_COMP_ZLIB 2u
#define TZ_COMP_BZIP2 3u
#define TZ_COMP_XZ 4u
#define TZ_COMP_ZSTD 5u

/* A decoder of one compressed stream. src/codec.c has the decoders of XZ
 * (liblzma) and Zstandard (libzstd); src/codec_none.c, for a build with no
 * libzstd and no liblzma, has none. */
typedef struct tz_codec tz_codec;

/* A new decoder for the compression TZ_COMP_XZ or TZ_COMP_ZSTD.
 * TZ_ERR_UNSUPPORTED when the build has no decoder for it. */
tz_error tz__codec_open(unsigned compression, tz_codec **out);

/* Decodes the bytes in[*in_pos, in_len) into out[*out_pos, out_len), and
 * moves *in_pos and *out_pos. *end is 1 when the stream is at its end.
 * TZ_ERR_FORMAT for bad data; TZ_ERR_NOMEM. */
tz_error tz__codec_run(tz_codec *codec, const unsigned char *in,
                       size_t in_len, size_t *in_pos, unsigned char *out,
                       size_t out_len, size_t *out_pos, int *end);

/* Frees the decoder. NULL does nothing. */
void tz__codec_close(tz_codec *codec);

/* The place in the archive of the content of the entry index, when its
 * cluster has no compression (src/content.c): the content is the bytes
 * [*pos, *pos + *size) of the archive, and they are in the cluster.
 * TZ_ERR_FORMAT for a cluster with a compression (also XZ and Zstandard),
 * and for the defects of tz_content. It also gives the errors of
 * tz_content. It reads the blob offsets, and no byte of the content. */
tz_error tz__raw_blob(const tz_archive *archive, uint32_t index,
                      uint64_t *pos, uint64_t *size);

/* MD5 (RFC 1321), for tz_checksum (src/checksum.c). */
typedef struct tz__md5 {
    uint32_t h[4];
    uint64_t length;          /* the number of bytes so far */
    unsigned char block[64];  /* the bytes of the block that is not full */
    size_t used;              /* the number of bytes in block */
} tz__md5;

void tz__md5_init(tz__md5 *md5);
void tz__md5_update(tz__md5 *md5, const void *data, size_t n);
void tz__md5_final(tz__md5 *md5, uint8_t out[16]);

/* Little-endian integers (the specification, "Integer Encoding"). */
uint16_t tz__le16(const unsigned char *p);
uint32_t tz__le32(const unsigned char *p);
uint64_t tz__le64(const unsigned char *p);

#endif
