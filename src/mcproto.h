/*
 * mcproto.h - Minecraft packet framing, reading and writing.
 *
 * Every packet on the wire is VarInt(length) + payload, and once "Set
 * Compression" arrives the payload becomes VarInt(uncompressed length) + body
 * where the body is zlib-compressed when that length is non-zero. This module
 * owns that, plus the typed field readers/writers the join sequence needs.
 */
#ifndef MC_MCPROTO_H
#define MC_MCPROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "crypto.h"

/* After Encryption Response the whole stream is AES-128-CFB8 with key = IV =
 * the shared secret. Both directions keep their own CFB state. */
typedef struct {
    McAes enc;
    McAes dec;
    bool on;
} McCipher;

void mc_cipher_begin(McCipher *c, const unsigned char secret[16]);

/* ------------------------------------------------------------------ read --- */

typedef struct {
    const unsigned char *data;
    size_t len;
    size_t pos;
    bool bad; /* set when a read ran past the end */
} MrBuf;

void mr_init(MrBuf *b, const unsigned char *data, size_t len);
int mr_varint(MrBuf *b);
long long mr_long(MrBuf *b);
int mr_int(MrBuf *b);
int mr_short(MrBuf *b);
int mr_ushort(MrBuf *b);
unsigned char mr_byte(MrBuf *b);
long long mr_position(MrBuf *b);
/* Copies a VarInt-prefixed UTF-8 string; returns false when it does not fit. */
bool mr_string(MrBuf *b, char *out, size_t cap);
bool mr_skip(MrBuf *b, size_t n);
size_t mr_left(const MrBuf *b);
/* Raw 16-byte UUID (undashed hex in out, 33 bytes) or false. */
bool mr_uuid(MrBuf *b, char *out, size_t cap);

/* ----------------------------------------------------------------- write --- */

typedef struct {
    unsigned char *data;
    size_t len;
    size_t cap;
    bool oom;
} MwBuf;

void mw_init(MwBuf *b, unsigned char *scratch, size_t cap);
void mw_varint(MwBuf *b, int value);
void mw_string(MwBuf *b, const char *s);
void mw_long(MwBuf *b, long long v);
void mw_int(MwBuf *b, int v);
void mw_float(MwBuf *b, float v);
void mw_double(MwBuf *b, double v);
void mw_bool(MwBuf *b, bool v);
void mw_ushort(MwBuf *b, unsigned short v);
void mw_byte(MwBuf *b, unsigned char v);
void mw_bytes(MwBuf *b, const void *p, size_t n);

/* ---------------------------------------------------------------- frames --- */

/* Reads one frame and returns its compressed-flag-stripped payload in out
 * (malloc'd; caller frees). compression < 0 means "still off". */
bool mc_read_frame(int sock, int compression, McCipher *cipher, unsigned char **out,
                   size_t *out_len, char *err, size_t err_cap);
/* Sends one frame, compressing when compression >= 0 and encrypting when set. */
bool mc_send_frame(int sock, int compression, McCipher *cipher, const unsigned char *body,
                   size_t len);

/* zlib helpers from the protocol's point of view */
bool mc_unpack(unsigned char **out, size_t *out_len);

#endif /* MC_MCPROTO_H */
