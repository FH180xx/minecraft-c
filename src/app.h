/*
 * app.h - application shell: owns the window, the clock, input and the screens.
 *
 * Phase 1: main menu. Phase 2: Microsoft account login page + floating code
 * window. The screen enum is where future gameplay slots in.
 */
#ifndef MC_APP_H
#define MC_APP_H

#include <windows.h>

#include <stdbool.h>

#include "game.h"
#include "credentials.h"
#include "gameassets.h"
#include "join.h"
#include "screen_loading.h"
#include "screen_assets.h"
#include "lanserver.h"
#include "screen_servers.h"
#include "servers.h"
#include "launcher.h"
#include "login.h"
#include "menu.h"
#include "settings.h"
#include "m3.h"
#include "msa.h"
#include "screen_inventory.h"
#include "screen_serverinv.h"
#include "screen_saves.h"
#include "skinsite.h"

typedef enum {
    APP_SCREEN_MENU = 0,
    APP_SCREEN_LOGIN,
    APP_SCREEN_SETTINGS,
    APP_SCREEN_GAME,
    APP_SCREEN_SERVERS,
    APP_SCREEN_ASSETS,
    APP_SCREEN_SAVES
} AppScreen;

typedef struct {
    int argc;
    char **argv;
    const char *screenshot_path;
    int frames; /* 0 = interactive */
    bool full_token;
    /* debug helpers for deterministic screenshots (never used interactively) */
    float pointer_x;
    float pointer_y;
    bool pointer_valid;
    bool open_dialog;
    bool selftest;
    int focus_index; /* -1 = leave keyboard focus alone */
    bool start_world;   /* boot straight into the 3D world (screenshots/tests) */
    bool start_server_list; /* boot straight into the multiplayer screen */
    bool start_servers;
    const char *join_addr;   /* --join host[:port]: connect immediately */
    const char *username;    /* --username: offline account name for --join */
    const char *uuid;        /* --uuid: account UUID for --join */
    bool show_loading;       /* --loading: show the overlay for a screenshot */
    bool loading_failed;     /* --loading-fail: same, in the error state */
    bool world_test;   /* headless world + physics self-test */
    bool inv_test;     /* headless inventory/crafting self-test */
    bool inv_ui_test;  /* scripted clicks through the inventory screen */
    bool inventory_demo; /* screenshot-only rich profile */
    bool roundtrip;    /* enter the world, leave it, keep drawing (regression shot) */
    bool start_pause;  /* screenshots: open the pause overlay right away */
    bool start_inventory; /* screenshots: open the inventory right away */
    bool chatdemo;     /* screenshots: fill the chat box with sample text */
    bool mobs_demo;    /* screenshots: place a few entity models in front of the player */
    bool start_third;  /* screenshots: start in F5 third-person view */
    bool start_saves;  /* screenshots: open the single-player save list */
    bool save_test;    /* headless save/load round-trip self-test */
    bool entity_gallery; /* screenshots: a row of real mobs for model inspection */
    bool sinv_demo;    /* screenshots: show a filled server inventory overlay */
    int pause_panel;   /* 0 = main pause, 1 = 杂七杂八 */
    bool start_login;
    int login_mode;   /* -1 = keep the default (Microsoft), else LOGIN_MODE_* */
    bool trace;       /* screenshots: dev mode + trace window already on */
    bool host_lan;    /* open the world to the LAN */
    int host_port;    /* port for --host-lan (0 = 25565) */
    char host_ip[64]; /* bind address, empty = every interface */
    const char *fake_code;
    bool msa_probe; /* live network test: fetch a device code, poll, then quit */
    const char *fake_account; /* screenshots: pretend this account is signed in */
    const char *fake_error;   /* screenshots: pretend the last login failed */
    bool start_settings;      /* screenshots: open the settings page */
    bool dev_warning;         /* screenshots: open the red warning panel */
    bool dev_mode;            /* screenshots: developer mode already on */
} AppOptions;

typedef struct {
    HWND hwnd;
    HDC hdc;
    HGLRC glrc;

    int win_w, win_h;  /* client area, pixels */
    float dpi_scale;   /* 1.0 at 96 dpi */
    float ui_scale;    /* px per dp after the fit factor */
    float view_w, view_h;

    double time;
    float dt;
    int frame_index;

    Input in;
    LoginInfo login;
    Account account;
    Menu menu;
    Login login_page;
    Settings settings;
    AssetGate assets;
    AssetScreen asset_screen;
    MsaSession msa;
    SkinSession skin;
    Game game;
    InventoryScreen inv_screen;
    bool inv_open;
    ServerInvScreen sinv;
    bool sinv_open;
    bool inv_test;
    float inv_save_timer;
    Servers servers;
    JoinSession session_join;
    LoadScreen load;        /* connecting overlay */
    bool join_pending;
    float join_retry_after; /* client-side throttle: no retry before this time */      /* a join is in flight */
    bool join_world_ready;  /* the joined world is on screen */
    bool joined_world;      /* the current world came from a server */
    LanServer *lan;         /* non-NULL while hosting on the LAN */
    int join_last_chunks;
    double join_last_fill; /* time of the last world fill + mesh */   /* chunk count at the last fill */
    int join_fill_center_x;
    int join_fill_center_z;
    /* A server teleport waits for the target area's chunks before it moves the
     * camera, so the player never sees the previous place at the new place. */
    bool join_teleport_wait;
    double join_teleport_pos[3];
    float join_teleport_yaw;
    float join_teleport_pitch;
    float join_teleport_deadline;
    /* Server-owned state mirrors: the revision last applied to Game, so one
     * window-0 / game-mode packet is imported once, not every frame. */
    unsigned join_inv_seen;
    unsigned join_mode_seen;
    bool join_bag_owned; /* the backpack was cleared for this server session */
    char join_host[NET_HOST_MAX];
    char cred_path[512];   /* credentials.bin next to the executable */
    char inv_path[512];    /* inventory.dat next to the executable */
    bool cred_loaded;      /* an account came back from disk */
    unsigned short join_port;
    ServerScreen srv_screen;
    SaveScreen save_screen;
    char save_dir[600];
    int save_slot;      /* -1 when this world is not backed by a slot */
    float save_timer;
    bool mouse_captured;
    bool pending_world;
    bool worldtest_failed;
    bool pending_pause;
    int return_screen; /* where 设置 goes back to: APP_SCREEN_MENU or ..._GAME */
    char skin_site[160];
    bool msa_handled;
    bool skin_handled;
    AppOptions opts;
    AppScreen screen;

    bool want_quit;
    bool shot_request;
    bool screenshot_mode;
    bool screenshot_done;
    int selftest_failures;
    bool probe_started;
    bool probe_logged;

    float fps;
    float fps_accum;
    int fps_frames;
} App;

bool app_init(App *app, const AppOptions *opts);
void app_frame(App *app);
void app_shutdown(App *app);
void app_apply_size(App *app, int w_px, int h_px);
void app_handle_screenshot_key(App *app);

#endif /* MC_APP_H */
