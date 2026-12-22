#define _GNU_SOURCE
#include <dlfcn.h>
#include <lzma.h>
#include <zstd.h>

static unsigned long decoder_starts;

unsigned long count_decoder_starts(void)
{
    return decoder_starts;
}

ZSTD_DStream *ZSTD_createDStream(void)
{
    ZSTD_DStream *(*next)(void);

    *(void **)&next = dlsym(RTLD_NEXT, "ZSTD_createDStream");
    decoder_starts++;
    return next();
}

lzma_ret lzma_stream_decoder(lzma_stream *stream, uint64_t memlimit,
                             uint32_t flags)
{
    lzma_ret (*next)(lzma_stream *, uint64_t, uint32_t);

    *(void **)&next = dlsym(RTLD_NEXT, "lzma_stream_decoder");
    decoder_starts++;
    return next(stream, memlimit, flags);
}
