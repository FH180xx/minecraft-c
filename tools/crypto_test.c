/*
 * crypto_test.c - checks the handshake primitives against published vectors,
 * and the RSA path against a key pair CNG generates for us.
 *
 *   gcc -std=c11 -Isrc tools/crypto_test.c src/crypto.c -o build\crypto_test.exe -lbcrypt
 */
#include "crypto.h"

#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <bcrypt.h>

static int failures = 0;

static void check(int ok, const char *what, const char *detail)
{
    if (ok) {
        printf("ok    %s\n", what);
    } else {
        printf("FAIL  %s  %s\n", what, detail != NULL ? detail : "");
        failures++;
    }
}

static void hex(const unsigned char *p, size_t n, char *out)
{
    size_t i;
    for (i = 0; i < n; ++i) {
        _snprintf(out + i * 2, 3, "%02x", p[i]);
    }
    out[n * 2] = 0;
}

static int from_hex(const char *s, unsigned char *out, size_t cap)
{
    size_t n = strlen(s) / 2;
    size_t i;
    if (n > cap) {
        return 0;
    }
    for (i = 0; i < n; ++i) {
        unsigned int v = 0;
        sscanf(s + i * 2, "%2x", &v);
        out[i] = (unsigned char)v;
    }
    return (int)n;
}

/* Wraps a raw (exponent, modulus) into a DER SubjectPublicKeyInfo, which is the
 * form a Minecraft server sends. */
static size_t put_der_len(unsigned char *p, size_t len)
{
    if (len < 0x80) {
        p[0] = (unsigned char)len;
        return 1;
    }
    if (len <= 0xFF) {
        p[0] = 0x81;
        p[1] = (unsigned char)len;
        return 2;
    }
    p[0] = 0x82;
    p[1] = (unsigned char)((len >> 8) & 0xFF);
    p[2] = (unsigned char)(len & 0xFF);
    return 3;
}

/* Builds a DER SubjectPublicKeyInfo (the form a Minecraft server sends). */
static size_t der_wrap(const unsigned char *exp, size_t exp_len, const unsigned char *mod,
                       size_t mod_len, unsigned char *out)
{
    unsigned char ints[600];
    unsigned char body[700];
    size_t n = 0;
    size_t o = 0;
    size_t hl;

    /* RSAPublicKey ::= SEQUENCE { INTEGER modulus, INTEGER publicExponent } */
    ints[n++] = 0x02;
    if (mod[0] & 0x80) {
        hl = put_der_len(ints + n, mod_len + 1);
        n += hl;
        ints[n++] = 0x00;
    } else {
        hl = put_der_len(ints + n, mod_len);
        n += hl;
    }
    memcpy(ints + n, mod, mod_len);
    n += mod_len;

    ints[n++] = 0x02;
    if (exp[0] & 0x80) {
        hl = put_der_len(ints + n, exp_len + 1);
        n += hl;
        ints[n++] = 0x00;
    } else {
        hl = put_der_len(ints + n, exp_len);
        n += hl;
    }
    memcpy(ints + n, exp, exp_len);
    n += exp_len;

    /* body = algid + BIT STRING { SEQ } */
    {
        static const unsigned char algid[] = {0x30, 0x0D, 0x06, 0x09, 0x2A, 0x86, 0x48,
                                              0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01, 0x05,
                                              0x00};
        memcpy(body + o, algid, sizeof(algid));
        o += sizeof(algid);
    }
    {
        size_t seq_total = n + 2 + 2; /* tag + len + content (len may be 2-3 bytes) */
        unsigned char hdr[4];
        size_t header_len;
        unsigned char tmp[700];
        size_t tmp_len = 0;
        hdr[0] = 0x30;
        header_len = 1 + put_der_len(hdr + 1, n);
        memcpy(tmp + tmp_len, hdr, header_len);
        tmp_len += header_len;
        memcpy(tmp + tmp_len, ints, n);
        tmp_len += n;
        (void)seq_total;
        body[o++] = 0x03;
        {
            size_t bit_len = tmp_len + 1; /* + the unused-bits byte */
            o += put_der_len(body + o, bit_len);
        }
        body[o++] = 0x00;
        memcpy(body + o, tmp, tmp_len);
        o += tmp_len;
    }

    out[0] = 0x30;
    {
        size_t ol = 1 + put_der_len(out + 1, o);
        memmove(out + ol, body, o);
        return ol + o;
    }
}

int main(void)
{
    char text[160];
    unsigned char digest[20];

    /* SHA-1, from the FIPS 180 examples */
    mc_sha1("abc", 3, digest);
    hex(digest, 20, text);
    check(strcmp(text, "a9993e364706816aba3e25717850c26c9cd0d89d") == 0, "sha1(abc)", text);
    mc_sha1("", 0, digest);
    hex(digest, 20, text);
    check(strcmp(text, "da39a3ee5e6b4b0d3255bfef95601890afd80709") == 0, "sha1(empty)", text);
    mc_sha1("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, digest);
    hex(digest, 20, text);
    check(strcmp(text, "84983e441c3bd26ebaae4aa1f95129e5e54670f1") == 0, "sha1(56 bytes)", text);

    /* AES-128, FIPS-197 appendix B */
    {
        unsigned char key[16];
        unsigned char plain[16];
        unsigned char cipher[16];
        McAes aes;
        from_hex("000102030405060708090a0b0c0d0e0f", key, sizeof(key));
        from_hex("00112233445566778899aabbccddeeff", plain, sizeof(plain));
        mc_aes128_init(&aes, key);
        mc_aes128_block(aes.rk, plain, cipher);
        hex(cipher, 16, text);
        check(strcmp(text, "69c4e0d86a7b0430d8cdb78070b4c55a") == 0, "aes128 block", text);
    }

    /* AES-128, FIPS-197 appendix B (a second, independent vector) */
    {
        unsigned char key[16];
        unsigned char plain[16];
        unsigned char cipher[16];
        McAes aes;
        from_hex("2b7e151628aed2a6abf7158809cf4f3c", key, sizeof(key));
        from_hex("3243f6a8885a308d313198a2e0370734", plain, sizeof(plain));
        mc_aes128_init(&aes, key);
        mc_aes128_block(aes.rk, plain, cipher);
        hex(cipher, 16, text);
        check(strcmp(text, "3925841d02dc09fbdc118597196a0b32") == 0, "aes128 appendix B", text);
    }

    /* CFB8: the first ciphertext byte of a zero plaintext is E(IV)[0] */
    {
        unsigned char key[16];
        McAes enc;
        McAes dec;
        unsigned char data[32];
        unsigned char cipher[32];
        unsigned char back[32];
        int i;
        from_hex("000102030405060708090a0b0c0d0e0f", key, sizeof(key));
        for (i = 0; i < 32; ++i) {
            data[i] = (unsigned char)(i * 7);
        }
        mc_aes128_init(&enc, key);
        for (i = 0; i < 32; ++i) {
            cipher[i] = mc_aes_cfb8(&enc, data[i], false);
        }
        mc_aes128_init(&dec, key);
        for (i = 0; i < 32; ++i) {
            back[i] = mc_aes_cfb8(&dec, cipher[i], true);
        }
        check(memcmp(back, data, 32) == 0, "cfb8 round-trip", NULL);
        mc_aes128_init(&enc, key);
        {
            unsigned char eiv[16];
            McAes probe;
            /* CFB8 with a zero input must return the first keystream byte */
            mc_aes128_init(&probe, key);
            mc_aes128_block(probe.rk, probe.iv, eiv);
            {
                unsigned char c0 = mc_aes_cfb8(&enc, 0x00, false);
                check(c0 == eiv[0], "cfb8 keystream starts at E(IV)[0]", NULL);
            }
        }
    }

    /* server hash: the signed-hex rendering of SHA-1(serverId | secret | key) */
    {
        unsigned char secret[16];
        unsigned char pub[64];
        int pub_len;
        from_hex("000102030405060708090a0b0c0d0e0f", secret, sizeof(secret));
        pub_len = from_hex(
            "3059301306072a8648ce3d020106082a8648ce3d03010703420004", pub, sizeof(pub));
        mc_server_hash("", secret, sizeof(secret), pub, (size_t)pub_len, text);
        /* computed independently with Python's hashlib */
        check(strcmp(text, "7f8a69a19161eabfbcddb355fb40796ffe118601") == 0, "server hash", text);
    }

    /* RSA: generate a key with CNG, wrap its public part as DER, encrypt with our
     * code and decrypt with CNG. If the DER parsing were wrong the plaintext
     * would not come back. */
    {
        BCRYPT_ALG_HANDLE alg = NULL;
        BCRYPT_KEY_HANDLE key = NULL;
        unsigned char blob[2048];
        ULONG blob_len = 0;
        BCRYPT_RSAKEY_BLOB *hdr = (BCRYPT_RSAKEY_BLOB *)blob;
        unsigned char der[2048];
        size_t der_len;
        unsigned char secret[16];
        unsigned char cipher[256];
        unsigned char back[256];
        long cipher_len;
        ULONG written = 0;

        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_RSA_ALGORITHM, NULL, 0) == 0 &&
            BCryptGenerateKeyPair(alg, &key, 1024, 0) == 0 && BCryptFinalizeKeyPair(key, 0) == 0 &&
            BCryptExportKey(key, NULL, BCRYPT_RSAPUBLIC_BLOB, blob, sizeof(blob), &blob_len, 0) ==
                0) {
            const unsigned char *exponent = blob + sizeof(BCRYPT_RSAKEY_BLOB);
            const unsigned char *modulus = exponent + hdr->cbPublicExp;
            der_len = der_wrap(exponent, hdr->cbPublicExp, modulus, hdr->cbModulus, der);
            {
                size_t q;
                printf("      der_len=%d hex=", (int)der_len);
                for (q = 0; q < der_len && q < 32; ++q) {
                    printf("%02x", der[q]);
                }
                printf("\n      exp_len=%u mod_len=%u\n", (unsigned)hdr->cbPublicExp,
                       (unsigned)hdr->cbModulus);
            }
            mc_random(secret, sizeof(secret));
            cipher_len = mc_rsa_encrypt(der, der_len, secret, sizeof(secret), cipher, sizeof(cipher));
            check(cipher_len == 128, "rsa ciphertext is one block", NULL);
            if (cipher_len > 0 &&
                BCryptDecrypt(key, cipher, (ULONG)cipher_len, NULL, NULL, 0, back, sizeof(back),
                              &written, BCRYPT_PAD_PKCS1) == 0) {
                check(written == sizeof(secret) && memcmp(back, secret, sizeof(secret)) == 0,
                      "rsa round-trip through CNG", NULL);
            } else {
                check(0, "rsa decrypt", NULL);
            }
            BCryptDestroyKey(key);
        } else {
            check(0, "rsa keygen", "CNG refused to make a key");
        }
        if (alg != NULL) {
            BCryptCloseAlgorithmProvider(alg, 0);
        }
    }

    /* randomness must not repeat */
    {
        unsigned char a[16];
        unsigned char b[16];
        mc_random(a, sizeof(a));
        mc_random(b, sizeof(b));
        check(memcmp(a, b, sizeof(a)) != 0, "random bytes differ", NULL);
    }

    printf("\n%s (%d failures)\n", failures == 0 ? "crypto_test PASS" : "crypto_test FAIL",
           failures);
    return failures == 0 ? 0 : 1;
}
