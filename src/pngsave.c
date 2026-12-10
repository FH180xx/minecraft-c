#include "pngsave.h"

#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t crc_table[256];
static int crc_ready = 0;

static void crc_init(void)
{
    uint32_t c;
    int n, k;
    for (n = 0; n < 256; ++n) {
        c = (uint32_t)n;
        for (k = 0; k < 8; ++k) {
            c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
        crc_table[n] = c;
    }
    crc_ready = 1;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len)
{
    uint32_t c = 0xFFFFFFFFu;
    size_t i;
    for (i = 0; i < len; ++i) {
        c = crc_table[(c ^ buf[i]) & 0xFFu] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

static uint32_t adler32_buf(const unsigned char *buf, size_t len)
{
    uint32_t a = 1, b = 0;
    size_t i;
    for (i = 0; i < len; ++i) {
        a = (a + buf[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static void put_u32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)(v);
}

typedef struct {
    FILE *f;
    bool ok;
} Out;

static void out_write(Out *o, const void *data, size_t n)
{
    if (o->ok && fwrite(data, 1, n, o->f) != n) {
        o->ok = false;
    }
}

static void write_chunk(Out *o, const char *type, const unsigned char *data, size_t len)
{
    unsigned char head[8];
    unsigned char crcbuf[4];
    uint32_t crc;
    size_t i;
    unsigned char *tmp;

    put_u32(head, (uint32_t)len);
    memcpy(head + 4, type, 4);
    out_write(o, head, 8);
    if (len > 0) {
        out_write(o, data, len);
    }
    /* CRC covers type + data */
    tmp = (unsigned char *)malloc(len + 4);
    if (tmp == NULL) {
        o->ok = false;
        return;
    }
    memcpy(tmp, type, 4);
    for (i = 0; i < len; ++i) {
        tmp[4 + i] = data[i];
    }
    crc = crc32_buf(tmp, len + 4);
    free(tmp);
    put_u32(crcbuf, crc);
    out_write(o, crcbuf, 4);
}

bool png_save_rgba(const char *path_utf8, int width, int height, const unsigned char *rgba)
{
    static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    unsigned char ihdr[13];
    unsigned char *raw;
    unsigned char *z;
    size_t raw_len;
    size_t z_len;
    size_t pos;
    int y;
    wchar_t wpath[MAX_PATH];
    Out o;

    if (!crc_ready) {
        crc_init();
    }
    if (width <= 0 || height <= 0) {
        return false;
    }
    raw_len = (size_t)height * (1 + (size_t)width * 4);
    raw = (unsigned char *)malloc(raw_len);
    if (raw == NULL) {
        return false;
    }
    for (y = 0; y < height; ++y) {
        unsigned char *row = raw + (size_t)y * (1 + (size_t)width * 4);
        row[0] = 0; /* filter: none */
        memcpy(row + 1, rgba + (size_t)y * (size_t)width * 4, (size_t)width * 4);
    }

    /* zlib stream: header + stored deflate blocks + adler32 */
    z_len = 2 + raw_len + (raw_len / 65535 + 1) * 5 + 4;
    z = (unsigned char *)malloc(z_len);
    if (z == NULL) {
        free(raw);
        return false;
    }
    pos = 0;
    z[pos++] = 0x78;
    z[pos++] = 0x01;
    {
        size_t off = 0;
        while (off < raw_len) {
            size_t block = raw_len - off;
            bool final;
            uint16_t len16, nlen;
            if (block > 65535) {
                block = 65535;
            }
            final = (off + block >= raw_len);
            z[pos++] = (unsigned char)(final ? 1 : 0);
            len16 = (uint16_t)block;
            nlen = (uint16_t)(~len16);
            z[pos++] = (unsigned char)(len16 & 0xFF);
            z[pos++] = (unsigned char)(len16 >> 8);
            z[pos++] = (unsigned char)(nlen & 0xFF);
            z[pos++] = (unsigned char)(nlen >> 8);
            memcpy(z + pos, raw + off, block);
            pos += block;
            off += block;
        }
    }
    put_u32(z + pos, adler32_buf(raw, raw_len));
    pos += 4;
    free(raw);

    MultiByteToWideChar(CP_UTF8, 0, path_utf8, -1, wpath, MAX_PATH);
    o.f = _wfopen(wpath, L"wb");
    o.ok = (o.f != NULL);
    if (!o.ok) {
        free(z);
        return false;
    }

    put_u32(ihdr, (uint32_t)width);
    put_u32(ihdr + 4, (uint32_t)height);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 6;  /* RGBA */
    ihdr[10] = 0; /* deflate */
    ihdr[11] = 0; /* filter adaptive */
    ihdr[12] = 0; /* no interlace */

    out_write(&o, sig, sizeof(sig));
    write_chunk(&o, "IHDR", ihdr, sizeof(ihdr));
    write_chunk(&o, "IDAT", z, pos);
    write_chunk(&o, "IEND", NULL, 0);
    free(z);
    fclose(o.f);
    return o.ok;
}
