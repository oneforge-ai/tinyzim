/* The decoders of a build with no libzstd and no liblzma (the -m32 build
 * of `make check-m32`): there are none. A compressed cluster gives
 * TZ_ERR_UNSUPPORTED. The other build uses src/codec.c. */
#include "internal.h"

struct tz_codec {
    int unused;
};

tz_error tz__codec_open(unsigned compression, tz_codec **out)
{
    (void)compression;
    *out = NULL;
    return TZ_ERR_UNSUPPORTED;
}

tz_error tz__codec_run(tz_codec *codec, const unsigned char *in,
                       size_t in_len, size_t *in_pos, unsigned char *out,
                       size_t out_len, size_t *out_pos, int *end)
{
    (void)codec;
    (void)in;
    (void)in_len;
    (void)in_pos;
    (void)out;
    (void)out_len;
    (void)out_pos;
    *end = 0;
    return TZ_ERR_UNSUPPORTED;
}

void tz__codec_close(tz_codec *codec)
{
    (void)codec;
}
