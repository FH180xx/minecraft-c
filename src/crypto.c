#include "crypto.h"

#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <bcrypt.h>

/* ------------------------------------------------------------------ SHA-1 -- */

typedef struct {
    unsigned int h[5];
    unsigned long long bits;
    unsigned char buf[64];
    size_t fill;
} Sha1;

static unsigned int rol32(unsigned int x, int n)
{
    return (x << n) | (x >> (32 - n));
}

static void sha1_block(Sha1 *s, const unsigned char *p)
{
    unsigned int w[80];
    unsigned int a;
    unsigned int b;
    unsigned int c;
    unsigned int d;
    unsigned int e;
    int i;

    for (i = 0; i < 16; ++i) {
        w[i] = ((unsigned int)p[i * 4] << 24) | ((unsigned int)p[i * 4 + 1] << 16) |
               ((unsigned int)p[i * 4 + 2] << 8) | (unsigned int)p[i * 4 + 3];
    }
    for (i = 16; i < 80; ++i) {
        w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    a = s->h[0];
    b = s->h[1];
    c = s->h[2];
    d = s->h[3];
    e = s->h[4];
    for (i = 0; i < 80; ++i) {
        unsigned int f;
        unsigned int k;
        unsigned int tmp;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5A827999u;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDCu;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6u;
        }
        tmp = rol32(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rol32(b, 30);
        b = a;
        a = tmp;
    }
    s->h[0] += a;
    s->h[1] += b;
    s->h[2] += c;
    s->h[3] += d;
    s->h[4] += e;
}

static void sha1_update(Sha1 *s, const void *data, size_t len)
{
    const unsigned char *p = (const unsigned char *)data;
    s->bits += (unsigned long long)len * 8ull;
    while (len > 0) {
        size_t take = 64 - s->fill;
        if (take > len) {
            take = len;
        }
        memcpy(s->buf + s->fill, p, take);
        s->fill += take;
        p += take;
        len -= take;
        if (s->fill == 64) {
            sha1_block(s, s->buf);
            s->fill = 0;
        }
    }
}

void mc_sha1(const void *data, size_t len, unsigned char out[20])
{
    Sha1 s;
    unsigned char pad[72];
    unsigned long long bits;
    size_t padlen;
    int i;

    s.h[0] = 0x67452301u;
    s.h[1] = 0xEFCDAB89u;
    s.h[2] = 0x98BADCFEu;
    s.h[3] = 0x10325476u;
    s.h[4] = 0xC3D2E1F0u;
    s.bits = 0;
    s.fill = 0;
    sha1_update(&s, data, len);
    bits = s.bits;

    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    padlen = (s.fill < 56) ? (56 - s.fill) : (120 - s.fill);
    sha1_update(&s, pad, padlen);
    memset(pad, 0, 8);
    for (i = 0; i < 8; ++i) {
        pad[i] = (unsigned char)((bits >> (56 - 8 * i)) & 0xFF);
    }
    sha1_update(&s, pad, 8);
    for (i = 0; i < 5; ++i) {
        out[i * 4] = (unsigned char)(s.h[i] >> 24);
        out[i * 4 + 1] = (unsigned char)(s.h[i] >> 16);
        out[i * 4 + 2] = (unsigned char)(s.h[i] >> 8);
        out[i * 4 + 3] = (unsigned char)(s.h[i]);
    }
}

/* ------------------------------------------------------------------ AES ---- */

static const unsigned char SBOX[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab,
    0x76, 0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4,
    0x72, 0xc0, 0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71,
    0xd8, 0x31, 0x15, 0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2,
    0xeb, 0x27, 0xb2, 0x75, 0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6,
    0xb3, 0x29, 0xe3, 0x2f, 0x84, 0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb,
    0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf, 0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45,
    0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8, 0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5,
    0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2, 0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44,
    0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73, 0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a,
    0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb, 0xe0, 0x32, 0x3a, 0x0a, 0x49,
    0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79, 0xe7, 0xc8, 0x37, 0x6d,
    0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08, 0xba, 0x78, 0x25,
    0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a, 0x70, 0x3e,
    0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e, 0xe1,
    0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb,
    0x16,
};

static const unsigned char RCON[11] = {0x00, 0x01, 0x02, 0x04, 0x08, 0x10,
                                       0x20, 0x40, 0x80, 0x1B, 0x36};

void mc_aes128_init(McAes *a, const unsigned char key[16])
{
    unsigned char temp[4];
    int i;
    memcpy(a->rk, key, 16);
    memcpy(a->iv, key, 16);
    for (i = 16; i < 176; i += 4) {
        memcpy(temp, a->rk + i - 4, 4);
        if (i % 16 == 0) {
            unsigned char t = temp[0];
            temp[0] = (unsigned char)(SBOX[temp[1]] ^ RCON[i / 16]);
            temp[1] = SBOX[temp[2]];
            temp[2] = SBOX[temp[3]];
            temp[3] = SBOX[t];
        }
        a->rk[i + 0] = (unsigned char)(a->rk[i - 16 + 0] ^ temp[0]);
        a->rk[i + 1] = (unsigned char)(a->rk[i - 16 + 1] ^ temp[1]);
        a->rk[i + 2] = (unsigned char)(a->rk[i - 16 + 2] ^ temp[2]);
        a->rk[i + 3] = (unsigned char)(a->rk[i - 16 + 3] ^ temp[3]);
    }
}

static unsigned char xtime(unsigned char x)
{
    return (unsigned char)((x << 1) ^ ((x & 0x80) ? 0x1B : 0x00));
}

void mc_aes128_block(const unsigned char rk[176], const unsigned char in[16],
                     unsigned char out[16])
{
    unsigned char s[16];
    int round;
    int i;

    for (i = 0; i < 16; ++i) {
        s[i] = (unsigned char)(in[i] ^ rk[i]);
    }
    for (round = 1; round <= 10; ++round) {
        /* SubBytes + ShiftRows (state is column-major: s[c*4 + r]) */
        unsigned char t[16];
        for (i = 0; i < 16; ++i) {
            t[i] = SBOX[s[i]];
        }
        /* ShiftRows: row r moves left by r (state is column-major) */
        {
            unsigned char u[16];
            int c;
            int r;
            for (c = 0; c < 4; ++c) {
                for (r = 0; r < 4; ++r) {
                    u[c * 4 + r] = t[((c + r) % 4) * 4 + r];
                }
            }
            memcpy(s, u, 16);
        }
        if (round != 10) {
            /* MixColumns */
            for (i = 0; i < 4; ++i) {
                unsigned char *col = s + i * 4;
                unsigned char a0 = col[0];
                unsigned char a1 = col[1];
                unsigned char a2 = col[2];
                unsigned char a3 = col[3];
                unsigned char x = (unsigned char)(a0 ^ a1 ^ a2 ^ a3);
                col[0] = (unsigned char)(a0 ^ x ^ xtime((unsigned char)(a0 ^ a1)));
                col[1] = (unsigned char)(a1 ^ x ^ xtime((unsigned char)(a1 ^ a2)));
                col[2] = (unsigned char)(a2 ^ x ^ xtime((unsigned char)(a2 ^ a3)));
                col[3] = (unsigned char)(a3 ^ x ^ xtime((unsigned char)(a3 ^ a0)));
            }
        }
        for (i = 0; i < 16; ++i) {
            s[i] = (unsigned char)(s[i] ^ rk[round * 16 + i]);
        }
    }
    memcpy(out, s, 16);
}

unsigned char mc_aes_cfb8(McAes *a, unsigned char in, bool decrypt)
{
    unsigned char keystream[16];
    unsigned char out;
    int i;

    mc_aes128_block(a->rk, a->iv, keystream);
    out = (unsigned char)(in ^ keystream[0]);
    for (i = 0; i < 15; ++i) {
        a->iv[i] = a->iv[i + 1];
    }
    a->iv[15] = decrypt ? in : out;
    return out;
}

/* ------------------------------------------------------------------ RSA ---- */

static bool der_read(const unsigned char **p, const unsigned char *end, int *tag, size_t *len)
{
    const unsigned char *q = *p;
    if (q >= end) {
        return false;
    }
    *tag = *q++;
    if (q >= end) {
        return false;
    }
    if ((*q & 0x80) == 0) {
        *len = *q++;
    } else {
        int n = *q++ & 0x7F;
        size_t v = 0;
        int i;
        if (n <= 0 || n > 4 || q + n > end) {
            return false;
        }
        for (i = 0; i < n; ++i) {
            v = (v << 8) | *q++;
        }
        *len = v;
    }
    if (q + *len > end) {
        return false;
    }
    *p = q;
    return true;
}

long mc_rsa_encrypt(const unsigned char *der, size_t der_len, const unsigned char *msg,
                    size_t msg_len, unsigned char *out, size_t out_cap)
{
    const unsigned char *p = der;
    const unsigned char *end = der + der_len;
    int tag;
    size_t len;
    const unsigned char *modulus = NULL;
    size_t modulus_len = 0;
    const unsigned char *exponent = NULL;
    size_t exponent_len = 0;
    BCRYPT_ALG_HANDLE alg = NULL;
    BCRYPT_KEY_HANDLE key = NULL;
    unsigned char blob[1024];
    BCRYPT_RSAKEY_BLOB *hdr = (BCRYPT_RSAKEY_BLOB *)blob;
    ULONG written = 0;
    long result = -1;

    /* SubjectPublicKeyInfo: SEQUENCE { SEQUENCE algid, BIT STRING { SEQUENCE { int, int } } } */
    if (!der_read(&p, end, &tag, &len) || tag != 0x30) {
        return -1;
    }
    end = p + len;
    if (!der_read(&p, end, &tag, &len) || tag != 0x30) {
        return -1;
    }
    p += len; /* algorithm identifier, skipped */
    if (!der_read(&p, end, &tag, &len) || tag != 0x03 || len < 2) {
        return -1;
    }
    end = p + len;
    ++p; /* unused-bits byte */
    if (!der_read(&p, end, &tag, &len) || tag != 0x30) {
        return -1;
    }
    end = p + len;
    if (!der_read(&p, end, &tag, &len) || tag != 0x02) {
        return -1;
    }
    modulus = p;
    modulus_len = len;
    p += len;
    if (!der_read(&p, end, &tag, &len) || tag != 0x02) {
        return -1;
    }
    exponent = p;
    exponent_len = len;
    while (modulus_len > 1 && modulus[0] == 0) {
        ++modulus;
        --modulus_len;
    }
    while (exponent_len > 1 && exponent[0] == 0) {
        ++exponent;
        --exponent_len;
    }
    if (modulus_len == 0 || exponent_len == 0 || 32 + modulus_len + exponent_len > sizeof(blob)) {
        return -1;
    }

    memset(blob, 0, sizeof(blob));
    hdr->Magic = BCRYPT_RSAPUBLIC_MAGIC;
    hdr->BitLength = (ULONG)(modulus_len * 8);
    hdr->cbPublicExp = (ULONG)exponent_len;
    hdr->cbModulus = (ULONG)modulus_len;
    memcpy(blob + sizeof(BCRYPT_RSAKEY_BLOB), exponent, exponent_len);
    memcpy(blob + sizeof(BCRYPT_RSAKEY_BLOB) + exponent_len, modulus, modulus_len);

    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_RSA_ALGORITHM, NULL, 0) != 0) {
        return -1;
    }
    if (BCryptImportKeyPair(alg, NULL, BCRYPT_RSAPUBLIC_BLOB, &key, blob,
                            (ULONG)(sizeof(BCRYPT_RSAKEY_BLOB) + exponent_len + modulus_len),
                            0) != 0) {
        BCryptCloseAlgorithmProvider(alg, 0);
        return -1;
    }
    if (BCryptEncrypt(key, (PUCHAR)msg, (ULONG)msg_len, NULL, NULL, 0, out, (ULONG)out_cap,
                      &written, BCRYPT_PAD_PKCS1) == 0) {
        result = (long)written;
    }
    BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(alg, 0);
    return result;
}

/* -------------------------------------------------------------- server hash */

void mc_server_hash(const char *server_id, const unsigned char *secret, size_t secret_len,
                    const unsigned char *pubkey, size_t pubkey_len, char out[41])
{
    unsigned char digest[20];
    Sha1 s;
    const unsigned char zero = 0;

    s.h[0] = 0x67452301u;
    s.h[1] = 0xEFCDAB89u;
    s.h[2] = 0x98BADCFEu;
    s.h[3] = 0x10325476u;
    s.h[4] = 0xC3D2E1F0u;
    s.bits = 0;
    s.fill = 0;
    sha1_update(&s, server_id != NULL ? server_id : "", server_id != NULL ? strlen(server_id) : 0);
    sha1_update(&s, secret, secret_len);
    sha1_update(&s, pubkey, pubkey_len);
    {
        unsigned char pad[72];
        unsigned long long bits = s.bits;
        size_t padlen;
        int i;
        memset(pad, 0, sizeof(pad));
        pad[0] = 0x80;
        padlen = (s.fill < 56) ? (56 - s.fill) : (120 - s.fill);
        sha1_update(&s, pad, padlen);
        memset(pad, 0, 8);
        for (i = 0; i < 8; ++i) {
            pad[i] = (unsigned char)((bits >> (56 - 8 * i)) & 0xFF);
        }
        sha1_update(&s, pad, 8);
    }
    {
        int i;
        for (i = 0; i < 5; ++i) {
            digest[i * 4] = (unsigned char)(s.h[i] >> 24);
            digest[i * 4 + 1] = (unsigned char)(s.h[i] >> 16);
            digest[i * 4 + 2] = (unsigned char)(s.h[i] >> 8);
            digest[i * 4 + 3] = (unsigned char)(s.h[i]);
        }
    }
    /* Minecraft renders the digest as a signed big integer in hex */
    {
        bool negative = (digest[0] & 0x80) != 0;
        char tmp[41];
        int i;
        if (negative) {
            /* two's complement negate */
            unsigned int carry = 1;
            for (i = 19; i >= 0; --i) {
                unsigned int v = (unsigned int)(unsigned char)(~digest[i]) + carry;
                digest[i] = (unsigned char)(v & 0xFF);
                carry = v >> 8;
            }
        }
        for (i = 0; i < 20; ++i) {
            _snprintf(tmp + i * 2, 3, "%02x", digest[i]);
        }
        tmp[40] = 0;
        _snprintf(out, 41, "%s%s", negative ? "-" : "", tmp);
    }
    (void)zero;
}

void mc_random(void *buf, size_t len)
{
    if (BCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)len, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        /* extremely unlikely; fall back to something non-deterministic anyway */
        unsigned char *p = (unsigned char *)buf;
        size_t i;
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        for (i = 0; i < len; ++i) {
            p[i] = (unsigned char)((t.QuadPart >> ((i % 8) * 8)) ^ (i * 131));
        }
    }
}
