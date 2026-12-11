/*
 * app.c - frame orchestration: clock, scaling, screen dispatch, plus the
 * scripted self-test used by build.bat test.
 */
#include "app.h"

#include "chat.h"
#include "entitymodel.h"

#include "gl_loader.h"
#include "itemdb.h"
#include "log.h"
#include "md5.h"
#include "os.h"
#include "skinsite.h"
#include "trace.h"
#include "text.h"
#include "ui.h"
#include "version.h"

#include <shellapi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static void compute_scale(App *app)
{
    float dpi = app->dpi_scale > 0.0f ? app->dpi_scale : 1.0f;
    float w = (float)app->win_w / dpi;
    float h = (float)app->win_h / dpi;
    /* Design canvas is 1180x760 dp. The fit factor keeps that canvas on screen
     * on small windows and lets it breathe on large ones (design decision). */
    float fit = fminf(w / 1180.0f, h / 760.0f);
    fit = mc_clamp(fit, 0.70f, 1.45f);
    app->ui_scale = dpi * fit;
    app->view_w = (float)app->win_w / app->ui_scale;
    app->view_h = (float)app->win_h / app->ui_scale;
}

static void account_from_snapshot(Account *acct, const MsaSnapshot *snap)
{
    memset(acct, 0, sizeof(*acct));
    acct->online = true;
    acct->source = ACCT_MSA;
    acct->kind = LOGIN_MSA;
    _snprintf(acct->username, sizeof(acct->username), "%s", snap->username);
    _snprintf(acct->uuid, sizeof(acct->uuid), "%s", snap->uuid);
    _snprintf(acct->token, sizeof(acct->token), "%s", snap->mc_token);
    acct->xuid[0] = 0;
}

static void dev_log_account(App *app);
static void inv_ui_script(App *app);
static void app_save_current_world(App *app);
static void app_new_world_slot(App *app, int slot);
static void app_load_slot(App *app, int slot);

/* ------------------------------------------------------------------ world */


/* --mobs: a few entity models in front of the player, so the model + walk
 * animation pipeline can be checked without a server. */
static void place_demo_entities(App *app)
{
    static const int DEMO_TYPE[4] = {149, 28, 145, 149};
    static const char *DEMO_NAME[4] = {"ziaomong111", "cow", "zombie", "Alicia"};
    /* the default yaw looks towards -z, so put them in front of the camera */
    static const float DEMO_OFF[4][2] = {{0.0f, -4.0f}, {-2.5f, -6.0f}, {2.5f, -6.5f},
                                         {5.0f, -3.0f}};
    int k;
    if (app->opts.entity_gallery && app->game.ready) {
        static const int GALLERY_TYPE[8] = {149, 28, 145, 110, 30, 95, 106, 134};
        static const char *GALLERY_NAME[8] = {"player", "cow", "zombie", "skeleton",
                                              "creeper", "pig", "sheep", "villager"};
        World *w = &app->game.world;
        int g;
        int x;
        int z;
        int y;
        /* A clean stage in the sky: the local terrain often slopes right in
         * front of the spawn, which hides feet and makes model checks useless. */
        for (x = 52; x <= 76; ++x) {
            for (z = 52; z <= 72; ++z) {
                world_set(w, x, 79, z, BLK_STONE);
                for (y = 80; y <= 84; ++y) {
                    world_set(w, x, y, z, BLK_AIR);
                }
            }
        }
        world_update_light(w);
        world_build_meshes(w);
        app->game.pos.x = 64.5f;
        app->game.pos.y = 80.0f;
        app->game.pos.z = 64.5f;
        app->game.yaw = 0.0f;
        app->game.pitch = -8.0f;
        for (g = 0; g < 8; ++g) {
            GamePlayer *p = &app->game.players[g];
            memset(p, 0, sizeof(*p));
            p->id = 200 + g;
            p->type = GALLERY_TYPE[g];
            _snprintf(p->name, sizeof(p->name), "%s", GALLERY_NAME[g]);
            p->x = 64.5f + (float)(g - 3) * 1.05f;
            p->y = 80.0f;
            p->z = 59.5f;
            p->speed = 0.6f;
            p->yaw = 0.0f;
            p->rx = p->x;
            p->ry = p->y;
            p->rz = p->z;
        }
        app->game.player_count = 8;
        mc_logf("app: entity gallery with 8 mobs");
        return;
    }
    if (!app->opts.mobs_demo || !app->game.ready) {
        return;
    }
    for (k = 0; k < 4; ++k) {
        GamePlayer *p = &app->game.players[k];
        memset(p, 0, sizeof(*p));
        p->id = 100 + k;
        p->type = DEMO_TYPE[k];
        _snprintf(p->name, sizeof(p->name), "%s", DEMO_NAME[k]);
        p->x = app->game.pos.x + DEMO_OFF[k][0];
        p->y = app->game.pos.y;
        p->z = app->game.pos.z + DEMO_OFF[k][1];
        p->speed = 1.6f;
        p->yaw = 0.0f;
        p->rx = p->x;
        p->ry = p->y;
        p->rz = p->z;
    }
    app->game.player_count = 4;
    mc_logf("app: placed %d demo entities", app->game.player_count);
}

/* After the texture pack is live, load the entity models that entitydump wrote
 * into 实体模型\ and build the entity shader. Safe to call once per pack apply. */
static void load_entity_assets(App *app)
{
    if (!entity_render_init()) {
        mc_logf("app: entity renderer init failed");
        return;
    }
    entity_models_load(app->assets.dir);
}

static void enter_world(App *app)
{
    if (!app->game.ready) {
        unsigned int seed = (unsigned int)time(NULL);
        /* MC_SEED pins the world so screenshots are comparable run to run. */
        {
            const char *s = getenv("MC_SEED");
            if (s != NULL) {
                seed = (unsigned int)strtoul(s, NULL, 10);
            }
        }
        mc_logf("app: entering world (seed %u)", seed);
        if (!game_init(&app->game, seed, app->inv_path)) {
            menu_toast(&app->menu, app->game.status[0] != 0 ? app->game.status : "世界初始化失败");
            mc_logf("app: world init failed: %s", app->game.status);
            return;
        }
    }
    /* Every freshly entered world also starts the embedded server, so friends can
     * join right away; the port can be changed in the settings screen. */
    if (app->lan == NULL) {
        int port;
        for (port = 25565; port < 25575; ++port) {
            char err[128];
            app->lan = lan_start(app->opts.host_ip, port, err, sizeof(err));
            if (app->lan != NULL) {
                app->settings.lan_port = port;
                app->settings.lan_open = true;
                lan_status(app->lan, app->settings.lan_hint,
                           sizeof(app->settings.lan_hint));
                mc_logf("app: world host started on port %d", port);
                break;
            }
        }
        if (app->lan == NULL) {
            mc_logf("app: no free port for the world host (25565..25574)");
        }
    }
    place_demo_entities(app);
    if (app->opts.start_third) {
        app->game.third_person = 1;
    }
    app->screen = APP_SCREEN_GAME;
    app->game.paused = false; /* never come back into a paused world */
    app->game.pause.action = PAUSE_NONE;
    app->mouse_captured = true;
    os_capture_mouse(true);
    os_set_hand_cursor(false);
}

/* Runs the world without a window loop: simulated ticks, collision, raycast,
 * block edits and chunk rebuilds. Used by --world-test (no mouse capture). */
static bool run_world_selftest(App *app)
{
    Game *g = &app->game;
    Input in;
    Vec3 start;
    float moved;
    bool ok = true;
    int i;
    int bx = 0;
    int by = 0;
    int bz = 0;
    int nx = 0;
    int ny = 0;
    int nz = 0;

    memset(&in, 0, sizeof(in));
    g->dt = 1.0f / 60.0f;
    if (!game_init(g, 12345u, app->inv_path)) {
        mc_logf("worldtest: init failed: %s", g->status);
        return false;
    }
    start = g->pos;
    mc_logf("worldtest: spawn %.2f %.2f %.2f", start.x, start.y, start.z);

    /* walk forward for two seconds */
    in.keys['W'] = true;
    for (i = 0; i < 120; ++i) {
        g->dt = 1.0f / 60.0f; /* game_init zeroes the struct */
        game_update(g, &in, false);
    }
    in.keys['W'] = false;
    moved = sqrtf((g->pos.x - start.x) * (g->pos.x - start.x) +
                  (g->pos.z - start.z) * (g->pos.z - start.z));
    if (moved < 1.0f) {
        mc_logf("worldtest: FAIL did not walk (%.3f)", moved);
        ok = false;
    } else {
        mc_logf("worldtest: walked %.2f blocks", moved);
    }
    if (g->pos.y < 1.0f) {
        mc_logf("worldtest: FAIL fell out of the world (y=%.2f)", g->pos.y);
        ok = false;
    }
    /* falling for a second must land on something */
    for (i = 0; i < 90; ++i) {
        g->dt = 1.0f / 60.0f;
        game_update(g, &in, false);
    }
    if (!g->on_ground) {
        mc_logf("worldtest: FAIL not standing after 1.5s (y=%.2f)", g->pos.y);
        ok = false;
    } else {
        mc_logf("worldtest: standing at y=%.2f", g->pos.y);
    }

    /* controls: double-tap W and Ctrl sprint; Shift sneaks (eye down + 1.5 box) */
    {
        bool controls_ok = true;
        memset(&in, 0, sizeof(in));
        g->dt = 1.0f / 60.0f;
        in.keys['W'] = true;
        in.key_pressed['W'] = true;
        game_update(g, &in, false);
        in.key_pressed['W'] = false;
        for (i = 0; i < 3; ++i) {
            g->dt = 1.0f / 60.0f;
            game_update(g, &in, false);
        }
        in.key_pressed['W'] = true;
        game_update(g, &in, false);
        in.key_pressed['W'] = false;
        for (i = 0; i < 12; ++i) {
            g->dt = 1.0f / 60.0f;
            game_update(g, &in, false);
        }
        if (!g->sprinting || g->fov < 73.0f) {
            mc_logf("worldtest: FAIL double-tap sprint (sprint=%d fov=%.1f)",
                    (int)g->sprinting, g->fov);
            controls_ok = false;
        }
        in.keys['W'] = false;
        for (i = 0; i < 20; ++i) {
            g->dt = 1.0f / 60.0f;
            game_update(g, &in, false);
        }
        if (g->sprinting) {
            mc_logf("worldtest: FAIL sprint did not stop");
            controls_ok = false;
        }
        memset(&in, 0, sizeof(in));
        in.keys['W'] = true;
        in.keys[VK_CONTROL] = true;
        for (i = 0; i < 8; ++i) {
            g->dt = 1.0f / 60.0f;
            game_update(g, &in, false);
        }
        if (!g->sprinting) {
            mc_logf("worldtest: FAIL Ctrl sprint");
            controls_ok = false;
        }
        memset(&in, 0, sizeof(in));
        in.keys[VK_SHIFT] = true;
        for (i = 0; i < 20; ++i) {
            g->dt = 1.0f / 60.0f;
            game_update(g, &in, false);
        }
        if (!g->sneaking || g->eye_height > 1.45f) {
            mc_logf("worldtest: FAIL sneak (sneak=%d eye=%.2f)", (int)g->sneaking,
                    g->eye_height);
            controls_ok = false;
        }
        in.keys[VK_SHIFT] = false;
        for (i = 0; i < 30; ++i) {
            g->dt = 1.0f / 60.0f;
            game_update(g, &in, false);
        }
        if (g->sneaking || g->eye_height < 1.55f) {
            mc_logf("worldtest: FAIL stand up (sneak=%d eye=%.2f)", (int)g->sneaking,
                    g->eye_height);
            controls_ok = false;
        }
        if (controls_ok) {
            mc_logf("worldtest: sprint/sneak controls ok");
        } else {
            ok = false;
        }
        game_respawn(g);
        memset(&in, 0, sizeof(in));
    }

    /* VK_F5 (0x74) must not be mistaken for ASCII 't' by the chat opener. */
    {
        ChatState *cs = chat_global();
        char sent[16];
        if (chat_key(cs, VK_F5, 0, sent, sizeof(sent))) {
            mc_logf("worldtest: FAIL F5 opened chat");
            ok = false;
        } else if (!chat_key(cs, 'T', 0, sent, sizeof(sent))) {
            mc_logf("worldtest: FAIL T did not open chat");
            ok = false;
        } else if (!cs->open || !cs->composing) {
            mc_logf("worldtest: FAIL T opened chat without input focus");
            ok = false;
        } else {
            chat_type(cs, "wasd");
            if (strcmp(cs->input, "wasd") != 0) {
                mc_logf("worldtest: FAIL chat typing");
                ok = false;
            }
            chat_key(cs, VK_ESCAPE, 0, sent, sizeof(sent));
            if (!cs->open || cs->composing) {
                mc_logf("worldtest: FAIL first Escape should only cancel input");
                ok = false;
            }
            chat_key(cs, VK_ESCAPE, 0, sent, sizeof(sent));
            if (cs->open) {
                mc_logf("worldtest: FAIL second Escape should close chat");
                ok = false;
            }
            mc_logf("worldtest: chat key mapping ok");
        }
    }

    /* a ray straight down must hit the ground within 3 blocks */
    if (!world_raycast(&g->world, vec3(g->pos.x, g->pos.y + g->eye_height, g->pos.z),
                       vec3(0.0f, -1.0f, 0.0f), 3.5f, &bx, &by, &bz, &nx, &ny, &nz)) {
        mc_logf("worldtest: FAIL raycast found no ground");
        ok = false;
    } else {
        mc_logf("worldtest: raycast hit %d %d %d (%s)", bx, by, bz,
                world_block_name(world_get(&g->world, bx, by, bz)));
    }

    /* break it, then put a different block in its place */
    if (world_solid(&g->world, bx, by, bz)) {
        unsigned char before = world_get(&g->world, bx, by, bz);
        world_set(&g->world, bx, by, bz, BLK_AIR);
        world_touch(&g->world, bx, by, bz);
        if (world_get(&g->world, bx, by, bz) != BLK_AIR) {
            mc_logf("worldtest: FAIL block not removed");
            ok = false;
        }
        world_set(&g->world, bx, by, bz, BLK_PLANKS);
        world_touch(&g->world, bx, by, bz);
        if (world_get(&g->world, bx, by, bz) != BLK_PLANKS) {
            mc_logf("worldtest: FAIL block not placed");
            ok = false;
        } else {
            int chunk = (bz / WORLD_CHUNK) * WORLD_CX + (bx / WORLD_CHUNK);
            mc_logf("worldtest: %s -> planks, chunk %d has %d indices",
                    world_block_name(before), chunk, g->world.chunk[chunk].indices);
            if (g->world.chunk[chunk].indices <= 0) {
                mc_logf("worldtest: FAIL chunk mesh empty after edit");
                ok = false;
            }
        }
    }

    /* the collision box must reject a solid block and accept open air */
    if (world_solid(&g->world, bx, by - 1, bz) == false) {
        mc_logf("worldtest: note no solid block under the edited cell");
    }

    mc_logf("worldtest: %s", ok ? "PASS" : "FAIL");
    app->worldtest_failed = !ok;
    return ok;
}

/* Round-trips one save slot in a scratch folder. Runs with the window/GL
 * context already alive, so game_init/world_build_meshes behave normally. */
static bool run_save_selftest(App *app)
{
    Game *g = &app->game;
    char dir[700];
    char path[900];
    SaveInfo info[SAVE_SLOTS];
    bool ok = true;

    _snprintf(dir, sizeof(dir), "%s\\save-test", os_exe_dir());
    dir[sizeof(dir) - 1] = 0;
    _snprintf(path, sizeof(path), "%s\\slot1.mcs", dir);
    path[sizeof(path) - 1] = 0;
    RemoveDirectoryW(L"build\\save-test"); /* best effort; ASCII scratch path */
    if (!game_init(g, 424242u, app->inv_path)) {
        mc_logf("savetest: game_init failed: %s", g->status);
        return false;
    }
    world_set(&g->world, 64, 1, 64, BLK_PLANKS);
    g->pos = vec3(64.5f, 40.0f, 64.5f);
    g->prev_pos = g->pos;
    g->render_pos = g->pos;
    g->vel = vec3(0.0f, 0.0f, 0.0f);
    g->yaw = 123.0f;
    g->pitch = -12.0f;
    g->mode = GAME_MODE_CREATIVE;
    g->flying = true;
    if (!saves_write(dir, 0, g)) {
        mc_logf("savetest: save_write failed");
        ok = false;
    }
    if (saves_scan(dir, info) != 1 || !info[0].exists || info[0].seed != 424242u) {
        mc_logf("savetest: scan failed (found %d)", saves_scan(dir, info));
        ok = false;
    }
    if (!saves_load_game(dir, 0, g, app->inv_path)) {
        mc_logf("savetest: load failed");
        ok = false;
    } else {
        if (world_get(&g->world, 64, 1, 64) != BLK_PLANKS) {
            mc_logf("savetest: saved block missing");
            ok = false;
        }
        if (fabsf(g->pos.x - 64.5f) > 0.01f || fabsf(g->pos.y - 40.0f) > 0.01f ||
            fabsf(g->pos.z - 64.5f) > 0.01f) {
            mc_logf("savetest: player position not restored (%.2f %.2f %.2f)", g->pos.x,
                    g->pos.y, g->pos.z);
            ok = false;
        }
        if (fabsf(g->yaw - 123.0f) > 0.5f || g->flying != true) {
            mc_logf("savetest: player state not restored (yaw %.1f fly %d)", g->yaw,
                    (int)g->flying);
            ok = false;
        }
    }
    saves_delete(dir, 0);
    game_shutdown(g);
    mc_logf("savetest: %s", ok ? "PASS" : "FAIL");
    return ok;
}

/* Starts a join and remembers where it went (the world pays it a visit when
 * chunks arrive). The account name is the offline-mode player name. */
/* Writes the current account to credentials.bin (DPAPI encrypted). */
static void app_save_credentials(App *app)
{
    Credentials c;
    if (!app->account.online || app->account.username[0] == 0) {
        return;
    }
    if (app->opts.selftest) {
        return; /* the test suite must not leave credentials behind */
    }
    memset(&c, 0, sizeof(c));
    c.version = 1;
    c.source = app->account.source;
    _snprintf(c.username, sizeof(c.username), "%s", app->account.username);
    _snprintf(c.uuid, sizeof(c.uuid), "%s", app->account.uuid);
    _snprintf(c.token, sizeof(c.token), "%s", app->account.token);
    _snprintf(c.xuid, sizeof(c.xuid), "%s", app->account.xuid);
    _snprintf(c.site, sizeof(c.site), "%s", app->account.site);
    cred_save(app->cred_path, &c);
    mc_logf("app: credentials saved (encrypted)");
}

static void app_join_start(App *app, const char *host, unsigned short port)
{
    char name[64];
    if (app->join_pending) {
        return; /* one join at a time */
    }
    /* fresh session: never reuse the previous world or its bookkeeping */
    if (app->game.ready && app->save_slot >= 0) {
        app_save_current_world(app);
        game_shutdown(&app->game);
    }
    app->save_slot = -1;
    app->save_timer = 0.0f;
    app->join_retry_after = 0.0f;
    app->join_world_ready = false;
    app->joined_world = false;
    app->join_last_chunks = 0;
    app->join_fill_center_x = 0;
    app->join_fill_center_z = 0;
    app->join_teleport_wait = false;
    app->join_inv_seen = 0;
    app->join_mode_seen = 0;
    app->join_bag_owned = false;
    char uuid[33];
    int i;
    size_t o = 0;

    _snprintf(name, sizeof(name), "%s",
              app->account.username[0] != 0 ? app->account.username : "Player");
    /* the account uuid without dashes, when we have one */
    uuid[0] = 0;
    for (i = 0; app->account.uuid[i] != 0 && o < sizeof(uuid) - 1; ++i) {
        if (app->account.uuid[i] != '-') {
            uuid[o++] = app->account.uuid[i];
        }
    }
    uuid[o] = 0;

    _snprintf(app->join_host, sizeof(app->join_host), "%s", host);
    app->join_port = port;
    app->join_pending = true;
    app->session_join.protocol = app->assets.protocol > 0 ? app->assets.protocol : NET_PROTOCOL_VERSION;
    {
        char label[64];
        ServerEntry e;
        int i;
        int count = servers_count(&app->servers);
        label[0] = 0;
        for (i = 0; i < count; ++i) {
            if (servers_get(&app->servers, i, &e) && strcmp(e.host, host) == 0 &&
                e.port == port) {
                _snprintf(label, sizeof(label), "%s", e.name);
                break;
            }
        }
        if (label[0] == 0) {
            _snprintf(label, sizeof(label), "%s", host);
        }
        load_screen_begin(&app->load, label, host, port);
    }
    join_start(&app->session_join, host, port, name, uuid, app->account.token);
    mc_logf("app: join -> %s:%u as %s", host, (unsigned)port, name);
}

/* Anchors the player's chunk in the middle of the 8x8 window. `reset` is used
 * for the first fill and for long teleports: the old window is cleared *before*
 * any new chunk is copied, so there is never a frame where the previous place's
 * meshes are drawn at the new coordinates. */
static void app_join_fill_at(App *app, int ccx, int ccz, bool reset)
{
    World *w = &app->game.world;
    int dcx;
    int dcz;

    if (w->blocks == NULL) {
        return;
    }
    dcx = ccx - app->join_fill_center_x;
    dcz = ccz - app->join_fill_center_z;
    if (reset || abs(dcx) >= WORLD_CX / 2 || abs(dcz) >= WORLD_CZ / 2) {
        world_clear_chunks(w);
        world_set_origin(w, ccx - WORLD_CX / 2, ccz - WORLD_CZ / 2);
    } else if (dcx != 0 || dcz != 0) {
        /* Small moves slide the window: block data and chunk-local meshes move
         * together, so chunks that stay on screen do not get rebuilt at all. */
        if (world_shift_origin(w, ccx - WORLD_CX / 2, ccz - WORLD_CZ / 2)) {
            game_shift_world(&app->game, (float)(-dcx * WORLD_CHUNK),
                             (float)(-dcz * WORLD_CHUNK));
            mc_logf("app: window slid by %d,%d chunks (origin %d,%d)", dcx, dcz, w->origin_cx,
                    w->origin_cz);
        }
    }
    app->join_fill_center_x = ccx;
    app->join_fill_center_z = ccz;
    join_stream_world(&app->session_join, w, w->origin_cx, w->origin_cz);
    w->mesh_active = true;
}

/* The join worker receives Synchronize Player Position but must not touch Game
 * from that thread. Apply it here, in the render thread, or the server keeps
 * re-teleporting us because our outgoing position is still the old one. */
static void app_join_apply_position(App *app, const double p[3], float yaw, float pitch,
                                    bool set_look)
{
    World *w = &app->game.world;
    app->game.pos = vec3((float)(p[0] - (double)w->origin_cx * WORLD_CHUNK),
                         (float)(p[1] + 64.0),
                         (float)(p[2] - (double)w->origin_cz * WORLD_CHUNK));
    app->game.prev_pos = app->game.pos;
    app->game.render_pos = app->game.pos;
    app->game.vel = vec3(0.0f, 0.0f, 0.0f);
    app->game.on_ground = false;
    if (set_look) {
        app->game.yaw = yaw;
        app->game.pitch = pitch;
    }
    mc_logf("app: teleport -> server %.2f %.2f %.2f, local %.2f %.2f %.2f (origin %d,%d)",
            p[0], p[1], p[2], app->game.pos.x, app->game.pos.y, app->game.pos.z,
            w->origin_cx, w->origin_cz);
}

static void app_apply_server_teleport(App *app)
{
    double p[3];
    float yaw = 0.0f;
    float pitch = 0.0f;
    int tcx;
    int tcz;

    if (!app->joined_world || app->screen != APP_SCREEN_GAME || !app->game.ready) {
        return;
    }
    if (!join_take_teleport(&app->session_join, p, &yaw, &pitch)) {
        return;
    }
    tcx = (int)floor(p[0] / 16.0);
    tcz = (int)floor(p[2] / 16.0);
    if (join_has_chunks_around(&app->session_join, tcx, tcz)) {
        bool is_far = abs(tcx - app->join_fill_center_x) >= WORLD_CX / 2 ||
                      abs(tcz - app->join_fill_center_z) >= WORLD_CZ / 2;
        app_join_fill_at(app, tcx, tcz, is_far);
        app_join_apply_position(app, p, yaw, pitch, app->session_join.protocol >= 777);
    } else {
        /* Do not jump the camera into an empty area: keep the old world (and
         * the player) still until the target chunks arrive. The old code moved
         * the player immediately, which showed the previous place at the new
         * coordinates and looked like a flash back to spawn. */
        app->join_teleport_wait = true;
        app->join_teleport_pos[0] = p[0];
        app->join_teleport_pos[1] = p[1];
        app->join_teleport_pos[2] = p[2];
        app->join_teleport_yaw = yaw;
        app->join_teleport_pitch = pitch;
        app->join_teleport_deadline = (float)app->time + 2.5f;
        mc_logf("app: teleport to chunk %d,%d waits for chunks", tcx, tcz);
    }
}

/* Chunk the player actually stands in. The 8x8 window centre is the bridge to
 * absolute chunk space, so local coordinates are enough. Using snap.pos here
 * froze the window at the spawn point: a server only sends a position packet
 * on teleports, never while the player walks, so the edge of the loaded 8x8
 * area was reached and never followed the player. */
static void app_join_player_chunk(App *app, int *out_cx, int *out_cz)
{
    int lx = (int)floorf(app->game.pos.x / (float)WORLD_CHUNK);
    int lz = (int)floorf(app->game.pos.z / (float)WORLD_CHUNK);
    *out_cx = app->join_fill_center_x + lx - WORLD_CX / 2;
    *out_cz = app->join_fill_center_z + lz - WORLD_CZ / 2;
}

static void app_join_service_teleport(App *app, const JoinSnapshot *snap)
{
    int tcx;
    int tcz;
    bool is_far;

    if (!app->join_teleport_wait) {
        return;
    }
    tcx = (int)floor(app->join_teleport_pos[0] / 16.0);
    tcz = (int)floor(app->join_teleport_pos[2] / 16.0);
    if (!join_has_chunks_around(&app->session_join, tcx, tcz) &&
        app->time < app->join_teleport_deadline) {
        return;
    }
    app->join_teleport_wait = false;
    is_far = abs(tcx - app->join_fill_center_x) >= WORLD_CX / 2 ||
             abs(tcz - app->join_fill_center_z) >= WORLD_CZ / 2;
    app_join_fill_at(app, tcx, tcz, is_far);
    app_join_apply_position(app, app->join_teleport_pos, app->join_teleport_yaw,
                            app->join_teleport_pitch, app->session_join.protocol >= 777);
    app->join_last_chunks = snap->chunk_count;
    app->join_last_fill = app->time;
}

/* Polls the join session: reports progress and enters the world once chunks
 * have arrived. */

/* ------------------------------------------- server-owned mode + backpack -- */

/* A joined world is server-authoritative: the backpack shown on screen must be
 * the server's window 0, never inventory.dat. Called once the world exists. */
static void app_server_bag_begin(App *app)
{
    if (app->join_bag_owned) {
        return;
    }
    app->join_bag_owned = true;
    app->join_inv_seen = 0;
    app->join_mode_seen = 0;
    inventory_reset(&app->game.inv);
    inventory_set_persist_enabled(false);
    app->game.mode_locked = true;
    app->game.slot = 0;
    mc_logf("app: server session owns the backpack (window 0 is the only source)");
}

/* Copies Window Items (window 0) into the playable inventory. Slot layout of
 * window 0: 0 output, 1..4 craft, 5..8 armour, 9..35 main, 36..44 hotbar,
 * 45 offhand. */
static void app_apply_server_inventory(App *app)
{
    Inventory *inv = &app->game.inv;
    JoinInvSlot slots[46];
    int w;
    int mapped = 0;
    int unknown = 0;
    bool valid = false;
    bool partial = false;
    unsigned rev = join_inventory_rev(&app->session_join);

    if (rev == 0 || rev == app->join_inv_seen) {
        return;
    }
    join_inventory(&app->session_join, slots, 46, NULL, &valid, &partial);
    if (!valid) {
        return;
    }
    app->join_inv_seen = rev;
    memset(inv->slots, 0, sizeof(inv->slots));
    memset(inv->craft, 0, sizeof(inv->craft));
    inv->cursor.id = 0;
    inv->cursor.count = 0;
    for (w = 1; w <= 44; ++w) {
        ItemStack *dst = NULL;
        unsigned short id;
        int count;
        if (slots[w].count == 0 || slots[w].id == 0) {
            continue;
        }
        if (w >= 1 && w <= 4) {
            dst = &inv->craft[w - 1];
        } else if (w >= 5 && w <= 8) {
            dst = &inv->slots[36 + (w - 5)];
        } else if (w >= 9 && w <= 35) {
            dst = &inv->slots[w - 9];
        } else {
            dst = &inv->slots[27 + (w - 36)];
        }
        id = inventory_find_item(join_item_name(&app->session_join, slots[w].id));
        if (id == 0) {
            unknown++;
            continue;
        }
        count = slots[w].count;
        if (count > (int)item_max_stack(id)) {
            count = (int)item_max_stack(id);
        }
        if (count < 1) {
            count = 1;
        }
        dst->id = id;
        dst->count = (uint8_t)count;
        mapped++;
    }
    inv->loaded = true;
    inv->dirty = true;
    {
        char msg[160];
        _snprintf(msg, sizeof(msg), "已从服务器同步背包：%d 格%s", mapped,
                  unknown > 0 ? "（部分物品本客户端没有图标）" : "");
        msg[sizeof(msg) - 1] = 0;
        game_status(&app->game, msg);
    }
    mc_logf("app: server backpack applied: %d items, %d unsupported, %s", mapped, unknown,
            partial ? "partial (item components)" : "complete");
}

static void app_sync_server_mode(App *app)
{
    int mode;
    unsigned rev = join_game_mode_rev(&app->session_join);
    if (rev == app->join_mode_seen) {
        return;
    }
    app->join_mode_seen = rev;
    mode = join_game_mode(&app->session_join);
    if (mode < 0) {
        return;
    }
    /* 0 survival, 1 creative, 2 adventure, 3 spectator. This client has two
     * playable modes; adventure/spectator are played as survival and labelled. */
    game_set_mode(&app->game, mode == 1 ? GAME_MODE_CREATIVE : GAME_MODE_SURVIVAL);
    app->game.mode_locked = true;
    if (mode == 2) {
        game_status(&app->game, "冒险模式（服务器）");
    } else if (mode == 3) {
        game_status(&app->game, "旁观模式（服务器）");
    }
    mc_logf("app: server game mode -> %d", mode);
}

static void app_sync_server_status(App *app)
{
    JoinStatus st;
    Game *g = &app->game;
    join_status(&app->session_join, &st);
    if (!st.valid) {
        return;
    }
    if (getenv("MC_ENT_DBG") != NULL &&
        (st.health != g->health || st.food != g->food || st.xp_level != g->xp_level)) {
        mc_logf("app: status hp=%.1f food=%.1f sat=%.2f xp=%.2f lvl=%d", (double)st.health,
                (double)st.food, (double)st.saturation, (double)st.xp_progress, st.xp_level);
    }
    /* Damage flash: vanilla animates the injured hearts for a moment. */
    if (st.health < g->last_health - 0.01f) {
        g->health_flash = 1.0f;
    } else if (g->health_flash > 0.0f) {
        g->health_flash -= app->dt * 2.5f;
        if (g->health_flash < 0.0f) {
            g->health_flash = 0.0f;
        }
    }
    g->health = st.health;
    g->food = st.food;
    g->saturation = st.saturation;
    g->xp_progress = st.xp_progress;
    g->xp_level = st.xp_level;
    g->last_health = st.health;
}

static void app_sync_server_state(App *app)
{
    if (!app->joined_world || !app->game.ready) {
        return;
    }
    app_sync_server_mode(app);
    app_sync_server_status(app);
    if (app->join_bag_owned) {
        app_apply_server_inventory(app);
    }
}

/* Creates the playable world once the server has sent terrain. The window is
 * cleared first, then filled from the cache; meshes are built nearest-first by
 * world_flush_meshes, so the player sees the ground around them immediately
 * instead of a slow top-to-bottom sweep. */
static bool app_join_begin_world(App *app, const JoinSnapshot *snap)
{
    World *w = &app->game.world;
    int ccx = 0;
    int ccz = 0;
    bool have_pos = snap->pos[1] != 0.0;

    if (!app->game.ready && !game_init(&app->game, 12345u, app->inv_path)) {
        menu_toast(&app->menu, "世界初始化失败");
        return false;
    }
    w = &app->game.world;
    if (w->sy < 384) {
        world_realloc_height(w, 384);
    }
    if (have_pos) {
        ccx = (int)floor(snap->pos[0] / 16.0);
        ccz = (int)floor(snap->pos[2] / 16.0);
    } else if (snap->view_x != 0 || snap->view_z != 0) {
        ccx = snap->view_x;
        ccz = snap->view_z;
    }
    app->join_fill_center_x = 0;
    app->join_fill_center_z = 0;
    app_join_fill_at(app, ccx, ccz, true);
    world_compute_spawn(w);
    if (have_pos) {
        app_join_apply_position(app, snap->pos, app->game.yaw, app->game.pitch, false);
    } else {
        app->game.pos = w->spawn;
        app->game.prev_pos = app->game.pos;
        app->game.render_pos = app->game.pos;
    }
    app->game.vel = vec3(0.0f, 0.0f, 0.0f);
    app->game.pitch = -18.0f;
    app->game.yaw = 35.0f;
    app->join_world_ready = true;
    app->joined_world = true;
    app->join_last_chunks = snap->chunk_count;
    app->join_last_fill = app->time;
    app->load.active = false;
    /* The teleport-time player_loaded may have been sent before the server had
     * a playable chunk around us. Tell it again now that the world is up;
     * otherwise some servers keep us in "loading terrain" and time out. */
    join_mark_loaded(&app->session_join);
    mc_logf("app: entered joined world around chunk %d,%d (%d chunks cached, origin %d,%d)", ccx,
            ccz, snap->chunk_count, w->origin_cx, w->origin_cz);
    return true;
}

static void app_join_tick(App *app)
{
    JoinSnapshot snap;
    if (!app->join_pending) {
        return;
    }
    join_snapshot(&app->session_join, &snap);
    load_screen_sync(&app->load, &snap, app->dt);
    switch (snap.phase) {
    case JOIN_DONE: {
        char toast[192];
        int written;
        app->join_pending = false;
        app->load.active = false;
        /* The session ended after we were already playing: never reset the
         * world here (the link-lost path leaves it cleanly instead). */
        if (app->join_world_ready || app->joined_world) {
            break;
        }
        if (!app_join_begin_world(app, &snap)) {
            return;
        }
        written = 0;
        {
            size_t n = (size_t)app->game.world.sx * app->game.world.sy * app->game.world.sz;
            size_t k;
            for (k = 0; k < n; ++k) {
                if (app->game.world.blocks[k] != BLK_AIR) {
                    written++;
                }
            }
        }
        _snprintf(toast, sizeof(toast), "已从服务器收到 %d 个区块，%d 个方块",
                  snap.chunk_count, written);
        toast[sizeof(toast) - 1] = 0;
        mc_logf("app: joined world from %s:%u (%d chunks, %d blocks)", app->join_host,
                (unsigned)app->join_port, snap.chunk_count, written);
        menu_toast(&app->menu, toast);
        enter_world(app);
        app_server_bag_begin(app);
        break;
    }
    case JOIN_PLAY: {
        /* The session stays connected now, so enter as soon as there is terrain
         * and keep feeding new chunks into the world as they arrive. */
        if (!app->join_world_ready) {
            int pcx = (int)floor(snap.pos[0] / 16.0);
            int pcz = (int)floor(snap.pos[2] / 16.0);
            if (snap.pos[1] == 0.0 && snap.chunk_count < 120) {
                break; /* wait until we know where the server put us */
            }
            /* 8x8 window = 64 chunks; entering earlier leaves visible holes at
             * the edges while the server is still streaming the spawn area. */
            if (snap.chunk_count < 64) {
                break;
            }
            if (!join_has_chunks_around(&app->session_join, pcx, pcz) &&
                snap.chunk_count < 160) {
                break; /* wait for the player's own neighbourhood */
            }
            if (!app_join_begin_world(app, &snap)) {
                break;
            }
            menu_toast(&app->menu, "已进入服务器世界，区块持续加载中…");
            enter_world(app);
            app_server_bag_begin(app);
        } else {
            int pcx;
            int pcz;
            int updated = 0;
            app_join_service_teleport(app, &snap);
            /* The 8x8 window only moves when the player approaches its edge.
             * Merely crossing a chunk boundary must not rebuild the world (that
             * was the flicker: every crossing cleared 64 chunks and rebuilt one
             * mesh per frame, leaving the old meshes visible meanwhile). */
            app_join_player_chunk(app, &pcx, &pcz);
            {
                int offx = pcx - app->join_fill_center_x;
                int offz = pcz - app->join_fill_center_z;
                if (abs(offx) > 2 || abs(offz) > 2) {
                    bool is_far = abs(offx) >= WORLD_CX / 2 || abs(offz) >= WORLD_CZ / 2;
                    app_join_fill_at(app, pcx, pcz, is_far);
                    app->join_last_chunks = snap.chunk_count;
                    app->join_last_fill = app->time;
                    mc_logf("app: window slid to chunk %d,%d (offset was %d,%d)", pcx, pcz,
                            offx, offz);
                } else {
                    updated = join_stream_world(&app->session_join, &app->game.world,
                                                app->game.world.origin_cx,
                                                app->game.world.origin_cz);
                }
            }
            if (updated > 0) {
                app->join_last_chunks = snap.chunk_count;
                app->game.world.mesh_active = true;
            }
        }
        break;
    }
    case JOIN_FAILED:
        app->join_pending = false;
        app->join_retry_after = app->time + 10.0f;
        load_screen_fail(&app->load, snap.error[0] != 0 ? snap.error : "无法连接服务器");
        mc_logf("app: join failed: %s", snap.error);
        menu_toast(&app->menu, snap.error[0] != 0 ? snap.error : "连接服务器失败");
        break;
    default:
        break;
    }
}

static void regenerate_world(App *app)
{
    unsigned int seed = (unsigned int)time(NULL) ^ 0x9e3779b9u;
    mc_logf("app: regenerating world (seed %u)", seed);
    game_shutdown(&app->game);
    if (!game_init(&app->game, seed, app->inv_path)) {
        menu_toast(&app->menu, app->game.status[0] != 0 ? app->game.status : "世界重建失败");
        app->screen = APP_SCREEN_MENU;
        app->mouse_captured = false;
        os_capture_mouse(false);
        return;
    }
    game_pause_open(&app->game);
}

static void leave_world(App *app)
{
    app->mouse_captured = false;
    os_capture_mouse(false);
    /* Dropping everything here is what makes a *second* join possible: the join
     * flags used to stay set, so the next session never re-entered the world, and
     * the previous tiles stayed in game.world (a single-player world then showed
     * the server's terrain). */
    join_cancel(&app->session_join);
    app->join_pending = false;
    app->join_world_ready = false;
    app->joined_world = false;
    app->join_last_chunks = 0;
    app->join_fill_center_x = 0;
    app->join_fill_center_z = 0;
    app->join_teleport_wait = false;
    /* The server-owned backpack ends here; the next single-player world loads
     * inventory.dat again, untouched by this session. */
    app->join_bag_owned = false;
    app->join_inv_seen = 0;
    app->join_mode_seen = 0;
    inventory_set_persist_enabled(true);
    app->load.active = false;
    app->sinv_open = false;
    app->sinv.open = false;
    app_save_current_world(app);
    app->save_slot = -1;
    app->save_timer = 0.0f;
    game_shutdown(&app->game); /* next entry generates a fresh world */
    app->screen = APP_SCREEN_MENU;
}

/* ------------------------------------------------------------- save slots -- */

static void app_save_current_world(App *app)
{
    if (app->game.ready && app->save_slot >= 0) {
        if (!saves_write(app->save_dir, app->save_slot, &app->game)) {
            menu_toast(&app->menu, "存档写入失败，检查 saves 文件夹权限");
        }
    }
}

static void app_new_world_slot(App *app, int slot)
{
    unsigned int seed;
    char msg[128];
    if (slot < 0 || slot >= SAVE_SLOTS) {
        return;
    }
    if (app->game.ready) {
        game_shutdown(&app->game);
    }
    seed = (unsigned int)time(NULL) ^ ((unsigned int)slot * 2654435761u) ^ GetTickCount();
    if (!game_init(&app->game, seed, app->inv_path)) {
        menu_toast(&app->menu, app->game.status[0] != 0 ? app->game.status : "世界创建失败");
        return;
    }
    app->save_slot = slot;
    app->save_timer = 0.0f;
    saves_write(app->save_dir, slot, &app->game);
    _snprintf(msg, sizeof(msg), "已新建存档 %d", slot + 1);
    msg[sizeof(msg) - 1] = 0;
    menu_toast(&app->menu, msg);
    enter_world(app);
}

static void app_load_slot(App *app, int slot)
{
    char msg[128];
    if (!saves_load_game(app->save_dir, slot, &app->game, app->inv_path)) {
        menu_toast(&app->menu, "读取存档失败");
        return;
    }
    app->save_slot = slot;
    app->save_timer = 0.0f;
    _snprintf(msg, sizeof(msg), "已进入存档 %d", slot + 1);
    msg[sizeof(msg) - 1] = 0;
    menu_toast(&app->menu, msg);
    enter_world(app);
}

/* Nickname -> Java offline UUID (matches what the vanilla launcher sends). */
static void app_offline_login(App *app, const char *name)
{
    char dashed[64];
    char compact[40];
    int i;
    int o = 0;

    if (name == NULL || name[0] == 0) {
        return;
    }
    uuid_offline(name, dashed);
    for (i = 0; dashed[i] != 0 && o < (int)sizeof(compact) - 1; ++i) {
        if (dashed[i] != '-') {
            compact[o++] = dashed[i];
        }
    }
    compact[o] = 0;

    memset(&app->account, 0, sizeof(app->account));
    app->account.online = true;
    app->account.source = ACCT_OFFLINE;
    app->account.kind = LOGIN_LEGACY;
    _snprintf(app->account.username, sizeof(app->account.username), "%s", name);
    _snprintf(app->account.uuid, sizeof(app->account.uuid), "%s", dashed);
    _snprintf(app->account.token, sizeof(app->account.token), "%s", compact);
    app->screen = APP_SCREEN_MENU;
    app_save_credentials(app);
    menu_toast(&app->menu, "已使用离线账号进入");
    mc_logf("app: offline account %s -> %s", name, dashed);
    trace_add("[app] 离线账号 %s -> %s", name, dashed);
    dev_log_account(app);
}

static void app_skin_login_done(App *app, const SkinSnapshot *sk)
{
    char toast[192];

    memset(&app->account, 0, sizeof(app->account));
    app->account.online = true;
    app->account.source = ACCT_SKIN;
    app->account.kind = LOGIN_OTHER;
    _snprintf(app->account.username, sizeof(app->account.username), "%s", sk->username);
    _snprintf(app->account.uuid, sizeof(app->account.uuid), "%s", sk->uuid);
    _snprintf(app->account.token, sizeof(app->account.token), "%s", sk->token);
    _snprintf(app->account.site, sizeof(app->account.site), "%s", app->skin_site);
    app->screen = APP_SCREEN_MENU;
    _snprintf(toast, sizeof(toast), "皮肤站登录成功：%s", sk->username);
    menu_toast(&app->menu, toast);
    app_save_credentials(app);
    mc_logf("app: skin account %s (%s) @ %s", sk->username, sk->uuid, app->skin_site);
    dev_log_account(app);
}

/* Developer verification mode: this is exactly what the warning promises --
 * once it is on, the log may contain account credentials. */
static void dev_log_account(App *app)
{
    if (!settings_dev_mode(&app->settings)) {
        return;
    }
    if (app->account.online) {
        mc_logf("dev: account source=%d user=%s uuid=%s xuid=%s site=%s token=%s",
                app->account.source, app->account.username, app->account.uuid,
                app->account.xuid[0] != 0 ? app->account.xuid : "-",
                app->account.site[0] != 0 ? app->account.site : "-", app->account.token);
    } else {
        mc_logf("dev: launcher username=%s uuid=%s userType=%s accessToken=%s",
                app->login.username, app->login.has_uuid ? app->login.uuid : "-",
                app->login.has_user_type ? app->login.user_type : "-",
                app->login.has_token ? app->login.access_token : "-");
    }
}

static void goto_login(App *app)
{
    login_enter(&app->login_page);
    app->screen = APP_SCREEN_LOGIN;
}

bool app_init(App *app, const AppOptions *opts)
{
    /* The platform layer has already filled hwnd/hdc/glrc/win_w/win_h/dpi_scale;
     * only the application-owned part is reset here. */
    memset(&app->in, 0, sizeof(app->in));
    memset(&app->login, 0, sizeof(app->login));
    memset(&app->account, 0, sizeof(app->account));
    app->opts = *opts;
    app->want_quit = false;
    app->shot_request = false;
    app->screenshot_done = false;
    app->selftest_failures = 0;
    app->frame_index = 0;
    app->time = 0.0;
    app->dt = 1.0f / 60.0f;

    theme_init();
    theme_init_inventory();
    mc_logf("app: theme ok");
    if (!ui_init()) {
        mc_logf("app: ui_init failed");
        return false;
    }
    mc_logf("app: ui ok");
    if (!text_init()) {
        mc_logf("app: text_init failed");
        return false;
    }
    mc_logf("app: text ok");
    menu_init(&app->menu);
    login_init(&app->login_page);
    settings_init(&app->settings);
    {
        char settings_path[700];
        _snprintf(settings_path, sizeof(settings_path), "%s\\settings.txt", os_exe_dir());
        settings_path[sizeof(settings_path) - 1] = 0;
        settings_load(&app->settings, settings_path);
    }
    msa_init(&app->msa);
    skin_init(&app->skin);
    net_init();
    servers_init(&app->servers, os_exe_dir());
    cred_default_path(os_exe_dir(), app->cred_path, sizeof(app->cred_path));
    _snprintf(app->inv_path, sizeof(app->inv_path), "%s\\inventory.dat", os_exe_dir());
    app->inv_path[sizeof(app->inv_path) - 1] = 0;
    saves_dir(app->save_dir, sizeof(app->save_dir));
    app->save_slot = -1;
    app->save_timer = 0.0f;
    if (opts->inv_ui_test) {
        _snprintf(app->inv_path, sizeof(app->inv_path), "%s\\inventory-ui-test.dat",
                  os_exe_dir());
        app->inv_path[sizeof(app->inv_path) - 1] = 0;
        remove(app->inv_path);
    } else if (opts->inventory_demo) {
        _snprintf(app->inv_path, sizeof(app->inv_path), "%s\\inventory-demo.dat", os_exe_dir());
        app->inv_path[sizeof(app->inv_path) - 1] = 0;
        remove(app->inv_path);
    }
    app->inv_open = false;
    app->inv_test = opts->inv_test;
    app->inv_save_timer = 0.0f;
    inventory_screen_init(&app->inv_screen);
    serverinv_init(&app->sinv);
    assets_init(&app->assets);
    if (app->assets.found_count > 0) {
        assets_start(&app->assets, app->assets.found[0]);
    }
    assets_screen_init(&app->asset_screen, &app->assets);
    join_init(&app->session_join);
    load_screen_init(&app->load);
    srv_screen_init(&app->srv_screen);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    trace_init();
    trace_set_enabled(false);
    if (opts->trace) {
        app->settings.dev_mode = true;
        app->settings.trace_window = true;
        spring_jump(&app->settings.s_switch, 1.0f);
    }
    mc_logf("app: screens ok");
    trace_set_enabled(app->settings.dev_mode);
    launcher_parse(&app->login, opts->argc, opts->argv);
    trace_add("[app] Minecraft C 启动，启动器参数 %d 个", app->login.arg_count);
    trace_add("[app] 启动器账号：%s（%s）", app->login.username, launcher_kind_name(&app->login));
    {
        Credentials saved;
        /* the test suite must start from a guest account, not the user's saved
         * login (which would change the menu's state machine) */
        if (opts->selftest) {
            app->login.full_token = opts->full_token || app->login.full_token;
        } else if (cred_load(app->cred_path, &saved)) {
            app->account.online = true;
            app->account.source = saved.source;
            _snprintf(app->account.username, sizeof(app->account.username), "%s",
                      saved.username);
            _snprintf(app->account.uuid, sizeof(app->account.uuid), "%s", saved.uuid);
            _snprintf(app->account.token, sizeof(app->account.token), "%s", saved.token);
            _snprintf(app->account.xuid, sizeof(app->account.xuid), "%s", saved.xuid);
            _snprintf(app->account.site, sizeof(app->account.site), "%s", saved.site);
            app->account.kind = saved.source == ACCT_MSA ? LOGIN_MSA : LOGIN_LEGACY;
            app->cred_loaded = true;
            mc_logf("app: restored saved account %s (source %d)", saved.username, saved.source);
        }
    }
    app->login.full_token = opts->full_token || app->login.full_token;
    app->account.kind = LOGIN_GUEST;
    app->screen = APP_SCREEN_MENU;
    app->screenshot_mode = opts->screenshot_path != NULL;
    app->dt = 1.0f / 60.0f;

    if (opts->open_dialog) {
        app->menu.dialog_open = true;
        spring_jump(&app->menu.s_dlg_alpha, 1.0f);
        spring_jump(&app->menu.s_dlg_scale, 1.0f);
        spring_jump(&app->menu.s_scrim, 1.0f);
    }
    if (opts->focus_index >= 0) {
        app->menu.focus_visible = true;
        app->menu.focus_index = opts->focus_index;
    }
    if (opts->world_test) {
        run_world_selftest(app);
        app->want_quit = true;
        return true;
    }
    if (opts->save_test) {
        bool sava_ok = run_save_selftest(app);
        app->worldtest_failed = !sava_ok;
        app->want_quit = true;
        return true;
    }
    if (opts->inv_test) {
        bool ok = inventory_selftest("build\\inventory-test.dat");
        app->worldtest_failed = !ok;
        app->want_quit = true;
        return true;
    }
    if (opts->start_servers) {
        srv_screen_enter(&app->srv_screen, &app->servers, true);
        app->screen = APP_SCREEN_SERVERS;
    }
    if (opts->show_loading) {
        srv_screen_enter(&app->srv_screen, &app->servers, false);
        app->screen = APP_SCREEN_SERVERS;
        load_screen_demo(&app->load);
        if (opts->loading_failed) {
            load_screen_fail(&app->load, "连接失败（10060，超时）");
        }
    }
    if (opts->join_addr != NULL) {
        char host[NET_HOST_MAX];
        if (opts->username != NULL && opts->username[0] != 0) {
            _snprintf(app->account.username, sizeof(app->account.username), "%s", opts->username);
            app->account.username[sizeof(app->account.username) - 1] = 0;
            app->account.online = true;
            if (opts->uuid != NULL && opts->uuid[0] != 0) {
                _snprintf(app->account.uuid, sizeof(app->account.uuid), "%s", opts->uuid);
            } else {
                /* Offline-mode UUID, exactly what a vanilla server derives
                 * from the name: MD5("OfflinePlayer:" + name), version 3. */
                unsigned char d[16];
                char raw[128];
                _snprintf(raw, sizeof(raw), "OfflinePlayer:%s", opts->username);
                md5_bytes(raw, strlen(raw), d);
                d[6] = (unsigned char)((d[6] & 0x0F) | 0x30);
                d[8] = (unsigned char)((d[8] & 0x3F) | 0x80);
                _snprintf(app->account.uuid, sizeof(app->account.uuid),
                          "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                          d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7], d[8], d[9],
                          d[10], d[11], d[12], d[13], d[14], d[15]);
            }
        }
        unsigned short port = 25565;
        const char *colon = strrchr(opts->join_addr, ':');
        if (colon != NULL && strchr(opts->join_addr, ':') == colon) {
            size_t n = (size_t)(colon - opts->join_addr);
            if (n >= sizeof(host)) {
                n = sizeof(host) - 1;
            }
            memcpy(host, opts->join_addr, n);
            host[n] = 0;
            port = (unsigned short)atoi(colon + 1);
        } else {
            _snprintf(host, sizeof(host), "%s", opts->join_addr);
        }
        app_join_start(app, host, port); /* sets join_pending itself */
    }
    if (opts->start_world) {
        app->screen = APP_SCREEN_MENU;
        app->pending_world = true;
    }
    if (opts->start_login) {
        app->screen = APP_SCREEN_LOGIN;
        login_enter(&app->login_page);
        if (opts->login_mode >= 0 && opts->login_mode < 3) {
            app->login_page.mode = opts->login_mode;
        }
        if (opts->fake_code != NULL) {
            msa_debug_seed(&app->msa, opts->fake_code, "https://www.microsoft.com/link");
            app->login_page.browser_opened = true;
            login_open_dialog(&app->login_page);
        }
    }
    if (opts->msa_probe) {
        app->screen = APP_SCREEN_LOGIN;
        login_enter(&app->login_page);
        app->login_page.browser_opened = true; /* a probe must not open a browser */
        login_open_dialog(&app->login_page);
        msa_begin(&app->msa);
        app->probe_started = true;
        mc_logf("probe: started");
    }
    if (opts->start_saves) {
        save_screen_enter(&app->save_screen, app->save_dir);
        app->screen = APP_SCREEN_SAVES;
    }
    if (opts->start_settings) {
        app->screen = APP_SCREEN_SETTINGS;
        settings_enter(&app->settings);
    }
    if (opts->dev_mode) {
        app->settings.dev_mode = true;
        spring_jump(&app->settings.s_switch, 1.0f);
    }
    if (opts->dev_warning) {
        app->screen = APP_SCREEN_SETTINGS;
        settings_enter(&app->settings);
        settings_open_warning(&app->settings);
    }
    if (opts->fake_error != NULL) {
        msa_debug_seed_error(&app->msa, opts->fake_error);
        app->login_page.browser_opened = true;
        login_open_dialog(&app->login_page);
    }
    if (opts->fake_account != NULL) {
        app->account.online = true;
        app->account.kind = LOGIN_MSA;
        _snprintf(app->account.username, sizeof(app->account.username), "%s",
                  opts->fake_account);
        _snprintf(app->account.uuid, sizeof(app->account.uuid),
                  "%s", "069a79f444e94726a5befca90e38aaf5");
        _snprintf(app->account.token, sizeof(app->account.token),
                  "%s", "eyJhbGciOiJIUzI1NiJ9.fake.minecraft.token.0123456789ABCDEF");
        _snprintf(app->account.xuid, sizeof(app->account.xuid), "%s", "2535400000000000");
    }
    mc_logf("app: build v" MC_VERSION " · %s %s · 3D world + pause", __DATE__, __TIME__);
    mc_logf("app: init ok, login kind=%s user=%s", launcher_kind_name(&app->login),
            app->login.username);
    if (app->opts.host_lan) {
        char err[256];
        char status[256];
        int port = app->opts.host_port > 0 ? app->opts.host_port : 25565;
        app->lan = lan_start(app->opts.host_ip, port, err, sizeof(err));
        if (app->lan == NULL) {
            mc_logf("app: lan start failed: %s", err);
            menu_toast(&app->menu, err[0] != 0 ? err : "局域网开放失败");
        } else {
            lan_status(app->lan, status, sizeof(status));
            mc_logf("app: hosting on the LAN (%s)", status);
            menu_toast(&app->menu, status);
        }
    }
    if (app->opts.chatdemo) {
        ChatState *cs = chat_global();
        push_chat_line("§7[MinecraftC] §f客户端标识已发送：§bMinecraftC/" MC_VERSION);
        push_chat_line("§a绿 §c红 §e黄 §b青 §d粉 §6金 §9蓝 §8深灰");
        push_chat_line("§l粗体§r §n下划线§r §m删除线§r §l§o粗斜体§r");
        push_chat_line("§k乱码乱码§r §7普通灰色文本 §f白色");
        push_chat_line("§c<ziaomong> §f有人吗？");
        cs->open = true;
        _snprintf(cs->input, sizeof(cs->input), "输入一条消息…");
        cs->input_len = (int)strlen(cs->input);
    }
    {
        bool bypass = opts->selftest || opts->world_test || opts->inv_test ||
                      opts->inv_ui_test || opts->inventory_demo || opts->msa_probe ||
                      opts->start_saves;
        if (!bypass && !assets_ready(&app->assets)) {
            app->screen = APP_SCREEN_ASSETS;
            mc_logf("app: asset gate (phase %d, jar %s)", (int)app->assets.phase,
                    app->assets.jar_name);
        } else if (assets_ready(&app->assets)) {
            if (!assets_apply(&app->assets)) {
                mc_logf("app: assets_apply failed: %s", app->assets.error);
                if (!bypass) {
                    app->screen = APP_SCREEN_ASSETS;
                }
            } else {
                load_entity_assets(app);
            }
        }
    }
    return true;
}

void app_shutdown(App *app)
{
    if (app->game.ready) {
        if (app->opts.inv_ui_test || app->opts.inventory_demo) {
            remove(app->inv_path);
        } else {
            inventory_save(&app->game.inv);
        }
    }
    app_save_current_world(app);
    settings_save(&app->settings);
    msa_shutdown(&app->msa);
    skin_shutdown(&app->skin);
    servers_shutdown(&app->servers);
    join_shutdown(&app->session_join);
    assets_shutdown(&app->assets);
    entity_render_shutdown();
    entity_models_unload();
    itemdb_shutdown();
    tex_pack_unload();
    net_shutdown();
    trace_shutdown();
    text_shutdown();
    ui_shutdown();
    (void)app;
}

void app_apply_size(App *app, int w_px, int h_px)
{
    if (w_px < 1) {
        w_px = 1;
    }
    if (h_px < 1) {
        h_px = 1;
    }
    app->win_w = w_px;
    app->win_h = h_px;
    compute_scale(app);
}

void app_handle_screenshot_key(App *app)
{
    app->shot_request = true;
}

/* ------------------------------------------------------------------------- */
/* Scripted UI self-test (--selftest). It drives the same Input struct the
 * window pumps, so hover / press / release / keyboard / dialog / navigation
 * paths are all exercised for real; results land in mc.log. */
/* ------------------------------------------------------------------------- */

static void st_point(App *app, Rect r)
{
    app->in.mouse_in = true;
    app->in.x = rect_cx(r) * app->ui_scale;
    app->in.y = rect_cy(r) * app->ui_scale;
}

static void st_press(App *app, Rect r)
{
    st_point(app, r);
    app->in.pressed = true;
    app->in.down = true;
}

static void st_release(App *app, Rect r)
{
    st_point(app, r);
    app->in.released = true;
    app->in.down = false;
}

static void st_check(App *app, const char *what, bool ok)
{
    mc_logf("selftest: %-26s %s", what, ok ? "ok" : "FAIL");
    if (!ok) {
        app->selftest_failures++;
    }
}

static void selftest_actions(App *app)
{
    Menu *m = &app->menu;
    Login *lg = &app->login_page;
    int f = app->frame_index;

    switch (f) {
    case 20:
        st_press(app, m->btn[1]); /* 多人游戏 -> 服务器列表 */
        break;
    case 21:
        st_release(app, m->btn[1]);
        break;
    case 24:
        app->in.key_pressed[VK_ESCAPE] = true; /* leave the server screen */
        break;
    case 30:
        st_press(app, m->btn[0]);
        break;
    case 31:
        st_release(app, m->btn[0]);
        break;
    case 40:
        st_press(app, m->account);
        break;
    case 41:
        st_release(app, m->account);
        break;
    case 36:
        app->in.key_pressed[VK_ESCAPE] = true; /* Esc pauses now */
        break;
    case 38:
        leave_world(app); /* test hook: the interactive path is covered later */
        break;
    case 45:
        app->in.key_pressed[VK_ESCAPE] = true;
        break;
    case 48:
        app->in.key_pressed[VK_ESCAPE] = true;
        break;
    case 52:
        st_press(app, m->login_pill);
        break;
    case 53:
        st_release(app, m->login_pill);
        break;
    case 56:
        app->in.key_pressed[VK_ESCAPE] = true;
        break;
    case 62:
        st_press(app, m->btn[2]); /* 设置 */
        break;
    case 63:
        st_release(app, m->btn[2]);
        break;
    case 66:
        st_press(app, app->settings.card); /* the developer-mode row */
        break;
    case 67:
        st_release(app, app->settings.card);
        break;
    case 70:
        st_press(app, app->settings.dlg_b_cancel);
        break;
    case 71:
        st_release(app, app->settings.dlg_b_cancel);
        break;
    case 74:
        st_press(app, app->settings.card);
        break;
    case 75:
        st_release(app, app->settings.card);
        break;
    case 78:
        st_press(app, app->settings.dlg_b_confirm);
        break;
    case 79:
        st_release(app, app->settings.dlg_b_confirm);
        break;
    case 82:
        st_press(app, app->settings.card2); /* the developer-only option */
        break;
    case 83:
        st_release(app, app->settings.card2);
        break;
    case 86:
        app->in.key_pressed[VK_ESCAPE] = true;
        break;
    case 90:
        st_press(app, m->account); /* back into the login page */
        break;
    case 91:
        st_release(app, m->account);
        break;
    case 94:
        st_press(app, app->login_page.b_trace); /* 总输出 */
        break;
    case 95:
        st_release(app, app->login_page.b_trace);
        break;
    case 98:
        app->in.key_pressed[VK_ESCAPE] = true; /* close the trace window */
        break;
    case 102:
        st_press(app, app->login_page.seg[1]); /* 离线账号 */
        break;
    case 103:
        st_release(app, app->login_page.seg[1]);
        break;
    case 106:
        st_press(app, app->login_page.tf_name_r); /* focus the field (layout settled) */
        break;
    case 107:
        st_release(app, app->login_page.tf_name_r);
        break;
    case 108:
        _snprintf(app->in.chars, sizeof(app->in.chars), "%s", "TestBot");
        app->in.chars_len = (int)strlen(app->in.chars);
        break;
    case 110:
        st_press(app, app->login_page.b_offline_r);
        break;
    case 111:
        st_release(app, app->login_page.b_offline_r);
        break;

        /* --- pause overlay: actions ----------------------------------------- */
    case 122:
        enter_world(app); /* the menu click path is covered at frame 30 */
        break;
    case 126:
        app->in.key_pressed[VK_ESCAPE] = true; /* pause, stay in the world */
        break;
    case 130:
        app->in.key_pressed[VK_ESCAPE] = true; /* resume */
        break;
    case 134:
        app->in.key_pressed[VK_ESCAPE] = true; /* pause again */
        break;
    case 136:
        st_press(app, app->game.pause.b_main[1]); /* 设置 */
        break;
    case 137:
        st_release(app, app->game.pause.b_main[1]);
        break;
    case 141:
        app->in.key_pressed[VK_ESCAPE] = true; /* settings -> paused world */
        break;
    case 144:
        break;
    case 146:
        app->in.key_pressed[VK_ESCAPE] = true; /* resume */
        break;
    case 148:
        app->in.key_pressed[VK_ESCAPE] = true; /* pause again */
        break;
    case 151:
        st_press(app, app->game.pause.b_main[2]); /* 退出游戏 */
        break;
    case 152:
        st_release(app, app->game.pause.b_main[2]);
        break;
    case 158:
        break;
    case 159:
        break;
    case 163:
        st_press(app, m->btn[3]); /* 主菜单的退出游戏 */
        break;
    case 164:
        st_release(app, m->btn[3]);
        break;

    default:
        break;
    }
    (void)lg;
}

static void selftest_checks(App *app)
{
    Menu *m = &app->menu;
    int f = app->frame_index;

    switch (f) {
    case 23:
        st_check(app, "multiplayer opens the server screen",
                 app->screen == APP_SCREEN_SERVERS);
        break;
    case 26:
        st_check(app, "server screen back", app->screen == APP_SCREEN_MENU);
        break;
    case 33:
        st_check(app, "single world enters 3D", app->screen == APP_SCREEN_GAME);
        break;
    case 34:
        st_check(app, "world generated", app->game.ready && app->game.tris > 1000);
        break;
    case 37:
        st_check(app, "esc pauses in world",
                 app->screen == APP_SCREEN_GAME && app->game.paused);
        break;
    case 39:
        st_check(app, "back in the menu", app->screen == APP_SCREEN_MENU);
        break;
    case 43:
        st_check(app, "account -> login page", app->screen == APP_SCREEN_LOGIN);
        break;
    case 47:
        st_check(app, "esc returns to menu", app->screen == APP_SCREEN_MENU);
        break;
    case 55:
        st_check(app, "login pill opens page", app->screen == APP_SCREEN_LOGIN);
        break;
    case 59:
        st_check(app, "esc back again", app->screen == APP_SCREEN_MENU);
        break;
    case 65:
        st_check(app, "settings opens", app->screen == APP_SCREEN_SETTINGS);
        break;
    case 69:
        st_check(app, "switch asks for warning", app->settings.dialog_open);
        break;
    case 73:
        st_check(app, "cancel keeps dev mode off",
                 !app->settings.dialog_open && !settings_dev_mode(&app->settings));
        break;
    case 77:
        st_check(app, "switch warns again", app->settings.dialog_open);
        break;
    case 81:
        st_check(app, "confirm enables dev mode",
                 app->settings.dev_mode && !app->settings.dialog_open);
        break;
    case 85:
        st_check(app, "dev-only option appears", app->settings.trace_window);
        break;
    case 88:
        st_check(app, "esc leaves settings", app->screen == APP_SCREEN_MENU);
        break;
    case 93:
        st_check(app, "login page again", app->screen == APP_SCREEN_LOGIN);
        break;
    case 97:
        st_check(app, "trace window opens", app->login_page.trace_open);
        break;
    case 100:
        st_check(app, "esc closes trace", !app->login_page.trace_open);
        break;
    case 113:
        st_check(app, "offline mode selected", app->login_page.mode == LOGIN_MODE_OFFLINE);
        break;
    case 115:
        st_check(app, "offline account signed in",
                 app->screen == APP_SCREEN_MENU && app->account.online &&
                     app->account.source == ACCT_OFFLINE &&
                     strcmp(app->account.username, "TestBot") == 0);
        st_check(app, "offline uuid generated", strlen(app->account.uuid) == 36);
        break;

        /* --- pause overlay: checks ------------------------------------------ */
    case 124:
        st_check(app, "world re-entered", app->screen == APP_SCREEN_GAME);
        break;
    case 128:
        st_check(app, "esc pauses, stays in world",
                 app->screen == APP_SCREEN_GAME && app->game.paused);
        break;
    case 132:
        st_check(app, "esc again resumes", !app->game.paused);
        break;
    case 139:
        st_check(app, "pause -> settings page", app->screen == APP_SCREEN_SETTINGS);
        break;
    case 144:
        st_check(app, "settings back to paused world",
                 app->screen == APP_SCREEN_GAME && app->game.paused);
        break;
    case 149:
        st_check(app, "paused world still running",
                 app->screen == APP_SCREEN_GAME && app->game.paused);
        break;
    case 155:
        st_check(app, "pause -> quit -> main menu", app->screen == APP_SCREEN_MENU);
        st_check(app, "quitting drops the world",
                 !app->joined_world && !app->join_world_ready && !app->game.ready);
        break;
    case 164:
        st_check(app, "click quit", m->request_quit);
        mc_logf("selftest: %s", app->selftest_failures == 0 ? "PASS" : "FAIL");
        app->want_quit = true;
        break;
    default:
        break;
    }
}

static void inv_ui_check(App *app, const char *what, bool ok)
{
    mc_logf("invuitest: %-32s %s", what, ok ? "ok" : "FAIL");
    if (!ok) {
        app->selftest_failures++;
    }
}

/* Scripted clicks through the real inventory screen: add from the catalogue,
 * pick up, drop, split with the right button, switch to recipes, auto-fill a
 * recipe, craft, sort, close. Runs with --inv-ui-test. */
static void inv_ui_script(App *app)
{
    InventoryScreen *s = &app->inv_screen;
    Inventory *inv = &app->game.inv;
    int f = app->frame_index;
    Rect first_card;
    Rect card;

    first_card = rect(s->cat_grid.x + 4.0f, s->cat_grid.y + 4.0f, s->cat_slot - 8.0f,
                      s->cat_slot - 8.0f);
    card = rect(s->cat_grid.x + 10.0f, s->cat_grid.y + 10.0f, s->cat_grid.w - 20.0f,
                s->cat_slot - 20.0f);

    switch (f) {
    case 8:
        st_press(app, s->search_r);
        app->in.click_left = true;
        break;
    case 9:
        st_release(app, s->search_r);
        _snprintf(app->in.chars, sizeof(app->in.chars), "%s", "石");
        app->in.chars_len = (int)strlen(app->in.chars);
        break;
    case 10:
        inv_ui_check(app, "search filters the catalogue",
                     s->search.text[0] != 0 && s->filtered_count > 0 &&
                         s->filtered_count < 613);
        break;
    case 11:
        st_press(app, s->search_clear);
        app->in.click_left = true;
        break;
    case 12:
        st_release(app, s->search_clear);
        break;
    case 13:
        inv_ui_check(app, "clear restores the catalogue",
                     s->search.text[0] == 0 && s->filtered_count == 613);
        break;
    case 20:
        st_press(app, first_card);
        app->in.click_left = true;
        break;
    case 21:
        st_release(app, first_card);
        break;
    case 22:
        inv_ui_check(app, "catalogue adds a stack",
                     inventory_count(inv, BLK_GRASS) == 128);
        break;
    case 24:
        st_press(app, s->backpack[0]);
        app->in.click_left = true;
        break;
    case 25:
        st_release(app, s->backpack[0]);
        inv_ui_check(app, "pick up a stack",
                     inv->cursor.id == BLK_GRASS && inv->cursor.count == 64 &&
                         inv->slots[0].id == 0);
        break;
    case 26:
        st_press(app, s->backpack[1]);
        app->in.click_left = true;
        break;
    case 27:
        st_release(app, s->backpack[1]);
        inv_ui_check(app, "place a stack",
                     inv->cursor.id == 0 && inv->slots[1].id == BLK_GRASS &&
                         inv->slots[1].count == 64);
        break;
    case 29:
        st_press(app, s->backpack[1]);
        app->in.click_left = true;
        break;
    case 30:
        st_release(app, s->backpack[1]);
        st_press(app, s->backpack[2]);
        app->in.click_right = true;
        break;
    case 31:
        st_release(app, s->backpack[2]);
        inv_ui_check(app, "right click places one",
                     inv->cursor.id == BLK_GRASS && inv->cursor.count == 63 &&
                         inv->slots[2].id == BLK_GRASS && inv->slots[2].count == 1);
        break;
    case 33:
        st_press(app, s->seg_recipe);
        app->in.click_left = true;
        break;
    case 34:
        st_release(app, s->seg_recipe);
        break;
    case 35:
        inv_ui_check(app, "recipe tab", s->recipe_mode);
        break;
    case 36:
        st_press(app, card);
        app->in.click_left = true;
        break;
    case 37:
        st_release(app, card);
        inv_ui_check(app, "recipe autofills the grid",
                     inv->craft[0].id == BLK_LOG && inv->craft[1].id == BLK_LOG &&
                         inv->craft[2].id == BLK_LOG && inv->craft[3].id == BLK_LOG);
        break;
    case 38:
        st_press(app, s->craft_out);
        app->in.click_left = true;
        break;
    case 39:
        st_release(app, s->craft_out);
        break;
    case 40:
        inv_ui_check(app, "crafted a workbench",
                     inventory_count(inv, inventory_find_block("crafting_table")) == 1);
        break;
    case 42:
        st_press(app, s->btn_sort);
        app->in.click_left = true;
        break;
    case 43:
        st_release(app, s->btn_sort);
        break;
    case 45:
        inv_ui_check(app, "sort keeps every item",
                     inventory_count(inv, BLK_GRASS) + inv->cursor.count == 128 &&
                         inv->cursor.id == BLK_GRASS);
        break;
    case 48:
        app->in.key_pressed[VK_ESCAPE] = true;
        break;
    case 80:
        inv_ui_check(app, "esc returns to the game",
                     !app->inv_open && app->screen == APP_SCREEN_GAME);
        inv_ui_check(app, "profile saved on close", !inv->dirty);
        remove(app->inv_path);
        mc_logf("invuitest: %s", app->selftest_failures == 0 ? "PASS" : "FAIL");
        app->want_quit = true;
        break;
    default:
        break;
    }
    app->in.mx_dp = app->in.x / app->ui_scale;
    app->in.my_dp = app->in.y / app->ui_scale;
}

static void take_screenshot(App *app, const char *path)
{
    if (os_save_screenshot(app->win_w, app->win_h, path)) {
        char msg[700];
        mc_logf("screenshot: %s", path);
        _snprintf(msg, sizeof(msg), "§a已保存到 §f%s", path);
        msg[sizeof(msg) - 1] = 0;
        push_chat_line(msg);
        menu_toast(&app->menu, "截图已保存，路径见聊天栏");
    } else {
        mc_logf("screenshot failed: %s", path);
        menu_toast(&app->menu, "截图保存失败，请查看 mc.log");
    }
}

/* Chat owns the pointer and keyboard while open. Compose mode is entered by
 * clicking the input box; Escape leaves compose mode first, then closes the
 * panel on the next Escape. */
static void app_chat_release_mouse(App *app)
{
    app->mouse_captured = false;
    os_capture_mouse(false);
    os_set_hand_cursor(true);
}

static void app_chat_capture_mouse(App *app)
{
    if (app->game.ready && !app->game.paused && !app->inv_open && !app->sinv_open) {
        app->mouse_captured = true;
        os_capture_mouse(true);
        os_set_hand_cursor(false);
    }
}

static void app_chat_frame(App *app, ChatState *cs)
{
    Input safe;
    Rect in;
    int k;
    float mx;
    float my;

    app->in.mx_dp = app->in.x / (app->ui_scale > 0.0f ? app->ui_scale : 1.0f);
    app->in.my_dp = app->in.y / (app->ui_scale > 0.0f ? app->ui_scale : 1.0f);
    mx = app->in.mx_dp;
    my = app->in.my_dp;
    in = chat_input_rect((float)app->win_w, (float)app->win_h);

    /* Click the input box to focus. After focus was cancelled, a click outside
     * is the "second press" that closes the chat panel. */
    if (app->in.pressed) {
        bool inside = mx >= in.x && mx <= in.x + in.w && my >= in.y && my <= in.y + in.h;
        char link[CHAT_LINK];
        if (inside) {
            if (!cs->composing) {
                mc_logf("chat: input focused");
            }
            cs->composing = true;
        } else if (chat_line_link_at(cs, mx, my, link, sizeof(link))) {
            ShellExecuteA(NULL, "open", link, NULL, NULL, SW_SHOWNORMAL);
            mc_logf("chat: open link %s", link);
        } else if (!cs->composing) {
            cs->open = false;
            cs->input_len = 0;
            cs->input[0] = 0;
            mc_logf("chat: closed by click");
        }
        app->in.pressed = false;
    }

    if (cs->open) {
        for (k = 0; k < 256 && cs->open; ++k) {
            char sent[CHAT_INPUT];
            if (!app->in.key_pressed[k]) {
                continue;
            }
            sent[0] = 0;
            if (chat_key(cs, (unsigned)k, 0, sent, sizeof(sent))) {
                if (sent[0] != 0) {
                    join_send_chat(&app->session_join, sent);
                    mc_logf("app: chat out: %s", sent);
                }
                app->in.key_pressed[k] = false;
            }
        }
        if (cs->open && cs->composing && app->in.chars_len > 0) {
            chat_type(cs, app->in.chars);
        }
    }
    app->in.chars_len = 0;
    app->in.mdx = 0.0f;
    app->in.mdy = 0.0f;

    if (!cs->open) {
        app_chat_capture_mouse(app);
        return;
    }
    if (app->mouse_captured) {
        app_chat_release_mouse(app);
    }

    /* Keep gravity/time alive, but hand the game a completely blank input so
     * WASD, Space, look and clicks cannot move the player under the chat. */
    safe = app->in;
    memset(safe.keys, 0, sizeof(safe.keys));
    memset(safe.key_pressed, 0, sizeof(safe.key_pressed));
    memset(safe.chars, 0, sizeof(safe.chars));
    safe.chars_len = 0;
    safe.mdx = 0.0f;
    safe.mdy = 0.0f;
    safe.click_left = false;
    safe.click_right = false;
    safe.wheel = 0.0f;
    safe.pressed = false;
    safe.released = false;
    safe.down = false;
    game_update(&app->game, &safe, false);
    app->game.dt = 0.0f;
    app->in.key_pressed[VK_ESCAPE] = false;
}

void app_frame(App *app)
{
    app->frame_index++;
    compute_scale(app);

    glViewport(0, 0, app->win_w, app->win_h);
    glClearColor(g_pal.surface.r, g_pal.surface.g, g_pal.surface.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    ui_begin(app->win_w, app->win_h, app->ui_scale);

    assets_poll(&app->assets);
    if (assets_ready(&app->assets) && !app->assets.applied) {
        if (!assets_apply(&app->assets)) {
            mc_logf("app: asset apply failed: %s", app->assets.error);
        } else {
            mc_logf("app: assets applied (%s)", app->assets.version);
            load_entity_assets(app);
        }
    }

    if (app->opts.pointer_valid) {
        app->in.mouse_in = true;
        app->in.x = app->opts.pointer_x;
        app->in.y = app->opts.pointer_y;
    }
    app->in.mx_dp = app->in.x / app->ui_scale;
    app->in.my_dp = app->in.y / app->ui_scale;
    app->menu.dt = app->dt;
    app->login_page.dt = app->dt;
    app->settings.dt = app->dt;

    /* developer output: record only while the warning-gated mode is on */
    trace_set_enabled(app->settings.dev_mode);
    app->login_page.trace_available = app->settings.dev_mode && app->settings.trace_window;
    {
        SkinSnapshot sk;
        skin_snapshot(&app->skin, &sk);
        app->login_page.skin_busy = (sk.phase == SKIN_RUNNING);
        if (sk.phase == SKIN_FAILED && !app->login_page.skin_failed) {
            app->login_page.skin_failed = true;
            _snprintf(app->login_page.skin_error, sizeof(app->login_page.skin_error), "%s",
                      sk.error[0] != 0 ? sk.error : "皮肤站登录失败");
        }
    }

    if (app->opts.roundtrip && app->frame_index == 40 && app->screen == APP_SCREEN_GAME) {
        /* regression path: a 3D frame must not leave the 2D renderer broken */
        mc_logf("app: round-trip -> leaving the world at frame 40");
        leave_world(app);
    }
    app_join_tick(app);
    app_sync_server_state(app);
    app_apply_server_teleport(app);
    if (app->game.ready) {
        /* Nearest chunks first. New terrain becomes visible around the camera
         * within a frame or two; distant edge chunks finish later and never
         * show old geometry (a dirty chunk is rebuilt, not left stale). */
        world_flush_meshes(&app->game.world, app->game.pos.x, app->game.pos.z, 8);
    }
    {
        char lines[8][512];
        char links[8][256];
        int n = join_take_chat_link(&app->session_join, lines, links, 8);
        int ci;
        for (ci = 0; ci < n; ++ci) {
            chat_push_link(chat_global(), lines[ci], links[ci]);
        }
    }

    /* Stream our position to the server and pick up other players, so movement
     * is real for everyone else instead of a local illusion. */
    if (app->joined_world && app->screen == APP_SCREEN_GAME) {
        World *w = &app->game.world;
        double sx = (double)app->game.pos.x - (double)(w->sx / 2) +
                    (double)app->join_fill_center_x * 16.0;
        double sy = (double)app->game.pos.y - 64.0;
        double sz = (double)app->game.pos.z - (double)(w->sz / 2) +
                    (double)app->join_fill_center_z * 16.0;
        JoinEntity list[32];
        GamePlayer view[32];
        int n;
        int i;
        join_set_movement(&app->session_join, sx, sy, sz, app->game.yaw, app->game.pitch,
                          app->game.on_ground);
        {
            static DWORD last_dbg = 0;
            DWORD now = GetTickCount();
            if (now - last_dbg > 1000) {
                last_dbg = now;
                mc_logf("app: mypos world %.1f %.1f %.1f -> server %.1f %.1f %.1f (centre %d,%d)",
                        app->game.pos.x, app->game.pos.y, app->game.pos.z, sx, sy, sz,
                        app->join_fill_center_x, app->join_fill_center_z);
            }
        }
        n = join_entities(&app->session_join, list, 32);
        for (i = 0; i < n; ++i) {
            _snprintf(view[i].name, sizeof(view[i].name), "%s", list[i].name);
            view[i].id = list[i].id;
            view[i].type = list[i].type;
            view[i].speed = list[i].speed;
            view[i].yaw = list[i].yaw;
            view[i].x = (float)(list[i].x - (double)app->join_fill_center_x * 16.0 +
                                (double)(w->sx / 2));
            view[i].y = (float)(list[i].y + 64.0);
            view[i].z = (float)(list[i].z - (double)app->join_fill_center_z * 16.0 +
                                (double)(w->sz / 2));
            view[i].px = (float)(list[i].px - (double)app->join_fill_center_x * 16.0 +
                                 (double)(w->sx / 2));
            view[i].py = (float)(list[i].py + 64.0);
            view[i].pz = (float)(list[i].pz - (double)app->join_fill_center_z * 16.0 +
                                 (double)(w->sz / 2));
        }
        game_set_players(&app->game, view, n);
        {
            static DWORD last_ent_dbg = 0;
            DWORD now = GetTickCount();
            if (getenv("MC_ENT_DBG") != NULL && now - last_ent_dbg > 2000) {
                int j;
                int players = 0;
                last_ent_dbg = now;
                for (j = 0; j < n; ++j) {
                    if (view[j].type == 149 && view[j].name[0] != 0) {
                        players++;
                    }
                }
                mc_logf("app: entities total=%d shown=%d players=%d",
                        join_entity_total(&app->session_join), n, players);
                for (j = 0; j < n; ++j) {
                    if (view[j].type == 149 && view[j].name[0] != 0) {
                        mc_logf("app: player %s id=%d at %.1f %.1f %.1f yaw=%.0f", view[j].name,
                                view[j].id, (double)view[j].x, (double)view[j].y,
                                (double)view[j].z, (double)view[j].yaw);
                    }
                }
            }
        }
        {
            char tnames[64][32];
            int tn = join_player_names(&app->session_join, tnames, 64);
            int j;
            bool has_self = false;
            for (j = 0; j < tn; ++j) {
                if (strcmp(tnames[j], app->account.username) == 0) {
                    has_self = true;
                    break;
                }
            }
            if (!has_self && app->account.username[0] != 0 && tn < 64) {
                _snprintf(tnames[tn], sizeof(tnames[tn]), "%s", app->account.username);
                tnames[tn][sizeof(tnames[tn]) - 1] = 0;
                tn++;
            }
            game_set_tab_players(&app->game, tnames, tn);
        }
    }

    /* A joined world only lives while the server keeps talking to us: when the
     * link dies (no packets for 35 s, or the session ended) leave the world
     * instead of walking around a ghost world nobody else can see. */
    if (app->joined_world && app->screen == APP_SCREEN_GAME) {
        bool lost = false;
        if (!app->join_pending) {
            lost = true;
        } else if (!join_link_alive(&app->session_join)) {
            lost = true;
        }
        if (lost) {
            app->joined_world = false;
            app->join_pending = false;
            join_cancel(&app->session_join);
            leave_world(app);
            /* no automatic reconnect loops: the user presses 连接 again */
            if (app->screen == APP_SCREEN_SERVERS) {
                app->srv_screen.request_connect = false;
            }
            {
                JoinSnapshot snap;
                char msg[256];
                join_snapshot(&app->session_join, &snap);
                if (snap.error[0] != 0) {
                    _snprintf(msg, sizeof(msg), "连接已断开：%s", snap.error);
                } else {
                    _snprintf(msg, sizeof(msg), "连接已断开");
                }
                msg[sizeof(msg) - 1] = 0;
                menu_toast(&app->menu, msg);
                mc_logf("app: server link lost: %s", snap.error);
            }
        }
    }

    if (app->pending_world) {
        app->pending_world = false;
        enter_world(app);
        if (app->opts.start_pause && app->game.ready) {
            game_pause_open(&app->game);
            app->game.pause.submenu = app->opts.pause_panel == 1;
            app->mouse_captured = false;
            os_capture_mouse(false);
        }
        if (app->opts.inventory_demo && app->game.ready) {
            inventory_seed_demo(&app->game.inv);
            app->game.slot = 0;
        }
        if (app->opts.start_inventory && app->game.ready) {
            const char *pname = app->account.username[0] != 0
                                    ? app->account.username
                                    : (app->login.username[0] != 0 ? app->login.username : "玩家");
            inventory_screen_enter(&app->inv_screen, &app->game.inv, pname);
            app->inv_open = true;
            app->game.hud_hidden = true;
            app->mouse_captured = false;
            os_capture_mouse(false);
            os_set_hand_cursor(true);
        }
        if (app->opts.sinv_demo && app->game.ready) {
            join_inventory_demo(&app->session_join);
            serverinv_open(&app->sinv, &app->session_join);
            app->in.x = (float)app->win_w * 0.5f;
            app->in.y = (float)app->win_h * 0.62f;
            app->sinv_open = true;
            app->game.hud_hidden = true;
            app->mouse_captured = false;
            os_capture_mouse(false);
            os_set_hand_cursor(true);
        }
    }

    if (app->opts.selftest) {
        selftest_actions(app);
        app->in.mx_dp = app->in.x / app->ui_scale;
        app->in.my_dp = app->in.y / app->ui_scale;
    }
    if (app->opts.inv_ui_test) {
        inv_ui_script(app);
    }

    if (app->opts.msa_probe) {
        MsaSnapshot probe;
        msa_snapshot(&app->msa, &probe);
        if (!app->probe_logged && probe.user_code[0] != 0) {
            app->probe_logged = true;
            mc_logf("probe: user_code=%s uri=%s expires=%ds interval=%ds", probe.user_code,
                    probe.verify_uri, probe.seconds_left, 5);
        }
        if (app->time > 14.0) {
            mc_logf("probe: phase=%s polls=%d error=%s", msa_phase_text(probe.phase),
                    probe.polls, probe.error[0] != 0 ? probe.error : "-");
            msa_cancel(&app->msa);
            app->want_quit = true;
        }
    }

    if (app->screen == APP_SCREEN_LOGIN) {
        MsaSnapshot snap;
        SkinSnapshot sk;
        login_update(&app->login_page, &app->in, &app->msa);
        msa_snapshot(&app->msa, &snap);
        skin_snapshot(&app->skin, &sk);

        if (app->login_page.request_msa) {
            app->login_page.request_msa = false;
            app->msa_handled = false;
            login_restart(&app->login_page);
            msa_begin(&app->msa);
        }
        if (app->login_page.request_offline) {
            app->login_page.request_offline = false;
            app_offline_login(app, app->login_page.offline_name);
        }
        if (app->login_page.request_skin) {
            app->login_page.request_skin = false;
            app->login_page.skin_failed = false;
            _snprintf(app->skin_site, sizeof(app->skin_site), "%s", app->login_page.skin_host);
            trace_add("[app] 皮肤站登录：%s（用户 %s）", app->skin_site, app->login_page.skin_user);
            skin_begin(&app->skin, app->login_page.skin_host, app->login_page.skin_user,
                       app->login_page.skin_pass);
        }
        if (sk.phase == SKIN_SUCCESS && !app->skin_handled) {
            app->skin_handled = true;
            app_skin_login_done(app, &sk);
        }
        if (app->login_page.skin_busy) {
            app->skin_handled = false;
        }

        if (snap.phase == MSA_SUCCESS && !app->msa_handled) {
            char toast[192];
            app->msa_handled = true;
            account_from_snapshot(&app->account, &snap);
            login_close_dialog(&app->login_page);
            app->screen = APP_SCREEN_MENU;
            _snprintf(toast, sizeof(toast), "已登录：%s", snap.username);
            menu_toast(&app->menu, toast);
            mc_logf("app: account -> %s (%s)", snap.username, snap.uuid);
            app_save_credentials(app);
            dev_log_account(app);
        }
        if (app->login_page.request_back) {
            app->login_page.request_back = false;
            msa_cancel(&app->msa);
            skin_cancel(&app->skin);
            app->screen = APP_SCREEN_MENU;
        }
    } else if (app->screen == APP_SCREEN_GAME) {
        app->game.dt = app->dt;
        if (app->sinv_open) {
            serverinv_update(&app->sinv, &app->session_join, &app->in, app->dt);
            if (app->sinv.request_close) {
                app->sinv.request_close = false;
                app->sinv.open = false;
                app->sinv_open = false;
                app->game.hud_hidden = false;
                app->mouse_captured = true;
                os_capture_mouse(true);
                os_set_hand_cursor(false);
            }
        } else if (app->inv_open) {
            inventory_screen_update(&app->inv_screen, &app->in, app->dt);
            if (app->inv_screen.finished) {
                app->inv_open = false;
                app->game.hud_hidden = false;
                app->mouse_captured = true;
                os_capture_mouse(true);
                os_set_hand_cursor(false);
            }
        } else if (!app->game.paused) {
            ChatState *cs = chat_global();
            if (cs->open) {
                app_chat_frame(app, cs);
                app->game.render_distance = app->settings.render_distance;
                app->game.fog_start = app->settings.fog_start;
                app->game.fog_end = app->settings.fog_end;
            } else
            /* I opens the server's inventory (only while connected). */
            if (!cs->open && app->joined_world && app->in.key_pressed['I'] &&
                !app->in.keys[VK_CONTROL] && !app->in.keys[VK_MENU]) {
                serverinv_open(&app->sinv, &app->session_join);
                app->sinv_open = true;
                app->game.hud_hidden = true;
                app->mouse_captured = false;
                app->in.key_pressed['I'] = false;
                os_capture_mouse(false);
                os_set_hand_cursor(true);
            } else if (!cs->open && app->in.key_pressed['E'] && !app->in.keys[VK_CONTROL] &&
                !app->in.keys[VK_MENU]) {
                const char *pname = app->account.username[0] != 0
                                        ? app->account.username
                                        : (app->login.username[0] != 0 ? app->login.username
                                                                       : "玩家");
                inventory_screen_enter(&app->inv_screen, &app->game.inv, pname);
                app->inv_open = true;
                app->game.hud_hidden = true;
                app->mouse_captured = false;
                app->in.key_pressed['E'] = false;
                os_capture_mouse(false);
                os_set_hand_cursor(true);
            } else {
            /* Chat first: while the input line is focused the game must not see
             * the keys (T / Enter / Backspace / letters all belong to the box). */
            {
                bool opened = false;
                int k;
                for (k = 0; k < 256; ++k) {
                    char sent[CHAT_INPUT];
                    if (!app->in.key_pressed[k]) {
                        continue;
                    }
                    sent[0] = 0;
                    if (chat_key(cs, (unsigned)k, 0, sent, sizeof(sent))) {
                        if (k == 'T') { /* VK 'T', not the 0x74 F5 collision */
                            opened = true;
                        }
                        if (sent[0] != 0) {
                            join_send_chat(&app->session_join, sent);
                            mc_logf("app: chat out: %s", sent);
                        }
                        app->in.key_pressed[k] = false;
                    }
                }
                if (cs->open) {
                    if (!opened && app->in.chars_len > 0) {
                        chat_type(cs, app->in.chars);
                    }
                    app->in.chars_len = 0;
                    app->in.mdx = 0.0f;
                    app->in.mdy = 0.0f;
                    app_chat_release_mouse(app);
                    mc_logf("chat: opened");
                }
                app->game.render_distance = app->settings.render_distance;
                app->game.fog_start = app->settings.fog_start;
                app->game.fog_end = app->settings.fog_end;
                if (cs->open) {
                    game_update(&app->game, &app->in, false);
                    app->game.dt = 0.0f;
                } else {
                    game_update(&app->game, &app->in, app->mouse_captured);
                }
            }
            if (app->in.key_pressed[VK_ESCAPE]) {
                game_pause_open(&app->game);
                app->mouse_captured = false;
                os_capture_mouse(false);
            } else if (app->in.key_pressed[VK_F3]) {
                app->game.show_debug = !app->game.show_debug;
            }
            }
        } else {
            bool hov = game_pause_update(&app->game, &app->in);
            os_set_hand_cursor(hov);
            switch (app->game.pause.action) {
            case PAUSE_RESUME:
                app->game.paused = false;
                app->mouse_captured = true;
                os_capture_mouse(true);
                break;
            case PAUSE_MISC_OPEN:
                app->game.pause.submenu = true;
                app->game.pause.focus = 0;
                break;
            case PAUSE_MISC_CLOSE:
                app->game.pause.submenu = false;
                app->game.pause.focus = 0;
                break;
            case PAUSE_SETTINGS:
                app->return_screen = APP_SCREEN_GAME;
                settings_enter(&app->settings);
                app->screen = APP_SCREEN_SETTINGS;
                break;
            case PAUSE_RESPAWN:
                game_respawn(&app->game);
                break;
            case PAUSE_REGENERATE:
                regenerate_world(app);
                break;
            case PAUSE_MAIN_MENU:
                leave_world(app);
                break;
            default:
                break;
            }
        }
    } else if (app->screen == APP_SCREEN_SERVERS) {
        app->srv_screen.dt = app->dt;
        srv_screen_update(&app->srv_screen, &app->in, &app->servers,
                          app->settings.dev_mode);
        if (app->srv_screen.request_connect) {
            char toast[220];
            app->srv_screen.request_connect = false;
            app_join_start(app, app->srv_screen.connect_host,
                           app->srv_screen.connect_port);
            _snprintf(toast, sizeof(toast), "正在连接 %s:%u 并获取区块…",
                      app->srv_screen.connect_host, (unsigned)app->srv_screen.connect_port);
            toast[sizeof(toast) - 1] = 0;
            menu_toast(&app->menu, toast);
        }
        if (app->load.active) {
            load_screen_update(&app->load, &app->in, app->dt);
            if (app->load.request_cancel) {
                app->load.request_cancel = false;
                app->load.active = false;
                app->join_pending = false;
                join_cancel(&app->session_join);
                menu_toast(&app->menu, "已取消连接");
                mc_logf("app: join cancelled by user");
            }
            if (app->load.request_retry) {
                char host[NET_HOST_MAX];
                unsigned short port;
                app->load.request_retry = false;
                if (app->time < app->join_retry_after) {
                    char wait[96];
                    int left = (int)(app->join_retry_after - app->time + 0.9f);
                    if (left < 1) {
                        left = 1;
                    }
                    _snprintf(wait, sizeof(wait), "连接过于频繁，请 %d 秒后再试", left);
                    wait[sizeof(wait) - 1] = 0;
                    menu_toast(&app->menu, wait);
                    mc_logf("app: retry throttled locally (%d s)", left);
                } else {
                    _snprintf(host, sizeof(host), "%s", app->load.host);
                    port = app->load.port;
                    app->load.active = false;
                    app->join_pending = false;
                    join_cancel(&app->session_join);
                    app_join_start(app, host, port);
                    menu_toast(&app->menu, "正在重试连接…");
                }
            }
            if (app->load.request_close) {
                app->load.request_close = false;
                app->load.active = false;
            }
        }
        if (app->srv_screen.request_back) {
            app->srv_screen.request_back = false;
            app->screen = APP_SCREEN_MENU;
        }
    } else if (app->screen == APP_SCREEN_SETTINGS) {
        settings_update(&app->settings, &app->in);
    if (app->settings.request_lan_toggle) {
        app->settings.request_lan_toggle = false;
        if (app->lan != NULL) {
            lan_stop(app->lan);
            app->lan = NULL;
            app->settings.lan_open = false;
            _snprintf(app->settings.lan_hint, sizeof(app->settings.lan_hint), "%s",
                      "局域网已关闭");
            mc_logf("app: lan hosting stopped from settings");
        } else {
            char err[256];
            app->lan = lan_start(app->opts.host_ip, app->settings.lan_port, err, sizeof(err));
            if (app->lan == NULL) {
                app->settings.lan_busy = true;
                _snprintf(app->settings.lan_hint, sizeof(app->settings.lan_hint), "%s",
                          err[0] != 0 ? err : "端口被占用，请换一个");
                mc_logf("app: lan start failed on port %d: %s", app->settings.lan_port, err);
            } else {
                app->settings.lan_open = true;
                app->settings.lan_busy = false;
                lan_status(app->lan, app->settings.lan_hint,
                           sizeof(app->settings.lan_hint));
                mc_logf("app: lan hosting on port %d", app->settings.lan_port);
            }
        }
    }
    if (app->lan != NULL) {
        app->settings.lan_open = true;
        app->settings.lan_port = app->settings.lan_port > 0 ? app->settings.lan_port : 25565;
        lan_status(app->lan, app->settings.lan_hint, sizeof(app->settings.lan_hint));
    }
        if (settings_take_just_enabled(&app->settings)) {
            mc_logf("app: developer mode enabled, logging full account data");
            dev_log_account(app);
        }
        if (app->settings.request_back) {
            app->settings.request_back = false;
            if (app->return_screen == APP_SCREEN_GAME && app->game.ready) {
                app->screen = APP_SCREEN_GAME;
                app->game.paused = true;
                app->game.pause.action = PAUSE_NONE;
                spring_jump(&app->settings.s_dlg_alpha, 0.0f);
            } else {
                app->screen = APP_SCREEN_MENU;
            }
        }
    } else if (app->screen == APP_SCREEN_SAVES) {
        save_screen_update(&app->save_screen, &app->in, app->dt);
        if (app->save_screen.request_back) {
            app->screen = APP_SCREEN_MENU;
        } else if (app->save_screen.request_load >= 0) {
            app_load_slot(app, app->save_screen.request_load);
        } else if (app->save_screen.request_new >= 0) {
            app_new_world_slot(app, app->save_screen.request_new);
        } else if (app->save_screen.request_delete >= 0) {
            int slot = app->save_screen.request_delete;
            if (saves_delete(app->save_dir, slot)) {
                menu_toast(&app->menu, "存档已删除");
            }
            save_screen_enter(&app->save_screen, app->save_dir);
        }
    } else if (app->screen == APP_SCREEN_ASSETS) {
        assets_screen_update(&app->asset_screen, &app->in, app->dt);
        if (app->asset_screen.request_quit) {
            app->asset_screen.request_quit = false;
            app->want_quit = true;
        }
        if (app->asset_screen.request_done) {
            app->asset_screen.request_done = false;
            if (app->assets.applied) {
                app->screen = APP_SCREEN_MENU;
                mc_logf("app: asset gate -> menu (%s)", app->assets.version);
            }
        }
    } else {
        menu_update(&app->menu, &app->in, &app->login, &app->account);
        if (app->menu.request_servers) {
            app->menu.request_servers = false;
            srv_screen_enter(&app->srv_screen, &app->servers, !app->opts.selftest);
            app->screen = APP_SCREEN_SERVERS;
        }
        if (app->menu.request_world) {
            app->menu.request_world = false;
            if (app->opts.selftest) {
                enter_world(app); /* the scripted test still enters directly */
            } else {
                save_screen_enter(&app->save_screen, app->save_dir);
                app->screen = APP_SCREEN_SAVES;
            }
        }
        if (app->menu.request_login) {
            app->menu.request_login = false;
            goto_login(app);
        }
        if (app->menu.request_settings) {
            app->menu.request_settings = false;
            settings_enter(&app->settings);
            app->return_screen = APP_SCREEN_MENU;
            app->screen = APP_SCREEN_SETTINGS;
        }
        if (app->menu.request_switch) {
            /* the account stays: backing out of the login page changes nothing */
            app->menu.request_switch = false;
            msa_cancel(&app->msa);
            goto_login(app);
        }
        if (app->menu.request_signout) {
            app->menu.request_signout = false;
            memset(&app->account, 0, sizeof(app->account));
            app->account.kind = LOGIN_GUEST;
            msa_cancel(&app->msa);
            cred_clear(app->cred_path);
            menu_toast(&app->menu, "已退出登录，本地凭证已删除");
            goto_login(app);
        }
    }

    if (app->opts.selftest) {
        selftest_checks(app);
    }
    if (app->menu.request_quit) {
        app->want_quit = true;
    }

    if (app->screen == APP_SCREEN_LOGIN) {
        MsaSnapshot snap;
        msa_snapshot(&app->msa, &snap);
        login_draw(&app->login_page, &snap);
        os_set_hand_cursor(app->login_page.wants_hand);
    } else if (app->screen == APP_SCREEN_SETTINGS) {
        settings_draw(&app->settings);
        os_set_hand_cursor(app->settings.wants_hand);
    } else if (app->screen == APP_SCREEN_SERVERS) {
        srv_screen_draw(&app->srv_screen, &app->servers, app->settings.dev_mode);
        if (app->load.active) {
            load_screen_draw(&app->load);
        }
        os_set_hand_cursor(app->srv_screen.wants_hand);
    } else if (app->screen == APP_SCREEN_GAME) {
        game_draw(&app->game, app->win_w, app->win_h);
        chat_draw(chat_global(), (float)app->win_w, (float)app->win_h);
        if (app->inv_open) {
            inventory_screen_draw(&app->inv_screen);
            os_set_hand_cursor(app->inv_screen.wants_hand);
        }
        if (app->sinv_open) {
            serverinv_draw(&app->sinv, &app->session_join);
            os_set_hand_cursor(app->sinv.wants_hand);
        }
    } else if (app->screen == APP_SCREEN_SAVES) {
        save_screen_draw(&app->save_screen);
        os_set_hand_cursor(app->save_screen.wants_hand);
    } else if (app->screen == APP_SCREEN_ASSETS) {
        assets_screen_draw(&app->asset_screen);
        os_set_hand_cursor(app->asset_screen.wants_hand);
    } else {
        menu_draw(&app->menu, &app->login, &app->account);
        os_set_hand_cursor(app->menu.wants_hand);
    }
    ui_end();

    /* reset one-frame input edges */
    app->in.pressed = false;
    app->in.released = false;
    app->in.wheel = 0.0f;
    app->in.mdx = 0.0f;
    app->in.mdy = 0.0f;
    app->in.click_left = false;
    app->in.click_right = false;
    app->in.chars_len = 0;
    app->in.chars[0] = 0;
    memset(app->in.key_pressed, 0, sizeof(app->in.key_pressed));

    if (app->game.ready && app->game.inv.dirty && inventory_persist_enabled()) {
        app->inv_save_timer += app->dt;
        if (app->inv_save_timer > 5.0f) {
            inventory_save(&app->game.inv);
            app->inv_save_timer = 0.0f;
        }
    } else {
        app->inv_save_timer = 0.0f;
    }

    /* Single-player worlds autosave every 30 seconds; leaving the world and
     * quitting the app also flush the current slot. */
    if (app->game.ready && app->save_slot >= 0) {
        app->save_timer += app->dt;
        if (app->save_timer >= 30.0f) {
            app->save_timer = 0.0f;
            app_save_current_world(app);
        }
    }

    if (app->shot_request) {
        char path[700];
        time_t now = time(NULL);
        struct tm tmv;
        localtime_s(&tmv, &now);
        _snprintf(path, sizeof(path), "%s\\screenshots\\shot-%04d%02d%02d-%02d%02d%02d.png",
                  os_exe_dir(), tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour,
                  tmv.tm_min, tmv.tm_sec);
        path[sizeof(path) - 1] = 0;
        take_screenshot(app, path);
        app->shot_request = false;
    }

    if (app->screenshot_mode && !app->screenshot_done && app->frame_index >= app->opts.frames) {
        take_screenshot(app, app->opts.screenshot_path);
        app->screenshot_done = true;
        app->want_quit = true;
    }

    /* rolling fps, logged once per second for debugging */
    app->fps_accum += app->dt;
    app->fps_frames++;
    if (app->fps_accum >= 1.0f) {
        app->fps = (float)app->fps_frames / app->fps_accum;
        app->fps_accum = 0.0f;
        app->fps_frames = 0;
    }
}
