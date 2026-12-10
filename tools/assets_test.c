/* assets_test.c - run the real jar extraction headlessly and check the output.
 *
 * Link with gameassets.c, mczip.c, texture.c, itemdb.c, blocktable.c, json.c,
 * log.c, zlib_inflate.c and gl_loader.c (itemdb only needs the GL entry points
 * at link time; this test never calls assets_apply()).
 */
#include "gameassets.h"
#include "texture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static int failures;

/* gameassets.c asks the platform layer for the exe directory. */
const char *os_exe_dir(void)
{
    static char dir[512];
    static int done;
    if (!done) {
        char exe[512];
        DWORD n = GetModuleFileNameA(NULL, exe, sizeof(exe));
        if (n > 0) {
            char *slash = strrchr(exe, '\\');
            if (slash != NULL) {
                *slash = 0;
            }
            _snprintf(dir, sizeof(dir), "%s", exe);
        }
        done = 1;
    }
    return dir;
}

static void check(int ok, const char *what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) {
        failures++;
    }
}

static long count_lines(const char *path)
{
    WCHAR wide[700];
    FILE *fp;
    long n = 0;
    int c;
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 700) <= 0) {
        return -1;
    }
    fp = _wfopen(wide, L"rb");
    if (fp == NULL) {
        return -1;
    }
    while ((c = fgetc(fp)) != EOF) {
        if (c == '\n') {
            n++;
        }
    }
    fclose(fp);
    return n;
}

static int count_files(const char *dir, const char *suffix)
{
    WCHAR wdir[700];
    WCHAR wsuf[64];
    WCHAR pat[900];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    int n = 0;
    if (MultiByteToWideChar(CP_UTF8, 0, dir, -1, wdir, 700) <= 0 ||
        MultiByteToWideChar(CP_UTF8, 0, suffix, -1, wsuf, 64) <= 0) {
        return 0;
    }
    _snwprintf(pat, 900, L"%ls\\*%ls", wdir, wsuf);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            n++;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}

static int dir_exists(const char *path)
{
    WCHAR wide[700];
    DWORD attr;
    if (MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 700) <= 0) {
        return 0;
    }
    attr = GetFileAttributesW(wide);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

int main(int argc, char **argv)
{
    AssetGate g;
    const char *jar = argc > 1 ? argv[1] : "26.3-Fabric 0.19.5.zip";
    int waited = 0;
    char p1[700], p2[700], p3[700], p4[700];
    int w = 0, h = 0;
    unsigned char *px = NULL;

    assets_init(&g);
    printf("folder: %s\n", g.dir);
    _snprintf(p1, sizeof(p1), "%s\\方块模型", g.dir);
    _snprintf(p2, sizeof(p2), "%s\\物品模型", g.dir);
    _snprintf(p3, sizeof(p3), "%s\\实体模型", g.dir);
    _snprintf(p4, sizeof(p4), "%s\\音效", g.dir);
    check(dir_exists(g.dir), "asset folder exists");
    check(dir_exists(p1), "方块模型 created");
    check(dir_exists(p2), "物品模型 created");
    check(dir_exists(p3), "实体模型 created");
    check(dir_exists(p4), "音效 created");

    check(assets_start(&g, jar), "assets_start accepted the jar");
    while (g.phase == ASSET_LOADING && waited < 600) {
        Sleep(100);
        waited++;
    }
    assets_poll(&g);
    printf("phase=%d version=%s protocol=%d progress=%ld/%ld status=%s\n", (int)g.phase,
           g.version, g.protocol, (long)g.progress, (long)g.total, g.status);
    if (g.phase == ASSET_FAILED) {
        printf("error: %s\n", g.error);
    }
    check(g.phase == ASSET_OK, "extraction finished");
    check(strcmp(g.version, "26.3") == 0 || strcmp(g.version, "26.2") == 0, "version parsed");
    check(g.protocol > 700, "protocol parsed");
    check(tex_pack_load_file(g.pack_path), "textures.pack loads");
    check(tex_pack_count() > 1000, "textures.pack has >1000 entries");
    check(tex_pack_get("block/stone.png", &w, &h, &px), "block/stone.png lookup");
    free(px);
    _snprintf(p1, sizeof(p1), "%s\\方块模型", g.dir);
    _snprintf(p2, sizeof(p2), "%s\\物品模型\\models", g.dir);
    _snprintf(p3, sizeof(p3), "%s\\物品模型\\items", g.dir);
    check(count_files(p1, ".json") > 2000, "block models written");
    check(count_files(p2, ".json") > 1000, "item models written");
    check(count_files(p3, ".json") > 1000, "item defs written");
    _snprintf(p1, sizeof(p1), "%s\\物品模型\\贴图索引.txt", g.dir);
    _snprintf(p2, sizeof(p2), "%s\\方块模型\\贴图索引.txt", g.dir);
    _snprintf(p3, sizeof(p3), "%s\\物品模型\\名称索引.txt", g.dir);
    check(count_lines(p1) > 1000, "item index lines");
    check(count_lines(p2) > 2000, "block index lines");
    check(count_lines(p3) > 1000, "name index lines");

    tex_pack_unload();
    assets_shutdown(&g);
    printf("assets_test: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
