#include "itemdb.h"

#include "log.h"
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define ITEMDB_MAX 4096
#define ITEMDB_TEX 4096
#define ITEMDB_NAME 4096

typedef struct {
    char id[64];
    char tex[96];
    int layer;
} ItemEntry;

typedef struct {
    char key[64];
    char name[96];
} NameEntry;

static ItemEntry g_item[ITEMDB_MAX];
static int g_items;
static char g_tex[ITEMDB_TEX][96];
static int g_tex_count;
static NameEntry g_name[ITEMDB_NAME];
static int g_names;
static unsigned int g_gl;
static bool g_inited;

static FILE *open_utf8(const char *path)
{
    WCHAR wide[1024];
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1024) <= 0) {
        return NULL;
    }
    return _wfopen(wide, L"rb");
}

static void strip_ns(const char *in, char *out, size_t cap)
{
    const char *s = in != NULL ? in : "";
    if (strncmp(s, "minecraft:", 10) == 0) {
        s += 10;
    }
    _snprintf(out, cap, "%s", s);
    out[cap - 1] = 0;
}

static int tex_index(const char *name)
{
    int i;
    for (i = 0; i < g_tex_count; ++i) {
        if (strcmp(g_tex[i], name) == 0) {
            return i;
        }
    }
    if (name[0] == 0 || g_tex_count >= ITEMDB_TEX) {
        return -1;
    }
    _snprintf(g_tex[g_tex_count], sizeof(g_tex[0]), "%s", name);
    g_tex[g_tex_count][sizeof(g_tex[0]) - 1] = 0;
    return g_tex_count++;
}

static void load_manifest(const char *asset_dir)
{
    char path[700];
    FILE *fp;
    char line[512];
    _snprintf(path, sizeof(path), "%s\\贴图索引.txt", asset_dir);
    path[sizeof(path) - 1] = 0;
    fp = open_utf8(path);
    if (fp == NULL) {
        mc_logf("itemdb: no manifest at %s", path);
        return;
    }
    while (fgets(line, sizeof(line), fp) != NULL && g_items < ITEMDB_MAX) {
        char *bar = strchr(line, '|');
        size_t n;
        if (bar == NULL) {
            continue;
        }
        *bar = 0;
        n = strlen(line);
        while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n')) {
            line[--n] = 0;
        }
        n = strlen(bar + 1);
        while (n > 0 && (bar[1 + n - 1] == '\r' || bar[1 + n - 1] == '\n')) {
            bar[1 + n - 1] = 0;
            --n;
        }
        _snprintf(g_item[g_items].id, sizeof(g_item[g_items].id), "%s", line);
        _snprintf(g_item[g_items].tex, sizeof(g_item[g_items].tex), "%s", bar + 1);
        g_item[g_items].layer = bar[1] != 0 ? tex_index(bar + 1) : -1;
        g_items++;
    }
    fclose(fp);
}

static void load_names(const char *asset_dir)
{
    char path[700];
    FILE *fp;
    char line[512];
    _snprintf(path, sizeof(path), "%s\\名称索引.txt", asset_dir);
    path[sizeof(path) - 1] = 0;
    fp = open_utf8(path);
    if (fp == NULL) {
        return;
    }
    while (fgets(line, sizeof(line), fp) != NULL && g_names < ITEMDB_NAME) {
        char *bar = strchr(line, '|');
        size_t n;
        if (bar == NULL) {
            continue;
        }
        *bar = 0;
        n = strlen(line);
        while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n')) {
            line[--n] = 0;
        }
        _snprintf(g_name[g_names].key, sizeof(g_name[g_names].key), "%s", line);
        _snprintf(g_name[g_names].name, sizeof(g_name[g_names].name), "%s", bar + 1);
        n = strlen(g_name[g_names].name);
        while (n > 0 && (g_name[g_names].name[n - 1] == '\r' ||
                         g_name[g_names].name[n - 1] == '\n')) {
            g_name[g_names].name[--n] = 0;
        }
        g_names++;
    }
    fclose(fp);
}

void itemdb_shutdown(void)
{
    if (g_gl != 0) {
        glDeleteTextures(1, &g_gl);
        g_gl = 0;
    }
    g_items = 0;
    g_tex_count = 0;
    g_names = 0;
    g_inited = false;
}

void itemdb_init(const char *asset_dir)
{
    static const char *names[ITEMDB_TEX];
    int i;
    itemdb_shutdown();
    load_manifest(asset_dir != NULL ? asset_dir : "");
    load_names(asset_dir != NULL ? asset_dir : "");
    g_inited = true;
    if (g_items <= 0) {
        mc_logf("itemdb: empty (asset gate not run?)");
        return;
    }
    for (i = 0; i < g_tex_count; ++i) {
        names[i] = g_tex[i];
    }
    g_gl = tex_array_build_names(names, g_tex_count, NULL);
    mc_logf("itemdb: %d items, %d textures, %d names, gl=%u", g_items, g_tex_count, g_names,
            g_gl);
}

bool itemdb_ready(void)
{
    return g_inited && g_items > 0;
}

int itemdb_count(void)
{
    return g_items;
}

unsigned int itemdb_texture(void)
{
    return g_gl;
}

static ItemEntry *find_item(const char *item_id)
{
    char id[64];
    int i;
    strip_ns(item_id, id, sizeof(id));
    if (id[0] == 0) {
        return NULL;
    }
    for (i = 0; i < g_items; ++i) {
        if (strcmp(g_item[i].id, id) == 0) {
            return &g_item[i];
        }
    }
    return NULL;
}

int itemdb_layer(const char *item_id)
{
    ItemEntry *e = find_item(item_id);
    return e != NULL ? e->layer : -1;
}

const char *itemdb_texture_name(const char *item_id)
{
    ItemEntry *e = find_item(item_id);
    return e != NULL ? e->tex : "";
}

const char *itemdb_name(const char *item_id)
{
    static char fallback[64];
    char id[64];
    char key[96];
    int i;
    ItemEntry *e;
    strip_ns(item_id, id, sizeof(id));
    if (id[0] == 0) {
        return "";
    }
    _snprintf(key, sizeof(key), "item.minecraft.%s", id);
    for (i = 0; i < g_names; ++i) {
        if (strcmp(g_name[i].key, key) == 0) {
            return g_name[i].name;
        }
    }
    _snprintf(key, sizeof(key), "block.minecraft.%s", id);
    for (i = 0; i < g_names; ++i) {
        if (strcmp(g_name[i].key, key) == 0) {
            return g_name[i].name;
        }
    }
    e = find_item(id);
    if (e != NULL) {
        return e->id;
    }
    _snprintf(fallback, sizeof(fallback), "%s", id);
    return fallback;
}
