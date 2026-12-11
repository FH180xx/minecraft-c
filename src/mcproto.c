#include "mcproto.h"

#include "log.h"
#include "trace.h"
#include "zlib_inflate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>

/* ------------------------------------------------------------------ read --- */

void mr_init(MrBuf *b, const unsigned char *data, size_t len)
{
    b->data = data;
    b->len = len;
    b->pos = 0;
    b->bad = false;
}

static bool take(MrBuf *b, size_t n, const unsigned char **out)
{
    if (b->bad || b->pos + n > b->len) {
        b->bad = true;
        return false;
    }
    *out = b->data + b->pos;
    b->pos += n;
    return true;
}

int mr_varint(MrBuf *b)
{
    int result = 0;
    int shift = 0;
    while (shift < 35) {
        const unsigned char *p;
        unsigned char byte;
        if (!take(b, 1, &p)) {
            return 0;
        }
        byte = *p;
        result |= (int)(byte & 0x7F) << shift;
        if ((byte & 0x80) == 0) {
            return result;
        }
        shift += 7;
    }
    b->bad = true;
    return 0;
}

unsigned char mr_byte(MrBuf *b)
{
    const unsigned char *p;
    if (!take(b, 1, &p)) {
        return 0;
    }
    return *p;
}

int mr_short(MrBuf *b)
{
    const unsigned char *p;
    if (!take(b, 2, &p)) {
        return 0;
    }
    return (int)(short)((p[0] << 8) | p[1]);
}

int mr_ushort(MrBuf *b)
{
    const unsigned char *p;
    if (!take(b, 2, &p)) {
        return 0;
    }
    return (p[0] << 8) | p[1];
}

int mr_int(MrBuf *b)
{
    const unsigned char *p;
    if (!take(b, 4, &p)) {
        return 0;
    }
    return (int)(((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) |
                 (uint32_t)p[3]);
}

long long mr_long(MrBuf *b)
{
    const unsigned char *p;
    uint64_t v = 0;
    int i;
    if (!take(b, 8, &p)) {
        return 0;
    }
    for (i = 0; i < 8; ++i) {
        v = (v << 8) | p[i];
    }
    return (long long)v;
}

bool mr_string(MrBuf *b, char *out, size_t cap)
{
    int len = mr_varint(b);
    const unsigned char *p;
    if (len < 0 || len > 32767) {
        b->bad = true;
        return false;
    }
    if (!take(b, (size_t)len, &p)) {
        return false;
    }
    if (cap > 0) {
        size_t n = (size_t)len < cap - 1 ? (size_t)len : cap - 1;
        memcpy(out, p, n);
        out[n] = 0;
    }
    return true;
}

bool mr_skip(MrBuf *b, size_t n)
{
    const unsigned char *p;
    return take(b, n, &p);
}

size_t mr_left(const MrBuf *b)
{
    return b->bad ? 0 : b->len - b->pos;
}

bool mr_uuid(MrBuf *b, char *out, size_t cap)
{
    const unsigned char *p;
    if (cap < 33 || !take(b, 16, &p)) {
        return false;
    }
    for (int i = 0; i < 16; ++i) {
        _snprintf(out + i * 2, cap - (size_t)i * 2, "%02x", p[i]);
    }
    out[32] = 0;
    return true;
}

/* ----------------------------------------------------------------- write --- */

void mw_init(MwBuf *b, unsigned char *scratch, size_t cap)
{
    b->data = scratch;
    b->len = 0;
    b->cap = cap;
    b->oom = false;
}

static bool put(MwBuf *b, const void *p, size_t n)
{
    if (b->len + n > b->cap) {
        b->oom = true;
        return false;
    }
    memcpy(b->data + b->len, p, n);
    b->len += n;
    return true;
}

void mw_varint(MwBuf *b, int value)
{
    unsigned int v = (unsigned int)value;
    while (1) {
        unsigned char byte = (unsigned char)(v & 0x7F);
        v >>= 7;
        if (v != 0) {
            byte |= 0x80;
        }
        if (!put(b, &byte, 1)) {
            return;
        }
        if (v == 0) {
            return;
        }
    }
}

void mw_string(MwBuf *b, const char *s)
{
    size_t n = s != NULL ? strlen(s) : 0;
    mw_varint(b, (int)n);
    if (n > 0) {
        put(b, s, n);
    }
}

void mw_long(MwBuf *b, long long v)
{
    unsigned char tmp[8];
    uint64_t u = (uint64_t)v;
    int i;
    for (i = 0; i < 8; ++i) {
        tmp[i] = (unsigned char)((u >> (56 - 8 * i)) & 0xFF);
    }
    put(b, tmp, 8);
}

void mw_int(MwBuf *b, int v)
{
    unsigned char tmp[4];
    tmp[0] = (unsigned char)((v >> 24) & 0xFF);
    tmp[1] = (unsigned char)((v >> 16) & 0xFF);
    tmp[2] = (unsigned char)((v >> 8) & 0xFF);
    tmp[3] = (unsigned char)(v & 0xFF);
    put(b, tmp, 4);
}

void mw_ushort(MwBuf *b, unsigned short v)
{
    unsigned char tmp[2];
    tmp[0] = (unsigned char)((v >> 8) & 0xFF);
    tmp[1] = (unsigned char)(v & 0xFF);
    put(b, tmp, 2);
}

void mw_byte(MwBuf *b, unsigned char v)
{
    put(b, &v, 1);
}

void mw_bytes(MwBuf *b, const void *p, size_t n)
{
    put(b, p, n);
}

/* ---------------------------------------------------------------- frames --- */

/* The sockets handed in by net_connect are non-blocking, so every read has to
 * wait for readability first. */
static bool wait_readable(int sock, int timeout_ms)
{
    fd_set rd;
    struct timeval tv;
    FD_ZERO(&rd);
    FD_SET((SOCKET)sock, &rd);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    return select(0, &rd, NULL, NULL, &tv) > 0;
}

void mc_cipher_begin(McCipher *c, const unsigned char secret[16])
{
    mc_aes128_init(&c->enc, secret);
    mc_aes128_init(&c->dec, secret);
    c->on = true;
}

static bool read_wait(int sock, void *buf, size_t len)
{
    char *p = (char *)buf;
    size_t got = 0;
    while (got < len) {
        int n;
        if (!wait_readable(sock, 30000)) {
            return false;
        }
        n = recv((SOCKET)sock, p + got, (int)(len - got), 0);
        if (n <= 0) {
            return false;
        }
        got += (size_t)n;
    }
    return true;
}

/* Reads bytes, decrypting them as they arrive (the length prefix is encrypted
 * too, so this has to be byte-wise). */
static bool read_plain(int sock, McCipher *cipher, void *buf, size_t len)
{
    size_t i;
    if (!read_wait(sock, buf, len)) {
        return false;
    }
    if (cipher != NULL && cipher->on) {
        unsigned char *p = (unsigned char *)buf;
        for (i = 0; i < len; ++i) {
            p[i] = mc_aes_cfb8(&cipher->dec, p[i], true);
        }
    }
    return true;
}

bool mc_read_frame(int sock, int compression, McCipher *cipher, unsigned char **out,
                   size_t *out_len, char *err, size_t err_cap)
{
    int length = 0;
    int shift = 0;
    int n = 0;
    unsigned char *payload = NULL;

    *out = NULL;
    *out_len = 0;

    /* VarInt frame length（用无符号累加，避免恶意 5 字节 VarInt 触发有符号溢出） */
    while (n < 5) {
        unsigned char b = 0;
        if (!read_plain(sock, cipher, &b, 1)) {
            if (err) {
                _snprintf(err, err_cap, "连接已断开（读长度）");
                err[err_cap - 1] = 0;
            }
            return false;
        }
        n++;
        length |= (int)((unsigned int)(b & 0x7F) << shift);
        shift += 7;
        if ((b & 0x80) == 0) {
            break;
        }
    }
    if (length <= 0 || length > 8 * 1024 * 1024) {
        if (err) {
            _snprintf(err, err_cap, "帧长度异常（%d）", length);
            err[err_cap - 1] = 0;
        }
        return false;
    }
    payload = (unsigned char *)malloc((size_t)length);
    if (payload == NULL) {
        return false;
    }
    if (!read_plain(sock, cipher, payload, (size_t)length)) {
        free(payload);
        if (err) {
            _snprintf(err, err_cap, "连接已断开（读载荷）");
            err[err_cap - 1] = 0;
        }
        return false;
    }

    if (compression >= 0) {
        /* VarInt(uncompressed length), then either raw or zlib body */
        int uncompressed = 0;
        int sh = 0;
        size_t head = 0;
        while (head < (size_t)length && head < 5) {
            unsigned char b = payload[head++];
            uncompressed |= (int)((unsigned int)(b & 0x7F) << sh);
            sh += 7;
            if ((b & 0x80) == 0) {
                break;
            }
        }
        /* 服务端可控的“解压后长度”：必须为正且不超过帧上限，否则视为恶意包 */
        if (uncompressed < 0 || uncompressed > 8 * 1024 * 1024) {
            free(payload);
            if (err) {
                _snprintf(err, err_cap, "解压长度异常（%d）", uncompressed);
                err[err_cap - 1] = 0;
            }
            return false;
        }
        if (uncompressed == 0) {
            size_t n2 = (size_t)length - head;
            unsigned char *copy = (unsigned char *)malloc(n2 > 0 ? n2 : 1);
            if (copy == NULL) {
                free(payload);
                return false;
            }
            memcpy(copy, payload + head, n2);
            free(payload);
            *out = copy;
            *out_len = n2;
            return true;
        }
        {
            unsigned char *plain = (unsigned char *)malloc((size_t)uncompressed);
            long got;
            if (plain == NULL) {
                free(payload);
                return false;
            }
            got = zlib_inflate(payload + head, (size_t)length - head, plain, (size_t)uncompressed);
            free(payload);
            if (got != uncompressed) {
                free(plain);
                if (err) {
                    _snprintf(err, err_cap, "解压失败（%ld / %d）", got, uncompressed);
                    err[err_cap - 1] = 0;
                }
                return false;
            }
            *out = plain;
            *out_len = (size_t)uncompressed;
            return true;
        }
    }

    *out = payload;
    *out_len = (size_t)length;
    return true;
}

/* zlib deflate for outgoing packets is never needed by a client that only
 * sends tiny handshakes: those go out uncompressed (length field 0). */
bool mc_send_frame(int sock, int compression, McCipher *cipher, const unsigned char *body,
                   size_t len)
{
    unsigned char header[8];
    int hlen = 0;
    size_t frame_len;
    unsigned char *frame;
    size_t off = 0;

    if (compression < 0) {
        frame_len = len;
        frame = (unsigned char *)malloc(len + 5);
        if (frame == NULL) {
            return false;
        }
        hlen = 0;
        {
            unsigned int v = (unsigned int)frame_len;
            do {
                unsigned char b = (unsigned char)(v & 0x7F);
                v >>= 7;
                if (v != 0) {
                    b |= 0x80;
                }
                header[hlen++] = b;
            } while (v != 0);
        }
        memcpy(frame, header, (size_t)hlen);
        off = (size_t)hlen;
        memcpy(frame + off, body, len);
        off += len;
    } else {
        /* uncompressed marker: 0 means "the rest is raw" */
        unsigned char zero = 0x00;
        size_t total = len + 1;
        frame_len = total;
        frame = (unsigned char *)malloc(total + 5);
        if (frame == NULL) {
            return false;
        }
        {
            unsigned int v = (unsigned int)frame_len;
            do {
                unsigned char b = (unsigned char)(v & 0x7F);
                v >>= 7;
                if (v != 0) {
                    b |= 0x80;
                }
                header[hlen++] = b;
            } while (v != 0);
        }
        memcpy(frame, header, (size_t)hlen);
        off = (size_t)hlen;
        frame[off++] = zero;
        memcpy(frame + off, body, len);
        off += len;
    }

    if (cipher != NULL && cipher->on) {
        size_t i;
        for (i = 0; i < off; ++i) {
            frame[i] = mc_aes_cfb8(&cipher->enc, frame[i], false);
        }
    }

    {
        size_t sent = 0;
        bool ok = true;
        while (sent < off) {
            int n = send((SOCKET)sock, (const char *)frame + sent, (int)(off - sent), 0);
            if (n <= 0) {
                ok = false;
                break;
            }
            sent += (size_t)n;
        }
        free(frame);
        return ok;
    }
}

void mw_float(MwBuf *w, float v)
{
    unsigned int u;
    memcpy(&u, &v, 4);
    mw_int(w, (int)u);
}

void mw_bool(MwBuf *w, bool v)
{
    mw_byte(w, v ? 1 : 0);
}

void mw_double(MwBuf *w, double v)
{
    unsigned long long u;
    int i;
    memcpy(&u, &v, 8);
    for (i = 0; i < 8; ++i) {
        mw_byte(w, (unsigned char)((u >> (56 - 8 * i)) & 0xFF));
    }
}
