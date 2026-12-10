#include "gameassets.h"

#include "blocktable.h"
#include "entityvisual.h"
#include "itemdb.h"
#include "json.h"
#include "log.h"
#include "mczip.h"
#include "os.h"
#include "texture.h"

#include <shellapi.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define PACK_MAGIC "MCTX"
#define ASSET_CACHE_VERSION 5  /* celestial sun texture */
#define README_TEXT                                                                            \
    "Minecraft C 资源文件夹\r\n"                                                              \
    "======================\r\n\r\n"                                                          \
    "本软件不内置任何 Mojang 贴图或模型，以规避版权风险。\r\n"                                \
    "请把你自己的《我的世界》Java 版客户端 jar（版本 26.2，兼容 26.3）放进本文件夹，\r\n"     \
    "然后在启动界面里输入 jar 文件名（例如 26.2.jar），点“读取资源”。\r\n\r\n"              \
    "读取完成后会生成：\r\n"                                                                  \
    "  方块模型\\   models/block 下的全部模型 + 贴图索引.txt\r\n"                            \
    "  物品模型\\   items/ 与 models/item 下的全部模型 + 贴图索引.txt\r\n"                    \
    "  实体模型\\   运行 build.bat entity 生成 .mcm（需要 JDK）\r\n"                   \
    "  音效\\       （占位，暂未实现）\r\n\r\n"                                               \
    "textures.pack 是从你的 jar 里解出来的贴图缓存，只存在本机，不会上传或分发。\r\n"          \
    "删除该文件后下次启动会重新从 jar 读取。\r\n"

typedef struct {
    char **v;
    int n;
    int cap;
} StrList;

static const char *FOLDER_BLOCK = "方块模型";
static const char *FOLDER_ITEM = "物品模型";
static const char *FOLDER_ENTITY = "实体模型";
static const char *FOLDER_SOUND = "音效";

/* ------------------------------------------------------------------ paths --- */

static bool utf8_to_wide(const char *s, WCHAR *out, int cap)
{
    return s != NULL && MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap) > 0;
}

static void wide_to_utf8(const WCHAR *w, char *out, size_t cap)
{
    if (WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL) <= 0) {
        if (cap > 0) {
            out[0] = 0;
        }
    }
}

static void mkdir_utf8(const char *path)
{
    WCHAR wide[1024];
    if (utf8_to_wide(path, wide, 1024)) {
        CreateDirectoryW(wide, NULL);
    }
}

static bool file_exists_utf8(const char *path)
{
    WCHAR wide[1024];
    DWORD attr;
    if (!utf8_to_wide(path, wide, 1024)) {
        return false;
    }
    attr = GetFileAttributesW(wide);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

/* Like fopen but the path is UTF-8 (the output folders have Chinese names). */
static FILE *fopen_utf8(const char *path, const wchar_t *mode)
{
    WCHAR wide[1024];
    if (!utf8_to_wide(path, wide, 1024)) {
        return NULL;
    }
    return _wfopen(wide, mode);
}

static void path_join(char *out, size_t cap, const char *a, const char *b)
{
    size_t n;
    if (a == NULL) {
        a = "";
    }
    if (b == NULL) {
        b = "";
    }
    if (b[0] == 0) {
        _snprintf(out, cap, "%s", a);
    } else if (strchr(b, ':') != NULL || strchr(b, '\\') != NULL || strchr(b, '/') != NULL) {
        _snprintf(out, cap, "%s", b);
    } else {
        _snprintf(out, cap, "%s\\%s", a, b);
    }
    out[cap - 1] = 0;
    n = strlen(out);
    while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) {
        out[--n] = 0;
    }
}

static bool read_file(const char *path, unsigned char **out, size_t *len)
{
    FILE *fp;
    WCHAR wide[1024];
    long size;
    unsigned char *buf;
    *out = NULL;
    *len = 0;
    if (!utf8_to_wide(path, wide, 1024)) {
        return false;
    }
    fp = _wfopen(wide, L"rb");
    if (fp == NULL) {
        return false;
    }
    fseek(fp, 0, SEEK_END);
    size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (size < 0) {
        fclose(fp);
        return false;
    }
    buf = (unsigned char *)malloc((size_t)size + 1);
    if (buf == NULL || fread(buf, 1, (size_t)size, fp) != (size_t)size) {
        free(buf);
        fclose(fp);
        return false;
    }
    fclose(fp);
    buf[size] = 0;
    *out = buf;
    *len = (size_t)size;
    return true;
}

static bool write_file(const char *path, const void *data, size_t len)
{
    FILE *fp;
    WCHAR wide[1024];
    if (!utf8_to_wide(path, wide, 1024)) {
        return false;
    }
    fp = _wfopen(wide, L"wb");
    if (fp == NULL) {
        return false;
    }
    if (len > 0 && fwrite(data, 1, len, fp) != len) {
        fclose(fp);
        return false;
    }
    fclose(fp);
    return true;
}

static bool get_file_info(const char *path, unsigned long long *size, unsigned long long *mtime)
{
    WCHAR wide[1024];
    WIN32_FILE_ATTRIBUTE_DATA fd;
    if (!utf8_to_wide(path, wide, 1024) || !GetFileAttributesExW(wide, GetFileExInfoStandard, &fd)) {
        return false;
    }
    if (size != NULL) {
        *size = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
    }
    if (mtime != NULL) {
        *mtime = ((unsigned long long)fd.ftLastWriteTime.dwHighDateTime << 32) |
                 fd.ftLastWriteTime.dwLowDateTime;
    }
    return true;
}

/* ------------------------------------------------------------------ lists --- */

static int list_add(StrList *l, const char *s)
{
    int i;
    if (s == NULL || s[0] == 0) {
        return -1;
    }
    for (i = 0; i < l->n; ++i) {
        if (strcmp(l->v[i], s) == 0) {
            return i;
        }
    }
    if (l->n == l->cap) {
        int cap = l->cap == 0 ? 64 : l->cap * 2;
        char **v = (char **)realloc(l->v, (size_t)cap * sizeof(char *));
        if (v == NULL) {
            return -1;
        }
        l->v = v;
        l->cap = cap;
    }
    l->v[l->n] = (char *)malloc(strlen(s) + 1);
    if (l->v[l->n] == NULL) {
        return -1;
    }
    strcpy(l->v[l->n], s);
    return l->n++;
}

static void list_free(StrList *l)
{
    int i;
    for (i = 0; i < l->n; ++i) {
        free(l->v[i]);
    }
    free(l->v);
    memset(l, 0, sizeof(*l));
}

static void canonical_texture(const char *in, char *out, size_t cap)
{
    const char *s = in != NULL ? in : "";
    if (strncmp(s, "minecraft:", 10) == 0) {
        s += 10;
    }
    if (strncmp(s, "item/", 5) == 0 || strncmp(s, "block/", 6) == 0) {
        _snprintf(out, cap, "%s", s);
    } else if (strstr(s, "/") != NULL) {
        _snprintf(out, cap, "%s", s); /* already a namespaced-ish path */
    } else {
        _snprintf(out, cap, "block/%s", s);
    }
    out[cap - 1] = 0;
    if (strlen(out) < 4 || strcmp(out + strlen(out) - 4, ".png") != 0) {
        size_t n = strlen(out);
        if (n + 5 < cap) {
            memcpy(out + n, ".png", 5);
        }
    }
}

static const char *path_base(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash != NULL ? slash + 1 : path;
}

/* ------------------------------------------------------------------- json --- */

/* Finds `"key"` and returns the string value that follows the colon. */
static bool json_key_string(const char *json, const char *key, int start, char *out, size_t cap,
                            int *end_pos)
{
    char pat[64];
    const char *p;
    size_t n;
    _snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = json != NULL ? strstr(json + start, pat) : NULL;
    if (p == NULL) {
        return false;
    }
    if (end_pos != NULL) {
        *end_pos = (int)(p - json) + (int)strlen(pat);
    }
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        ++p;
    }
    if (*p != ':') {
        return false;
    }
    ++p;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        ++p;
    }
    if (*p != '"') {
        return false;
    }
    ++p;
    n = 0;
    while (*p != 0 && *p != '"' && n + 1 < cap) {
        out[n++] = *p++;
    }
    out[n] = 0;
    if (end_pos != NULL) {
        *end_pos = (int)(p - json);
    }
    return n > 0;
}

/* First namespaced value inside the "textures" object. Parents also contain
 * namespaced ids (model paths), so scanning the whole file can pick the wrong
 * thing; the textures object is what actually names a texture. */
static bool json_texture_value(const char *json, char *out, size_t cap)
{
    const char *p;
    if (json == NULL) {
        return false;
    }
    p = strstr(json, "\"textures\"");
    if (p == NULL) {
        return false;
    }
    p = strchr(p, '{');
    if (p == NULL) {
        return false;
    }
    ++p;
    while (*p != 0 && *p != '}') {
        const char *k = strchr(p, '"');
        const char *ke;
        const char *colon;
        const char *v;
        const char *ve;
        if (k == NULL) {
            break;
        }
        ke = strchr(k + 1, '"');
        if (ke == NULL) {
            break;
        }
        colon = strchr(ke, ':');
        if (colon == NULL) {
            break;
        }
        v = strchr(colon, '"');
        if (v == NULL) {
            break;
        }
        ++v;
        ve = strchr(v, '"');
        if (ve == NULL) {
            break;
        }
        if (strncmp(v, "minecraft:", 10) == 0) {
            size_t n = (size_t)(ve - v);
            if (n >= cap) {
                n = cap - 1;
            }
            memcpy(out, v, n);
            out[n] = 0;
            return true;
        }
        p = ve + 1;
    }
    return false;
}

/* Last "minecraft:block/..." or "minecraft:item/..." string in the file: for a
 * block model that is one of its textures (the parent comes first). */
static bool json_last_asset(const char *json, char *out, size_t cap)
{
    const char *p = json;
    const char *best = NULL;
    size_t best_len = 0;
    while (p != NULL && *p != 0) {
        const char *b = strstr(p, "minecraft:block/");
        const char *i = strstr(p, "minecraft:item/");
        const char *s = b;
        if (s == NULL || (i != NULL && i < s)) {
            s = i;
        }
        if (s == NULL) {
            break;
        }
        best = s;
        {
            const char *e = s;
            while (*e != 0 && *e != '"' && *e != ',' && *e != '}') {
                ++e;
            }
            best_len = (size_t)(e - s);
        }
        p = s + 1;
    }
    if (best == NULL) {
        return false;
    }
    {
        size_t n = best_len < cap - 1 ? best_len : cap - 1;
        memcpy(out, best, n);
        out[n] = 0;
    }
    return true;
}

/* --------------------------------------------------------------- version --- */

static bool version_allowed(const char *v)
{
    return v != NULL && (strcmp(v, "26.2") == 0 || strcmp(v, "26.3") == 0);
}

/* ------------------------------------------------------------------ cache --- */

typedef struct {
    char version[32];
    int packver;
    int protocol;
    unsigned long long size;
    unsigned long long mtime;
    int blocks;
    int items;
    int block_models;
} AssetCache;

static void cache_path(const AssetGate *g, char *out, size_t cap)
{
    _snprintf(out, cap, "%s\\assets.cache", g->dir);
    out[cap - 1] = 0;
}

static bool cache_read(const AssetGate *g, AssetCache *c)
{
    char path[700];
    unsigned char *buf = NULL;
    size_t len = 0;
    char *save = NULL;
    char *line;
    memset(c, 0, sizeof(*c));
    cache_path(g, path, sizeof(path));
    if (!read_file(path, &buf, &len)) {
        return false;
    }
    line = strtok_s((char *)buf, "\r\n", &save);
    while (line != NULL) {
        if (strncmp(line, "version=", 8) == 0) {
            _snprintf(c->version, sizeof(c->version), "%s", line + 8);
        } else if (strncmp(line, "packver=", 8) == 0) {
            c->packver = atoi(line + 8);
        } else if (strncmp(line, "protocol=", 9) == 0) {
            c->protocol = atoi(line + 9);
        } else if (strncmp(line, "size=", 5) == 0) {
            c->size = _strtoui64(line + 5, NULL, 10);
        } else if (strncmp(line, "mtime=", 6) == 0) {
            c->mtime = _strtoui64(line + 6, NULL, 10);
        } else if (strncmp(line, "blocks=", 7) == 0) {
            c->blocks = atoi(line + 7);
        } else if (strncmp(line, "items=", 6) == 0) {
            c->items = atoi(line + 6);
        } else if (strncmp(line, "block_models=", 13) == 0) {
            c->block_models = atoi(line + 13);
        }
        line = strtok_s(NULL, "\r\n", &save);
    }
    free(buf);
    return c->version[0] != 0;
}

static void cache_write(const AssetGate *g, unsigned long long size, unsigned long long mtime)
{
    char path[700];
    char text[512];
    _snprintf(text, sizeof(text),
              "version=%s\npackver=%d\nprotocol=%d\nsize=%llu\nmtime=%llu\nblocks=%d\n"
              "items=%d\nblock_models=%d\n",
              g->version, ASSET_CACHE_VERSION, g->protocol, size, mtime, g->block_textures,
              g->item_textures, g->block_models);
    cache_path(g, path, sizeof(path));
    write_file(path, text, strlen(text));
}

static bool cache_valid(AssetGate *g)
{
    AssetCache c;
    unsigned long long size = 0;
    unsigned long long mtime = 0;
    char pack[700];
    char idx1[700];
    char idx2[700];

    if (!cache_read(g, &c) || !version_allowed(c.version) ||
        c.packver != ASSET_CACHE_VERSION) {
        return false;
    }
    if (!get_file_info(g->jar, &size, &mtime) || size != c.size || mtime != c.mtime) {
        return false;
    }
    _snprintf(pack, sizeof(pack), "%s\\textures.pack", g->dir);
    _snprintf(idx1, sizeof(idx1), "%s\\%s\\贴图索引.txt", g->dir, FOLDER_BLOCK);
    _snprintf(idx2, sizeof(idx2), "%s\\%s\\贴图索引.txt", g->dir, FOLDER_ITEM);
    if (!file_exists_utf8(pack) || !file_exists_utf8(idx1) || !file_exists_utf8(idx2)) {
        return false;
    }
    _snprintf(g->version, sizeof(g->version), "%s", c.version);
    _snprintf(g->pack_path, sizeof(g->pack_path), "%s", pack);
    g->protocol = c.protocol;
    g->block_textures = c.blocks;
    g->item_textures = c.items;
    g->block_models = c.block_models;
    return true;
}

/* ------------------------------------------------------------- extraction --- */

static void set_status(AssetGate *g, const char *fmt, ...)
{
    char buf[192];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    _snprintf(g->status, sizeof(g->status), "%s", buf);
    g->status[sizeof(g->status) - 1] = 0;
}

static void fail(AssetGate *g, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    _snprintf(g->error, sizeof(g->error), "%s", buf);
    g->error[sizeof(g->error) - 1] = 0;
    g->status[0] = 0;
    InterlockedExchange((volatile LONG *)&g->phase, ASSET_FAILED);
    mc_logf("assets: FAILED %s", buf);
}

static void bump(AssetGate *g)
{
    InterlockedIncrement(&g->progress);
}

static void build_pack(AssetGate *g, McZip *z, StrList *names)
{
    char tmp[700];
    char final_path[700];
    FILE *fp;
    WCHAR wide[1024];
    unsigned int count = 0;
    unsigned long zero = 0;
    int i;

    _snprintf(tmp, sizeof(tmp), "%s\\textures.pack.tmp", g->dir);
    _snprintf(final_path, sizeof(final_path), "%s\\textures.pack", g->dir);
    if (!utf8_to_wide(tmp, wide, 1024)) {
        fail(g, "无法创建贴图缓存路径");
        return;
    }
    fp = _wfopen(wide, L"wb");
    if (fp == NULL) {
        fail(g, "无法写入 textures.pack（文件夹只读？）");
        return;
    }
    fwrite(PACK_MAGIC, 1, 4, fp);
    fwrite(&zero, 1, 4, fp);
    for (i = 0; i < names->n; ++i) {
        char entry[512];
        char tex[400];
        const char *name = names->v[i];
        int zi;
        unsigned char *png = NULL;
        size_t png_len = 0;
        int w = 0;
        int h = 0;
        unsigned char *px = NULL;
        unsigned short nlen;
        unsigned short ww;
        unsigned short hh;
        size_t bytes;

        if (strncmp(name, "block/", 6) == 0) {
            _snprintf(entry, sizeof(entry), "assets/minecraft/textures/%s", name);
        } else if (strncmp(name, "item/", 5) == 0) {
            _snprintf(entry, sizeof(entry), "assets/minecraft/textures/%s", name);
        } else if (strncmp(name, "entity/", 7) == 0) {
            _snprintf(entry, sizeof(entry), "assets/minecraft/textures/%s", name);
        } else if (strncmp(name, "environment/", 12) == 0) {
            _snprintf(entry, sizeof(entry), "assets/minecraft/textures/%s", name);
        } else {
            _snprintf(tex, sizeof(tex), "block/%s", name);
            _snprintf(entry, sizeof(entry), "assets/minecraft/textures/%s", tex);
        }
        entry[sizeof(entry) - 1] = 0;
        zi = mczip_find(z, entry);
        if (zi < 0) {
            bump(g);
            continue;
        }
        if (!mczip_read(z, zi, &png, &png_len)) {
            bump(g);
            continue;
        }
        if (!tex_decode_rgba_mem(png, png_len, &w, &h, &px)) {
            free(png);
            bump(g);
            continue;
        }
        free(png);
        nlen = (unsigned short)strlen(name);
        ww = (unsigned short)(w > 0 ? w : 1);
        hh = (unsigned short)(h > 0 ? h : 1);
        bytes = (size_t)ww * hh * 4;
        if (fwrite(&nlen, 2, 1, fp) != 1 || fwrite(name, 1, nlen, fp) != nlen ||
            fwrite(&ww, 2, 1, fp) != 1 || fwrite(&hh, 2, 1, fp) != 1 ||
            fwrite(px, 1, bytes, fp) != bytes) {
            free(px);
            fclose(fp);
            fail(g, "写入 textures.pack 失败（磁盘空间不足？）");
            return;
        }
        free(px);
        count++;
        if ((count % 24) == 0) {
            set_status(g, "解压贴图 %u / %d", count, names->n);
        }
        bump(g);
    }
    if (fseek(fp, 4, SEEK_SET) != 0 || fwrite(&count, 4, 1, fp) != 1) {
        fclose(fp);
        fail(g, "贴图缓存收尾失败");
        return;
    }
    fclose(fp);
    {
        WCHAR wtmp[1024];
        WCHAR wfin[1024];
        if (utf8_to_wide(tmp, wtmp, 1024) && utf8_to_wide(final_path, wfin, 1024)) {
            DeleteFileW(wfin);
            MoveFileW(wtmp, wfin);
        }
    }
    g->block_textures = (int)count;
    mc_logf("assets: textures.pack %u entries", count);
}

static void collect_texture_names(StrList *names)
{
    int i;
    for (i = 0; i < MC_TEX_COUNT; ++i) {
        char canon[300];
        canonical_texture(MC_TEX_LAYERS[i].file, canon, sizeof(canon));
        list_add(names, canon);
    }
    /* Entity skins are variable-sized, so they stay individual GL_TEXTURE_2D
     * objects; the pack just carries their pixels like every other texture. */
    list_add(names, "environment/celestial/sun.png");
    for (i = 0; i < MC_ENTITY_VISUAL_COUNT; ++i) {
        const McEntityVisual *v = &MC_ENTITY_VISUALS[i];
        if (v->texture != NULL) {
            list_add(names, v->texture);
        }
        if (v->baby_texture != NULL) {
            list_add(names, v->baby_texture);
        }
        if (v->overlay_texture != NULL) {
            list_add(names, v->overlay_texture);
        }
    }
}

/* Reads models/item/<name>.json (or models/block/<name>.json) and returns the
 * first layer0 / texture it can find. */
static bool model_texture(McZip *z, const char *model_path, char *out, size_t cap)
{
    int mi = mczip_find(z, model_path);
    char *text;
    char v[300];
    bool got = false;
    if (mi < 0) {
        return false;
    }
    text = mczip_read_text(z, mi);
    if (text == NULL) {
        return false;
    }
    if (json_key_string(text, "layer0", 0, v, sizeof(v), NULL)) {
        canonical_texture(v, out, cap);
        got = true;
    } else if (json_texture_value(text, v, sizeof(v))) {
        canonical_texture(v, out, cap);
        got = true;
    } else if (json_last_asset(text, v, sizeof(v))) {
        canonical_texture(v, out, cap);
        got = true;
    }
    free(text);
    return got;
}

static bool texture_exists(McZip *z, const char *canon)
{
    char entry[512];
    _snprintf(entry, sizeof(entry), "assets/minecraft/textures/%s", canon);
    entry[sizeof(entry) - 1] = 0;
    return mczip_find(z, entry) >= 0;
}

/* Resolves the icon texture for one item id (file name under items/). */
static bool resolve_item(McZip *z, const char *id, const char *def_json, char *out, size_t cap)
{
    char model[300];
    int pos = 0;
    bool have_model = false;

    out[0] = 0;
    /* items/<id>.json: {"model": {"type": ..., "model": "minecraft:item/x"}}.
     * The outer key's value is an object, so keep scanning after a miss. */
    for (;;) {
        int before = pos;
        bool is_string = json_key_string(def_json, "model", pos, model, sizeof(model), &pos);
        if (!is_string) {
            if (pos <= before) {
                break;
            }
            continue;
        }
        if (strncmp(model, "minecraft:", 10) == 0 && strchr(model, '/') != NULL &&
            strcmp(model, "minecraft:model") != 0) {
            have_model = true;
            break;
        }
        if (pos <= before) {
            break;
        }
    }    if (have_model) {
        const char *m = model + 10;
        char path[512];
        char got[300];
        if (strncmp(m, "item/", 5) == 0) {
            _snprintf(path, sizeof(path), "assets/minecraft/models/item/%s.json", m + 5);
            path[sizeof(path) - 1] = 0;
            if (model_texture(z, path, got, sizeof(got)) && texture_exists(z, got)) {
                _snprintf(out, cap, "%s", got);
                return true;
            }
        } else if (strncmp(m, "block/", 6) == 0) {
            _snprintf(path, sizeof(path), "assets/minecraft/models/block/%s.json", m + 6);
            path[sizeof(path) - 1] = 0;
            if (model_texture(z, path, got, sizeof(got)) && texture_exists(z, got)) {
                _snprintf(out, cap, "%s", got);
                return true;
            }
        }
    }
    {
        char cand[300];
        char entry[512];
        _snprintf(cand, sizeof(cand), "item/%s.png", id);
        _snprintf(entry, sizeof(entry), "assets/minecraft/textures/%s", cand);
        if (mczip_find(z, entry) >= 0) {
            _snprintf(out, cap, "%s", cand);
            return true;
        }
        _snprintf(cand, sizeof(cand), "block/%s.png", id);
        _snprintf(entry, sizeof(entry), "assets/minecraft/textures/%s", cand);
        if (mczip_find(z, entry) >= 0) {
            _snprintf(out, cap, "%s", cand);
            return true;
        }
    }
    return false;
}

/* The vanilla jar ships en_us.json; pull "item.minecraft.x"/"block.minecraft.x"
 * display names out of it so server inventory tooltips are readable. */
static void emit_lang_entries(const char *lang, const char *prefix, FILE *out)
{
    char pat[64];
    const char *p = lang;
    _snprintf(pat, sizeof(pat), "\"%s", prefix);
    pat[sizeof(pat) - 1] = 0;
    while (p != NULL && (p = strstr(p, pat)) != NULL) {
        const char *k = p + 1;
        const char *ke = strchr(k, '"');
        const char *colon;
        const char *v;
        const char *ve;
        if (ke == NULL) {
            break;
        }
        colon = strchr(ke, ':');
        if (colon == NULL) {
            break;
        }
        v = strchr(colon, '"');
        if (v == NULL) {
            break;
        }
        ++v;
        ve = v;
        while (*ve != 0 && *ve != '"') {
            if (*ve == '\\' && ve[1] != 0) {
                ve += 2;
            } else {
                ++ve;
            }
        }
        if (*ve == '"' && ke > k + (int)strlen(prefix)) {
            fwrite(k + strlen(prefix), 1, (size_t)(ke - (k + strlen(prefix))), out);
            fwrite("|", 1, 1, out);
            fwrite(v, 1, (size_t)(ve - v), out);
            fwrite("\n", 1, 1, out);
        }
        p = ve;
    }
}

static void write_name_index(McZip *z, const char *dir)
{
    int li = mczip_find(z, "assets/minecraft/lang/en_us.json");
    char *lang;
    FILE *out;
    char path[700];
    if (li < 0) {
        return;
    }
    lang = mczip_read_text(z, li);
    if (lang == NULL) {
        return;
    }
    _snprintf(path, sizeof(path), "%s\\名称索引.txt", dir);
    path[sizeof(path) - 1] = 0;
    out = fopen_utf8(path, L"wb");
    if (out != NULL) {
        emit_lang_entries(lang, "item.minecraft.", out);
        emit_lang_entries(lang, "block.minecraft.", out);
        fclose(out);
    }
    free(lang);
}

static void extract_all(AssetGate *g, McZip *z, StrList *names)
{
    char out_block[700];
    char out_item[700];
    char out_item_models[700];
    char out_item_defs[700];
    char block_index_path[700];
    char item_index_path[700];
    FILE *block_index = NULL;
    FILE *item_index = NULL;
    int i;

    _snprintf(out_block, sizeof(out_block), "%s\\%s", g->dir, FOLDER_BLOCK);
    _snprintf(out_item, sizeof(out_item), "%s\\%s", g->dir, FOLDER_ITEM);
    _snprintf(out_item_models, sizeof(out_item_models), "%s\\%s\\models", g->dir, FOLDER_ITEM);
    _snprintf(out_item_defs, sizeof(out_item_defs), "%s\\%s\\items", g->dir, FOLDER_ITEM);
    _snprintf(block_index_path, sizeof(block_index_path), "%s\\贴图索引.txt", out_block);
    _snprintf(item_index_path, sizeof(item_index_path), "%s\\贴图索引.txt", out_item);
    block_index_path[sizeof(block_index_path) - 1] = 0;
    item_index_path[sizeof(item_index_path) - 1] = 0;

    mkdir_utf8(out_block);
    mkdir_utf8(out_item);
    mkdir_utf8(out_item_models);
    mkdir_utf8(out_item_defs);

    block_index = fopen_utf8(block_index_path, L"wb");
    item_index = fopen_utf8(item_index_path, L"wb");
    if (block_index == NULL || item_index == NULL) {
        if (block_index != NULL) {
            fclose(block_index);
        }
        if (item_index != NULL) {
            fclose(item_index);
        }
        fail(g, "无法写入模型索引（路径含中文但系统不支持？）");
        return;
    }

    /* 1. copy every block model and remember one representative texture */
    for (i = 0; i < mczip_count(z); ++i) {
        const char *n = mczip_name(z, i);
        const char *prefix = "assets/minecraft/models/block/";
        size_t plen = strlen(prefix);
        if (strncmp(n, prefix, plen) != 0 || strstr(n, ".json") == NULL) {
            continue;
        }
        {
            const char *base = n + plen;
            const char *file = path_base(base);
            char path[700];
            char *text;
            int zi = i;
            _snprintf(path, sizeof(path), "%s\\%s", out_block, file);
            path[sizeof(path) - 1] = 0;
            text = mczip_read_text(z, zi);
            if (text != NULL) {
                char tex[300];
                write_file(path, text, strlen(text));
                if (json_texture_value(text, tex, sizeof(tex)) ||
                    json_last_asset(text, tex, sizeof(tex))) {
                    char canon[300];
                    canonical_texture(tex, canon, sizeof(canon));
                    fprintf(block_index, "%s|%s\n", base, canon);
                }
                free(text);
            }
            g->block_models++;
            bump(g);
        }
    }

    /* 2. copy models/item and items/, build the item icon index */
    for (i = 0; i < mczip_count(z); ++i) {
        const char *n = mczip_name(z, i);
        const char *mp = "assets/minecraft/models/item/";
        const char *ip = "assets/minecraft/items/";
        size_t mplen = strlen(mp);
        size_t iplen = strlen(ip);
        if (strncmp(n, mp, mplen) == 0 && strstr(n, ".json") != NULL) {
            const char *base = n + mplen;
            const char *file = path_base(base);
            char path[700];
            unsigned char *data = NULL;
            size_t len = 0;
            _snprintf(path, sizeof(path), "%s\\%s", out_item_models, file);
            path[sizeof(path) - 1] = 0;
            if (mczip_read(z, i, &data, &len)) {
                write_file(path, data, len);
                free(data);
            }
            if (strstr(base, "in_hand") != NULL) {
                g->hand_models++;
            }
            g->item_models++;
            bump(g);
        } else if (strncmp(n, ip, iplen) == 0 && strstr(n, ".json") != NULL) {
            const char *base = n + iplen;
            const char *file = path_base(base);
            char path[700];
            char *text = mczip_read_text(z, i);
            if (text != NULL) {
                char id[120];
                size_t ln = strlen(file);
                char tex[300];
                _snprintf(path, sizeof(path), "%s\\%s", out_item_defs, file);
                path[sizeof(path) - 1] = 0;
                write_file(path, text, strlen(text));
                if (ln > 5 && strcmp(file + ln - 5, ".json") == 0) {
                    ln -= 5;
                }
                if (ln >= sizeof(id)) {
                    ln = sizeof(id) - 1;
                }
                memcpy(id, file, ln);
                id[ln] = 0;
                if (resolve_item(z, id, text, tex, sizeof(tex))) {
                    char canon[300];
                    canonical_texture(tex, canon, sizeof(canon));
                    fprintf(item_index, "%s|%s\n", id, canon);
                    list_add(names, canon);
                    g->item_textures++;
                } else {
                    fprintf(item_index, "%s|\n", id);
                }
                free(text);
            }
            bump(g);
        }
    }

    fclose(block_index);
    fclose(item_index);
    write_name_index(z, out_item);
    g->block_textures = MC_TEX_COUNT;
}

/* --------------------------------------------------------------- worker ---- */

static DWORD WINAPI load_worker(LPVOID param)
{
    AssetGate *g = (AssetGate *)param;
    McZip *z;
    int vi;
    char *version_json;
    char version[32];
    double protocol = 0;
    unsigned long long size = 0;
    unsigned long long mtime = 0;
    StrList names;
    char pack_path[700];
    char readme[700];

    memset(&names, 0, sizeof(names));
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    set_status(g, "打开 jar…");
    z = mczip_open(g->jar);
    if (z == NULL) {
        fail(g, "打不开这个 jar：%s", g->jar_name);
        CoUninitialize();
        return 0;
    }
    vi = mczip_find(z, "version.json");
    if (vi < 0) {
        mczip_close(z);
        fail(g, "jar 里没有 version.json —— 这不是 Java 版客户端 jar");
        CoUninitialize();
        return 0;
    }
    version_json = mczip_read_text(z, vi);
    if (version_json == NULL || !json_string(version_json, "id", version, sizeof(version))) {
        free(version_json);
        mczip_close(z);
        fail(g, "version.json 读不出 id");
        CoUninitialize();
        return 0;
    }
    free(version_json);
    {
        char *vj = mczip_read_text(z, vi);
        if (vj != NULL) {
            json_number(vj, "protocol_version", &protocol);
            free(vj);
        }
    }
    _snprintf(g->version, sizeof(g->version), "%s", version);
    g->protocol = (int)protocol;
    if (!version_allowed(version)) {
        mczip_close(z);
        fail(g, "版本是 %s，这个客户端锁定 26.2（兼容 26.3）", version);
        CoUninitialize();
        return 0;
    }
    set_status(g, "客户端版本 %s（协议 %d）", version, g->protocol);
    mc_logf("assets: jar %s version %s protocol %d", g->jar_name, version, g->protocol);

    _snprintf(pack_path, sizeof(pack_path), "%s\\textures.pack", g->dir);
    _snprintf(g->pack_path, sizeof(g->pack_path), "%s", pack_path);

    /* make sure the four output folders exist even if a user deleted one */
    {
        char p[700];
        _snprintf(p, sizeof(p), "%s\\%s", g->dir, FOLDER_BLOCK);
        mkdir_utf8(p);
        _snprintf(p, sizeof(p), "%s\\%s", g->dir, FOLDER_ITEM);
        mkdir_utf8(p);
        _snprintf(p, sizeof(p), "%s\\%s", g->dir, FOLDER_ENTITY);
        mkdir_utf8(p);
        _snprintf(p, sizeof(p), "%s\\%s", g->dir, FOLDER_SOUND);
        mkdir_utf8(p);
    }

    collect_texture_names(&names);
    InterlockedExchange(&g->total, names.n + 6000);
    set_status(g, "读取方块模型 / 物品模型…");
    extract_all(g, z, &names);
    if (g->phase == ASSET_FAILED) {
        list_free(&names);
        mczip_close(z);
        CoUninitialize();
        return 0;
    }

    set_status(g, "解压贴图…");
    build_pack(g, z, &names);
    if (g->phase == ASSET_FAILED) {
        list_free(&names);
        mczip_close(z);
        CoUninitialize();
        return 0;
    }

    list_free(&names);
    mczip_close(z);

    if (g->phase == ASSET_FAILED) {
        CoUninitialize();
        return 0;
    }
    if (get_file_info(g->jar, &size, &mtime)) {
        cache_write(g, size, mtime);
    }

    /* a short note inside the folder explains what goes where */
    _snprintf(readme, sizeof(readme), "%s\\README.txt", g->dir);
    if (!file_exists_utf8(readme)) {
        write_file(readme, README_TEXT, strlen(README_TEXT));
    }

    InterlockedExchange(&g->total, 1);
    InterlockedExchange(&g->progress, 1);
    set_status(g, "完成：%d 张方块贴图 · %d 个物品图标 · %d 个方块模型",
               g->block_textures, g->item_textures, g->block_models);
    InterlockedExchange((volatile LONG *)&g->phase, ASSET_OK);
    mc_logf("assets: OK %s (%d block / %d item textures, %d block models, %d hand models)",
            version, g->block_textures, g->item_textures, g->block_models, g->hand_models);
    CoUninitialize();
    return 0;
}

/* ------------------------------------------------------------------- API --- */

void assets_init(AssetGate *g)
{
    memset(g, 0, sizeof(*g));
    _snprintf(g->dir, sizeof(g->dir), "%s\\%s", os_exe_dir(), ASSET_DIR_NAME);
    g->dir[sizeof(g->dir) - 1] = 0;
    g->phase = ASSET_IDLE;
    g->progress = 0;
    g->total = 1;
    mkdir_utf8(g->dir);
    {
        char p[700];
        _snprintf(p, sizeof(p), "%s\\%s", g->dir, FOLDER_BLOCK);
        mkdir_utf8(p);
        _snprintf(p, sizeof(p), "%s\\%s", g->dir, FOLDER_ITEM);
        mkdir_utf8(p);
        _snprintf(p, sizeof(p), "%s\\%s", g->dir, FOLDER_ENTITY);
        mkdir_utf8(p);
        _snprintf(p, sizeof(p), "%s\\%s", g->dir, FOLDER_SOUND);
        mkdir_utf8(p);
        _snprintf(p, sizeof(p), "%s\\README.txt", g->dir);
        if (!file_exists_utf8(p)) {
            write_file(p, README_TEXT, strlen(README_TEXT));
        }
    }
    assets_rescan(g);
    mc_logf("assets: folder %s (%d jar(s))", g->dir, g->found_count);
}

void assets_shutdown(AssetGate *g)
{
    if (g->thread != NULL) {
        WaitForSingleObject(g->thread, 30000);
        CloseHandle(g->thread);
        g->thread = NULL;
    }
    g->applied = false;
}

int assets_rescan(AssetGate *g)
{
    WCHAR wide[1024];
    WCHAR pat[1200];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    g->found_count = 0;
    if (!utf8_to_wide(g->dir, wide, 1024)) {
        return 0;
    }
    _snwprintf(pat, 1200, L"%ls\\*.jar", wide);
    pat[1199] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            continue;
        }
        if (g->found_count < ASSET_MAX_FOUND) {
            wide_to_utf8(fd.cFileName, g->found[g->found_count], sizeof(g->found[0]));
            g->found_count++;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    /* deterministic order */
    {
        int i;
        int j;
        for (i = 1; i < g->found_count; ++i) {
            char tmp[260];
            _snprintf(tmp, sizeof(tmp), "%s", g->found[i]);
            j = i - 1;
            while (j >= 0 && strcmp(g->found[j], tmp) > 0) {
                _snprintf(g->found[j + 1], sizeof(g->found[0]), "%s", g->found[j]);
                --j;
            }
            _snprintf(g->found[j + 1], sizeof(g->found[0]), "%s", tmp);
        }
    }
    return g->found_count;
}

bool assets_start(AssetGate *g, const char *jar_name)
{
    char name[260];
    unsigned long long size = 0;
    unsigned long long mtime = 0;

    if (g->thread != NULL) {
        return false;
    }
    if (g->applied) {
        assets_reset(g);
    }
    name[0] = 0;
    if (jar_name != NULL) {
        _snprintf(name, sizeof(name), "%s", jar_name);
        name[sizeof(name) - 1] = 0;
    }
    /* trim */
    {
        char *s = name;
        size_t n;
        while (*s == ' ' || *s == '\t') {
            ++s;
        }
        memmove(name, s, strlen(s) + 1);
        n = strlen(name);
        while (n > 0 && (name[n - 1] == ' ' || name[n - 1] == '\t')) {
            name[--n] = 0;
        }
    }
    if (name[0] == 0) {
        _snprintf(g->error, sizeof(g->error), "先输入 jar 文件名（或点一下扫描到的文件）");
        g->phase = ASSET_FAILED;
        return false;
    }
    {
        const char *dot = strrchr(name, '.');
        const char *slash = strrchr(name, '\\');
        if (dot == NULL || (slash != NULL && dot < slash)) {
            if (strlen(name) + 5 < sizeof(name)) {
                strcat(name, ".jar");
            }
        }
    }
    _snprintf(g->jar_name, sizeof(g->jar_name), "%s", name);
    path_join(g->jar, sizeof(g->jar), g->dir, name);
    if (!file_exists_utf8(g->jar)) {
        _snprintf(g->error, sizeof(g->error), "找不到文件：%s", g->jar_name);
        g->phase = ASSET_FAILED;
        mc_logf("assets: missing %s", g->jar);
        return false;
    }
    get_file_info(g->jar, &size, &mtime);
    if (cache_valid(g)) {
        g->phase = ASSET_OK;
        g->error[0] = 0;
        _snprintf(g->status, sizeof(g->status), "已缓存：%s（%s）", g->version,
                  g->jar_name);
        mc_logf("assets: cache hit %s", g->jar);
        return true;
    }

    g->phase = ASSET_LOADING;
    g->error[0] = 0;
    g->status[0] = 0;
    g->progress = 0;
    g->total = 1;
    g->block_textures = 0;
    g->item_textures = 0;
    g->block_models = 0;
    g->item_models = 0;
    g->hand_models = 0;
    g->thread = CreateThread(NULL, 0, load_worker, g, 0, NULL);
    if (g->thread == NULL) {
        _snprintf(g->error, sizeof(g->error), "无法创建读取线程");
        g->phase = ASSET_FAILED;
        return false;
    }
    mc_logf("assets: loading %s", g->jar);
    return true;
}

void assets_poll(AssetGate *g)
{
    if (g->thread == NULL) {
        return;
    }
    if (WaitForSingleObject(g->thread, 0) == WAIT_OBJECT_0) {
        CloseHandle(g->thread);
        g->thread = NULL;
    }
}

bool assets_ready(const AssetGate *g)
{
    return g->phase == ASSET_OK;
}

bool assets_apply(AssetGate *g)
{
    char idx[700];
    if (g->applied) {
        return true;
    }
    if (g->pack_path[0] == 0) {
        _snprintf(g->pack_path, sizeof(g->pack_path), "%s\\textures.pack", g->dir);
    }
    if (!tex_pack_load_file(g->pack_path)) {
        _snprintf(g->error, sizeof(g->error), "textures.pack 读不出来，请重新读取 jar");
        g->error[sizeof(g->error) - 1] = 0;
        InterlockedExchange((volatile LONG *)&g->phase, ASSET_FAILED);
        return false;
    }
    _snprintf(idx, sizeof(idx), "%s\\%s", g->dir, FOLDER_ITEM);
    itemdb_init(idx);
    g->applied = true;
    return true;
}

const char *assets_phase_text(const AssetGate *g)
{
    switch (g->phase) {
    case ASSET_IDLE:
        return "等待选择 jar";
    case ASSET_LOADING:
        return "正在读取";
    case ASSET_OK:
        return "资源已就绪";
    case ASSET_FAILED:
        return "读取失败";
    default:
        return "?";
    }
}

bool assets_open_folder(AssetGate *g)
{
    WCHAR wide[1024];
    HINSTANCE r;
    if (!utf8_to_wide(g->dir, wide, 1024)) {
        return false;
    }
    r = ShellExecuteW(NULL, L"open", wide, NULL, NULL, SW_SHOWNORMAL);
    return (INT_PTR)r > 32;
}

void assets_reset(AssetGate *g)
{
    if (g->thread != NULL) {
        WaitForSingleObject(g->thread, 30000);
        CloseHandle(g->thread);
        g->thread = NULL;
    }
    g->phase = ASSET_IDLE;
    g->error[0] = 0;
    g->status[0] = 0;
    g->progress = 0;
    g->total = 1;
    g->applied = false;
    tex_pack_unload();
}
