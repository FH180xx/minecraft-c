/*
 * crypto.h - the primitives the Minecraft login handshake needs.
 *
 *   SHA-1        the "server hash" that authenticates a join
 *   AES-128      one block; CFB8 is built on top of it, which is what the
 *                protocol uses after Encryption Response (key = IV = secret)
 *   RSA          PKCS#1 v1.5 encryption of the shared secret and verify token,
 *                with the server's public key taken straight from DER (via CNG)
 */
#ifndef MC_CRYPTO_H
#define MC_CRYPTO_H

#include <stdbool.h>
#include <stddef.h>

void mc_sha1(const void *data, size_t len, unsigned char out[20]);

typedef struct {
    unsigned char rk[176]; /* expanded key schedule (11 round keys) */
    unsigned char iv[16];  /* CFB8 feedback register */
} McAes;

void mc_aes128_init(McAes *a, const unsigned char key[16]);
void mc_aes128_block(const unsigned char rk[176], const unsigned char in[16],
                     unsigned char out[16]);
/* CFB8: one byte in, one byte out, state kept in a->iv (same call encrypts and
 * decrypts, exactly like Minecraft's cipher instance). */
unsigned char mc_aes_cfb8(McAes *a, unsigned char in, bool decrypt);

/* Encrypts with an RSA public key in DER (SubjectPublicKeyInfo). Returns the
 * ciphertext length, or -1. */
long mc_rsa_encrypt(const unsigned char *der, size_t der_len, const unsigned char *msg,
                    size_t msg_len, unsigned char *out, size_t out_cap);

/* Minecraft's signed hex SHA-1 used as serverId in the session join. */
void mc_server_hash(const char *server_id, const unsigned char *secret, size_t secret_len,
                    const unsigned char *pubkey, size_t pubkey_len, char out[41]);

/* Fills bytes from the OS random source. */
void mc_random(void *buf, size_t len);

#endif /* MC_CRYPTO_H */
