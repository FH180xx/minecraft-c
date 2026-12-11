#include "md5.h"

#include <stdio.h>
#include <string.h>

/* Compact MD5 (RFC 1321). Small enough to keep, and it is the only place a
 * crypto primitive is needed. */
typedef struct {
    unsigned int a, b, c, d;
    unsigned int len;
    unsigned char block[64];
    unsigned int fill;
} Md5Ctx;

static const unsigned int K[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu, 0x4787c62au,
    0xa8304613u, 0xfd469501u, 0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu,
    0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u, 0xf61e2562u, 0xc040b340u,
    0x265e5a51u, 0xe9b6c7aau, 0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u,
    0x676f02d9u, 0x8d2a4c8au, 0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu,
    0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u, 0x289b7ec6u, 0xeaa127fau,
    0xd4ef3085u, 0x04881d05u, 0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u,
    0xffeff47du, 0x85845dd1u, 0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u,
    0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
};

static const unsigned char R[64] = {
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
};

static unsigned int rotl(unsigned int x, unsigned int c)
{
    return (x << c) | (x >> (32u - c));
}

static void md5_block(Md5Ctx *ctx, const unsigned char *p)
{
    unsigned int m[16];
    unsigned int a = ctx->a, b = ctx->b, c = ctx->c, d = ctx->d;
    int i;

    for (i = 0; i < 16; ++i) {
        m[i] = (unsigned int)p[i * 4] | ((unsigned int)p[i * 4 + 1] << 8) |
               ((unsigned int)p[i * 4 + 2] << 16) | ((unsigned int)p[i * 4 + 3] << 24);
    }
    for (i = 0; i < 64; ++i) {
        unsigned int f;
        int g;
        if (i < 16) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) & 15;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) & 15;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) & 15;
        }
        {
            unsigned int tmp = d;
            d = c;
            c = b;
            b = b + rotl(a + f + K[i] + m[g], R[i]);
            a = tmp;
        }
    }
    ctx->a += a;
    ctx->b += b;
    ctx->c += c;
    ctx->d += d;
}

static void md5_init(Md5Ctx *ctx)
{
    ctx->a = 0x67452301u;
    ctx->b = 0xefcdab89u;
    ctx->c = 0x98badcfeu;
    ctx->d = 0x10325476u;
    ctx->len = 0;
    ctx->fill = 0;
}

static void md5_update(Md5Ctx *ctx, const void *data, size_t len)
{
    const unsigned char *p = (const unsigned char *)data;
    ctx->len += (unsigned int)len;
    while (len > 0) {
        unsigned int take = 64 - ctx->fill;
        if (take > len) {
            take = (unsigned int)len;
        }
        memcpy(ctx->block + ctx->fill, p, take);
        ctx->fill += take;
        p += take;
        len -= take;
        if (ctx->fill == 64) {
            md5_block(ctx, ctx->block);
            ctx->fill = 0;
        }
    }
}

static void md5_final(Md5Ctx *ctx, unsigned char out[16])
{
    unsigned long long bits = (unsigned long long)ctx->len * 8ull;
    unsigned char pad[128];
    unsigned int padlen;
    int i;

    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    padlen = (ctx->fill < 56) ? (56 - ctx->fill) : (120 - ctx->fill);
    md5_update(ctx, pad, padlen);
    /* 64-bit little-endian bit length, as RFC 1321 requires */
    memset(pad, 0, 8);
    for (i = 0; i < 8; ++i) {
        pad[i] = (unsigned char)((bits >> (8 * i)) & 0xFFu);
    }
    md5_update(ctx, pad, 8);
    for (i = 0; i < 4; ++i) {
        out[i] = (unsigned char)((ctx->a >> (8 * i)) & 0xFFu);
        out[4 + i] = (unsigned char)((ctx->b >> (8 * i)) & 0xFFu);
        out[8 + i] = (unsigned char)((ctx->c >> (8 * i)) & 0xFFu);
        out[12 + i] = (unsigned char)((ctx->d >> (8 * i)) & 0xFFu);
    }
}

void md5_bytes(const void *data, size_t len, unsigned char out[16])
{
    Md5Ctx ctx;
    md5_init(&ctx);
    md5_update(&ctx, data, len);
    md5_final(&ctx, out);
}

static void uuid_format(const unsigned char raw[16], char out[37])
{
    _snprintf(out, 37,
              "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", raw[0],
              raw[1], raw[2], raw[3], raw[4], raw[5], raw[6], raw[7], raw[8], raw[9], raw[10],
              raw[11], raw[12], raw[13], raw[14], raw[15]);
    out[36] = 0;
}

void uuid_offline(const char *name, char out[37])
{
    char buf[512];
    unsigned char digest[16];

    _snprintf(buf, sizeof(buf), "OfflinePlayer:%s", name != NULL ? name : "");
    buf[sizeof(buf) - 1] = 0;
    md5_bytes(buf, strlen(buf), digest);
    /* version 3 + IETF variant, exactly like Java's nameUUIDFromBytes */
    digest[6] = (unsigned char)((digest[6] & 0x0F) | 0x30);
    digest[8] = (unsigned char)((digest[8] & 0x3F) | 0x80);
    uuid_format(digest, out);
}

void uuid_dashify(const char *in, char *out, size_t cap)
{
    size_t n;
    if (out == NULL || cap == 0) {
        return;
    }
    out[0] = 0;
    if (in == NULL) {
        return;
    }
    n = strlen(in);
    if (n == 36) {
        _snprintf(out, cap, "%s", in);
        out[cap - 1] = 0;
        return;
    }
    if (n != 32) {
        _snprintf(out, cap, "%s", in);
        out[cap - 1] = 0;
        return;
    }
    _snprintf(out, cap, "%.8s-%.4s-%.4s-%.4s-%.12s", in, in + 8, in + 12, in + 16, in + 20);
    out[cap - 1] = 0;
}
