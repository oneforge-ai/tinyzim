/* The decoders of compressed clusters: XZ (4) with liblzma, and Zstandard
 * (5) with libzstd (the specification, "Clusters"). Each decoder reads one
 * stream: one XZ stream, or one Zstandard frame. */
#include <stdlib.h>

#include <lzma.h>
#include <zstd.h>
#include <zstd_errors.h>

#include "internal.h"

struct tz_codec {
    unsigned compression;
    ZSTD_DStream *zstd;
    lzma_stream xz;
};

tz_error tz__codec_open(unsigned compression, tz_codec **out)
{
    tz_codec *c;
    lzma_stream init = LZMA_STREAM_INIT;

    *out = NULL;
    if (compression != TZ_COMP_XZ && compression != TZ_COMP_ZSTD)
        return TZ_ERR_UNSUPPORTED;
    c = calloc(1, sizeof(*c));
    if (c == NULL)
        return TZ_ERR_NOMEM;
    c->compression = compression;
    c->xz = init;
    if (compression == TZ_COMP_ZSTD) {
        c->zstd = ZSTD_createDStream();
        if (c->zstd == NULL) {
            free(c);
            return TZ_ERR_NOMEM;
        }
        if (ZSTD_isError(ZSTD_initDStream(c->zstd))) {
            ZSTD_freeDStream(c->zstd);
            free(c);
            return TZ_ERR_NOMEM;
        }
    } else {
        /* No memory limit, and no flags: one XZ stream. */
        lzma_ret r = lzma_stream_decoder(&c->xz, UINT64_MAX, 0);

        if (r != LZMA_OK) {
            lzma_end(&c->xz);
            free(c);
            return r == LZMA_MEM_ERROR ? TZ_ERR_NOMEM : TZ_ERR_FORMAT;
        }
    }
    *out = c;
    return TZ_OK;
}

static tz_error run_zstd(tz_codec *c, const unsigned char *in, size_t in_len,
                         size_t *in_pos, unsigned char *out, size_t out_len,
                         size_t *out_pos, int *end)
{
    ZSTD_inBuffer ib;
    ZSTD_outBuffer ob;
    size_t r;

    ib.src = in;
    ib.size = in_len;
    ib.pos = *in_pos;
    ob.dst = out;
    ob.size = out_len;
    ob.pos = *out_pos;
    r = ZSTD_decompressStream(c->zstd, &ob, &ib);
    *in_pos = ib.pos;
    *out_pos = ob.pos;
    if (ZSTD_isError(r))
        return ZSTD_getErrorCode(r) == ZSTD_error_memory_allocation
                   ? TZ_ERR_NOMEM
                   : TZ_ERR_FORMAT;
    /* 0: "a frame is completely decoded and fully flushed". */
    *end = r == 0;
    return TZ_OK;
}

static tz_error run_xz(tz_codec *c, const unsigned char *in, size_t in_len,
                       size_t *in_pos, unsigned char *out, size_t out_len,
                       size_t *out_pos, int *end)
{
    lzma_ret r;

    c->xz.next_in = in + *in_pos;
    c->xz.avail_in = in_len - *in_pos;
    c->xz.next_out = out + *out_pos;
    c->xz.avail_out = out_len - *out_pos;
    r = lzma_code(&c->xz, LZMA_RUN);
    *in_pos = in_len - c->xz.avail_in;
    *out_pos = out_len - c->xz.avail_out;
    switch (r) {
    case LZMA_STREAM_END:
        *end = 1;
        return TZ_OK;
    case LZMA_OK:
    case LZMA_BUF_ERROR: /* no progress: the caller sees it */
        return TZ_OK;
    case LZMA_MEM_ERROR:
        return TZ_ERR_NOMEM;
    default:
        return TZ_ERR_FORMAT;
    }
}

tz_error tz__codec_run(tz_codec *codec, const unsigned char *in,
                       size_t in_len, size_t *in_pos, unsigned char *out,
                       size_t out_len, size_t *out_pos, int *end)
{
    *end = 0;
    if (codec->compression == TZ_COMP_ZSTD)
        return run_zstd(codec, in, in_len, in_pos, out, out_len, out_pos,
                        end);
    return run_xz(codec, in, in_len, in_pos, out, out_len, out_pos, end);
}

void tz__codec_close(tz_codec *codec)
{
    if (codec == NULL)
        return;
    if (codec->zstd != NULL)
        ZSTD_freeDStream(codec->zstd);
    lzma_end(&codec->xz);
    free(codec);
}
