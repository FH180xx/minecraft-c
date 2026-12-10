/*
 * join.h - joining a server far enough to receive chunks.
 *
 * The session runs on a worker thread and walks the protocol states:
 *
 *   handshake(next=2) -> login start -> [set compression] -> login success
 *     -> login acknowledged -> configuration (client information, finish)
 *     -> play: join game, chunk data, keep alive
 *
 * Chunk data is detected structurally (chunk X/Z, heightmaps NBT, section
 * palette containers) instead of by packet id, because ids shift every version.
 * Decoded blocks are stored per chunk and handed to the world renderer.
 */
#ifndef MC_JOIN_H
#define MC_JOIN_H

#include <windows.h>

#include <stdbool.h>

#include "chat.h"

#include "net.h"
#include "world.h"

/* A server at render distance 10 sends 441 chunks; the old 256-slot cache filled
 * up after the spawn area and then silently threw every new chunk away, so
 * walking to another place showed the spawn terrain forever. The cache now
 * evicts the chunk farthest from the player instead. */
#define JOIN_CHUNK_MAX 512
#define JOIN_CHUNK_VOLUME 4096
#define JOIN_SECTIONS 24
/* Entity slots are recycled as soon as the server destroys an entity, so this is
 * the number of entities visible at once, not the number of spawns a session may
 * ever see. A busy server sends hundreds of spawns per minute. */
#define JOIN_ENT_MAX 256

enum {
    JOIN_IDLE = 0,
    JOIN_CONNECTING,
    JOIN_LOGIN,
    JOIN_CONFIG,
    JOIN_PLAY,
    JOIN_DONE,
    JOIN_FAILED,
    JOIN_CANCELLED
};

typedef struct {
    int cx;
    int cz;
    int used;                 /* sections that contained blocks */
    unsigned short *blocks;            /* 4096 entries, SECTION count * 4096 */
    int sections;
    unsigned rev;             /* bumped on every update, drives incremental fill */
} JoinChunk;

/* One other player as the server sees them (server coordinates). */
typedef struct {
    int id;
    int type;      /* entity type id (149 = player) */
    char uuid[40];
    char name[32];
    double x, y, z;    /* where the server says it is */
    double px, py, pz; /* where it was on the previous update (for smoothing) */
    float yaw;
    float speed;       /* blocks per second, drives the walk animation */
    double last_move;  /* GetTickCount/1000 of the last position update */
    bool alive;
} JoinEntity;

typedef struct {
    int id;
    int count;
} JoinInvSlot;

typedef struct {
    CRITICAL_SECTION cs;
    bool inited;
    HANDLE thread;
    volatile LONG cancel;
    int phase;
    char error[192];
    char host[NET_HOST_MAX];
    unsigned short port;
    char username[64];
    char uuid[33];
    char mc_token[2048]; /* Minecraft access token, for the session join */

    int protocol;
    char version[48];
    char dimension[64];
    int entity_id;
    double pos[3];
    int chunk_count;
    int block_count;
    int keep_alives;
    int batches;
    bool player_loaded;
    /* Set by the render thread once the world is actually playable, so the
     * worker can send ServerboundPlayerLoaded again if the early one arrived
     * before the server had chunks to hand out. */
    volatile LONG loaded_pending;
    bool respawned;
    /* A server teleport that the app must apply to Game (the worker must not
     * move Game itself). */
    bool teleport_pending;
    double teleport_pos[3];
    float teleport_yaw, teleport_pitch;
    /* Server/system chat lines waiting for the render thread to show. */
    char chat_in[32][512];
    char chat_in_click[32][256];
    int chat_in_count;
    float health;
    /* Survival status straight from the server, in vanilla units:
     * health 0..20, food 0..20, saturation 0..20, xp_progress 0..1. */
    float food;
    float saturation;
    float xp_progress;
    int xp_level;
    int xp_total;
    bool status_valid;   /* true after the first Update Health / Set Experience */
    unsigned status_rev; /* bumps whenever any of the values above changes */
    int ignored;
    int view_x, view_z;   /* chunk centre the server told us about */
    bool centre_dirty;    /* the server moved our view: re-centre the world */

    /* other players */
    JoinEntity ent[JOIN_ENT_MAX];
    int ent_count;
    char pname_uuid[64][40]; /* player_info remembers names by uuid, in case the */
    char pname[64][32];      /* spawn packet arrives before or after it        */
    int pname_count;
    /* our own movement, pushed in by the app each frame */
    double my_x, my_y, my_z;
    float my_yaw, my_pitch;
    bool my_on_ground;
    bool my_valid;
    /* chat outbox: text waiting to be sent by the worker */
    char chat_out[2][CHAT_INPUT];
    int chat_pending;
    /* item registry (configuration) and the server's copy of window 0 */
    char item_names[2048][48];
    int item_name_count;
    JoinInvSlot inv_slots[46];
    int inv_slot_count;
    int inv_state;
    bool inv_valid;
    bool inv_partial;
    /* Bumped whenever the server changes window 0. The shell re-imports the
     * server's copy into the playable inventory on every bump, so a new session
     * never keeps the locally saved backpack. */
    unsigned inv_rev;
    /* Server game mode (0 survival, 1 creative, 2 adventure, 3 spectator);
     * -1 until the server tells us. game_mode_rev bumps on every change. */
    int game_mode;
    unsigned game_mode_rev;
    JoinInvSlot cursor;
    bool cursor_valid;
    struct {
        int slot;
        int button;
        int mode;
    } click_out[8];
    int click_pending;
    int centre_cx, centre_cz; /* world<->server mapping used by the fill */
    int chunks_kept;
    unsigned chunk_rev_seq;   /* monotonic revision counter for JoinChunk.rev */
    bool encrypted; /* stream is AES-CFB8 now */
    volatile LONG last_rx; /* GetTickCount of the last packet received */
    JoinChunk chunk[JOIN_CHUNK_MAX];
} JoinSession;

void join_init(JoinSession *js);
void join_shutdown(JoinSession *js);
bool join_start(JoinSession *js, const char *host, unsigned short port, const char *username,
                const char *uuid_undashed, const char *mc_access_token);
void join_cancel(JoinSession *js);
void join_free_chunks(JoinSession *js);

typedef struct {
    int phase;
    int chunk_count;
    int block_count;
    int keep_alives;
    int ignored;
    bool encrypted;
    char error[192];
    char version[48];
    char dimension[64];
    double pos[3];
    int view_x, view_z;
    bool centre_dirty;
} JoinSnapshot;

void join_snapshot(JoinSession *js, JoinSnapshot *out);

/* Sends a chat line or a /command to the server. Copies the text, so the
 * caller can reuse its buffer immediately. */
void join_send_chat(JoinSession *js, const char *text);

/* Copies the players the server told us about. Returns how many were written. */
int join_entities(JoinSession *js, JoinEntity *out, int cap);
/* Number of entity slots currently in use (for diagnostics). */
int join_entity_total(JoinSession *js);
/* True when at least one decoded chunk lies inside the 8x8 window around
 * (cx, cz). A teleport to another room must wait for its chunks before the
 * world is rebuilt, otherwise the old terrain is wiped for nothing. */
bool join_has_chunks_around(JoinSession *js, int cx, int cz);
/* Names remembered from Player Info Update (includes players outside the
 * current view). Returns the number copied; capped at 64. */
int join_player_names(JoinSession *js, char out[][32], int cap);
bool join_take_teleport(JoinSession *js, double pos[3], float *yaw, float *pitch);
int join_take_chat(JoinSession *js, char out[][512], int cap);
int join_take_chat_link(JoinSession *js, char out[][512], char links[][256], int cap);

/* --- server inventory (window 0) ------------------------------------------- */

/* Copies the 46 player-inventory slots. Returns how many were written; valid is
 * false until the server sends Window Items. partial means some slots carried
 * item components we cannot skip, so only the leading slots are reliable. */
int join_inventory(JoinSession *js, JoinInvSlot *out, int cap, JoinInvSlot *cursor,
                   bool *valid, bool *partial);
/* Revision of the server's window 0; changes on Window Items / Set Slot. */
unsigned join_inventory_rev(JoinSession *js);
/* Server game mode (-1 unknown). game_mode_rev changes when the server changes
 * it (Game Event reason 3, or our own Player Info entry). */
int join_game_mode(JoinSession *js);
unsigned join_game_mode_rev(JoinSession *js);

/* Survival HUD values (vanilla units). valid stays false until the server has
 * sent Update Health / Set Experience; the shell then keeps its local defaults. */
typedef struct {
    float health;      /* 0..20 */
    float food;        /* 0..20, 2 per drumstick */
    float saturation;  /* FoodData#getSaturationLevel() */
    float xp_progress; /* 0..1 through the current level */
    int xp_level;
    int xp_total;
    bool valid;
} JoinStatus;
void join_status(JoinSession *js, JoinStatus *out);
/* Queues a Window Click (mode 0 = pickup/place, 4 = drop). slot -999 means
 * outside the window (dropping the cursor). */
void join_inventory_click(JoinSession *js, int slot, int button, int mode);
/* Registry name for a numeric item id ("minecraft:stone"), or "". */
const char *join_item_name(JoinSession *js, int item_id);
/* Screenshot helper: fills a plausible inventory without a server. */
void join_inventory_demo(JoinSession *js);

/* Our own position in server coordinates; the worker streams it to the server so
 * other players see us move. */
void join_set_movement(JoinSession *js, double x, double y, double z, float yaw, float pitch,
                       bool on_ground);

/* The world<->server offset that join_fill_world used. */
void join_set_center(JoinSession *js, int cx, int cz);

/* Ask the worker to send ServerboundPlayerLoaded again. Call once the world is
 * on screen; some servers ignore the packet that arrives during the initial
 * teleport and keep the player in "loading terrain" until they time out. */
void join_mark_loaded(JoinSession *js);

/* False once the server has been silent for too long: the caller must leave the
 * world instead of rendering a ghost world nobody can see us in. */
bool join_link_alive(JoinSession *js);
const char *join_phase_text(int phase);

/* Copies the received chunks into the renderer's world (overwriting terrain).
 * Kept for the initial fill and the headless join test; the live game uses the
 * incremental streamer below so walking never wipes the world. */
int join_fill_world(JoinSession *js, World *w, int *out_center_x, int *out_center_z);

/* Incremental streaming: copies only chunks whose revision differs from the
 * revision already applied to the window. Never clears a chunk that is still
 * valid, so moving inside the window does not rebuild anything. */
int join_stream_world(JoinSession *js, World *w, int origin_cx, int origin_cz);



/* Maps a vanilla block-state id onto this renderer's block ids (0 = air). */
/* Converts the server's player position into this world's coordinates. */
/* Converts the server's player position into this world's coordinates. */
bool join_world_pos(const JoinSession *js, const World *w, int center_cx, int center_cz,
                    double out[3]);

unsigned short join_block_from_state(int state_id);

#endif /* MC_JOIN_H */
