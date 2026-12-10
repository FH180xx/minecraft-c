/*
 * game.h - the playable 3D world: first-person player with block collision,
 * block breaking/placing, hotbar and HUD. Rendering is the voxel renderer in
 * world.c; the HUD and the pause overlay reuse the rounded-rect UI batch.
 */
#ifndef MC_GAME_H
#define MC_GAME_H

#include <stdbool.h>

#include "gl_loader.h"
#include "inventory.h"
#include "widgets.h"
#include "world.h"

#define GAME_EYE_HEIGHT 1.62f
#define GAME_PLAYER_HALF 0.3f
#define GAME_PLAYER_HEIGHT 1.8f
#define GAME_SNEAK_HEIGHT 1.5f
#define GAME_SNEAK_EYE_HEIGHT 1.27f
#define GAME_FOV 72.0f
#define GAME_SPRINT_FOV 79.0f

/* Survival consumes blocks and drops broken ones; creative flies and builds
 * without consuming. The local sandbox starts in creative, the pause menu
 * switches at any time. */
enum { GAME_MODE_SURVIVAL = 0, GAME_MODE_CREATIVE = 1 };

/* One other player, already in this world's coordinates. */
typedef struct {
    int id;
    int type;          /* entity type id, 149 = player */
    char name[32];
    float x, y, z;     /* server position (interpolated towards) */
    float px, py, pz;  /* position before the last update */
    float yaw;         /* entity yaw in Minecraft degrees (0 = +Z) */
    float speed;       /* blocks per second: drives the walk cycle */
    float rx, ry, rz;  /* rendered position */
    float anim;        /* walk cycle phase */
} GamePlayer;

/* what the pause overlay asks the shell to do */
enum {
    PAUSE_NONE = 0,
    PAUSE_RESUME,
    PAUSE_MISC_OPEN,
    PAUSE_MISC_CLOSE,
    PAUSE_SETTINGS,
    PAUSE_MAIN_MENU,
    PAUSE_RESPAWN,
    PAUSE_REGENERATE
};

typedef struct {
    Rect panel;
    Rect title;
    Rect sub;
    Rect b_main[3]; /* 继续 / 杂七杂八 / 设置 */
    Btn bb_main[3];
    Rect b_respawn;
    Btn bb_respawn;

    Rect misc;
    Rect misc_title;
    Rect misc_rows[3];
    Rect misc_sw[3];
    Rect misc_b[3]; /* 重新生成世界 / 回到主菜单 / 返回 */
    Btn misc_bb[3];

    bool submenu; /* 杂七杂八 panel instead of the main one */
    int focus;
    int action;
    float t;
} Pause;

typedef struct {
    World world;
    GLuint tex;
    GLuint sun_tex; /* one-layer vanilla environment/sun.png array */
    Vec3 pos;
    Vec3 prev_pos;   /* position before the most recent 20 Hz physics tick */
    Vec3 render_pos; /* interpolated camera position (smooth at any FPS) */
    float render_alpha;
    Vec3 vel;
    float tick_acc; /* leftover time towards the next 20 Hz tick */
    float yaw;
    float pitch;
    bool on_ground;
    bool flying;
    bool sprinting;   /* Ctrl or double-tap W while moving forward */
    bool sneaking;    /* Shift; lowers eye and shrink collision height */
    bool sprint_toggle;
    int third_person; /* 0 = first person, 1 = F5 third person */
    float player_anim;/* own walk cycle for the third-person model */
    float last_w_tap;
    float eye_height; /* smoothly follows GAME_EYE_HEIGHT / GAME_SNEAK_EYE_HEIGHT */
    float fov;        /* smoothly widens while sprinting */
    int render_distance; /* horizontal chunk radius, set from settings */
    int fog_start;       /* boundary fog start/end in blocks */
    int fog_end;
    int day_time;     /* 0..23999, noon at 6000 (vanilla-style) */
    int day_offset;   /* clock shift, set from MC_DAY_TIME for screenshots */
    float day_factor; /* 0 night .. 1 noon */
    float sun_x, sun_y, sun_z;
    int mode; /* GAME_MODE_* */
    /* A joined world owns survival/creative: the pause menu must not change it
     * locally, or the client and the server disagree again. */
    bool mode_locked;
    /* Survival HUD, vanilla units: health/food 0..20, saturation 0..20,
     * xp_progress 0..1 through the current level. A joined session overwrites
     * these from the server's Update Health / Set Experience packets. */
    float health;
    float food;
    float saturation;
    float xp_progress;
    int xp_level;
    float last_health;
    float health_flash; /* counts down after damage, for the white flash */
    /* progressive block breaking (vanilla getDestroyProgress) */
    bool breaking;
    int break_x, break_y, break_z;
    float break_progress; /* 0..1 */
    bool in_water;
    int slot;
    Inventory inv; /* persistent storage; the hotbar is the first nine entries */
    GamePlayer players[32];
    int player_count;
    /* Tab player list: names come from Player Info Update, not from the
     * nearby-entity stream, so players outside the view are included. */
    char tab_names[64][32];
    int tab_count;
    bool show_tab;
    float dt;
    float time;
    int tris;
    int blocks_broken;
    int blocks_placed;
    /* block under the crosshair */
    bool has_target;
    int tx, ty, tz;
    int tnx, tny, tnz;
    bool show_debug;
    bool hud_hidden; /* the inventory overlay hides the gameplay HUD */
    char status[128];
    float status_timer;
    bool ready;
    /* pause overlay */
    bool paused;
    Pause pause;
} Game;

bool game_init(Game *g, unsigned int seed, const char *inv_path);
void game_shutdown(Game *g);
void game_respawn(Game *g);
/* Switches survival/creative: flight, item use and drops change immediately. */
void game_set_mode(Game *g, int mode);
/* Shows a short HUD status line (also used by the pause overlay). */
void game_status(Game *g, const char *text);
void game_update(Game *g, Input *in, bool look_locked);
void game_draw(Game *g, int w_px, int h_px);

/* Shifts every local coordinate by a whole-chunk window move. The player keeps
 * standing at the same absolute point: positions, target block and other
 * players are all translated, so sliding the chunk window is invisible. */
void game_shift_world(Game *g, float dx, float dz);

/* Other players, as reported by the server (world coordinates). */
void game_set_players(Game *g, const GamePlayer *list, int count);
void game_set_tab_players(Game *g, const char names[][32], int count);

/* pause overlay: update returns PAUSE_* in g->pause.action */
void game_pause_open(Game *g);
bool game_pause_update(Game *g, Input *in);
void game_pause_draw(Game *g);

#endif /* MC_GAME_H */
