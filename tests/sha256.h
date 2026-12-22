/* SHA-256 (FIPS 180-4) for the tests of tinyzim: the compare of the
 * content with the sha256 of "zimref.py dump". It is not a part of the
 * library. tests/test_content.c checks it with the examples of FIPS 180-2
 * and tests/check-content.sh with sha256sum. */
#ifndef TZ_TEST_SHA256_H
#define TZ_TEST_SHA256_H

#include <stddef.h>
#include <stdint.h>

typedef struct sha256_ctx {
    uint32_t h[8];
    uint64_t length;        /* bytes */
    unsigned char block[64];
    size_t used;            /* bytes in block */
} sha256_ctx;

void sha256_init(sha256_ctx *c);
void sha256_update(sha256_ctx *c, const void *data, size_t n);
void sha256_final(sha256_ctx *c, unsigned char out[32]);
/* The sha256 of data as 64 lowercase hex digits and a zero byte. */
void sha256_hex(const void *data, size_t n, char out[65]);

#endif
