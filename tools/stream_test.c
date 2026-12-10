/*
 * stream_test.c - headless regression test for the chunk window.
 *
 * It checks the properties that fix the "chunk flicker / old terrain at the new
 * place" bug:
 *   - chunks are mapped by absolute chunk coordinate, not by arrival order;
 *   - sliding the 8x8 window keeps every block and every mesh at its absolute
 *     position (no wipe, no rebuild of the visible area);
 *   - a chunk revision only replaces that chunk and removes blocks the server
 *     removed;
 *   - a too-large jump clears the window instead of leaving stale data.
 *
 * No window, no GL context: only CPU-side world data is exercised.
 */
#include "join.h"
#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static int failures = 0;

/* gfx3d asks the UI for its design canvas size. */
float ui_w(void)
{
    return 1280.0f;
}

float ui_h(void)
{
    return 800.0f;
}

static void check(int ok, const char *what, const char *detail)
{
    if (ok) {
        printf("ok    %s\n", what);
    } else {
        printf("FAIL  %s  %s\n", what, detail != NULL ? detail : "");
        failures++;
    }
}

static unsigned short *make_chunk(void)
{
    unsigned short *blocks = (unsigned short *)calloc(4096, sizeof(unsigned short));
    int i;
    for (i = 0; i < 4096; ++i) {
        blocks[i] = BLK_STONE;
    }
    blocks[0] = BLK_GRASS; /* local (0,0,0) */
    return blocks;
}

static JoinChunk *find_slot(JoinSession *js, int cx, int cz)
{
    int i;
    for (i = 0; i < js->chunks_kept; ++i) {
        if (js->chunk[i].cx == cx && js->chunk[i].cz == cz) {
            return &js->chunk[i];
        }
    }
    return NULL;
}

static void add_chunk(JoinSession *js, int cx, int cz, unsigned rev)
{
    JoinChunk *c = &js->chunk[js->chunks_kept++];
    c->cx = cx;
    c->cz = cz;
    c->sections = 1;
    c->rev = rev;
    c->blocks = make_chunk();
}

static BlkId at(World *w, int local_x, int y, int local_z)
{
    return world_get(w, local_x, y, local_z);
}

int main(void)
{
    JoinSession js;
    World w;
    int cx;
    int cz;
    int updated;

    setvbuf(stdout, NULL, _IONBF, 0);
    join_init(&js);
    memset(&w, 0, sizeof(w));
    w.sx = WORLD_SX;
    w.sy = WORLD_SY;
    w.sz = WORLD_SZ;
    w.blocks = (BlkId *)calloc((size_t)w.sx * w.sy * w.sz, sizeof(BlkId));
    w.sky = (unsigned char *)calloc((size_t)w.sx * w.sy * w.sz, 1);

    /* A 12x12 chunk area around (100,200), all replicated locally. */
    for (cz = 194; cz < 206; ++cz) {
        for (cx = 94; cx < 106; ++cx) {
            add_chunk(&js, cx, cz, (unsigned)(cx * 1000 + cz));
        }
    }

    world_clear_chunks(&w);
    world_set_origin(&w, 96, 196);
    updated = join_stream_world(&js, &w, w.origin_cx, w.origin_cz);
    check(updated == 64, "first stream fills the 8x8 window", "expected 64 chunks");
    check(world_chunk_rev(&w, 100, 200) != 0, "centre chunk has a revision", NULL);
    check(at(&w, 64, 0, 64) == BLK_GRASS, "absolute marker landed at local (64,0,64)", NULL);
    check(at(&w, 65, 0, 64) == BLK_STONE, "neighbour block landed next to it", NULL);

    /* Slide the window +3 chunks in x. The same absolute block must now be 48
     * blocks further left; no chunk is cleared and no revision is lost. */
    check(world_shift_origin(&w, 99, 196), "window slides by 3 chunks", NULL);
    check(at(&w, 64 - 48, 0, 64) == BLK_GRASS,
          "marker keeps its absolute position after the slide", NULL);
    check(world_chunk_rev(&w, 100, 200) != 0,
          "slid chunk keeps its revision (no rebuild, no wipe)", NULL);
    check(world_chunk_rev(&w, 96, 200) == 0, "chunk that left the window is gone", NULL);
    check(at(&w, 112 - 48, 0, 64) == BLK_GRASS,
          "chunk entering the middle of the window is still correct", NULL);

    /* Warm the new strip that the slide exposed (chunks 104..106), then update
     * one chunk: everything else must stay, removed blocks must vanish. */
    join_stream_world(&js, &w, w.origin_cx, w.origin_cz);
    {
        JoinChunk *c = find_slot(&js, 103, 200);
        int i;
        for (i = 0; i < 4096; ++i) {
            c->blocks[i] = BLK_AIR;
        }
        c->blocks[0] = BLK_SAND;
        c->rev = 9999;
        updated = join_stream_world(&js, &w, w.origin_cx, w.origin_cz);
        check(updated == 1, "revision update copies exactly one chunk", NULL);
        check(at(&w, 64, 0, 64) == BLK_SAND, "updated block is visible", NULL);
        check(at(&w, 64, 1, 64) == BLK_AIR, "blocks removed by the server are gone", NULL);
        check(world_chunk_rev(&w, 103, 200) == 9999, "revision advanced", NULL);
        check(at(&w, 16, 0, 64) == BLK_GRASS, "other chunks were not touched", NULL);
    }

    /* A long teleport cannot slide an 8-chunk window: clear instead of keeping
     * data that would render as the previous location. */
    check(!world_shift_origin(&w, 400, 400), "huge jump clears the window", NULL);
    check(w.origin_cx == 400 && w.origin_cz == 400, "origin follows the jump", NULL);
    check(world_chunk_rev(&w, 100, 200) == 0, "no stale revision survives the jump", NULL);
    check(at(&w, 64, 0, 64) == BLK_AIR, "no stale blocks survive the jump", NULL);

    join_shutdown(&js);
    free(w.blocks);
    free(w.sky);
    printf("\n%s (%d failures)\n", failures == 0 ? "stream_test PASS" : "stream_test FAIL",
           failures);
    return failures == 0 ? 0 : 1;
}

/* The headless test does not link the UI/chat formatter. */
void chat_component_nbt_ex(const unsigned char *data, size_t len, char *out, size_t cap,
                           char *click, size_t click_cap);
void chat_component_nbt_ex(const unsigned char *data, size_t len, char *out, size_t cap,
                           char *click, size_t click_cap)
{
    (void)data;
    (void)len;
    if (out != NULL && cap > 0) {
        out[0] = 0;
    }
    if (click != NULL && click_cap > 0) {
        click[0] = 0;
    }
}

void chat_component_nbt(const unsigned char *data, size_t len, char *out, size_t cap)
{
    (void)data;
    (void)len;
    if (out != NULL && cap > 0) {
        out[0] = 0;
    }
}
