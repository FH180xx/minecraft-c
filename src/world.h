/*
 * world.h - the voxel world: block table, terrain generation, chunk meshing and
 * the one 3D shader the game uses (texture array + baked face shading + fog).
 *
 * Everything is cubes built from the Blockframe texture set; no third-party
 * engine, no model files.
 */
#ifndef MC_WORLD_H
#define MC_WORLD_H

#include <windows.h>

#include <stdbool.h>

#include "blocktable.h"
#include "gl_loader.h"
#include "gfx3d.h"
#include "m3.h"

/* A block in the world is an index into the generated kind table (blocktable.h):
 * 599 kinds covering every vanilla block, 0 = air. 16 bits wide, because the
 * vanilla set does not fit in a byte. */
typedef unsigned short BlkId;

#define WORLD_SX 128
#define WORLD_SY 96
#define WORLD_LIGHT_RADIUS 15.0f
#define WORLD_SUN_DIR_X 0.35f
#define WORLD_SUN_DIR_Y 0.82f
#define WORLD_SUN_DIR_Z 0.32f
#define WORLD_SZ 128
#define WORLD_CHUNK 16
#define WORLD_CX (WORLD_SX / WORLD_CHUNK)
#define WORLD_CZ (WORLD_SZ / WORLD_CHUNK)
#define WORLD_SEA 34

typedef struct {
    GLuint vao;
    GLuint vbo;
    GLuint ibo;
    int indices;
} Mesh;

/* Everything the 3D shader needs to know about the sky. game.c derives it from
 * the time of day, so dawn really lights the world from the east and the fog
 * always matches the horizon the terrain fades into. */
typedef struct {
    Vec3 sun_dir;       /* unit vector towards the sun (or the moon at night) */
    Vec3 sun_color;     /* direct light colour (warm at dawn, blue at night) */
    Vec3 sky_color;     /* ambient light arriving from above */
    Vec3 ground_color;  /* ambient bounce from below */
    Vec3 fog_color;     /* horizon colour: the terrain melts into the sky */
    float sun_strength; /* 0 = no direct light, ~1 = noon */
    float day;          /* 0 night .. 1 noon, scales the whole lightmap */
    float fog_start;
    float fog_end;
    float time;         /* seconds, drives the water ripple */
} WorldEnv;

#define WORLD_SLOTS (WORLD_CX * WORLD_CZ)

typedef struct {
    BlkId *blocks;
    unsigned char *sky; /* 0..15 sky light per cell (vanilla-style) */
    int sx;
    int sy;
    int sz;
    Mesh chunk[WORLD_SLOTS];
    /* Water is transparent and drawn after the opaque pass, but each chunk
     * keeps its own mesh so a single block edit only rebuilds the 3x3
     * neighbourhood instead of the whole world. */
    Mesh water[WORLD_SLOTS];
    Vec3 spawn;
    unsigned int seed;
    int solid_count;
    /* The fixed 8x8 chunk window is anchored in absolute server chunk space:
     * local block x maps to server x = origin_cx * 16 + x. Moving the window
     * moves the block array and the (chunk-local) meshes together, so chunks
     * that stay visible keep their GPU mesh instead of being rebuilt.
     * Single-player worlds simply keep origin 0,0. */
    int origin_cx;
    int origin_cz;
    /* Revision of the server chunk currently copied into each local slot.
     * 0 means the slot has no server data. */
    unsigned int chunk_rev[WORLD_SLOTS];
    /* Sections currently present in each slot, so a chunk update only clears
     * the height it can actually affect instead of all 384 blocks. */
    unsigned char chunk_sections[WORLD_SLOTS];
    /* Meshes waiting for a build. The flush picks the chunks nearest to the
     * player first, so terrain appears around the camera instead of sweeping
     * across the screen from one corner. */
    unsigned char chunk_dirty[WORLD_SLOTS];
    int dirty_count;
    /* Incremental mesh build state kept for the single-player path. */
    int mesh_next;
    bool mesh_active;
} World;

/* One-time GL setup (program + VAOs); call after the context exists. */
bool world_render_init(void);
void world_set_texture(GLuint tex);
void world_render_shutdown(void);

void world_init(World *w, unsigned int seed);
/* Re-allocates the block array with a different height, keeping sx/sz. Used
 * when a joined server's world is taller than the local one (384 = 1.18+). */
bool world_realloc_height(World *w, int sy);
void world_free(World *w);
void world_generate(World *w);
void world_build_meshes(World *w);
/* Time-sliced variant: begin, then call step once per frame until it returns 0. */
void world_mesh_begin(World *w);
int world_mesh_step(World *w, int max_chunks);

/* --- server chunk window (absolute chunk coordinates) --------------------- */

/* Anchors the local 8x8 window: local chunk (0,0) is absolute chunk (cx,cz).
 * Call after world_clear_chunks(); it does not move existing block data. */
void world_set_origin(World *w, int cx, int cz);
/* Forgets every server chunk and empties all block data. Existing GPU meshes
 * are hidden immediately (never shown with stale data). */
void world_clear_chunks(World *w);
/* Slides the window by whole chunks, moving block data and the chunk-local
 * meshes together. Returns false when the shift is larger than the window (the
 * window is then cleared and re-anchored). */
bool world_shift_origin(World *w, int cx, int cz);
/* Revision of the server chunk mapped onto absolute chunk (cx,cz), or 0. */
unsigned int world_chunk_rev(const World *w, int cx, int cz);
/* Copies one decoded chunk (sections x 4096 entries) into the window and marks
 * the affected meshes dirty. Safe to call while holding the join lock: it only
 * touches CPU data, never GL. */
void world_apply_chunk(World *w, int cx, int cz, const BlkId *blocks, int sections,
                       unsigned int rev);
/* Builds up to `budget` dirty chunk meshes, nearest to (fx,fz) first.
 * Returns the number of chunks still waiting. */
int world_flush_meshes(World *w, float fx, float fz, int budget);
/* Ground level at the centre column, for spawn/respawn after a server fill. */
void world_compute_spawn(World *w);

BlkId world_get(const World *w, int x, int y, int z);
unsigned char world_sky_get(const World *w, int x, int y, int z);
void world_update_light(World *w);
void world_set(World *w, int x, int y, int z, BlkId id);
bool world_solid(const World *w, int x, int y, int z);

/* Rebuilds just the chunk that owns (x,y,z) plus any neighbour it touches. */
void world_touch(World *w, int x, int y, int z);

void world_draw(World *w, Mat4 view, Mat4 proj, Vec3 eye, int render_chunks, const WorldEnv *env);

/* Selection box around the block under the crosshair (GL_LINES). */
void world_draw_outline(Mat4 view, Mat4 proj, int x, int y, int z);

/* Destroy-stage overlay (destroy_stage_0..9) on the block being mined. */
void world_draw_break(Mat4 view, Mat4 proj, int x, int y, int z, int stage);

/* Solid shaded box in block units, for entity stand-ins. */
void world_draw_box3d(Mat4 view, Mat4 proj, Vec3 min, Vec3 max, Color col);

/* Ray from the eye; returns the first solid block hit and the face normal. */
bool world_raycast(const World *w, Vec3 origin, Vec3 dir, float reach, int *bx, int *by, int *bz,
                   int *nx, int *ny, int *nz);

const char *world_block_name(int id);

#endif /* MC_WORLD_H */
