/*
 * gameassets.h - the copyright gate.
 *
 * Minecraft C ships no Mojang textures or models. On first launch it creates a
 * folder next to the executable, asks the player to drop their own Java client
 * jar (version 26.2, 26.3 also accepted) into it and types the file name. This
 * module opens that jar, verifies version.json, extracts the texture pack and
 * the block/item models, and creates the four output folders:
 *
 *   方块模型   物品模型   实体模型（占位）   音效（占位）
 *
 * Loading runs on a worker thread so the gate screen can show progress; the UI
 * polls assets_poll() and applies the pack on the GL thread.
 */
#ifndef MC_GAMEASSETS_H
#define MC_GAMEASSETS_H

#include <windows.h>

#include <stdbool.h>

#define ASSET_DIR_NAME "MC-26.2-Assets"
#define ASSET_MAX_FOUND 16

typedef enum {
    ASSET_IDLE = 0,
    ASSET_LOADING,
    ASSET_OK,
    ASSET_FAILED
} AssetPhase;

typedef struct {
    char dir[600];   /* <exe dir>\MC-26.2-Assets */
    char jar[600];   /* full path that was opened */
    char jar_name[260];
    char version[32];
    int protocol;

    AssetPhase phase;
    volatile LONG progress;
    volatile LONG total;
    char status[192];
    char error[512];

    int block_textures;
    int item_textures;
    int block_models;
    int item_models;
    int hand_models;

    int found_count;
    char found[ASSET_MAX_FOUND][260];

    char pack_path[700];
    HANDLE thread;
    bool applied; /* texture pack + item db are live on the GL thread */
} AssetGate;

void assets_init(AssetGate *g);
void assets_shutdown(AssetGate *g);

/* Re-lists *.jar in the asset folder. Returns how many were found. */
int assets_rescan(AssetGate *g);

/* Starts (or validates a cached) extraction. jar_name may be a bare file name
 * inside the asset folder or a full path. */
bool assets_start(AssetGate *g, const char *jar_name);

/* Joins the worker when it finishes. Cheap to call every frame. */
void assets_poll(AssetGate *g);

/* Loads textures.pack and the item manifest into the renderer. Must run on the
 * thread that owns the GL context. Returns true when the pack is usable. */
bool assets_apply(AssetGate *g);

bool assets_ready(const AssetGate *g);
const char *assets_phase_text(const AssetGate *g);
bool assets_open_folder(AssetGate *g);
void assets_reset(AssetGate *g);

#endif /* MC_GAMEASSETS_H */
