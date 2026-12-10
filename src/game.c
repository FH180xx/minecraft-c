#include "game.h"

#include "entitymodel.h"
#include "entitytable.h"
#include "entityvisual.h"
#include "gfx3d.h"
#include "itemdb.h"

#include "m3.h"

#include "log.h"
#include "texture.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

/* ------------------------------------------------------------------ tables */

/* Every block kind shares the generated texture list (682 layers of vanilla art
 * extracted from the client jar); the HUD swatches use the average colour of the
 * side texture, also generated. */
static const char *T_HINT = "Esc 暂停 · E 背包 · 左键破坏 · 右键放置 · F 飞行 · 1-9 选方块";
/* Vanilla movement constants, blocks per tick (prismarine-physics /
 * net.minecraft.world.entity.LivingEntity). The client runs physics at a fixed
 * 20 Hz tick, so we accumulate real time and step whole ticks. */
#define VANILLA_TICK 0.05f
#define VANILLA_GRAVITY 0.08f
#define VANILLA_AIRDRAG 0.98f  /* airdrag = 1 - 0.02 */
#define VANILLA_SLIP 0.6f      /* defaultSlipperiness */
#define VANILLA_WALK 0.1f      /* playerSpeed attribute */
#define VANILLA_SPRINT 1.3f    /* sprint = speed * (1 + 0.3) */
#define VANILLA_SNEAK 0.3f
#define VANILLA_JUMP 0.42f
#define VANILLA_AIR_ACCEL 0.02f
#define VANILLA_AIR_INERTIA 0.91f

static const char *T_FLY = "飞行：开";
static const char *T_WALK = "飞行：关";
static const char *T_CREATIVE = "创造模式";
static const char *T_SURVIVAL = "生存模式";

/* ------------------------------------------------------------- lifecycle */

bool game_init(Game *g, unsigned int seed, const char *inv_path)
{
    memset(g, 0, sizeof(*g));
    inventory_init(&g->inv, inv_path);
    g->slot = g->inv.selected;
    if (g->slot < 0 || g->slot >= INV_HOTBAR) {
        g->slot = 0;
    }
    g->mode = GAME_MODE_CREATIVE;
    g->inv.creative = true;
    /* Survival HUD defaults: full bars, no XP. A joined session overwrites these
     * from the server's Update Health / Set Experience packets every frame. */
    g->health = 20.0f;
    g->last_health = 20.0f;
    g->food = 20.0f;
    g->saturation = 5.0f;
    g->xp_progress = 0.0f;
    g->xp_level = 0;
    g->health_flash = 0.0f;
    /* Screenshot helper: a low-health / hungry / mid-level survival HUD. */
    if (getenv("MC_HUD_DEMO") != NULL) {
        g->mode = GAME_MODE_SURVIVAL;
        g->inv.creative = false;
        g->health = 13.5f;
        g->last_health = 13.5f;
        g->food = 7.0f;
        g->saturation = 2.4f;
        g->xp_progress = 0.62f;
        g->xp_level = 17;
        g->health_flash = 0.0f;
    }

    /* Textures come from textures.pack, which the asset gate built from the
     * player's own client jar. No Mojang art is compiled into this binary. */
    tex_set_search_paths(NULL, 0);

    if (!world_render_init()) {
        _snprintf(g->status, sizeof(g->status), "3D 着色器编译失败");
        return false;
    }
    g->tex = tex_array_build(MC_TEX_LAYERS, MC_TEX_COUNT, NULL);
    if (g->tex == 0) {
        _snprintf(g->status, sizeof(g->status), "方块贴图加载失败");
        return false;
    }
    {
        static const TexLayer sun_layer = {"environment/celestial/sun.png", NULL, true};
        GLuint block_tex = g->tex;
        g->sun_tex = tex_array_build(&sun_layer, 1, NULL);
        tex_set_block_array(block_tex);
    }
    world_set_texture(g->tex);
    ui_set_texture_array(g->tex);

    world_init(&g->world, seed);
    world_generate(&g->world);
    world_build_meshes(&g->world);

    g->pos = g->world.spawn;
    g->prev_pos = g->pos;
    g->render_pos = g->pos;
    g->render_alpha = 0.0f;
    g->eye_height = GAME_EYE_HEIGHT;
    g->fov = GAME_FOV;
    g->render_distance = 8;
    g->fog_start = 70;
    g->fog_end = 170;
    g->day_time = 6000;
    g->day_offset = 0;
    /* MC_DAY_TIME=1000 hangs the clock at dawn, 11000 at dusk, 18000 at night;
     * the screenshots are taken this way. */
    {
        const char *t = getenv("MC_DAY_TIME");
        if (t != NULL) {
            g->day_offset = atoi(t);
            g->day_time = ((6000 + g->day_offset) % 24000 + 24000) % 24000;
        }
    }
    g->day_factor = 1.0f;
    {
        float a = (float)g->day_time / 24000.0f * 6.2831853f;
        g->sun_x = cosf(a);
        g->sun_y = sinf(a);
        g->sun_z = 0.0f;
        g->day_factor = g->sun_y > 0.0f ? fminf(1.0f, g->sun_y * 1.8f) : 0.0f;
        if (g->day_factor < 0.08f) {
            g->day_factor = 0.08f;
        }
    }
    g->last_w_tap = -10.0f;
    g->third_person = 0;
    g->player_anim = 0.0f;
    g->vel = vec3(0.0f, 0.0f, 0.0f);
    g->yaw = 20.0f;
    g->pitch = -2.0f;
    if (getenv("MC_BREAK_DEMO") != NULL) {
        g->pitch = -65.0f; /* look at the ground so the crack overlay is visible */
    }
    /* Screenshot helpers: MC_YAW/MC_PITCH aim the camera and MC_POS="x,y,z"
     * lifts it, which is how the lighting shots are taken. */
    if (getenv("MC_YAW") != NULL) {
        g->yaw = (float)atof(getenv("MC_YAW"));
    }
    if (getenv("MC_PITCH") != NULL) {
        g->pitch = (float)atof(getenv("MC_PITCH"));
    }
    if (getenv("MC_POS") != NULL) {
        float px = 0.0f;
        float py = 0.0f;
        float pz = 0.0f;
        if (sscanf(getenv("MC_POS"), "%f,%f,%f", &px, &py, &pz) == 3) {
            g->pos = vec3(px, py, pz);
            g->prev_pos = g->pos;
            g->render_pos = g->pos;
            g->flying = true;
        }
    }
    {
        int i;
        g->tris = 0;
        for (i = 0; i < WORLD_CX * WORLD_CZ; ++i) {
            g->tris += g->world.chunk[i].indices / 3;
        }
    }
    g->ready = true;
    mc_logf("game: ready, spawn %.1f %.1f %.1f, %d triangles", g->pos.x, g->pos.y, g->pos.z,
            g->tris);
    return true;
}

void game_respawn(Game *g)
{
    g->pos = g->world.spawn;
    g->prev_pos = g->pos;
    g->render_pos = g->pos;
    g->render_alpha = 0.0f;
    g->eye_height = GAME_EYE_HEIGHT;
    g->fov = GAME_FOV;
    g->third_person = 0;
    g->player_anim = 0.0f;
    g->sprinting = false;
    g->sneaking = false;
    g->sprint_toggle = false;
    g->last_w_tap = -10.0f;
    g->vel = vec3(0.0f, 0.0f, 0.0f);
    g->on_ground = false;
    mc_logf("game: respawn at %.1f %.1f %.1f", g->pos.x, g->pos.y, g->pos.z);
}

void game_shift_world(Game *g, float dx, float dz)
{
    int ix = (int)lroundf(dx);
    int iz = (int)lroundf(dz);
    int i;
    g->pos.x += dx;
    g->pos.z += dz;
    g->prev_pos.x += dx;
    g->prev_pos.z += dz;
    g->render_pos.x += dx;
    g->render_pos.z += dz;
    g->world.spawn.x += dx;
    g->world.spawn.z += dz;
    if (g->has_target) {
        g->tx += ix;
        g->tz += iz;
    }
    if (g->breaking) {
        g->break_x += ix;
        g->break_z += iz;
    }
    for (i = 0; i < g->player_count; ++i) {
        g->players[i].x += dx;
        g->players[i].z += dz;
        g->players[i].px += dx;
        g->players[i].pz += dz;
        g->players[i].rx += dx;
        g->players[i].rz += dz;
    }
}

void game_shutdown(Game *g)
{
    inventory_save(&g->inv);
    world_free(&g->world);
    if (g->tex != 0) {
        glDeleteTextures(1, &g->tex);
        g->tex = 0;
    }
    if (g->sun_tex != 0) {
        glDeleteTextures(1, &g->sun_tex);
        g->sun_tex = 0;
    }
    world_render_shutdown();
    g->ready = false;
}

/* --------------------------------------------------------------- collision */

static float player_height(const Game *g)
{
    return g->sneaking ? GAME_SNEAK_HEIGHT : GAME_PLAYER_HEIGHT;
}

static bool box_hits(const World *w, Vec3 p, float height)
{
    int x0 = (int)floorf(p.x - GAME_PLAYER_HALF);
    int x1 = (int)floorf(p.x + GAME_PLAYER_HALF);
    int y0 = (int)floorf(p.y);
    int y1 = (int)floorf(p.y + height - 0.001f);
    int z0 = (int)floorf(p.z - GAME_PLAYER_HALF);
    int z1 = (int)floorf(p.z + GAME_PLAYER_HALF);
    int x;
    int y;
    int z;
    for (y = y0; y <= y1; ++y) {
        for (z = z0; z <= z1; ++z) {
            for (x = x0; x <= x1; ++x) {
                if (world_solid(w, x, y, z)) {
                    return true;
                }
            }
        }
    }
    return false;
}

static void move_axis(Game *g, int axis, float delta)
{
    Vec3 p = g->pos;
    if (delta == 0.0f) {
        return;
    }
    if (axis == 0) {
        p.x += delta;
    } else if (axis == 1) {
        p.y += delta;
    } else {
        p.z += delta;
    }
    if (!box_hits(&g->world, p, player_height(g))) {
        g->pos = p;
        return;
    }
    /* step up a single block, like a player walking onto a stair */
    if (axis != 1 && g->on_ground) {
        Vec3 up = p;
        up.y += 1.01f;
        if (!box_hits(&g->world, up, player_height(g))) {
            g->pos = up;
            return;
        }
    }
    if (axis == 1) {
        if (delta < 0.0f) {
            g->on_ground = true;
        }
        g->vel.y = 0.0f;
    } else if (axis == 0) {
        g->vel.x = 0.0f;
    } else {
        g->vel.z = 0.0f;
    }
}

/* ------------------------------------------------------------------ update */

static void set_status(Game *g, const char *text)
{
    _snprintf(g->status, sizeof(g->status), "%s", text);
    g->status[sizeof(g->status) - 1] = 0;
    g->status_timer = 2.5f;
}

static void set_status_block(Game *g, const char *verb, int id)
{
    _snprintf(g->status, sizeof(g->status), "%s：%s", verb, world_block_name(id));
    g->status[sizeof(g->status) - 1] = 0;
    g->status_timer = 2.5f;
}

void game_status(Game *g, const char *text)
{
    set_status(g, text);
}

void game_set_mode(Game *g, int mode)
{
    g->mode = mode == GAME_MODE_SURVIVAL ? GAME_MODE_SURVIVAL : GAME_MODE_CREATIVE;
    g->inv.creative = g->mode == GAME_MODE_CREATIVE;
    if (g->mode == GAME_MODE_SURVIVAL && g->flying) {
        g->flying = false;
        g->vel.y = 0.0f;
    }
    set_status(g, g->mode == GAME_MODE_CREATIVE ? "创造模式" : "生存模式");
    mc_logf("game: mode -> %s", g->mode == GAME_MODE_CREATIVE ? "creative" : "survival");
}


/* One vanilla physics tick. accel/inertia follow moveEntityWithHeading():
 *   inertia    = slipperiness * 0.91 on the ground, 0.91 in the air, exactly
 *                like vanilla; no extra custom air drag
 *   acceleration = speed * 0.1627714 / inertia^3 on the ground, 0.02 in the air
 *   v += heading * acceleration; move; v.y -= 0.08; v.y *= 0.98; v.xz *= inertia
 */
static void game_tick_step(Game *g, float mf, float mr, const Input *in)
{
    float inertia;
    float accel;
    float speed = VANILLA_WALK;
    Vec3 fwd;
    Vec3 right;
    float pr = g->pitch * 3.14159265f / 180.0f;
    float yr = g->yaw * 3.14159265f / 180.0f;

    fwd = vec3(-cosf(pr) * sinf(yr), 0.0f, -cosf(pr) * cosf(yr));
    fwd = vec3_norm(fwd);
    right = vec3_norm(vec3_cross(fwd, vec3(0.0f, 1.0f, 0.0f)));

    /* water at the head or feet */
    {
        int fx = (int)floorf(g->pos.x);
        int fz = (int)floorf(g->pos.z);
        g->in_water = world_get(&g->world, fx, (int)floorf(g->pos.y + 1.0f), fz) == BLK_WATER ||
                      world_get(&g->world, fx, (int)floorf(g->pos.y + 0.1f), fz) == BLK_WATER;
    }

    if (g->flying) {
        Vec3 wish = vec3_add(vec3_scale(fwd, mf), vec3_scale(right, mr));
        float fly = in->keys[VK_SHIFT] ? 10.9f : 10.9f;
        float vy = ((float)in->keys[VK_SPACE] - (float)in->keys[VK_SHIFT]) * (fly * 0.75f);
        if (vec3_dot(wish, wish) > 0.0001f) {
            wish = vec3_norm(wish);
        }
        g->vel.x = wish.x * fly;
        g->vel.z = wish.z * fly;
        g->vel.y = vy;
        g->on_ground = false;
        move_axis(g, 0, g->vel.x);
        move_axis(g, 2, g->vel.z);
        move_axis(g, 1, g->vel.y);
        return;
    }

    if (g->sneaking) {
        speed *= VANILLA_SNEAK;
    } else if (g->sprinting) {
        speed *= VANILLA_SPRINT;
    }

    if (g->on_ground) {
        inertia = VANILLA_SLIP * 0.91f;
        accel = speed * (0.1627714f / (inertia * inertia * inertia));
    } else {
        inertia = VANILLA_AIR_INERTIA;
        accel = VANILLA_AIR_ACCEL;
    }

    /* applyHeading(): normalise the input, then rotate by yaw */
    {
        float len = sqrtf(mf * mf + mr * mr);
        if (len >= 0.01f) {
            float k = accel / (len > 1.0f ? len : 1.0f);
            Vec3 wish = vec3_add(vec3_scale(fwd, mf * k), vec3_scale(right, mr * k));
            if (g->in_water) {
                wish = vec3_scale(wish, 0.4f); /* liquid drag feels like this */
            }
            g->vel.x += wish.x;
            g->vel.z += wish.z;
        }
    }

    /* jump happens before the move, exactly like the game does */
    if (in->keys[VK_SPACE] && g->on_ground) {
        g->vel.y = g->in_water ? 0.15f : VANILLA_JUMP;
        g->on_ground = false;
        /* Vanilla sprint-jump: jumping while sprinting adds 0.2 blocks/tick
         * along the look direction. Without this a sprint-jump is slower than
         * staying on the ground, because air acceleration is only 0.02. */
        if (g->sprinting && !g->sneaking && !g->in_water) {
            g->vel.x += fwd.x * 0.2f;
            g->vel.z += fwd.z * 0.2f;
        }
    }

    g->on_ground = false;
    move_axis(g, 0, g->vel.x);
    move_axis(g, 2, g->vel.z);
    move_axis(g, 1, g->vel.y);

    /* collided on the way down? then we stand on something */
    if (box_hits(&g->world, vec3(g->pos.x, g->pos.y - 0.06f, g->pos.z),
                 player_height(g))) {
        g->on_ground = true;
    }
    if (g->on_ground && g->vel.y < 0.0f) {
        g->vel.y = 0.0f;
    }

    if (g->in_water) {
        g->vel.y -= VANILLA_GRAVITY / 16.0f;
        g->vel.y *= 0.8f;
    } else {
        g->vel.y -= VANILLA_GRAVITY;
        g->vel.y *= VANILLA_AIRDRAG;
    }
    g->vel.x *= inertia;
    g->vel.z *= inertia;

    /* a little squash so walking into a wall does not keep the velocity */
    if (fabsf(g->vel.x) < 0.003f) {
        g->vel.x = 0.0f;
    }
    if (fabsf(g->vel.z) < 0.003f) {
        g->vel.z = 0.0f;
    }
}

/* ---------------------------------------------------- block breaking ---- */

/* Which tool class mines a block fastest. 1 pickaxe, 2 axe, 3 shovel,
 * 4 sword, 5 shears, 0 hand. This mirrors the vanilla tool tags closely enough
 * for the survival break time; the authoritative hardness comes from the
 * generated block table (BlockBehaviour.destroyTime). */
static int block_tool_class(BlkId id)
{
    const char *n;
    static const char *const woods[] = {"oak", "spruce", "birch", "jungle", "acacia",
                                        "dark_oak", "cherry", "pale_oak", "mangrove",
                                        "crimson", "warped", "bamboo"};
    int i;
    if (id <= 0 || id >= MC_KIND_COUNT) {
        return 0;
    }
    n = MC_KINDS[id].name;
    if (strstr(n, "leaves") != NULL || strstr(n, "wool") != NULL ||
        strstr(n, "web") != NULL || strstr(n, "vine") != NULL) {
        return 5;
    }
    for (i = 0; i < (int)(sizeof(woods) / sizeof(woods[0])); ++i) {
        if (strstr(n, woods[i]) != NULL && strstr(n, "sapling") == NULL) {
            return 2;
        }
    }
    if (strstr(n, "planks") || strstr(n, "fence") || strstr(n, "door") ||
        strstr(n, "trapdoor") || strstr(n, "sign") || strstr(n, "chest") ||
        strstr(n, "barrel") || strstr(n, "crafting_table") || strstr(n, "bookshelf") ||
        strstr(n, "ladder") || strstr(n, "campfire") || strstr(n, "lectern") ||
        strstr(n, "composter") || strstr(n, "beehive") || strstr(n, "mushroom_block") ||
        strstr(n, "pumpkin") || strstr(n, "melon") || strstr(n, "shelf") ||
        strstr(n, "cartography_table") || strstr(n, "smithing_table") ||
        strstr(n, "fletching_table") || strstr(n, "loom") || strstr(n, "note_block") ||
        strstr(n, "jukebox") || strstr(n, "cocoa") || strstr(n, "sponge")) {
        return 2;
    }
    if (strstr(n, "stone") || strstr(n, "ore") || strstr(n, "cobble") ||
        strstr(n, "deepslate") || strstr(n, "granite") || strstr(n, "diorite") ||
        strstr(n, "andesite") || strstr(n, "tuff") || strstr(n, "basalt") ||
        strstr(n, "blackstone") || strstr(n, "obsidian") || strstr(n, "netherrack") ||
        strstr(n, "brick") || strstr(n, "furnace") || strstr(n, "terracotta") ||
        strstr(n, "concrete") || strstr(n, "quartz") || strstr(n, "amethyst") ||
        strstr(n, "copper") || strstr(n, "iron_block") || strstr(n, "gold_block") ||
        strstr(n, "diamond_block") || strstr(n, "emerald_block") ||
        strstr(n, "lapis_block") || strstr(n, "redstone_block") ||
        strstr(n, "coal_block") || strstr(n, "anvil") || strstr(n, "rail") ||
        strstr(n, "lantern") || strstr(n, "chain") || strstr(n, "cauldron") ||
        strstr(n, "piston") || strstr(n, "beacon") || strstr(n, "conduit") ||
        strstr(n, "sandstone") || strstr(n, "prismarine") || strstr(n, "purpur") ||
        strstr(n, "end_stone") || strstr(n, "mossy") || strstr(n, "cracked") ||
        strstr(n, "chiseled") || strstr(n, "smooth")) {
        return 1;
    }
    if (strstr(n, "dirt") || strstr(n, "sand") || strstr(n, "gravel") ||
        strstr(n, "clay") || strstr(n, "mud") || strstr(n, "snow") ||
        strstr(n, "grass_block") || strstr(n, "podzol") || strstr(n, "mycelium") ||
        strstr(n, "farmland") || strstr(n, "soul_sand") || strstr(n, "soul_soil") ||
        strstr(n, "path") || strstr(n, "suspicious")) {
        return 3;
    }
    return 0;
}

static float tool_speed_for(Game *g, BlkId id, bool *correct)
{
    ItemStack *hs = &g->inv.slots[INV_MAIN + g->inv.selected];
    int want = block_tool_class(id);
    int have = 0;
    float speed = 1.0f;

    switch (hs->id) {
    case ITEM_IRON_PICKAXE: have = 1; speed = 6.0f; break;
    case ITEM_IRON_AXE: have = 2; speed = 6.0f; break;
    case ITEM_IRON_SHOVEL: have = 3; speed = 6.0f; break;
    case ITEM_IRON_SWORD: have = 4; speed = 1.5f; break;
    default: have = 0; speed = 1.0f; break;
    }
    *correct = (want == 0) || (have == want);
    if (have != 0 && have != want) {
        speed = 1.0f;
    }
    return speed;
}

static void break_block_at(Game *g, int x, int y, int z, bool correct_tool)
{
    BlkId old = world_get(&g->world, x, y, z);
    unsigned short drop;
    if (old == BLK_AIR || old == BLK_BEDROCK) {
        return;
    }
    world_set(&g->world, x, y, z, BLK_AIR);
    world_touch(&g->world, x, y, z);
    g->blocks_broken++;
    drop = inventory_drop_for(old);
    if (g->mode == GAME_MODE_CREATIVE) {
        set_status_block(g, "破坏", (int)old);
        return;
    }
    if (blk_requires_tool(old) && !correct_tool) {
        set_status_block(g, "破坏（需要正确工具，无掉落）", (int)old);
        return;
    }
    if (drop != 0) {
        int added = inventory_add(&g->inv, drop, 1);
        char line[160];
        if (added > 0) {
            _snprintf(line, sizeof(line), "破坏 %s · 获得 %s", world_block_name(old),
                      item_name(drop));
            line[sizeof(line) - 1] = 0;
            set_status(g, line);
        } else {
            _snprintf(line, sizeof(line), "破坏 %s · 背包已满", world_block_name(old));
            line[sizeof(line) - 1] = 0;
            set_status(g, line);
        }
    } else {
        set_status_block(g, "破坏", (int)old);
    }
}

void game_update(Game *g, Input *in, bool look_locked)
{
    float dt = g->dt;
    int i;

    /* hold Tab to show the server player list */
    g->show_tab = in->keys[VK_TAB] != 0;

    g->time += dt;
    g->day_time = ((6000 + g->day_offset + (int)(g->time * 20.0f)) % 24000 + 24000) % 24000;
    {
        float a = (float)g->day_time / 24000.0f * 6.2831853f;
        g->sun_x = cosf(a);
        g->sun_y = sinf(a);
        g->sun_z = 0.0f;
        g->day_factor = g->sun_y > 0.0f ? fminf(1.0f, g->sun_y * 1.8f) : 0.0f;
        if (g->day_factor < 0.08f) {
            g->day_factor = 0.08f;
        }
    }
    if (g->status_timer > 0.0f) {
        g->status_timer -= dt;
    }
    if (dt > 0.1f) {
        dt = 0.1f;
    }

    /* look */
    if (look_locked) {
        g->yaw -= in->mdx * 0.16f;
        g->pitch -= in->mdy * 0.16f;
    }
    if (g->pitch > 89.5f) {
        g->pitch = 89.5f;
    }
    if (g->pitch < -89.5f) {
        g->pitch = -89.5f;
    }
    while (g->yaw >= 360.0f) {
        g->yaw -= 360.0f;
    }
    while (g->yaw < 0.0f) {
        g->yaw += 360.0f;
    }

    if (in->key_pressed['F']) {
        if (g->mode == GAME_MODE_SURVIVAL) {
            set_status(g, "生存模式不能飞行");
        } else {
            g->flying = !g->flying;
            g->vel.y = 0.0f;
            set_status(g, g->flying ? "飞行：开" : "飞行：关");
        }
    }
    if (in->key_pressed[VK_F5]) {
        g->third_person = g->third_person ? 0 : 1;
        set_status(g, g->third_person ? "第三人称" : "第一人称");
    }
    if (in->key_pressed['1'] || in->key_pressed['2'] || in->key_pressed['3'] ||
        in->key_pressed['4'] || in->key_pressed['5'] || in->key_pressed['6'] ||
        in->key_pressed['7'] || in->key_pressed['8'] || in->key_pressed['9']) {
        for (i = 0; i < 9; ++i) {
            if (in->key_pressed['1' + i]) {
                g->inv.selected = i;
            }
        }
    }
    if (in->wheel != 0.0f) {
        g->inv.selected = (g->inv.selected + (in->wheel > 0.0f ? -1 : 1) + 9) % 9;
    }
    if (g->inv.selected < 0 || g->inv.selected >= INV_HOTBAR) {
        g->inv.selected = 0;
    }
    g->slot = g->inv.selected;

    /* movement input: vanilla physics at a fixed 20 Hz tick */
    {
        float mf = 0.0f;
        float mr = 0.0f;
        int steps;
        int i;

        if (in->keys['W']) {
            mf += 1.0f;
        }
        if (in->keys['S']) {
            mf -= 1.0f;
        }
        if (in->keys['D']) {
            mr += 1.0f;
        }
        if (in->keys['A']) {
            mr -= 1.0f;
        }

        /* Sprint: hold Ctrl, or double-tap W. Sneak: hold Shift. Sneak also
         * lowers the eye and shrinks the collision box (1.8 -> 1.5), and only
         * stands back up when there is headroom. */
        {
            bool forward = in->keys['W'] != 0;
            bool want_sneak = in->keys[VK_SHIFT] != 0 && !g->flying;

            if (in->key_pressed['W']) {
                if (g->last_w_tap > 0.0f && g->time - g->last_w_tap < 0.30f) {
                    g->sprint_toggle = true;
                }
                g->last_w_tap = g->time;
            }
            if (g->flying) {
                g->sneaking = false;
            } else if (want_sneak) {
                g->sneaking = true;
            } else if (g->sneaking) {
                if (!box_hits(&g->world, g->pos, GAME_PLAYER_HEIGHT)) {
                    g->sneaking = false;
                }
            }
            if (!forward || g->sneaking || g->flying) {
                g->sprint_toggle = false;
                g->sprinting = false;
            } else if (in->keys[VK_CONTROL] || g->sprint_toggle) {
                g->sprinting = true;
            } else {
                g->sprinting = false;
            }
            {
                float k = 1.0f - expf(-dt * 16.0f);
                float target_eye = g->sneaking ? GAME_SNEAK_EYE_HEIGHT : GAME_EYE_HEIGHT;
                g->eye_height += (target_eye - g->eye_height) * k;
            }
            {
                float k = 1.0f - expf(-dt * 8.0f);
                float target_fov = g->sprinting ? GAME_SPRINT_FOV : GAME_FOV;
                g->fov += (target_fov - g->fov) * k;
            }
        }

        g->tick_acc += dt;
        steps = (int)(g->tick_acc / VANILLA_TICK);
        if (steps > 5) {
            steps = 5; /* do not try to catch up a whole stall */
        }
        g->tick_acc -= (float)steps * VANILLA_TICK;
        /* Keep the camera between the last two physics ticks. Without this the
         * view moves in 20 Hz steps even though the world draws at 60+ FPS. */
        if (fabsf(g->pos.x - g->prev_pos.x) > 4.0f ||
            fabsf(g->pos.y - g->prev_pos.y) > 8.0f ||
            fabsf(g->pos.z - g->prev_pos.z) > 4.0f) {
            g->prev_pos = g->pos; /* external teleport / joined-world spawn */
        }
        for (i = 0; i < steps; ++i) {
            g->prev_pos = g->pos;
            game_tick_step(g, mf, mr, in);
        }
        g->render_alpha = g->tick_acc / VANILLA_TICK;
        if (g->render_alpha < 0.0f) {
            g->render_alpha = 0.0f;
        }
        if (g->render_alpha > 1.0f) {
            g->render_alpha = 1.0f;
        }
        g->render_pos = vec3(
            g->prev_pos.x + (g->pos.x - g->prev_pos.x) * g->render_alpha,
            g->prev_pos.y + (g->pos.y - g->prev_pos.y) * g->render_alpha,
            g->prev_pos.z + (g->pos.z - g->prev_pos.z) * g->render_alpha);
        {
            float hs = sqrtf(g->vel.x * g->vel.x + g->vel.z * g->vel.z);
            g->player_anim += dt * (2.0f + hs * 1.5f);
        }
    }

    if (g->pos.y < -12.0f) {
        g->pos = g->world.spawn;
        g->prev_pos = g->pos;
        g->render_pos = g->pos;
        g->vel = vec3(0.0f, 0.0f, 0.0f);
        set_status(g, "掉出世界，已回到出生点");
    }

    /* block targeting and interaction */
    {
        Vec3 eye = vec3(g->pos.x, g->pos.y + g->eye_height, g->pos.z);
        float pr = g->pitch * 3.14159265f / 180.0f;
        float yr = g->yaw * 3.14159265f / 180.0f;
        Vec3 dir = vec3(-cosf(pr) * sinf(yr), sinf(pr), -cosf(pr) * cosf(yr));
        int bx = 0;
        int by = 0;
        int bz = 0;
        int nx = 0;
        int ny = 0;
        int nz = 0;
        g->has_target = world_raycast(&g->world, eye, dir, 6.0f, &bx, &by, &bz, &nx, &ny, &nz);
        g->tx = bx;
        g->ty = by;
        g->tz = bz;
        g->tnx = nx;
        g->tny = ny;
        g->tnz = nz;

        if (g->has_target && look_locked) {
            if (in->click_left && g->mode == GAME_MODE_CREATIVE) {
                if (world_get(&g->world, bx, by, bz) != BLK_BEDROCK) {
                    break_block_at(g, bx, by, bz, false);
                }
            } else if (in->down) {
                BlkId target = world_get(&g->world, bx, by, bz);
                bool same = g->breaking && g->break_x == bx && g->break_y == by &&
                            g->break_z == bz;
                if (!same) {
                    g->breaking = true;
                    g->break_x = bx;
                    g->break_y = by;
                    g->break_z = bz;
                    g->break_progress = 0.0f;
                }
                if (g->mode == GAME_MODE_CREATIVE) {
                    /* creative: one click per block, no hold */
                    g->breaking = false;
                    g->break_progress = 0.0f;
                } else if (target != BLK_AIR) {
                    float hardness = blk_hardness(target);
                    if (hardness < 0.0f) {
                        g->breaking = false;
                        g->break_progress = 0.0f;
                        set_status_block(g, "无法破坏", (int)target);
                    } else if (hardness == 0.0f) {
                        break_block_at(g, bx, by, bz, true);
                        g->breaking = false;
                        g->break_progress = 0.0f;
                    } else {
                        bool correct = false;
                        float speed = tool_speed_for(g, target, &correct);
                        /* net.minecraft.world.level.block.state.BlockBehaviour#getDestroyProgress:
                         * speed / hardness / (canHarvest ? 30 : 100) per tick, where
                         * canHarvest also covers blocks that need no tool at all. */
                        bool can_harvest = !blk_requires_tool(target) || correct;
                        float per_tick = speed / hardness / (can_harvest ? 30.0f : 100.0f);
                        g->break_progress += per_tick * (g->dt * 20.0f);
                        if (g->break_progress >= 1.0f) {
                            break_block_at(g, bx, by, bz, correct);
                            g->breaking = false;
                            g->break_progress = 0.0f;
                        }
                    }
                }
                if (world_get(&g->world, bx, by, bz) == BLK_AIR) {
                    g->breaking = false;
                    g->break_progress = 0.0f;
                }
            } else {
                g->breaking = false;
                g->break_progress = 0.0f;
            }
            if (in->click_right) {
                int px = bx + nx;
                int py = by + ny;
                int pz = bz + nz;
                ItemStack *hs = &g->inv.slots[INV_MAIN + g->inv.selected];
                BlkId id = (hs->id > 0 && hs->id < MC_KIND_COUNT) ? (BlkId)hs->id : BLK_AIR;
                if (id == BLK_AIR) {
                    set_status(g, hs->id != 0 ? "这个物品不能放置" : "快捷栏里没有方块");
                } else if (world_get(&g->world, px, py, pz) == BLK_AIR) {
                    Vec3 test = vec3(g->pos.x, g->pos.y, g->pos.z);
                    world_set(&g->world, px, py, pz, id);
                    if (!box_hits(&g->world, test, player_height(g))) {
                        world_touch(&g->world, px, py, pz);
                        g->blocks_placed++;
                        if (g->mode == GAME_MODE_SURVIVAL) {
                            hs->count = (uint8_t)(hs->count - 1);
                            if (hs->count == 0) {
                                hs->id = 0;
                            }
                            g->inv.dirty = true;
                        }
                        set_status_block(g, "放置", (int)id);
                    } else {
                        world_set(&g->world, px, py, pz, BLK_AIR);
                    }
                }
            }
        } else {
            g->breaking = false;
            g->break_progress = 0.0f;
        }
    }
}

/* --------------------------------------------------------- survival HUD ---- */

/* Vanilla units. Gui.renderPlayerHealth / renderFood / renderExperienceBar are
 * the reference for the ratios and the low-value feedback. */
#define SURV_HEALTH_MAX 20.0f
#define SURV_FOOD_MAX 20.0f

/* Palette taken from the supplied bar sheet: a pale lavender groove under flat
 * pastel fills, closed by a thin neutral outline. */
#define SURV_TRACK_HEX 0xF0E9FFu
#define SURV_OUTLINE_HEX 0x938F99u
#define SURV_HEALTH_HEX 0xF58686u
#define SURV_FOOD_HEX 0xFFDB94u
#define SURV_XP_HEX 0x95FF8Eu
#define SURV_INK_HEX 0x40394Du

#define SURV_STROKE 1.5f

static float surv_clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

/* Filled part of a bar: inset by the outline so the stroke stays crisp, and
 * only as wide as `frac` of the groove. */
static Rect surv_fill_rect(Rect bar, float frac)
{
    Rect fill = rect_inset(bar, SURV_STROKE);
    fill.w = (bar.w - SURV_STROKE * 2.0f) * surv_clamp01(frac);
    return fill;
}

/* One flat pill: pale track, thin outline, then a solid pastel fill with a
 * rounded leading cap. No gloss and no gradient -- the shape and the outline
 * carry the style, exactly like the reference. */
static void surv_pill(Rect bar, float frac, Color fill, float alpha)
{
    float radius = bar.h * 0.5f;
    ui_fill(bar, corners_all(radius), color_hex(SURV_TRACK_HEX, 1.0f));
    frac = surv_clamp01(frac);
    if (frac > 0.0005f) {
        Rect fill_rect = surv_fill_rect(bar, frac);
        ui_fill(fill_rect, corners_all(fill_rect.h * 0.5f), color_alpha(fill, alpha));
    }
    ui_stroke(bar, corners_all(radius), SURV_STROKE, color_hex(SURV_OUTLINE_HEX, 1.0f));
}

/* Survival HUD, laid out like the reference sheet: health and hunger share
 * one row, the experience bar spans underneath and is inset a touch so its
 * ends sit inside the pair. Anchored above the hotbar; returns its top edge. */
static float draw_survival_hud(Game *g, float cx, float y0)
{
    const float panel_w = 420.0f;
    const float bar_h = 20.0f;
    const float gap_x = 12.0f;
    const float gap_y = 12.0f;
    const float xp_inset = 10.0f;
    const float half = (panel_w - gap_x) * 0.5f;
    const float panel_h = bar_h * 2.0f + gap_y;
    const float px = cx - panel_w * 0.5f;
    const float py = y0 - 16.0f - panel_h;
    float health_alpha = 1.0f;
    float food_jitter = 0.0f;
    Rect hp = rect(px, py, half, bar_h);
    Rect food = rect(px + half + gap_x, py, half, bar_h);
    Rect xp = rect(px + xp_inset, py + bar_h + gap_y, panel_w - xp_inset * 2.0f, bar_h);
    const TextStyle *level = type_style(TS_LABEL_SMALL, true);

    /* Health. Vanilla hearts blink while health is below 4 (2 hearts); only the
     * fill blinks, so the groove and the layout stay steady. */
    if (g->health > 0.0f && g->health <= 4.0f) {
        health_alpha = 0.55f + 0.45f * (0.5f + 0.5f * sinf(g->time * 9.0f));
    }
    surv_pill(hp, g->health / SURV_HEALTH_MAX, color_hex(SURV_HEALTH_HEX, 1.0f), health_alpha);
    if (g->health_flash > 0.0f) {
        Rect hurt = surv_fill_rect(hp, g->health / SURV_HEALTH_MAX);
        if (hurt.w > 1.0f) {
            float a = g->health_flash > 1.0f ? 1.0f : g->health_flash;
            ui_fill(hurt, corners_all(hurt.h * 0.5f), color_rgba(1.0f, 1.0f, 1.0f, 0.38f * a));
        }
    }

    /* Food. Vanilla shakes the drumsticks while the food level is 6 or lower;
     * here the whole bar shivers by the same amount. */
    if (g->food <= 6.0f) {
        food_jitter = sinf(g->time * 21.0f) * 1.3f;
    }
    surv_pill(rect(food.x, food.y + food_jitter, food.w, food.h), g->food / SURV_FOOD_MAX,
              color_hex(SURV_FOOD_HEX, 1.0f), 1.0f);

    /* Experience: the same pill, one solid green block from the left. The level
     * number sits directly in the bar in dark ink; the fills and the groove are
     * both light enough to keep it readable at any progress. */
    surv_pill(xp, g->xp_progress, color_hex(SURV_XP_HEX, 1.0f), 1.0f);
    {
        char lvl[12];
        _snprintf(lvl, sizeof(lvl), "%d", g->xp_level);
        ui_text_center_in(xp, lvl, level, color_hex(SURV_INK_HEX, 0.92f));
    }
    return py;
}

/* -------------------------------------------------------------------- draw */

static void hud(Game *g, int w_px, int h_px)
{
    float W = ui_w();
    float H = ui_h();
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    const TextStyle *label = type_style(TS_LABEL_SMALL, true);
    float cx = W * 0.5f;
    float cy = H * 0.5f;
    float slot_w = 46.0f;
    float slot_h = 46.0f;
    float gap = 4.0f;
    float total = 9.0f * slot_w + 8.0f * gap;
    float x0 = cx - total * 0.5f;
    float y0 = H - 64.0f;
    int i;

    (void)w_px;
    (void)h_px;

    /* crosshair */
    ui_fill(rect(cx - 9.0f, cy - 1.0f, 18.0f, 2.0f), corners_all(1.0f),
            color_rgba(1, 1, 1, 0.85f));
    ui_fill(rect(cx - 1.0f, cy - 9.0f, 2.0f, 18.0f), corners_all(1.0f),
            color_rgba(1, 1, 1, 0.85f));

    /* hotbar: the real, persistent stacks from the inventory */
    ui_fill(rect(x0 - 8.0f, y0 - 8.0f, total + 16.0f, slot_h + 16.0f), corners_all(14.0f),
            color_rgba(0.06f, 0.07f, 0.06f, 0.55f));
    for (i = 0; i < 9; ++i) {
        Rect r = rect(x0 + (slot_w + gap) * (float)i, y0, slot_w, slot_h);
        ItemStack *st = &g->inv.slots[INV_MAIN + i];
        ui_fill(r, corners_all(10.0f), color_rgba(0.12f, 0.14f, 0.13f, 0.72f));
        if (st->id != 0) {
            ItemInfo info = item_info(st->id);
            const char *tex_name = item_texture_name(st->id);
            int item_layer = tex_name != NULL ? itemdb_layer(tex_name) : -1;
            if (info.kind == ITEMK_BLOCK && info.block != 0) {
                ui_set_texture_array(tex_block_array());
                ui_tex(rect_inset(r, 6.0f), corners_all(6.0f), (float)info.tex,
                       color_rgba(1, 1, 1, 1));
            } else if (item_layer >= 0 && itemdb_texture() != 0) {
                ui_set_texture_array(itemdb_texture());
                ui_tex(rect_inset(r, 7.0f), corners_all(6.0f), (float)item_layer,
                       color_rgba(1, 1, 1, 1));
                ui_set_texture_array(tex_block_array());
            } else {
                unsigned int hex = (unsigned int)info.color;
                Color sw = color_rgba(((hex >> 16) & 0xFF) / 255.0f,
                                      ((hex >> 8) & 0xFF) / 255.0f, (hex & 0xFF) / 255.0f,
                                      1.0f);
                ui_set_texture_array(tex_block_array());
                ui_fill(rect_inset(r, 7.0f), corners_all(6.0f), sw);
                draw_icon(ICON_BLOCK, rect(r.x + 14.0f, r.y + 12.0f, 18.0f, 18.0f),
                          color_alpha(g_pal.on_surface, 0.65f));
            }
            if (st->count > 1) {
                char num[8];
                _snprintf(num, sizeof(num), "%d", (int)st->count);
                ui_text_right(r.x + r.w - 3.0f, r.y + r.h - 14.0f, num, label,
                              color_rgba(1, 1, 1, 0.9f));
            }
        }
        if (i == g->slot) {
            ui_stroke(rect_inset(r, -2.0f), corners_all(12.0f), 2.0f, g_pal.primary);
        }
        {
            char num[4];
            _snprintf(num, sizeof(num), "%d", i + 1);
            ui_text(r.x + 4.0f, r.y + 2.0f, num, label, color_rgba(1, 1, 1, 0.55f));
        }
    }
    {
        ItemStack *sel = &g->inv.slots[INV_MAIN + g->slot];
        float name_y = y0 - 26.0f;
        if (g->mode == GAME_MODE_SURVIVAL) {
            name_y = draw_survival_hud(g, cx, y0) - 22.0f;
        }
        ui_text_center(cx, name_y, sel->id != 0 ? item_name(sel->id) : "空手", small,
                       color_rgba(1, 1, 1, 0.9f));
    }

    /* hints */
    ui_text(24.0f, H - 30.0f, T_HINT, small, color_rgba(1, 1, 1, 0.62f));
    if (g->mode == GAME_MODE_CREATIVE) {
        char mode_line[64];
        _snprintf(mode_line, sizeof(mode_line), "%s · %s", T_CREATIVE,
                  g->flying ? T_FLY : T_WALK);
        mode_line[sizeof(mode_line) - 1] = 0;
        ui_text(24.0f, H - 48.0f, mode_line, small, g_pal.primary);
    } else {
        ui_text(24.0f, H - 48.0f, T_SURVIVAL, small, color_rgba(1, 1, 1, 0.62f));
    }

    /* debug overlay */
    if (g->show_debug) {
        char line[160];
        float box_y = 56.0f;
        float y = box_y + 10.0f;
        ui_fill(rect(16.0f, box_y, 300.0f, 118.0f), corners_all(12.0f),
                color_rgba(0.0f, 0.0f, 0.0f, 0.45f));
        _snprintf(line, sizeof(line), "XYZ %.2f %.2f %.2f", g->pos.x, g->pos.y, g->pos.z);
        ui_text(26.0f, y, line, small, color_rgba(1, 1, 1, 0.9f));
        _snprintf(line, sizeof(line), "Yaw %.0f  Pitch %.0f  %s", g->yaw, g->pitch,
                  g->on_ground ? "在地面" : "空中");
        ui_text(26.0f, y + 16.0f, line, small, color_rgba(1, 1, 1, 0.9f));
        _snprintf(line, sizeof(line), "三角形 %d  破坏 %d  放置 %d", g->tris, g->blocks_broken,
                  g->blocks_placed);
        ui_text(26.0f, y + 32.0f, line, small, color_rgba(1, 1, 1, 0.9f));
        if (g->has_target) {
            _snprintf(line, sizeof(line), "准星 %d %d %d  %s", g->tx, g->ty, g->tz,
                      world_block_name(world_get(&g->world, g->tx, g->ty, g->tz)));
        } else {
            _snprintf(line, sizeof(line), "准星 -");
        }
        ui_text(26.0f, y + 48.0f, line, small, color_rgba(1, 1, 1, 0.9f));
        _snprintf(line, sizeof(line), "FPS %.0f", g->dt > 0.0f ? 1.0f / g->dt : 0.0f);
        ui_text(26.0f, y + 64.0f, line, small, color_rgba(1, 1, 1, 0.9f));
    }

    if (g->status_timer > 0.0f && g->status[0] != 0) {
        ui_text_center(cx, cy + 40.0f, g->status, small, color_rgba(1, 1, 1, 0.9f));
    }
}

void game_set_players(Game *g, const GamePlayer *list, int count)
{
    int i;
    int j;
    int cap = (int)(sizeof(g->players) / sizeof(g->players[0]));
    GamePlayer next[sizeof(g->players) / sizeof(g->players[0])];
    int n = 0;

    if (count > cap) {
        count = cap;
    }
    /* keep the rendered position of entities we already know, so they glide
     * instead of teleporting on every packet */
    for (i = 0; i < count; ++i) {
        GamePlayer *dst = &next[n];
        GamePlayer *old = NULL;
        for (j = 0; j < g->player_count; ++j) {
            if (g->players[j].id == list[i].id) {
                old = &g->players[j];
                break;
            }
        }
        *dst = list[i];
        if (old != NULL && dst->id == old->id) {
            dst->rx = old->rx;
            dst->ry = old->ry;
            dst->rz = old->rz;
            dst->anim = old->anim;
        } else {
            dst->rx = dst->x;
            dst->ry = dst->y;
            dst->rz = dst->z;
            dst->anim = 0.0f;
        }
        n++;
    }
    for (i = 0; i < n; ++i) {
        g->players[i] = next[i];
    }
    g->player_count = n;
}

void game_set_tab_players(Game *g, const char names[][32], int count)
{
    int i;
    int cap = (int)(sizeof(g->tab_names) / sizeof(g->tab_names[0]));
    if (count < 0) {
        count = 0;
    }
    if (count > cap) {
        count = cap;
    }
    for (i = 0; i < count; ++i) {
        _snprintf(g->tab_names[i], sizeof(g->tab_names[i]), "%s", names[i]);
        g->tab_names[i][sizeof(g->tab_names[i]) - 1] = 0;
    }
    g->tab_count = count;
}


static void draw_tab_list(Game *g)
{
    const TextStyle *title = type_style(TS_TITLE_SMALL, false);
    const TextStyle *body = type_style(TS_BODY_SMALL, false);
    int rows = g->tab_count;
    float w = 360.0f;
    float row_h = 24.0f;
    float h;
    float x;
    float y;
    int i;

    if (rows < 1) {
        rows = 1;
    }
    if (rows > 18) {
        rows = 18;
    }
    h = 54.0f + row_h * (float)rows + 12.0f;
    x = (ui_w() - w) * 0.5f;
    y = (ui_h() - h) * 0.42f;
    if (x < 18.0f) {
        x = 18.0f;
    }
    ui_fill(rect(x, y, w, h), corners_all(18.0f), color_rgba(0.04f, 0.05f, 0.04f, 0.90f));
    ui_stroke(rect_inset(rect(x, y, w, h), -1.0f), corners_all(18.0f), 1.0f,
              color_rgba(0.55f, 0.62f, 0.48f, 0.45f));
    {
        char head[64];
        _snprintf(head, sizeof(head), "在线玩家  %d", g->tab_count);
        head[sizeof(head) - 1] = 0;
        ui_text(x + 18.0f, y + 16.0f, head, title, color_rgba(0.95f, 0.98f, 0.90f, 1.0f));
    }
    for (i = 0; i < rows; ++i) {
        const char *name = (i < g->tab_count && g->tab_names[i][0] != 0)
                               ? g->tab_names[i]
                               : "等待服务器玩家信息…";
        Color c = i < g->tab_count ? color_rgba(0.95f, 0.97f, 0.92f, 0.96f)
                                   : color_rgba(0.75f, 0.78f, 0.72f, 0.7f);
        ui_text(x + 22.0f, y + 46.0f + row_h * (float)i, name, body, c);
    }
}

static float game_saturate(float x)
{
    return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
}

/* 0 below a, 1 above b, smooth in between. */
static float game_smooth(float a, float b, float x)
{
    float t = game_saturate((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

/* The sky palette drives both the backdrop and the fog/ambient colours the
 * terrain shader gets, so the ground always melts into exactly the horizon
 * that is drawn behind it. Three stops: darker zenith, pale horizon, and a
 * warm band when the sun sits low. */
static void sky_palette(Game *g, Color *zen, Color *hor)
{
    float day = g->day_factor;
    Color night_zen = color_rgba(0.012f, 0.022f, 0.060f, 1.0f);
    Color night_hor = color_rgba(0.035f, 0.055f, 0.120f, 1.0f);
    Color day_zen = color_rgba(0.36f, 0.57f, 0.90f, 1.0f);
    Color day_hor = color_rgba(0.72f, 0.85f, 1.00f, 1.0f);

    *zen = color_mix(night_zen, day_zen, day);
    *hor = color_mix(night_hor, day_hor, day);
    if (g->sun_y > -0.10f) {
        float warm = 1.0f - fminf(1.0f, fabsf(g->sun_y) / 0.38f);
        if (g->sun_y < 0.0f) {
            warm *= 0.45f;
        }
        if (warm > 0.0f) {
            *hor = color_mix(*hor, color_rgba(0.96f, 0.52f, 0.26f, 1.0f), warm * 0.65f);
        }
    }
}

/* Everything the world shader needs about the sky at this time of day. */
static void game_world_env(Game *g, WorldEnv *e)
{
    Color zen;
    Color hor;
    float day = g->day_factor;
    float elev = g->sun_y;
    float warm = 1.0f - fminf(1.0f, fabsf(elev) / 0.42f);
    Vec3 day_sky = vec3(0.46f, 0.60f, 0.86f);
    Vec3 night_sky = vec3(0.10f, 0.14f, 0.26f);
    Vec3 day_ground = vec3(0.26f, 0.23f, 0.17f);
    Vec3 night_ground = vec3(0.05f, 0.055f, 0.07f);

    memset(e, 0, sizeof(*e));
    sky_palette(g, &zen, &hor);
    e->fog_color = vec3(hor.r, hor.g, hor.b);
    /* Ambient brightness follows the sun's height, not the sky's "day factor":
     * a low orange sun still lights the ground, while the sky is already warm.
     * The floor keeps caves and midnight readable without flattening noon. */
    e->day = 0.18f + 0.82f * game_smooth(-0.22f, 0.30f, elev);
    e->fog_start = (float)g->fog_start;
    e->fog_end = (float)g->fog_end;
    e->time = g->time;

    if (elev >= 0.0f) {
        /* The sun: white overhead, deep orange as it touches the horizon. */
        Vec3 dir = vec3_norm(vec3(g->sun_x, elev * 0.9f + 0.12f, g->sun_z));
        e->sun_dir = dir;
        e->sun_color = vec3(1.00f, 1.00f - 0.40f * warm, 1.00f - 0.78f * warm);
        e->sun_strength = 0.62f * game_smooth(-0.02f, 0.20f, elev);
    } else {
        /* The moon: a weak, cool light from the opposite side of the sky. */
        Vec3 dir = vec3_norm(vec3(-g->sun_x, -elev, -g->sun_z));
        e->sun_dir = dir;
        e->sun_color = vec3(0.55f, 0.68f, 1.00f);
        e->sun_strength = 0.20f * game_smooth(0.02f, 0.30f, -elev);
    }
    e->sky_color = vec3_mix(night_sky, day_sky, day);
    e->ground_color = vec3_mix(night_ground, day_ground, day);
    if (elev > -0.10f) {
        /* Low sun warms the ambient as well as the sky itself. */
        Vec3 warm_amb = vec3(0.62f, 0.40f, 0.26f);
        e->sky_color = vec3_mix(e->sky_color, warm_amb, warm * 0.30f * day);
        e->ground_color = vec3_mix(e->ground_color, warm_amb, warm * 0.18f * day);
    }
}

static void draw_sky_gradient(Game *g, Mat4 view, Mat4 proj, Vec3 eye)
{
    float W = ui_w();
    float H = ui_h();
    float horizon = H * 0.5f;
    Color zen;
    Color hor;
    Vec3 ahead;
    float sx = 0.0f;
    Color day_zen = color_rgba(0.36f, 0.57f, 0.90f, 1.0f);

    {
        float yr = g->yaw * 3.14159265f / 180.0f;
        ahead = vec3(eye.x - sinf(yr) * 300.0f, eye.y, eye.z - cosf(yr) * 300.0f);
        if (gfx3d_project(view, proj, ahead, &sx, &horizon)) {
            if (horizon < H * 0.04f) {
                horizon = H * 0.04f;
            }
            if (horizon > H * 0.96f) {
                horizon = H * 0.96f;
            }
        }
    }

    sky_palette(g, &zen, &hor);
    ui_fill_grad(rect(0.0f, 0.0f, W, horizon), corners_all(0.0f), zen, hor);
    ui_fill_grad(rect(0.0f, horizon, W, H - horizon), corners_all(0.0f), hor,
                 color_mix(hor, day_zen, 0.12f));
    ui_flush();
}

/* Weather-free sky sun: a soft screen-space glow drawn before the terrain so
 * depth testing naturally hides it behind hills. */
static void draw_sun_glow(Game *g, Mat4 view, Mat4 proj, Vec3 eye)
{
    Vec3 sun = vec3_norm(vec3(g->sun_x, g->sun_y, g->sun_z));
    float pr = g->pitch * 3.14159265f / 180.0f;
    float yr = g->yaw * 3.14159265f / 180.0f;
    Vec3 cam_fwd = vec3(-cosf(pr) * sinf(yr), sinf(pr), -cosf(pr) * cosf(yr));
    Vec3 far_point = vec3_add(eye, vec3_scale(sun, 300.0f));
    float sx = 0.0f;
    float sy = 0.0f;

    if (g->sun_y <= 0.02f || vec3_dot(cam_fwd, sun) <= 0.08f) {
        return;
    }
    if (!gfx3d_project(view, proj, far_point, &sx, &sy)) {
        return;
    }
    if (sx < -80.0f || sy < -80.0f || sx > ui_w() + 80.0f || sy > ui_h() + 80.0f) {
        return;
    }
    ui_fill(rect(sx - 62.0f, sy - 62.0f, 124.0f, 124.0f), corners_all(62.0f),
            color_rgba(1.0f, 0.90f, 0.58f, 0.10f));
    ui_fill(rect(sx - 40.0f, sy - 40.0f, 80.0f, 80.0f), corners_all(40.0f),
            color_rgba(1.0f, 0.92f, 0.62f, 0.18f));
    if (g->sun_tex != 0) {
        unsigned int old_tex = ui_texture_array();
        ui_set_texture_array(g->sun_tex);
        ui_tex(rect(sx - 38.0f, sy - 38.0f, 76.0f, 76.0f), corners_all(0.0f), 0.0f,
               color_rgba(1.0f, 1.0f, 1.0f, 1.0f));
        ui_flush();
        ui_set_texture_array(old_tex);
    } else {
        ui_fill(rect(sx - 18.0f, sy - 18.0f, 36.0f, 36.0f), corners_all(18.0f),
                color_rgba(1.0f, 0.96f, 0.76f, 0.92f));
    }
    ui_flush();
}


void game_draw(Game *g, int w_px, int h_px)
{
    Vec3 eye = vec3(g->render_pos.x, g->render_pos.y + g->eye_height, g->render_pos.z);
    Vec3 head = eye;
    Mat4 proj;
    Mat4 view;
    Mat4 vp;
    float aspect = (h_px > 0) ? (float)w_px / (float)h_px : 1.0f;

    if (!g->ready) {
        return;
    }
    glViewport(0, 0, w_px, h_px);
    glClearColor(0.62f, 0.78f, 0.95f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    proj = mat4_perspective(g->fov, aspect, 0.08f, 400.0f);
    {
        float pr = g->pitch * 3.14159265f / 180.0f;
        float yr = g->yaw * 3.14159265f / 180.0f;
        Vec3 fwd = vec3(-cosf(pr) * sinf(yr), sinf(pr), -cosf(pr) * cosf(yr));
        head = vec3(g->render_pos.x, g->render_pos.y + g->eye_height, g->render_pos.z);
        if (g->third_person) {
            Vec3 back = vec3_scale(fwd, -1.0f);
            float dist = 4.4f;
            int bx = 0;
            int by = 0;
            int bz = 0;
            int nx = 0;
            int ny = 0;
            int nz = 0;
            if (world_raycast(&g->world, head, back, dist, &bx, &by, &bz, &nx, &ny, &nz)) {
                float dx = (float)bx + 0.5f - head.x;
                float dy = (float)by + 0.5f - head.y;
                float dz = (float)bz + 0.5f - head.z;
                float hit = sqrtf(dx * dx + dy * dy + dz * dz);
                if (hit > 0.35f) {
                    dist = fminf(dist, hit - 0.25f);
                }
                if (dist < 0.65f) {
                    dist = 0.65f;
                }
            }
            eye = vec3(head.x - fwd.x * dist, head.y - fwd.y * dist, head.z - fwd.z * dist);
            view = mat4_look_at(eye, head, vec3(0.0f, 1.0f, 0.0f));
        } else {
            view = mat4_look_at(eye, vec3_add(eye, fwd), vec3(0.0f, 1.0f, 0.0f));
        }
    }
    vp = mat4_mul(proj, view);

    draw_sky_gradient(g, view, proj, eye);
    draw_sun_glow(g, view, proj, eye);

    {
        WorldEnv env;
        game_world_env(g, &env);
        world_draw(&g->world, view, proj, eye, g->render_distance, &env);
    }

    /* F5: draw the local player model. The camera sits behind the model and
     * looks at the head, so the crosshair still points where the player aims. */
    if (g->third_person) {
        const McEntityVisual *vis = mc_entity_visual("player");
        McEntityModel *pm = vis != NULL ? entity_model_find(vis->layer) : NULL;
        if (pm != NULL) {
            McEntityAnim ea;
            float hs = sqrtf(g->vel.x * g->vel.x + g->vel.z * g->vel.z);
            memset(&ea, 0, sizeof(ea));
            ea.walk = g->player_anim * 6.0f;
            ea.speed = hs > 0.15f ? 1.0f : 0.0f;
            ea.head_yaw = 0.0f;
            ea.head_pitch = -g->pitch;
            ea.time = g->time;
            entity_model_draw(pm, vp, g->render_pos, g->yaw + 180.0f, 1.0f, &ea,
                              vis->texture);
        }
    }

    if (getenv("MC_BREAK_DEMO") != NULL) {
        /* Screenshot helper: raycast like the player would and hold the crack
         * overlay at stage 5, independent of mouse capture. */
        float pr = g->pitch * 3.14159265f / 180.0f;
        float yr = g->yaw * 3.14159265f / 180.0f;
        Vec3 bdir = vec3(-cosf(pr) * sinf(yr), sinf(pr), -cosf(pr) * cosf(yr));
        int bx = 0;
        int by = 0;
        int bz = 0;
        int nx = 0;
        int ny = 0;
        int nz = 0;
        if (world_raycast(&g->world, eye, bdir, 6.0f, &bx, &by, &bz, &nx, &ny, &nz)) {
            g->breaking = true;
            g->break_x = bx;
            g->break_y = by;
            g->break_z = bz;
            g->break_progress = 0.55f;
        }
    }
    if (g->has_target) {
        world_draw_outline(view, proj, g->tx, g->ty, g->tz);
    }
    if (g->breaking && g->break_progress > 0.0f) {
        int stage = (int)(g->break_progress * 10.0f);
        if (stage > 9) {
            stage = 9;
        }
        world_draw_break(view, proj, g->break_x, g->break_y, g->break_z, stage);
    }

    /* entities: try the real vanilla model first, fall back to the small box
     * stand-in when the player has not generated 实体模型\ yet. */
    {
        int i;
        float dt = g->dt > 0.0f ? g->dt : 0.016f;
        for (i = 0; i < g->player_count; ++i) {
            GamePlayer *p = &g->players[i];
            const McEntityDef *def = mc_entity_def(p->type);
            const McEntityVisual *vis = def != NULL ? mc_entity_visual(def->name) : NULL;
            McEntityModel *model = vis != NULL ? entity_model_find(vis->layer) : NULL;
            float w = def != NULL ? def->width : 0.6f;
            float h = def != NULL ? def->height : 1.8f;
            Color col = def != NULL ? color_rgba(def->r, def->g, def->b, 1.0f)
                                    : color_rgba(0.6f, 0.6f, 0.6f, 1.0f);
            float k = 1.0f - expf(-dt * 14.0f);
            float bob;
            float swing;
            float half_w = w * 0.5f;

            /* Frame-rate independent smoothing; snap on a server teleport so
             * the model does not fly across the map. */
            if (fabsf(p->x - p->rx) > 4.0f || fabsf(p->y - p->ry) > 8.0f ||
                fabsf(p->z - p->rz) > 4.0f) {
                p->rx = p->x;
                p->ry = p->y;
                p->rz = p->z;
            } else {
                p->rx += (p->x - p->rx) * k;
                p->ry += (p->y - p->ry) * k;
                p->rz += (p->z - p->rz) * k;
            }

            /* walk cycle: fastest when moving, plus a small idle sway */
            p->anim += dt * (2.0f + p->speed * 2.2f);

            if (model != NULL) {
                McEntityAnim ea;
                float to_cam = atan2f(g->render_pos.x - p->rx, g->render_pos.z - p->rz);
                float rel = to_cam - p->yaw * 3.14159265f / 180.0f;
                while (rel > 3.14159265f) {
                    rel -= 6.2831853f;
                }
                while (rel < -3.14159265f) {
                    rel += 6.2831853f;
                }
                if (rel > 0.8f) {
                    rel = 0.8f;
                }
                if (rel < -0.8f) {
                    rel = -0.8f;
                }
                memset(&ea, 0, sizeof(ea));
                ea.walk = p->anim * 6.0f;
                ea.speed = p->speed > 0.15f ? 1.0f : 0.0f;
                ea.head_yaw = rel;
                ea.head_pitch = 0.0f;
                ea.time = g->time;
                if (entity_model_draw(model, vp, vec3(p->rx, p->ry, p->rz), p->yaw,
                                      (def != NULL && strcmp(def->name, "giant") == 0) ? 6.0f
                                                                                       : 1.0f,
                                      &ea, vis->texture)) {
                    if (vis->overlay_layer != NULL) {
                        McEntityModel *over = entity_model_find(vis->overlay_layer);
                        if (over != NULL) {
                            entity_model_draw(over, vp, vec3(p->rx, p->ry, p->rz), p->yaw,
                                              (def != NULL && strcmp(def->name, "giant") == 0)
                                                  ? 6.0f
                                                  : 1.0f,
                                              &ea, vis->overlay_texture);
                        }
                    }
                    continue;
                }
            }

            swing = sinf(p->anim * 6.0f) * 0.16f * (p->speed > 0.15f ? 1.0f : 0.0f);
            bob = fabsf(sinf(p->anim * 6.0f)) * 0.045f * (p->speed > 0.15f ? 1.0f : 0.0f);

            /* body */
            world_draw_box3d(view, proj,
                             vec3(p->rx - half_w, p->ry + h * 0.30f + bob, p->rz - half_w),
                             vec3(p->rx + half_w, p->ry + h * 0.86f + bob, p->rz + half_w), col);
            /* head */
            world_draw_box3d(view, proj,
                             vec3(p->rx - half_w * 0.62f, p->ry + h * 0.82f + bob,
                                  p->rz - half_w * 0.62f),
                             vec3(p->rx + half_w * 0.62f, p->ry + h + bob,
                                  p->rz + half_w * 0.62f),
                             color_rgba(col.r * 1.15f, col.g * 1.15f, col.b * 1.15f, 1.0f));
            /* legs: they swing in opposite directions while walking */
            {
                Color dark = color_rgba(col.r * 0.65f, col.g * 0.65f, col.b * 0.65f, 1.0f);
                float leg_w = w * 0.22f;
                world_draw_box3d(view, proj,
                                 vec3(p->rx - half_w + leg_w * 0.2f, p->ry,
                                      p->rz - leg_w * 0.5f + swing),
                                 vec3(p->rx - leg_w * 0.2f, p->ry + h * 0.32f,
                                      p->rz + leg_w * 0.5f + swing),
                                 dark);
                world_draw_box3d(view, proj,
                                 vec3(p->rx + leg_w * 0.2f, p->ry,
                                      p->rz - leg_w * 0.5f - swing),
                                 vec3(p->rx + half_w - leg_w * 0.2f, p->ry + h * 0.32f,
                                      p->rz + leg_w * 0.5f - swing),
                                 dark);
            }
        }
    }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    /* name tags above the players, projected into the 2D layer */
    {
        const TextStyle *tag = type_style(TS_LABEL_MEDIUM, true);
        int i;
        for (i = 0; i < g->player_count; ++i) {
            const GamePlayer *p = &g->players[i];
            float sx = 0.0f;
            float sy = 0.0f;
            if (p->name[0] == 0) {
                continue;
            }
            if (p->type != 149) {
                continue; /* only players get name tags */
            }
            if (gfx3d_project(view, proj, vec3(p->rx, p->ry + 2.1f, p->rz), &sx, &sy)) {
                ui_text_center(sx, sy, p->name, tag, color_rgba(1.0f, 1.0f, 1.0f, 0.95f));
            }
        }
    }

    if (!g->hud_hidden) {
        hud(g, w_px, h_px);
    }
    if (g->show_tab && !g->paused && !g->hud_hidden) {
        draw_tab_list(g);
    }
    if (g->paused) {
        game_pause_draw(g);
    }
    /* the ui batch flushes in ui_frame_end; platform calls it after us */
}
