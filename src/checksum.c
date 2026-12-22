/* The MD5 checksum of an archive (the specification, "Header":
 * checksumPos is the "pointer to the md5checksum of this archive without
 * the checksum itself. This points always 16 bytes before the end of the
 * archive."), and MD5 itself, from the algorithm of RFC 1321. */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

/* The MD5 constants: K[i] is the integer part of |sin(i + 1)| * 2^32. */
static const uint32_t md5_k[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu,
    0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
    0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu,
    0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
    0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau,
    0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu,
    0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
    0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu,
    0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
    0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u,
    0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u,
    0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
    0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
    0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
};

/* The rotate counts of the four rounds. */
static const unsigned char md5_s[16] = {
    7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21,
};

static uint32_t rotl(uint32_t x, unsigned n)
{
    return (x << n) | (x >> (32u - n));
}

static void md5_block(uint32_t h[4], const unsigned char *p)
{
    uint32_t m[16], a = h[0], b = h[1], c = h[2], d = h[3];
    unsigned i;

    for (i = 0; i < 16; i++)
        m[i] = tz__le32(p + 4 * i);
    for (i = 0; i < 64; i++) {
        uint32_t f, t;
        unsigned g, round = i / 16;

        if (round == 0) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (round == 1) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) % 16;
        } else if (round == 2) {
            f = b ^ c ^ d;
            g = (3 * i + 5) % 16;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) % 16;
        }
        t = d;
        d = c;
        c = b;
        b = b + rotl(a + f + md5_k[i] + m[g], md5_s[round * 4 + i % 4]);
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
}

void tz__md5_init(tz__md5 *md5)
{
    md5->h[0] = 0x67452301u;
    md5->h[1] = 0xefcdab89u;
    md5->h[2] = 0x98badcfeu;
    md5->h[3] = 0x10325476u;
    md5->length = 0;
    md5->used = 0;
}

void tz__md5_update(tz__md5 *md5, const void *data, size_t n)
{
    const unsigned char *p = data;

    md5->length += n;
    if (md5->used > 0) {
        size_t take = 64 - md5->used;

        if (take > n)
            take = n;
        memcpy(md5->block + md5->used, p, take);
        md5->used += take;
        p += take;
        n -= take;
        if (md5->used < 64)
            return;
        md5_block(md5->h, md5->block);
        md5->used = 0;
    }
    while (n >= 64) {
        md5_block(md5->h, p);
        p += 64;
        n -= 64;
    }
    if (n > 0) {
        memcpy(md5->block, p, n);
        md5->used = n;
    }
}

void tz__md5_final(tz__md5 *md5, uint8_t out[16])
{
    uint64_t bits = md5->length * 8u;
    unsigned char pad[72];
    size_t n = (md5->used < 56 ? 56 : 120) - md5->used;
    unsigned i;

    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    for (i = 0; i < 8; i++)
        pad[n + i] = (unsigned char)(bits >> (8 * i));
    tz__md5_update(md5, pad, n + 8);
    for (i = 0; i < 16; i++)
        out[i] = (uint8_t)(md5->h[i / 4] >> (8 * (i % 4)));
}

/* The size of one read of the archive for the MD5. */
#define CHECKSUM_BLOCK (64u * 1024u)

tz_error tz_checksum(const tz_archive *archive, uint8_t stored[16],
                     uint8_t computed[16])
{
    uint64_t pos, off = 0;
    unsigned char *buf;
    tz__md5 md5;
    tz_error err;

    if (archive == NULL || stored == NULL || computed == NULL)
        return TZ_ERR_ARG;
    pos = archive->header.checksum_pos;
    if (pos < TZ_HEADER_SIZE || pos > archive->size
        || archive->size - pos < 16)
        return TZ_ERR_FORMAT;
    buf = malloc(CHECKSUM_BLOCK);
    if (buf == NULL)
        return TZ_ERR_NOMEM;
    err = tz__read_at(archive, pos, buf, 16);
    if (err != TZ_OK) {
        free(buf);
        return err;
    }
    memcpy(stored, buf, 16);
    tz__md5_init(&md5);
    while (off < pos) {
        size_t n = pos - off < CHECKSUM_BLOCK ? (size_t)(pos - off)
                                              : CHECKSUM_BLOCK;

        err = tz__read_at(archive, off, buf, n);
        if (err != TZ_OK) {
            free(buf);
            return err;
        }
        tz__md5_update(&md5, buf, n);
        off += n;
    }
    free(buf);
    tz__md5_final(&md5, computed);
    return TZ_OK;
}
