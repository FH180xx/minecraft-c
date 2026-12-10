/* worldsave.c - single-player MCSV slots (see worldsave.h). */
#include "worldsave.h"

#include "log.h"
#include "os.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>

#define SAVE_MAGIC "MCSV"
#define SAVE_VERSION 1u

typedef struct {
    unsigned int seed;
    int sx, sy, sz;
    float x, y, z;
    float yaw, pitch;
    unsigned int mode;
    unsigned int flying;
    unsigned long long stamp;
    unsigned int count;
} SaveHeader;

static bool to_wide(const char *s, WCHAR *w, int cap)
{
    return s != NULL && MultiByteToWideChar(CP_UTF8, 0, s, -1, w, cap) > 0;
}

static void ensure_dir(const char *dir)
{
    WCHAR w[1024];
    if (to_wide(dir, w, 1024)) {
        CreateDirectoryW(w, NULL);
    }
}

static FILE *open_utf8(const char *path, const wchar_t *mode)
{
    WCHAR w[1024];
    if (!to_wide(path, w, 1024)) {
        return NULL;
    }
    return _wfopen(w, mode);
}

static void slot_path(const char *dir, int slot, char *out, size_t cap)
{
    _snprintf(out, cap, "%s\\slot%d.mcs", dir, slot + 1);
    out[cap - 1] = 0;
}

static void wr_u32(FILE *fp, unsigned int v)
{
    unsigned char b[4];
    b[0] = (unsigned char)(v & 0xff);
    b[1] = (unsigned char)((v >> 8) & 0xff);
    b[2] = (unsigned char)((v >> 16) & 0xff);
    b[3] = (unsigned char)((v >> 24) & 0xff);
    fwrite(b, 1, 4, fp);
}

static void wr_f32(FILE *fp, float v)
{
    unsigned int u;
    memcpy(&u, &v, sizeof(u));
    wr_u32(fp, u);
}

static void wr_u64(FILE *fp, unsigned long long v)
{
    wr_u32(fp, (unsigned int)(v & 0xffffffffu));
    wr_u32(fp, (unsigned int)(v >> 32));
}

static bool rd_u32(FILE *fp, unsigned int *v)
{
    unsigned char b[4];
    if (fread(b, 1, 4, fp) != 4) {
        return false;
    }
    *v = (unsigned int)b[0] | ((unsigned int)b[1] << 8) | ((unsigned int)b[2] << 16) |
         ((unsigned int)b[3] << 24);
    return true;
}

static bool rd_f32(FILE *fp, float *v)
{
    unsigned int u;
    if (!rd_u32(fp, &u)) {
        return false;
    }
    memcpy(v, &u, sizeof(*v));
    return true;
}

static bool rd_u64(FILE *fp, unsigned long long *v)
{
    unsigned int lo;
    unsigned int hi;
    if (!rd_u32(fp, &lo) || !rd_u32(fp, &hi)) {
        return false;
    }
    *v = (unsigned long long)lo | ((unsigned long long)hi << 32);
    return true;
}

static bool read_header(FILE *fp, SaveHeader *h)
{
    char magic[4];
    unsigned int version;
    unsigned int seed;
    unsigned int sx;
    unsigned int sy;
    unsigned int sz;
    unsigned int mode;
    unsigned int flying;

    if (fread(magic, 1, 4, fp) != 4 || memcmp(magic, SAVE_MAGIC, 4) != 0) {
        return false;
    }
    if (!rd_u32(fp, &version) || version != SAVE_VERSION) {
        return false;
    }
    if (!rd_u32(fp, &seed) || !rd_u32(fp, &sx) || !rd_u32(fp, &sy) || !rd_u32(fp, &sz)) {
        return false;
    }
    if (!rd_f32(fp, &h->x) || !rd_f32(fp, &h->y) || !rd_f32(fp, &h->z) ||
        !rd_f32(fp, &h->yaw) || !rd_f32(fp, &h->pitch)) {
        return false;
    }
    if (!rd_u32(fp, &mode) || !rd_u32(fp, &flying) || !rd_u64(fp, &h->stamp)) {
        return false;
    }
    if (!rd_u32(fp, &h->count)) {
        return false;
    }
    if (sx == 0 || sy == 0 || sz == 0 || sx > 4096 || sy > 4096 || sz > 4096) {
        return false;
    }
    if (h->count != sx * sy * sz) {
        return false;
    }
    h->seed = seed;
    h->sx = (int)sx;
    h->sy = (int)sy;
    h->sz = (int)sz;
    h->mode = mode;
    h->flying = flying;
    return true;
}

static bool read_info_file(const char *path, SaveInfo *info)
{
    FILE *fp = open_utf8(path, L"rb");
    SaveHeader h;
    if (fp == NULL) {
        return false;
    }
    if (!read_header(fp, &h)) {
        fclose(fp);
        return false;
    }
    fclose(fp);
    info->exists = true;
    info->seed = h.seed;
    info->stamp = h.stamp;
    info->sx = h.sx;
    info->sy = h.sy;
    info->sz = h.sz;
    return true;
}

void saves_dir(char *out, size_t cap)
{
    _snprintf(out, cap, "%s\\saves", os_exe_dir());
    out[cap - 1] = 0;
}

int saves_scan(const char *dir, SaveInfo out[SAVE_SLOTS])
{
    int i;
    int found = 0;
    memset(out, 0, sizeof(SaveInfo) * SAVE_SLOTS);
    for (i = 0; i < SAVE_SLOTS; ++i) {
        char path[900];
        out[i].slot = i;
        slot_path(dir, i, path, sizeof(path));
        if (read_info_file(path, &out[i])) {
            found++;
        }
    }
    return found;
}

bool saves_write(const char *dir, int slot, const Game *g)
{
    char path[900];
    char tmp[900];
    char tmp_name[900];
    WCHAR wtmp[1024];
    WCHAR wpath[1024];
    FILE *fp;
    unsigned int count;
    SaveHeader h;

    if (slot < 0 || slot >= SAVE_SLOTS || g == NULL || !g->ready || g->world.blocks == NULL) {
        return false;
    }
    ensure_dir(dir);
    slot_path(dir, slot, path, sizeof(path));
    _snprintf(tmp_name, sizeof(tmp_name), "%s.tmp", path);
    tmp_name[sizeof(tmp_name) - 1] = 0;
    _snprintf(tmp, sizeof(tmp), "%s", tmp_name);
    fp = open_utf8(tmp, L"wb");
    if (fp == NULL) {
        mc_logf("save: cannot write %s", path);
        return false;
    }
    count = (unsigned int)(g->world.sx * g->world.sy * g->world.sz);
    memset(&h, 0, sizeof(h));
    h.seed = g->world.seed;
    h.sx = g->world.sx;
    h.sy = g->world.sy;
    h.sz = g->world.sz;
    h.x = g->pos.x;
    h.y = g->pos.y;
    h.z = g->pos.z;
    h.yaw = g->yaw;
    h.pitch = g->pitch;
    h.mode = (unsigned int)g->mode;
    h.flying = g->flying ? 1u : 0u;
    h.stamp = (unsigned long long)time(NULL);
    h.count = count;

    fwrite(SAVE_MAGIC, 1, 4, fp);
    wr_u32(fp, SAVE_VERSION);
    wr_u32(fp, h.seed);
    wr_u32(fp, (unsigned int)h.sx);
    wr_u32(fp, (unsigned int)h.sy);
    wr_u32(fp, (unsigned int)h.sz);
    wr_f32(fp, h.x);
    wr_f32(fp, h.y);
    wr_f32(fp, h.z);
    wr_f32(fp, h.yaw);
    wr_f32(fp, h.pitch);
    wr_u32(fp, h.mode);
    wr_u32(fp, h.flying);
    wr_u64(fp, h.stamp);
    wr_u32(fp, h.count);
    if (fwrite(g->world.blocks, sizeof(BlkId), count, fp) != count) {
        fclose(fp);
        if (to_wide(tmp, wtmp, 1024)) {
            DeleteFileW(wtmp);
        }
        return false;
    }
    fflush(fp);
    fclose(fp);

    if (!to_wide(tmp, wtmp, 1024) || !to_wide(path, wpath, 1024)) {
        return false;
    }
    if (!MoveFileExW(wtmp, wpath, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(wpath);
        if (!MoveFileExW(wtmp, wpath, MOVEFILE_REPLACE_EXISTING)) {
            mc_logf("save: cannot replace %s", path);
            return false;
        }
    }
    mc_logf("save: wrote slot %d (%u blocks, seed %u)", slot + 1, count, h.seed);
    return true;
}

bool saves_delete(const char *dir, int slot)
{
    char path[900];
    WCHAR w[1024];
    if (slot < 0 || slot >= SAVE_SLOTS) {
        return false;
    }
    slot_path(dir, slot, path, sizeof(path));
    if (to_wide(path, w, 1024)) {
        return DeleteFileW(w) != 0 || GetLastError() == ERROR_FILE_NOT_FOUND;
    }
    return false;
}

bool saves_load_game(const char *dir, int slot, Game *g, const char *inv_path)
{
    char path[900];
    FILE *fp;
    SaveHeader h;
    BlkId *blocks = NULL;
    unsigned int count;
    bool ok = false;

    if (slot < 0 || slot >= SAVE_SLOTS || g == NULL) {
        return false;
    }
    slot_path(dir, slot, path, sizeof(path));
    fp = open_utf8(path, L"rb");
    if (fp == NULL) {
        return false;
    }
    if (!read_header(fp, &h)) {
        fclose(fp);
        return false;
    }
    count = h.count;
    blocks = (BlkId *)malloc((size_t)count * sizeof(BlkId));
    if (blocks == NULL) {
        fclose(fp);
        return false;
    }
    if (fread(blocks, sizeof(BlkId), count, fp) != count) {
        free(blocks);
        fclose(fp);
        return false;
    }
    fclose(fp);

    if (g->ready) {
        game_shutdown(g);
    }
    if (!game_init(g, h.seed, inv_path)) {
        free(blocks);
        return false;
    }
    if (g->world.sx != h.sx || g->world.sz != h.sz) {
        free(blocks);
        return false;
    }
    if (g->world.sy != h.sy) {
        if (!world_realloc_height(&g->world, h.sy)) {
            free(blocks);
            return false;
        }
    }
    if ((unsigned int)(g->world.sx * g->world.sy * g->world.sz) != count) {
        free(blocks);
        return false;
    }
    memcpy(g->world.blocks, blocks, (size_t)count * sizeof(BlkId));
    free(blocks);
    world_update_light(&g->world);
    world_build_meshes(&g->world);

    g->pos = vec3(h.x, h.y, h.z);
    g->prev_pos = g->pos;
    g->render_pos = g->pos;
    g->render_alpha = 0.0f;
    g->vel = vec3(0.0f, 0.0f, 0.0f);
    g->yaw = h.yaw;
    g->pitch = h.pitch;
    g->third_person = 0;
    g->player_anim = 0.0f;
    g->eye_height = GAME_EYE_HEIGHT;
    g->fov = GAME_FOV;
    g->sneaking = false;
    g->sprinting = false;
    g->sprint_toggle = false;
    g->on_ground = false;
    g->mode = h.mode == GAME_MODE_SURVIVAL ? GAME_MODE_SURVIVAL : GAME_MODE_CREATIVE;
    g->inv.creative = g->mode == GAME_MODE_CREATIVE;
    g->flying = h.flying != 0 && g->mode == GAME_MODE_CREATIVE;
    ok = true;
    mc_logf("save: loaded slot %d (seed %u, %.1f %.1f %.1f)", slot + 1, h.seed, h.x, h.y,
            h.z);
    return ok;
}
