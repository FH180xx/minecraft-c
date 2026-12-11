#include "mczip.h"

#include "log.h"
#include "zlib_inflate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define ZIP_EOCD 0x06054b50u
#define ZIP_CENTRAL 0x02014b50u
#define ZIP_LOCAL 0x04034b50u

typedef struct {
    char *name;
    unsigned int crc;
    unsigned int comp;
    unsigned int uncomp;
    unsigned int local;
    unsigned short method;
    unsigned short flags;
} ZipEnt;

struct McZip {
    FILE *fp;
    long long size;
    ZipEnt *ent;
    int count;
    int *tab; /* index + 1, 0 = empty */
    int tab_cap;
};

static unsigned int fnv1a(const char *s)
{
    unsigned int h = 2166136261u;
    while (*s != 0) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

static unsigned int rd16(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static unsigned int rd32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) | ((unsigned int)p[2] << 16) |
           ((unsigned int)p[3] << 24);
}

static bool read_at(McZip *z, long long off, void *buf, size_t n)
{
    if (off < 0 || (long long)n > z->size - off) {
        return false;
    }
    if (_fseeki64(z->fp, off, SEEK_SET) != 0) {
        return false;
    }
    return fread(buf, 1, n, z->fp) == n;
}

static bool hash_put(McZip *z, int idx)
{
    unsigned int h = fnv1a(z->ent[idx].name) & (unsigned int)(z->tab_cap - 1);
    int probe = 0;
    while (probe < z->tab_cap) {
        int slot = (int)((h + (unsigned int)probe) & (unsigned int)(z->tab_cap - 1));
        if (z->tab[slot] == 0) {
            z->tab[slot] = idx + 1;
            return true;
        }
        ++probe;
    }
    return false;
}

McZip *mczip_open(const char *utf8_path)
{
    McZip *z;
    WCHAR wide[1024];
    long long size;
    unsigned char *tail = NULL;
    size_t tail_len;
    size_t eocd_i = 0;
    bool have_eocd = false;
    size_t i;
    int count;
    long long cd;
    long long pos;

    if (utf8_path == NULL || utf8_path[0] == 0) {
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wide, 1024) <= 0) {
        return NULL;
    }
    z = (McZip *)calloc(1, sizeof(*z));
    if (z == NULL) {
        return NULL;
    }
    z->fp = _wfopen(wide, L"rb");
    if (z->fp == NULL) {
        free(z);
        return NULL;
    }
    _fseeki64(z->fp, 0, SEEK_END);
    size = _ftelli64(z->fp);
    z->size = size;
    if (size < 22) {
        mczip_close(z);
        return NULL;
    }

    tail_len = (size_t)(size < 66560 ? size : 66560);
    tail = (unsigned char *)malloc(tail_len);
    if (tail == NULL || !read_at(z, size - (long long)tail_len, tail, tail_len)) {
        free(tail);
        mczip_close(z);
        return NULL;
    }
    for (i = tail_len - 22 + 1; i-- > 0;) {
        if (rd32(tail + i) == ZIP_EOCD && i + 22 <= tail_len) {
            unsigned int comment = rd16(tail + i + 20);
            if (i + 22 + comment == tail_len) {
                eocd_i = i;
                have_eocd = true;
                break;
            }
        }
    }
    if (!have_eocd) {
        free(tail);
        mczip_close(z);
        return NULL;
    }
    count = (int)rd16(tail + eocd_i + 10);
    cd = (long long)rd32(tail + eocd_i + 16);
    free(tail);
    if (count <= 0 || count > 200000 || cd <= 0 || cd >= size) {
        mczip_close(z);
        return NULL;
    }

    z->ent = (ZipEnt *)calloc((size_t)count, sizeof(ZipEnt));
    z->tab_cap = 1;
    while (z->tab_cap < count * 2) {
        z->tab_cap <<= 1;
    }
    z->tab = (int *)calloc((size_t)z->tab_cap, sizeof(int));
    if (z->ent == NULL || z->tab == NULL) {
        mczip_close(z);
        return NULL;
    }

    pos = cd;
    for (i = 0; i < (size_t)count; ++i) {
        unsigned char hdr[46];
        unsigned int nlen;
        unsigned int elen;
        unsigned int clen;
        char *name;
        if (!read_at(z, pos, hdr, sizeof(hdr)) || rd32(hdr) != ZIP_CENTRAL) {
            break;
        }
        nlen = rd16(hdr + 28);
        elen = rd16(hdr + 30);
        clen = rd16(hdr + 32);
        if (nlen == 0 || nlen > 1024 || pos + 46 + (long long)nlen > size) {
            break;
        }
        name = (char *)malloc((size_t)nlen + 1);
        if (name == NULL || !read_at(z, pos + 46, name, nlen)) {
            free(name);
            break;
        }
        name[nlen] = 0;
        z->ent[i].name = name;
        z->ent[i].method = (unsigned short)rd16(hdr + 10);
        z->ent[i].flags = (unsigned short)rd16(hdr + 8);
        z->ent[i].crc = rd32(hdr + 16);
        z->ent[i].comp = rd32(hdr + 20);
        z->ent[i].uncomp = rd32(hdr + 24);
        z->ent[i].local = rd32(hdr + 42);
        z->count = i + 1;
        hash_put(z, i);
        pos += 46 + (long long)nlen + (long long)elen + (long long)clen;
    }
    if (z->count == 0) {
        mczip_close(z);
        return NULL;
    }
    mc_logf("zip: %s -> %d entries", utf8_path, z->count);
    return z;
}

void mczip_close(McZip *z)
{
    int i;
    if (z == NULL) {
        return;
    }
    if (z->fp != NULL) {
        fclose(z->fp);
    }
    for (i = 0; i < z->count; ++i) {
        free(z->ent[i].name);
    }
    free(z->ent);
    free(z->tab);
    free(z);
}

int mczip_count(const McZip *z)
{
    return z != NULL ? z->count : 0;
}

const char *mczip_name(const McZip *z, int index)
{
    if (z == NULL || index < 0 || index >= z->count) {
        return "";
    }
    return z->ent[index].name;
}

int mczip_find(const McZip *z, const char *name)
{
    unsigned int h;
    int probe;
    if (z == NULL || name == NULL) {
        return -1;
    }
    h = fnv1a(name) & (unsigned int)(z->tab_cap - 1);
    for (probe = 0; probe < z->tab_cap; ++probe) {
        int slot = (int)((h + (unsigned int)probe) & (unsigned int)(z->tab_cap - 1));
        int v = z->tab[slot];
        if (v == 0) {
            return -1;
        }
        if (strcmp(z->ent[v - 1].name, name) == 0) {
            return v - 1;
        }
    }
    return -1;
}

bool mczip_read(const McZip *z, int index, unsigned char **out, size_t *out_len)
{
    unsigned char lh[30];
    unsigned int nlen;
    unsigned int elen;
    unsigned long long dataoff;
    unsigned char *comp = NULL;
    unsigned char *dst;
    size_t want;
    size_t got;

    *out = NULL;
    *out_len = 0;
    if (z == NULL || index < 0 || index >= z->count) {
        return false;
    }
    if (!read_at((McZip *)z, (long long)z->ent[index].local, lh, sizeof(lh)) ||
        rd32(lh) != ZIP_LOCAL) {
        return false;
    }
    nlen = rd16(lh + 26);
    elen = rd16(lh + 28);
    dataoff = (unsigned long long)z->ent[index].local + 30ull + nlen + elen;
    want = (size_t)z->ent[index].uncomp;
    dst = (unsigned char *)malloc(want + 1);
    if (dst == NULL) {
        return false;
    }
    if (z->ent[index].comp > 0) {
        comp = (unsigned char *)malloc((size_t)z->ent[index].comp);
        if (comp == NULL) {
            free(dst);
            return false;
        }
        if (!read_at((McZip *)z, (long long)dataoff, comp, (size_t)z->ent[index].comp)) {
            free(comp);
            free(dst);
            return false;
        }
    }
    if (z->ent[index].method == 0) {
        size_t stored = (size_t)z->ent[index].comp;
        /* 声明尺寸与数据必须一致，否则是损坏/伪造的条目 */
        if (stored > want) {
            free(comp);
            free(dst);
            return false;
        }
        if (comp != NULL && stored > 0) {
            memcpy(dst, comp, stored);
        }
        got = stored;
    } else if (z->ent[index].method == 8) {
        long n = deflate_inflate(comp, (size_t)z->ent[index].comp, dst, want + 1);
        got = n > 0 ? (size_t)n : 0;
    } else {
        got = 0;
    }
    free(comp);
    if (got > want) {
        free(dst);
        return false;
    }
    if (got == 0 && want != 0) {
        free(dst);
        return false;
    }
    dst[got] = 0;
    *out = dst;
    *out_len = got;
    return true;
}

char *mczip_read_text(const McZip *z, int index)
{
    unsigned char *buf = NULL;
    size_t len = 0;
    if (!mczip_read(z, index, &buf, &len)) {
        return NULL;
    }
    /* binary-ish entries are not text; cap runaway sizes */
    if (len > 16u * 1024u * 1024u) {
        free(buf);
        return NULL;
    }
    buf[len] = 0;
    return (char *)buf;
}
