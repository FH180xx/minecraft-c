#include "text.h"

#include "log.h"

#include <string.h>
#include <wchar.h>

#define ATLAS_W 2048
#define ATLAS_H 1024

#define GLYPH_MAX 6000
#define HASH_SIZE 16384
#define FONT_MAX 64

typedef struct {
    uint32_t cp;
    float u0, v0, u1, v1;
    float adv;
    int w, h;   /* atlas cell size */
    int ox, oy; /* quad offset from pen / baseline */
} Glyph;

typedef struct {
    HFONT font;
    int px;
    int weight;
    int face;
    TextMetrics m;
} FontSlot;

static FontSlot g_fonts[FONT_MAX];
static int g_nfonts = 0;

static Glyph g_glyphs[GLYPH_MAX];
static int g_nglyphs = 0;

static uint64_t g_hash_keys[HASH_SIZE];
static int g_hash_vals[HASH_SIZE];

static HDC g_dc = NULL;
static HBITMAP g_dib = NULL;
static HGDIOBJ g_old_bmp = NULL;
static unsigned char *g_dib_bits = NULL;
static const int kDibSize = 512;

static unsigned char g_atlas[ATLAS_W * ATLAS_H];
static int g_atlas_x = 1, g_atlas_y = 1, g_atlas_row = 0;
static GLuint g_atlas_tex = 0;

static bool g_brand_ok = false;
static bool g_cjk_ok = false;
static bool g_roboto_ok = false;

/* ------------------------------------------------------------------ helpers */

static int utf8_decode(const unsigned char *s, uint32_t *out)
{
    unsigned char c = s[0];
    if (c < 0x80) {
        *out = c;
        return 1;
    }
    if ((c & 0xE0) == 0xC0) {
        if ((s[1] & 0xC0) != 0x80) {
            return 0;
        }
        *out = ((uint32_t)(c & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
        return 2;
    }
    if ((c & 0xF0) == 0xE0) {
        if ((s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80) {
            return 0;
        }
        *out = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) |
               (uint32_t)(s[2] & 0x3F);
        return 3;
    }
    if ((c & 0xF8) == 0xF0) {
        if ((s[1] & 0xC0) != 0x80 || (s[2] & 0xC0) != 0x80 || (s[3] & 0xC0) != 0x80) {
            return 0;
        }
        *out = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) |
               ((uint32_t)(s[2] & 0x3F) << 6) | (uint32_t)(s[3] & 0x3F);
        return 4;
    }
    return 0;
}

static int face_for_cp(int face, uint32_t cp)
{
    if (cp >= 0x2E80u && cp <= 0x9FFFu) {
        return MC_FACE_CJK;
    }
    if (cp >= 0xF900u && cp <= 0xFAFFu) {
        return MC_FACE_CJK;
    }
    if (cp >= 0x3000u && cp <= 0x303Fu) {
        return MC_FACE_CJK;
    }
    if (cp >= 0xFF00u && cp <= 0xFFEFu) {
        return MC_FACE_CJK;
    }
    (void)face;
    return face;
}

static const wchar_t *face_name(int face)
{
    switch (face) {
    case MC_FACE_BRAND:
        return g_brand_ok ? L"Bahnschrift SemiBold" : L"Segoe UI";
    case MC_FACE_CJK:
        return g_cjk_ok ? L"Microsoft YaHei UI" : L"Microsoft YaHei";
    default:
        return g_roboto_ok ? L"Roboto" : L"Segoe UI";
    }
}

static int CALLBACK enum_font_cb(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type,
                                 LPARAM lparam)
{
    (void)lf;
    (void)tm;
    (void)type;
    if (lparam != 0) {
        *(bool *)(void *)lparam = true;
    }
    return 0; /* stop after the first match */
}

static bool font_family_exists(const wchar_t *name)
{
    bool found = false;
    LOGFONTW lf;
    HDC dc = GetDC(NULL);
    memset(&lf, 0, sizeof(lf));
    lf.lfCharSet = DEFAULT_CHARSET;
    wcsncpy(lf.lfFaceName, name, LF_FACESIZE - 1);
    if (dc != NULL) {
        EnumFontFamiliesExW(dc, &lf, (FONTENUMPROCW)enum_font_cb, (LPARAM)(void *)&found, 0);
        ReleaseDC(NULL, dc);
    }
    return found;
}

static FontSlot *font_slot(int face, int px, int weight)
{
    int i;
    FontSlot *slot;
    LOGFONTW lf;

    if (px < 6) {
        px = 6;
    }
    if (px > 220) {
        px = 220;
    }
    if (weight < 400) {
        weight = 400;
    }
    for (i = 0; i < g_nfonts; ++i) {
        if (g_fonts[i].face == face && g_fonts[i].px == px && g_fonts[i].weight == weight) {
            return &g_fonts[i];
        }
    }
    if (g_nfonts >= FONT_MAX) {
        return &g_fonts[0];
    }
    slot = &g_fonts[g_nfonts++];
    memset(&lf, 0, sizeof(lf));
    lf.lfHeight = -px;
    lf.lfWeight = weight;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfOutPrecision = OUT_TT_PRECIS;
    lf.lfQuality = ANTIALIASED_QUALITY;
    lf.lfPitchAndFamily = DEFAULT_PITCH | FF_DONTCARE;
    wcsncpy(lf.lfFaceName, face_name(face), LF_FACESIZE - 1);
    slot->font = CreateFontIndirectW(&lf);
    slot->px = px;
    slot->weight = weight;
    slot->face = face;
    slot->m.ascent = (float)px * 0.78f;
    slot->m.descent = (float)px * 0.22f;
    slot->m.cell_h = (float)px;
    if (g_dc != NULL && slot->font != NULL) {
        HGDIOBJ prev = SelectObject(g_dc, slot->font);
        TEXTMETRICW tm;
        if (GetTextMetricsW(g_dc, &tm)) {
            slot->m.ascent = (float)tm.tmAscent;
            slot->m.descent = (float)tm.tmDescent;
            slot->m.cell_h = (float)(tm.tmAscent + tm.tmDescent);
        }
        SelectObject(g_dc, prev);
    }
    return slot;
}

static uint64_t glyph_key(uint32_t cp, int px, int weight, int face)
{
    uint64_t k = 1469598103934665603ull;
    k ^= (uint64_t)cp + 0x9E3779B97F4A7C15ull;
    k *= 1099511628211ull;
    k ^= (uint64_t)(uint32_t)px << 17;
    k *= 1099511628211ull;
    k ^= (uint64_t)(uint32_t)weight << 7;
    k *= 1099511628211ull;
    k ^= (uint64_t)(uint32_t)face;
    return k == 0 ? 1 : k;
}

static int hash_slot(uint64_t key)
{
    uint32_t h = (uint32_t)(key ^ (key >> 32));
    h *= 2654435761u;
    return (int)(h & (HASH_SIZE - 1));
}

static Glyph *glyph_find(uint64_t key)
{
    int i = hash_slot(key);
    int guard = 0;
    while (g_hash_keys[i] != 0 && guard++ < HASH_SIZE) {
        if (g_hash_keys[i] == key) {
            return &g_glyphs[g_hash_vals[i]];
        }
        i = (i + 1) & (HASH_SIZE - 1);
    }
    return NULL;
}

static void glyph_insert(uint64_t key, int index)
{
    int i = hash_slot(key);
    int guard = 0;
    while (g_hash_keys[i] != 0 && guard++ < HASH_SIZE) {
        if (g_hash_keys[i] == key) {
            g_hash_vals[i] = index;
            return;
        }
        i = (i + 1) & (HASH_SIZE - 1);
    }
    if (guard >= HASH_SIZE) {
        return;
    }
    g_hash_keys[i] = key;
    g_hash_vals[i] = index;
}

static void atlas_reset(void)
{
    g_atlas_x = 1;
    g_atlas_y = 1;
    g_atlas_row = 0;
    g_nglyphs = 0;
    memset(g_hash_keys, 0, sizeof(g_hash_keys));
    memset(g_hash_vals, 0, sizeof(g_hash_vals));
    memset(g_atlas, 0, sizeof(g_atlas));
    if (g_atlas_tex != 0) {
        glBindTexture(GL_TEXTURE_2D, g_atlas_tex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ATLAS_W, ATLAS_H, GL_RED, GL_UNSIGNED_BYTE,
                        g_atlas);
    }
}

/* Rasterise one codepoint into the atlas. Returns NULL when it cannot fit. */
static Glyph *glyph_make(uint32_t cp, int px, int weight, int face)
{
    static const wchar_t empty = 0;
    FontSlot *slot;
    HGDIOBJ prev;
    SIZE sz;
    int len;
    int cw, ch;
    int ax, ay;
    int row;
    int i;
    Glyph *g;
    uint64_t key;
    wchar_t wbuf[4];
    int wlen;
    uint32_t c = cp;

    if (c < 32) {
        c = ' ';
    }
    face = face_for_cp(face, c);
    slot = font_slot(face, px, weight);
    if (slot->font == NULL || g_dc == NULL) {
        return NULL;
    }
    if (c < 0x10000u) {
        wbuf[0] = (wchar_t)c;
        wlen = 1;
    } else {
        uint32_t v = c - 0x10000u;
        wbuf[0] = (wchar_t)(0xD800 + (v >> 10));
        wbuf[1] = (wchar_t)(0xDC00 + (v & 0x3FF));
        wlen = 2;
    }
    (void)empty;

    prev = SelectObject(g_dc, slot->font);
    if (!GetTextExtentPoint32W(g_dc, wbuf, wlen, &sz)) {
        sz.cx = px / 2;
        sz.cy = (LONG)slot->m.cell_h;
    }
    /* GetTextExtentPoint32W already includes the inter-character gap. */
    len = sz.cx > 0 ? (int)sz.cx : 1;
    cw = len + 6;
    ch = (int)slot->m.cell_h + 6;
    if (cw > kDibSize || ch > kDibSize || cw < 1 || ch < 1) {
        SelectObject(g_dc, prev);
        return NULL;
    }

    if (g_atlas_x + cw + 1 >= ATLAS_W) {
        g_atlas_x = 1;
        g_atlas_y += g_atlas_row + 1;
        g_atlas_row = 0;
    }
    if (g_atlas_y + ch + 1 >= ATLAS_H) {
        mc_logf("text: atlas full (%d glyphs), resetting", g_nglyphs);
        atlas_reset();
    }
    ax = g_atlas_x;
    ay = g_atlas_y;
    g_atlas_x += cw + 1;
    if (ch > g_atlas_row) {
        g_atlas_row = ch;
    }

    /* Clear the cell, then draw white-on-black so red == coverage. */
    for (row = 0; row < ch; ++row) {
        memset(g_dib_bits + ((size_t)row * kDibSize) * 4, 0, (size_t)cw * 4);
    }
    TextOutW(g_dc, 3, 3, wbuf, wlen);
    SelectObject(g_dc, prev);

    if (g_nglyphs >= GLYPH_MAX) {
        return NULL;
    }
    g = &g_glyphs[g_nglyphs];
    memset(g, 0, sizeof(*g));
    g->cp = c;
    g->adv = (float)len;
    g->w = cw;
    g->h = ch;
    g->ox = 3;
    g->oy = 3 + (int)slot->m.ascent;
    g->u0 = (float)ax / (float)ATLAS_W;
    g->v0 = (float)ay / (float)ATLAS_H;
    g->u1 = (float)(ax + cw) / (float)ATLAS_W;
    g->v1 = (float)(ay + ch) / (float)ATLAS_H;

    /* Copy red channel into the atlas. */
    for (row = 0; row < ch; ++row) {
        const unsigned char *src = g_dib_bits + ((size_t)row * kDibSize) * 4;
        unsigned char *dst = g_atlas + (size_t)(ay + row) * ATLAS_W + ax;
        for (i = 0; i < cw; ++i) {
            dst[i] = src[i * 4 + 2];
        }
    }

    if (g_atlas_tex != 0) {
        glBindTexture(GL_TEXTURE_2D, g_atlas_tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, ATLAS_W);
        glTexSubImage2D(GL_TEXTURE_2D, 0, ax, ay, cw, ch, GL_RED, GL_UNSIGNED_BYTE,
                        g_atlas + (size_t)ay * ATLAS_W + ax);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    }

    key = glyph_key(c, px, weight, face);
    glyph_insert(key, g_nglyphs);
    ++g_nglyphs;
    return g;
}

static Glyph *glyph_get(uint32_t cp, int px, int weight, int face)
{
    int f = face_for_cp(face, cp);
    uint64_t key = glyph_key(cp, px, weight, f);
    Glyph *g = glyph_find(key);
    if (g != NULL) {
        return g;
    }
    return glyph_make(cp, px, weight, f);
}

/* --------------------------------------------------------------------- API */

bool text_init(void)
{
    BITMAPINFO bi;
    LOGFONTW probe;

    g_brand_ok = font_family_exists(L"Bahnschrift");
    g_cjk_ok = font_family_exists(L"Microsoft YaHei UI");
    g_roboto_ok = font_family_exists(L"Roboto");

    g_dc = CreateCompatibleDC(NULL);
    if (g_dc == NULL) {
        mc_logf("text: CreateCompatibleDC failed");
        return false;
    }
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = kDibSize;
    bi.bmiHeader.biHeight = -kDibSize; /* top-down */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    g_dib = CreateDIBSection(g_dc, &bi, DIB_RGB_COLORS, (void **)&g_dib_bits, NULL, 0);
    if (g_dib == NULL || g_dib_bits == NULL) {
        mc_logf("text: CreateDIBSection failed");
        return false;
    }
    g_old_bmp = SelectObject(g_dc, g_dib);
    SetBkMode(g_dc, TRANSPARENT);
    SetTextColor(g_dc, RGB(255, 255, 255));
    SetBkColor(g_dc, RGB(0, 0, 0));

    memset(&probe, 0, sizeof(probe));
    (void)probe;

    glGenTextures(1, &g_atlas_tex);
    glBindTexture(GL_TEXTURE_2D, g_atlas_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, ATLAS_W, ATLAS_H, 0, GL_RED, GL_UNSIGNED_BYTE, NULL);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

void text_shutdown(void)
{
    if (g_atlas_tex != 0) {
        glDeleteTextures(1, &g_atlas_tex);
        g_atlas_tex = 0;
    }
    if (g_dc != NULL) {
        if (g_old_bmp != NULL) {
            SelectObject(g_dc, g_old_bmp);
        }
        DeleteDC(g_dc);
        g_dc = NULL;
    }
    if (g_dib != NULL) {
        DeleteObject(g_dib);
        g_dib = NULL;
    }
}

GLuint text_atlas_tex(void)
{
    return g_atlas_tex;
}

const TextMetrics *text_metrics(float px, int weight, int face)
{
    FontSlot *slot = font_slot(face, (int)(px + 0.5f), weight);
    return &slot->m;
}

float text_measure(const char *utf8, float px, int weight, int face, float tracking_px)
{
    const unsigned char *p = (const unsigned char *)utf8;
    float w = 0.0f;
    int count = 0;

    if (utf8 == NULL) {
        return 0.0f;
    }
    while (*p) {
        uint32_t cp;
        int n = utf8_decode(p, &cp);
        Glyph *g;
        if (n <= 0) {
            break;
        }
        if (cp == '\n') {
            break;
        }
        if (cp < 32) {
            p += n;
            continue;
        }
        g = glyph_get(cp, (int)(px + 0.5f), weight, face);
        if (g != NULL) {
            w += g->adv;
        } else {
            w += px * 0.5f;
        }
        count++;
        p += n;
    }
    if (tracking_px != 0.0f && count > 1) {
        w += tracking_px * (float)(count - 1);
    }
    return w;
}

float text_run(float x, float baseline, const char *utf8, float px, int weight, int face,
               float tracking_px, Color color, TextGlyphSink sink, void *ud)
{
    const unsigned char *p = (const unsigned char *)utf8;
    float pen = x;
    int prev_any = 0;

    if (utf8 == NULL) {
        return 0.0f;
    }
    while (*p) {
        uint32_t cp;
        int n = utf8_decode(p, &cp);
        Glyph *g;
        if (n <= 0) {
            break;
        }
        if (cp == '\n') {
            break;
        }
        if (cp < 32) {
            p += n;
            continue;
        }
        if (prev_any) {
            pen += tracking_px;
        }
        g = glyph_get(cp, (int)(px + 0.5f), weight, face);
        if (g != NULL) {
            if (sink != NULL && g->w > 0 && g->h > 0) {
                sink(ud, pen - (float)g->ox, baseline - (float)g->oy, (float)g->w, (float)g->h,
                     g->u0, g->v0, g->u1, g->v1, color);
            }
            pen += g->adv;
        } else {
            pen += px * 0.5f;
        }
        prev_any = 1;
        p += n;
    }
    return pen - x;
}
