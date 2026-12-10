/*
 * texture.c - block/texture arrays built from the player's own client jar.
 *
 * The executable ships no Mojang art. At startup gameassets.c extracts the
 * textures it needs out of the jar into "textures.pack" (MCTX, see below) next
 * to the jar, and this module turns that pack into GL_TEXTURE_2D_ARRAY layers.
 *
 * A texture array avoids atlas bleeding entirely and keeps GL_NEAREST crisp.
 * Grass and leaves are grayscale in vanilla and tinted by the biome colour at
 * runtime; the loader detects "all pixels have r==g==b" and applies the tint
 * only then, so packs with the colour already baked in are not double-tinted.
 *
 * If the pack is absent (first launch, wrong jar) every layer becomes the
 * magenta/black checker, so the renderer still runs while the gate screen asks
 * the player for a jar.
 */
#include "texture.h"

#include "gl_loader.h"
#include "log.h"

#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wincodec.h>

#define TEX_MAX_DIRS 6

typedef struct {
    char *name;
    unsigned short w;
    unsigned short h;
    const unsigned char *px;
} PackEntry;

typedef struct {
    unsigned char *buf;
    size_t len;
    PackEntry *ent;
    int count;
} Pack;

static const char *g_dirs[TEX_MAX_DIRS];
static int g_dir_count;
static char g_used[512];
static Pack g_pack;
static bool g_pack_tried;
static unsigned int g_block_gl;

void tex_set_search_paths(const char *const *dirs, int count)
{
    int i;
    g_dir_count = 0;
    for (i = 0; i < count && i < TEX_MAX_DIRS; ++i) {
        g_dirs[i] = dirs[i];
        g_dir_count++;
    }
}

const char *tex_last_dir_used(void)
{
    return g_used;
}

/* ------------------------------------------------------------------ WIC ---- */

static bool wic_decode(IWICImagingFactory *fac, IWICBitmapDecoder *dec, int *w, int *h,
                       unsigned char **pixels)
{
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *conv = NULL;
    UINT ww = 0;
    UINT hh = 0;
    unsigned char *px = NULL;
    bool ok = false;

    if (dec == NULL || fac == NULL) {
        return false;
    }
    if (SUCCEEDED(dec->lpVtbl->GetFrame(dec, 0, &frame)) &&
        SUCCEEDED(fac->lpVtbl->CreateFormatConverter(fac, &conv)) &&
        SUCCEEDED(conv->lpVtbl->Initialize(conv, (IWICBitmapSource *)frame,
                                           &GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                           NULL, 0.0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(conv->lpVtbl->GetSize(conv, &ww, &hh)) && ww > 0 && hh > 0) {
        px = (unsigned char *)malloc((size_t)ww * hh * 4);
        if (px != NULL && SUCCEEDED(conv->lpVtbl->CopyPixels(conv, NULL, ww * 4, ww * hh * 4, px))) {
            *w = (int)ww;
            *h = (int)hh;
            *pixels = px;
            ok = true;
        }
    }
    if (!ok) {
        free(px);
    }
    if (conv != NULL) {
        conv->lpVtbl->Release(conv);
    }
    if (frame != NULL) {
        frame->lpVtbl->Release(frame);
    }
    return ok;
}

bool tex_load_rgba(const char *utf8_path, int *w, int *h, unsigned char **pixels)
{
    IWICImagingFactory *fac = NULL;
    IWICBitmapDecoder *dec = NULL;
    WCHAR wide[1024];
    bool ok = false;

    *w = 0;
    *h = 0;
    *pixels = NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wide, 1024) <= 0) {
        return false;
    }
    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IWICImagingFactory, (void **)&fac))) {
        return false;
    }
    if (SUCCEEDED(fac->lpVtbl->CreateDecoderFromFilename(fac, wide, NULL, GENERIC_READ,
                                                        WICDecodeMetadataCacheOnDemand, &dec))) {
        ok = wic_decode(fac, dec, w, h, pixels);
    }
    if (dec != NULL) {
        dec->lpVtbl->Release(dec);
    }
    if (fac != NULL) {
        fac->lpVtbl->Release(fac);
    }
    return ok;
}

/* Decodes a PNG held in memory: the jar reader hands us compressed bytes, so
 * nothing has to be written to disk just to look at one texture. */
bool tex_decode_rgba_mem(const void *data, size_t len, int *w, int *h, unsigned char **pixels)
{
    IWICImagingFactory *fac = NULL;
    IWICBitmapDecoder *dec = NULL;
    IStream *istream = NULL;
    bool ok = false;

    *w = 0;
    *h = 0;
    *pixels = NULL;
    if (data == NULL || len == 0 || len > 64u * 1024u * 1024u) {
        return false;
    }
    if (FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                &IID_IWICImagingFactory, (void **)&fac))) {
        return false;
    }
    /* Ole stream: WIC only needs IStream + ISequentialStream */
    if (FAILED(CreateStreamOnHGlobal(NULL, TRUE, &istream))) {
        fac->lpVtbl->Release(fac);
        return false;
    }
    {
        ULONG written = 0;
        HRESULT hr = istream->lpVtbl->Write(istream, data, (ULONG)len, &written);
        LARGE_INTEGER zero;
        zero.QuadPart = 0;
        if (SUCCEEDED(hr) && written == (ULONG)len &&
            SUCCEEDED(istream->lpVtbl->Seek(istream, zero, STREAM_SEEK_SET, NULL)) &&
            SUCCEEDED(fac->lpVtbl->CreateDecoderFromStream(fac, istream, NULL,
                                                           WICDecodeMetadataCacheOnDemand, &dec))) {
            ok = wic_decode(fac, dec, w, h, pixels);
        }
    }
    if (dec != NULL) {
        dec->lpVtbl->Release(dec);
    }
    if (istream != NULL) {
        istream->lpVtbl->Release(istream);
    }
    fac->lpVtbl->Release(fac);
    return ok;
}

/* --------------------------------------------------------------- helpers --- */

static bool is_gray(const unsigned char *px, int w, int h)
{
    int i;
    int n = w * h;
    int gray = 0;
    for (i = 0; i < n; ++i) {
        const unsigned char *p = px + (size_t)i * 4;
        int lo = p[0];
        int hi = p[0];
        if (p[1] < lo) {
            lo = p[1];
        }
        if (p[1] > hi) {
            hi = p[1];
        }
        if (p[2] < lo) {
            lo = p[2];
        }
        if (p[2] > hi) {
            hi = p[2];
        }
        if (hi - lo <= 6) {
            gray++;
        }
    }
    /* vanilla's tintable layers are grayscale with a little palette noise */
    return n > 0 && gray * 100 >= n * 94;
}

static void apply_tint(unsigned char *px, int w, int h, const char *hex)
{
    unsigned int r;
    unsigned int g;
    unsigned int b;
    int i;
    int n = w * h;

    if (hex == NULL || strlen(hex) < 7 || hex[0] != '#') {
        return;
    }
    r = (unsigned int)strtoul((const char[]){hex[1], hex[2], 0}, NULL, 16);
    g = (unsigned int)strtoul((const char[]){hex[3], hex[4], 0}, NULL, 16);
    b = (unsigned int)strtoul((const char[]){hex[5], hex[6], 0}, NULL, 16);
    for (i = 0; i < n; ++i) {
        unsigned char *p = px + (size_t)i * 4;
        p[0] = (unsigned char)((p[0] * r) / 255u);
        p[1] = (unsigned char)((p[1] * g) / 255u);
        p[2] = (unsigned char)((p[2] * b) / 255u);
    }
}

static void make_placeholder(unsigned char *px, int size, int layer)
{
    int x;
    int y;
    for (y = 0; y < size; ++y) {
        for (x = 0; x < size; ++x) {
            int odd = ((x >> 1) + (y >> 1) + layer) & 1;
            unsigned char *p = px + ((size_t)y * size + x) * 4;
            p[0] = odd ? 255 : 24;
            p[1] = odd ? 0 : 24;
            p[2] = odd ? 255 : 24;
            p[3] = 255;
        }
    }
}

/* --------------------------------------------------------------- pack ------ */
/* textures.pack format:
 *   "MCTX", u32 count, then per entry:
 *   u16 name_len, name, u16 w, u16 h, w*h*4 RGBA.
 * gameassets.c writes it from the jar; nothing outside the player's own
 * installation ever contains these bytes. */

static unsigned rd_u16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static unsigned long rd_u32(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16) |
           ((unsigned long)p[3] << 24);
}

bool tex_pack_load_file(const char *utf8_path)
{
    FILE *fp;
    WCHAR wide[1024];
    long size;
    unsigned char *buf;
    unsigned long count;
    unsigned long k;
    size_t off;

    tex_pack_unload();
    g_pack_tried = true;
    if (utf8_path == NULL || MultiByteToWideChar(CP_UTF8, 0, utf8_path, -1, wide, 1024) <= 0) {
        return false;
    }
    fp = _wfopen(wide, L"rb");
    if (fp == NULL) {
        mc_logf("texture: no pack at %s", utf8_path);
        return false;
    }
    fseek(fp, 0, SEEK_END);
    size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (size < 8) {
        fclose(fp);
        return false;
    }
    buf = (unsigned char *)malloc((size_t)size);
    if (buf == NULL || fread(buf, 1, (size_t)size, fp) != (size_t)size) {
        free(buf);
        fclose(fp);
        return false;
    }
    fclose(fp);
    if (memcmp(buf, "MCTX", 4) != 0) {
        free(buf);
        mc_logf("texture: %s is not a texture pack", utf8_path);
        return false;
    }
    count = rd_u32(buf + 4);
    g_pack.ent = (PackEntry *)calloc(count > 0 ? count : 1, sizeof(PackEntry));
    if (g_pack.ent == NULL) {
        free(buf);
        return false;
    }
    off = 8;
    for (k = 0; k < count; ++k) {
        unsigned nlen;
        unsigned iw;
        unsigned ih;
        size_t bytes;
        char *name;
        if (off + 2 > (size_t)size) {
            break;
        }
        nlen = rd_u16(buf + off);
        off += 2;
        if (off + nlen + 4 > (size_t)size) {
            break;
        }
        name = (char *)malloc((size_t)nlen + 1);
        if (name == NULL) {
            break;
        }
        memcpy(name, buf + off, nlen);
        name[nlen] = 0;
        off += nlen;
        iw = rd_u16(buf + off);
        ih = rd_u16(buf + off + 2);
        off += 4;
        bytes = (size_t)iw * ih * 4;
        if (iw == 0 || ih == 0 || off + bytes > (size_t)size) {
            free(name);
            break;
        }
        g_pack.ent[k].name = name;
        g_pack.ent[k].w = (unsigned short)iw;
        g_pack.ent[k].h = (unsigned short)ih;
        g_pack.ent[k].px = buf + off;
        off += bytes;
        g_pack.count = (int)k + 1;
    }
    g_pack.buf = buf;
    g_pack.len = (size_t)size;
    mc_logf("texture: pack %s, %d entries", utf8_path, g_pack.count);
    return g_pack.count > 0;
}

void tex_pack_unload(void)
{
    int i;
    for (i = 0; i < g_pack.count; ++i) {
        free(g_pack.ent[i].name);
    }
    free(g_pack.ent);
    free(g_pack.buf);
    memset(&g_pack, 0, sizeof(g_pack));
}

static const PackEntry *pack_find_exact(const char *name)
{
    int i;
    if (name == NULL) {
        return NULL;
    }
    for (i = 0; i < g_pack.count; ++i) {
        if (strcmp(g_pack.ent[i].name, name) == 0) {
            return &g_pack.ent[i];
        }
    }
    return NULL;
}

static const PackEntry *pack_find(const char *name)
{
    const PackEntry *e = pack_find_exact(name);
    if (e == NULL && name != NULL && strncmp(name, "block/", 6) != 0) {
        char alt[512];
        _snprintf(alt, sizeof(alt), "block/%s", name);
        alt[sizeof(alt) - 1] = 0;
        e = pack_find_exact(alt);
    }
    return e;
}

bool tex_pack_get(const char *name, int *w, int *h, unsigned char **px)
{
    const PackEntry *e;
    size_t bytes;
    *w = 0;
    *h = 0;
    *px = NULL;
    if (!g_pack_tried) {
        g_pack_tried = true;
    }
    e = pack_find(name);
    if (e == NULL) {
        return false;
    }
    bytes = (size_t)e->w * e->h * 4;
    *px = (unsigned char *)malloc(bytes);
    if (*px == NULL) {
        return false;
    }
    memcpy(*px, e->px, bytes);
    *w = e->w;
    *h = e->h;
    return true;
}

int tex_pack_count(void)
{
    return g_pack.count;
}

const char *tex_pack_name(int i)
{
    if (i < 0 || i >= g_pack.count) {
        return "";
    }
    return g_pack.ent[i].name;
}

/* --------------------------------------------------------------- arrays ---- */

/* Vanilla's celestial sun.png has a black, fully opaque background; it is
 * normally drawn additively. We draw it through the UI batch, so turn the
 * background into alpha from luminance and keep the glow. */
static void prepare_sun_alpha(unsigned char *px, int w, int h, const char *name)
{
    int i;
    if (name == NULL || strstr(name, "celestial/sun") == NULL) {
        return;
    }
    for (i = 0; i < w * h; ++i) {
        unsigned char r = px[(size_t)i * 4 + 0];
        unsigned char g = px[(size_t)i * 4 + 1];
        unsigned char b = px[(size_t)i * 4 + 2];
        unsigned char a = r > g ? r : g;
        if (b > a) {
            a = b;
        }
        px[(size_t)i * 4 + 3] = a;
    }
}

GLuint tex_array_build(const TexLayer *layers, int count, int *out_size)
{
    GLuint tex = 0;
    int size = 16;
    int i;
    int missing = 0;
    unsigned char *buf;
    bool any = false;

    if (out_size != NULL) {
        *out_size = size;
    }
    if (count <= 0) {
        return 0;
    }
    /* all layers must share one size; probe the pack, then the search dirs */
    for (i = 0; i < count && !any; ++i) {
        int pw = 0;
        int ph = 0;
        unsigned char *ppx = NULL;
        if (tex_pack_get(layers[i].file, &pw, &ph, &ppx)) {
            if (pw > 0) {
                size = pw;
                any = true;
            }
            free(ppx);
        }
    }
    for (i = 0; i < count && !any; ++i) {
        int d;
        for (d = 0; d < g_dir_count; ++d) {
            char path[768];
            int w = 0;
            int h = 0;
            unsigned char *px = NULL;
            _snprintf(path, sizeof(path), "%s\\%s", g_dirs[d], layers[i].file);
            path[sizeof(path) - 1] = 0;
            if (tex_load_rgba(path, &w, &h, &px)) {
                if (w > 0) {
                    size = w;
                    any = true;
                }
                free(px);
                break;
            }
        }
    }
    if (size < 1) {
        size = 16;
    }
    while (size * size * 4 > 64 * 64 * 4 && size > 64) {
        size /= 2; /* cap absurd source sizes */
    }

    buf = (unsigned char *)malloc((size_t)size * size * 4);
    if (buf == NULL) {
        return 0;
    }

    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tex);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, size, size, count, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, NULL);

    for (i = 0; i < count; ++i) {
        int d;
        bool loaded = false;
        {
            int pw = 0;
            int ph = 0;
            unsigned char *px = NULL;
            if (tex_pack_get(layers[i].file, &pw, &ph, &px)) {
                prepare_sun_alpha(px, pw, ph, layers[i].file);
                if (pw == size && ph == size) {
                    if (is_gray(px, pw, ph) && layers[i].tint != NULL) {
                        apply_tint(px, pw, ph, layers[i].tint);
                    }
                    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, i, size, size, 1, GL_RGBA,
                                    GL_UNSIGNED_BYTE, px);
                } else {
                    int y;
                    int x;
                    for (y = 0; y < size; ++y) {
                        for (x = 0; x < size; ++x) {
                            int sx = x < pw ? x : pw - 1;
                            int sy = y < ph ? y : ph - 1;
                            memcpy(buf + ((size_t)y * size + x) * 4,
                                   px + ((size_t)sy * pw + sx) * 4, 4);
                        }
                    }
                    prepare_sun_alpha(buf, size, size, layers[i].file);
                    if (is_gray(buf, size, size) && layers[i].tint != NULL) {
                        apply_tint(buf, size, size, layers[i].tint);
                    }
                    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, i, size, size, 1, GL_RGBA,
                                    GL_UNSIGNED_BYTE, buf);
                }
                _snprintf(g_used, sizeof(g_used), "%s", "<textures.pack>");
                free(px);
                loaded = true;
            }
        }
        for (d = 0; d < g_dir_count && !loaded; ++d) {
            char path[768];
            int w = 0;
            int h = 0;
            unsigned char *px = NULL;
            _snprintf(path, sizeof(path), "%s\\%s", g_dirs[d], layers[i].file);
            path[sizeof(path) - 1] = 0;
            if (!tex_load_rgba(path, &w, &h, &px)) {
                continue;
            }
            if (w == size && h == size) {
                if (is_gray(px, w, h) && layers[i].tint != NULL) {
                    apply_tint(px, w, h, layers[i].tint);
                }
                glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, i, size, size, 1, GL_RGBA,
                                GL_UNSIGNED_BYTE, px);
                _snprintf(g_used, sizeof(g_used), "%s", g_dirs[d]);
                loaded = true;
            } else {
                /* animated / oversized source: take the top-left tile */
                int y;
                int x;
                for (y = 0; y < size; ++y) {
                    for (x = 0; x < size; ++x) {
                        int sx = x < w ? x : w - 1;
                        int sy = y < h ? y : h - 1;
                        memcpy(buf + ((size_t)y * size + x) * 4,
                               px + ((size_t)sy * w + sx) * 4, 4);
                    }
                }
                if (is_gray(buf, size, size) && layers[i].tint != NULL) {
                    apply_tint(buf, size, size, layers[i].tint);
                }
                glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, i, size, size, 1, GL_RGBA,
                                GL_UNSIGNED_BYTE, buf);
                _snprintf(g_used, sizeof(g_used), "%s", g_dirs[d]);
                loaded = true;
            }
            free(px);
        }
        if (!loaded) {
            make_placeholder(buf, size, i);
            glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, i, size, size, 1, GL_RGBA,
                            GL_UNSIGNED_BYTE, buf);
            missing++;
        }
    }
    free(buf);

    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);

    if (out_size != NULL) {
        *out_size = size;
    }
    g_block_gl = tex;
    if (missing > 0) {
        mc_logf("texture: %d/%d layers missing (placeholder) - asset gate not run?", missing, count);
    }
    mc_logf("texture: array %ux%u x %d layers from %s", (unsigned)size, (unsigned)size, count,
            g_used[0] != 0 ? g_used : "(none)");
    return tex;
}

unsigned int tex_block_array(void)
{
    return g_block_gl;
}

void tex_set_block_array(unsigned int tex)
{
    g_block_gl = (GLuint)tex;
}

GLuint tex_array_build_names(const char *const *names, int count, int *out_size)
{
    GLuint tex = 0;
    unsigned char *buf;
    int i;

    if (out_size != NULL) {
        *out_size = 16;
    }
    if (names == NULL || count <= 0) {
        return 0;
    }
    buf = (unsigned char *)malloc(16 * 16 * 4);
    if (buf == NULL) {
        return 0;
    }
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tex);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 16, 16, count, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 NULL);
    for (i = 0; i < count; ++i) {
        int w = 0;
        int h = 0;
        unsigned char *px = NULL;
        if (tex_pack_get(names[i], &w, &h, &px) && w > 0 && h > 0) {
            int y;
            int x;
            for (y = 0; y < 16; ++y) {
                for (x = 0; x < 16; ++x) {
                    int sx = x < w ? x : w - 1;
                    int sy = y < h ? y : h - 1;
                    memcpy(buf + ((size_t)y * 16 + x) * 4, px + ((size_t)sy * w + sx) * 4, 4);
                }
            }
            free(px);
        } else {
            make_placeholder(buf, 16, i);
        }
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, i, 16, 16, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                        buf);
    }
    free(buf);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    mc_logf("texture: item array 16x16 x %d layers", count);
    return tex;
}
