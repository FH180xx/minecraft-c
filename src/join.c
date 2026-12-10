#include "join.h"

#include "chat.h"
#include "chatfmt.h"
#include "entitytable.h"

#include "log.h"
#include "blocktable.h"
#include "crypto.h"
#include "http.h"
#include "mcproto.h"
#include "trace.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int g_pal_debug = 0;

/* Guards against a mis-parsed packet: a position outside the vanilla world
 * limits is never a real coordinate, and letting it through makes the renderer
 * draw garbage across the screen. */
static bool pos_sane(double x, double y, double z)
{
    return isfinite(x) && isfinite(y) && isfinite(z) && fabs(x) < 3.0e7 &&
           fabs(z) < 3.0e7 && y > -1024.0 && y < 8192.0;
}

/* ------------------------------------------------------- state -> block ----- */

/* The table in blocktable.c covers the 26.3 client's 35723 block states
 * (BlockDump.java from the player's own jar); keep a thin wrapper. */
static unsigned short state_to_block(int state_id)
{
    if (state_id < 0 || state_id >= MC_STATE_COUNT) {
        return BLK_STONE;
    }
    return MC_KIND_OF_STATE[state_id];
}

/* Converts the server's player position into this world's coordinates. */
bool join_world_pos(const JoinSession *js, const World *w, int center_cx, int center_cz,
                    double out[3])
{
    if (js->pos[1] == 0.0) {
        return false;
    }
    out[0] = js->pos[0] - (double)(center_cx * 16) + (double)(w->sx / 2);
    out[1] = js->pos[1] + 64.0; /* 1.18+ worlds start at y = -64 */
    out[2] = js->pos[2] - (double)(center_cz * 16) + (double)(w->sz / 2);
    return true;
}

/* ------------------------------------------------------------------ lock --- */

static void lock(JoinSession *js)
{
    EnterCriticalSection(&js->cs);
}

static void unlock(JoinSession *js)
{
    LeaveCriticalSection(&js->cs);
}

static void set_phase(JoinSession *js, int phase, const char *note)
{
    lock(js);
    js->phase = phase;
    unlock(js);
    mc_logf("join: %s%s%s", join_phase_text(phase), note != NULL ? " · " : "",
            note != NULL ? note : "");
    trace_add("[join] %s%s%s", join_phase_text(phase), note != NULL ? " · " : "",
              note != NULL ? note : "");
}

static void set_error(JoinSession *js, const char *msg)
{
    lock(js);
    js->phase = JOIN_FAILED;
    _snprintf(js->error, sizeof(js->error), "%s", msg != NULL ? msg : "未知错误");
    js->error[sizeof(js->error) - 1] = 0;
    unlock(js);
    mc_logf("join: failed: %s", msg);
    trace_add("[join] 失败：%s", msg != NULL ? msg : "?");
}

const char *join_phase_text(int phase)
{
    switch (phase) {
    case JOIN_IDLE:
        return "空闲";
    case JOIN_CONNECTING:
        return "连接中";
    case JOIN_LOGIN:
        return "登录中";
    case JOIN_CONFIG:
        return "配置中";
    case JOIN_PLAY:
        return "已进入游戏";
    case JOIN_DONE:
        return "完成";
    case JOIN_FAILED:
        return "失败";
    case JOIN_CANCELLED:
        return "已取消";
    default:
        return "?";
    }
}

void join_init(JoinSession *js)
{
    memset(js, 0, sizeof(*js));
    InitializeCriticalSection(&js->cs);
    js->inited = true;
    js->phase = JOIN_IDLE;
    js->game_mode = -1;
}

void join_free_chunks(JoinSession *js)
{
    int i;
    for (i = 0; i < JOIN_CHUNK_MAX; ++i) {
        if (js->chunk[i].blocks != NULL) {
            free(js->chunk[i].blocks);
            js->chunk[i].blocks = NULL;
        }
        js->chunk[i].sections = 0;
        js->chunk[i].cx = 0;
        js->chunk[i].cz = 0;
        js->chunk[i].rev = 0;
    }
    js->chunks_kept = 0;
    js->chunk_count = 0;
    js->block_count = 0;
    js->chunk_rev_seq = 0;
}

void join_shutdown(JoinSession *js)
{
    if (!js->inited) {
        return;
    }
    join_cancel(js);
    if (js->thread != NULL) {
        WaitForSingleObject(js->thread, 6000);
        CloseHandle(js->thread);
        js->thread = NULL;
    }
    join_free_chunks(js);
    DeleteCriticalSection(&js->cs);
    js->inited = false;
}

void join_cancel(JoinSession *js)
{
    if (!js->inited) {
        return;
    }
    InterlockedExchange(&js->cancel, 1);
}

void join_snapshot(JoinSession *js, JoinSnapshot *out)
{
    memset(out, 0, sizeof(*out));
    lock(js);
    out->phase = js->phase;
    out->chunk_count = js->chunk_count;
    out->block_count = js->block_count;
    out->keep_alives = js->keep_alives;
    out->ignored = js->ignored;
    memcpy(out->error, js->error, sizeof(out->error));
    memcpy(out->version, js->version, sizeof(out->version));
    memcpy(out->dimension, js->dimension, sizeof(out->dimension));
    memcpy(out->pos, js->pos, sizeof(out->pos));
    out->view_x = js->view_x;
    out->view_z = js->view_z;
    out->centre_dirty = js->centre_dirty;
    unlock(js);
}

/* Floats are big-endian too. */
static float mr_float(MrBuf *b)
{
    unsigned char raw[4];
    unsigned int v = 0;
    float f = 0.0f;
    int i;
    if (b->pos + 4 > b->len) {
        b->bad = true;
        return 0.0f;
    }
    memcpy(raw, b->data + b->pos, 4);
    b->pos += 4;
    for (i = 0; i < 4; ++i) {
        v = (v << 8) | raw[i];
    }
    memcpy(&f, &v, 4);
    return f;
}

/* Doubles travel as big-endian IEEE-754 on the wire. */
static double mr_double(MrBuf *b)
{
    unsigned char raw[8];
    unsigned long long v = 0;
    double d = 0.0;
    int i;
    if (!mr_skip(b, 0)) {
        return 0.0;
    }
    if (b->pos + 8 > b->len) {
        b->bad = true;
        return 0.0;
    }
    memcpy(raw, b->data + b->pos, 8);
    b->pos += 8;
    for (i = 0; i < 8; ++i) {
        v = (v << 8) | raw[i];
    }
    memcpy(&d, &v, 8);
    return d;
}

/* VarInt-prefixed byte array (public key, verify token, ...). */
static bool mr_bytes(MrBuf *b, unsigned char *out, size_t cap, size_t *out_len)
{
    int len = mr_varint(b);
    const unsigned char *p;
    if (len < 0 || (size_t)len > cap) {
        b->bad = true;
        return false;
    }
    if (!mr_skip(b, 0)) {
        return false;
    }
    p = b->data + b->pos;
    if (b->pos + (size_t)len > b->len) {
        b->bad = true;
        return false;
    }
    if (len > 0) {
        memcpy(out, p, (size_t)len);
    }
    b->pos += (size_t)len;
    *out_len = (size_t)len;
    return true;
}

/* ------------------------------------------------------- network NBT text ---
 *
 * Since 1.20.2 chat components travel as *unnamed* NBT: the tag type comes
 * first and compound children carry their own names. Disconnect reasons use
 * this, so a kick message can be shown instead of a binary blob. */
static bool nbt_skip_payload(MrBuf *b, int type, int depth);

static bool nbt_str(MrBuf *b, char *out, size_t cap)
{
    int len = mr_ushort(b);
    const unsigned char *p;
    if (b->bad || len < 0) {
        return false;
    }
    p = b->data + b->pos;
    if (b->pos + (size_t)len > b->len) {
        b->bad = true;
        return false;
    }
    if (cap > 0) {
        size_t n = (size_t)len < cap - 1 ? (size_t)len : cap - 1;
        memcpy(out, p, n);
        out[n] = 0;
    }
    b->pos += (size_t)len;
    return true;
}

static void nbt_collect(MrBuf *b, int type, int depth, char *out, size_t cap, size_t *used)
{
    if (depth > 8 || b->bad) {
        return;
    }
    if (type == 0x08) { /* TAG_String: a bare component */
        char value[256];
        if (nbt_str(b, value, sizeof(value))) {
            size_t n = strlen(value);
            if (*used + n + 1 < cap) {
                memcpy(out + *used, value, n);
                *used += n;
                out[*used] = 0;
            }
        }
        return;
    }
    if (type == 0x09) { /* TAG_List: array of components */
        int elem = mr_byte(b);
        int count = mr_int(b);
        int i;
        if (count < 0 || count > 512) {
            return;
        }
        for (i = 0; i < count && !b->bad; ++i) {
            nbt_collect(b, elem, depth + 1, out, cap, used);
        }
        return;
    }
    if (type == 0x0A) { /* TAG_Compound */
        char name[128];
        while (!b->bad) {
            int child = mr_byte(b);
            if (b->bad || child == 0) {
                return;
            }
            if (!nbt_str(b, name, sizeof(name))) {
                return;
            }
            if (child == 0x0A || child == 0x09) {
                nbt_collect(b, child, depth + 1, out, cap, used);
            } else if (child == 0x08) {
                char value[256];
                if (!nbt_str(b, value, sizeof(value))) {
                    return;
                }
                if (_stricmp(name, "text") == 0 || _stricmp(name, "translate") == 0) {
                    size_t n = strlen(value);
                    if (*used + n + 1 < cap) {
                        memcpy(out + *used, value, n);
                        *used += n;
                        out[*used] = 0;
                    }
                }
            } else if (!nbt_skip_payload(b, child, depth + 1)) {
                return;
            }
        }
    }
}

/* Renders a network-NBT chat component as plain text. */
static void nbt_text(const unsigned char *data, size_t len, char *out, size_t cap)
{
    MrBuf b;
    int type;
    size_t used = 0;

    if (cap == 0) {
        return;
    }
    out[0] = 0;
    mr_init(&b, data, len);
    type = mr_byte(&b);
    nbt_collect(&b, type, 0, out, cap, &used);
}

/* --------------------------------------------------- registry + inventory ---
 *
 * The configuration state sends the whole registry as one NBT compound. The
 * client only needs the item registry: it maps the numeric ids in item stacks
 * to names ("minecraft:stone"), which the item DB then turns into an icon.
 *
 * Window 0 is the player inventory (46 slots: 0..4 craft, 5..8 armour,
 * 9..35 main, 36..44 hotbar, 45 offhand). Slot payloads are
 *   VarInt count, [VarInt itemId, VarInt added, VarInt removed, components...]
 * and a stack with components cannot be skipped without a full component
 * registry, so parsing stops there and the UI says so.
 */

static void registry_parse_items(MrBuf *b, JoinSession *js)
{
    int elem = mr_byte(b);
    int count = mr_int(b);
    int i;
    if (elem != 0x0A || count < 0 || count > 4096) {
        return;
    }
    for (i = 0; i < count && !b->bad; ++i) {
        int id = -1;
        char name[48];
        name[0] = 0;
        while (!b->bad) {
            int t = mr_byte(b);
            char key[64];
            if (t == 0 || b->bad) {
                break;
            }
            if (!nbt_str(b, key, sizeof(key))) {
                break;
            }
            if (t == 0x08 && strcmp(key, "name") == 0) {
                nbt_str(b, name, sizeof(name));
            } else if (t == 0x03 && strcmp(key, "id") == 0) {
                id = mr_int(b);
            } else if (!nbt_skip_payload(b, t, 1)) {
                break;
            }
        }
        if (id >= 0 && id < 2048 && name[0] != 0) {
            _snprintf(js->item_names[id], sizeof(js->item_names[id]), "%s", name);
            if (id + 1 > js->item_name_count) {
                js->item_name_count = id + 1;
            }
        }
    }
}

static void registry_parse_root(JoinSession *js, const unsigned char *data, size_t len)
{
    MrBuf b;
    int root;
    mr_init(&b, data, len);
    root = mr_byte(&b);
    if (root != 0x0A) {
        return;
    }
    while (!b.bad) {
        int t = mr_byte(&b);
        char key[128];
        if (t == 0 || b.bad) {
            break;
        }
        if (!nbt_str(&b, key, sizeof(key))) {
            break;
        }
        if (t == 0x0A) {
            /* registry entry: { type: "minecraft:item", value: [ ... ] } */
            while (!b.bad) {
                int ct = mr_byte(&b);
                char ck[64];
                if (ct == 0 || b.bad) {
                    break;
                }
                if (!nbt_str(&b, ck, sizeof(ck))) {
                    break;
                }
                if (ct == 0x09 && strcmp(ck, "value") == 0) {
                    if (strcmp(key, "minecraft:item") == 0) {
                        registry_parse_items(&b, js);
                    } else if (!nbt_skip_payload(&b, 0x09, 1)) {
                        break;
                    }
                } else if (!nbt_skip_payload(&b, ct, 1)) {
                    break;
                }
            }
        } else if (!nbt_skip_payload(&b, t, 1)) {
            break;
        }
    }
    mc_logf("join: item registry %d entries", js->item_name_count);
}

static bool read_slot(MrBuf *b, JoinInvSlot *out, bool *components)
{
    int count = mr_varint(b);
    out->id = 0;
    out->count = 0;
    if (b->bad || count <= 0) {
        return true;
    }
    out->count = count;
    out->id = mr_varint(b);
    {
        int added = mr_varint(b);
        int removed = mr_varint(b);
        if (b->bad) {
            return false;
        }
        if (added > 0 || removed > 0) {
            *components = true;
            return false;
        }
    }
    return true;
}

static void read_window_items(JoinSession *js, MrBuf *b)
{
    int win = mr_varint(b);
    int state = mr_varint(b);
    int count = mr_varint(b);
    JoinInvSlot tmp[46];
    int got = 0;
    bool partial = false;
    JoinInvSlot cur;
    bool have_cur = false;
    int i;

    memset(tmp, 0, sizeof(tmp));
    memset(&cur, 0, sizeof(cur));
    if (win != 0 || b->bad) {
        return;
    }
    if (count < 0 || count > 128) {
        return;
    }
    for (i = 0; i < count && i < 46; ++i) {
        if (!read_slot(b, &tmp[i], &partial)) {
            partial = true;
            break;
        }
        got = i + 1;
    }
    if (!partial) {
        bool comp = false;
        have_cur = read_slot(b, &cur, &comp);
    }
    lock(js);
    for (i = 0; i < 46; ++i) {
        js->inv_slots[i] = i < got ? tmp[i] : (JoinInvSlot){0, 0};
    }
    js->inv_slot_count = count;
    js->inv_state = state;
    js->inv_valid = true;
    js->inv_partial = partial;
    js->inv_rev++;
    if (have_cur) {
        js->cursor = cur;
        js->cursor_valid = true;
    }
    unlock(js);
    mc_logf("join: window 0 items: %d/%d slots, state %d%s", got, count, state,
            partial ? " (partial: item components)" : "");
    if (partial) {
        mc_logf("join: window items partial (%d/%d slots, item components present)", got, count);
    }
}

static void read_set_slot(JoinSession *js, MrBuf *b)
{
    int win = mr_varint(b);
    int state = mr_varint(b);
    int slot = mr_short(b);
    JoinInvSlot st;
    bool comp = false;
    if (win != 0 || b->bad) {
        return;
    }
    if (!read_slot(b, &st, &comp)) {
        return;
    }
    if (slot < 0 || slot >= 46) {
        return;
    }
    lock(js);
    js->inv_slots[slot] = st;
    js->inv_state = state;
    js->inv_valid = true;
    js->inv_rev++;
    unlock(js);
}

static int player_inv_window_slot(int id)
{
    if (id >= 0 && id <= 8) {
        return 36 + id; /* hotbar */
    }
    if (id >= 9 && id <= 35) {
        return id; /* main */
    }
    if (id >= 36 && id <= 39) {
        return 5 + (id - 36); /* armour */
    }
    if (id == 40) {
        return 45; /* offhand */
    }
    return -1;
}

static void read_set_player_inventory(JoinSession *js, MrBuf *b)
{
    int id = mr_varint(b);
    JoinInvSlot st;
    bool comp = false;
    int slot = player_inv_window_slot(id);
    if (b->bad || slot < 0) {
        return;
    }
    if (!read_slot(b, &st, &comp)) {
        return;
    }
    lock(js);
    js->inv_slots[slot] = st;
    js->inv_valid = true;
    js->inv_rev++;
    unlock(js);
}

static void read_cursor_item(JoinSession *js, MrBuf *b)
{
    JoinInvSlot st;
    bool comp = false;
    if (!read_slot(b, &st, &comp)) {
        return;
    }
    lock(js);
    js->cursor = st;
    js->cursor_valid = true;
    unlock(js);
}

int join_inventory(JoinSession *js, JoinInvSlot *out, int cap, JoinInvSlot *cursor, bool *valid,
                   bool *partial)
{
    int n = 0;
    int i;
    lock(js);
    if (out != NULL && cap > 0) {
        n = cap < 46 ? cap : 46;
        for (i = 0; i < n; ++i) {
            out[i] = js->inv_slots[i];
        }
    }
    if (cursor != NULL) {
        *cursor = js->cursor;
    }
    if (valid != NULL) {
        *valid = js->inv_valid;
    }
    if (partial != NULL) {
        *partial = js->inv_partial;
    }
    unlock(js);
    return n;
}

unsigned join_inventory_rev(JoinSession *js)
{
    unsigned rev;
    lock(js);
    rev = js->inv_rev;
    unlock(js);
    return rev;
}

int join_game_mode(JoinSession *js)
{
    int mode;
    lock(js);
    mode = js->game_mode;
    unlock(js);
    return mode;
}

unsigned join_game_mode_rev(JoinSession *js)
{
    unsigned rev;
    lock(js);
    rev = js->game_mode_rev;
    unlock(js);
    return rev;
}

void join_status(JoinSession *js, JoinStatus *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    lock(js);
    out->health = js->health;
    out->food = js->food;
    out->saturation = js->saturation;
    out->xp_progress = js->xp_progress;
    out->xp_level = js->xp_level;
    out->xp_total = js->xp_total;
    out->valid = js->status_valid;
    unlock(js);
}

void join_inventory_click(JoinSession *js, int slot, int button, int mode)
{
    lock(js);
    if (js->click_pending < (int)(sizeof(js->click_out) / sizeof(js->click_out[0]))) {
        js->click_out[js->click_pending].slot = slot;
        js->click_out[js->click_pending].button = button;
        js->click_out[js->click_pending].mode = mode;
        js->click_pending++;
    }
    unlock(js);
}

const char *join_item_name(JoinSession *js, int item_id)
{
    if (item_id < 0 || item_id >= 2048 || js->item_names[item_id][0] == 0) {
        return "";
    }
    return js->item_names[item_id];
}

void join_inventory_demo(JoinSession *js)
{
    static const char *names[] = {"",          "minecraft:stone",     "minecraft:iron_sword",
                                  "minecraft:apple", "minecraft:diamond", "minecraft:oak_planks",
                                  "minecraft:bread", "minecraft:coal"};
    int i;
    lock(js);
    for (i = 1; i < (int)(sizeof(names) / sizeof(names[0])); ++i) {
        _snprintf(js->item_names[i], sizeof(js->item_names[i]), "%s", names[i]);
    }
    js->item_name_count = (int)(sizeof(names) / sizeof(names[0]));
    memset(js->inv_slots, 0, sizeof(js->inv_slots));
    js->inv_slots[9] = (JoinInvSlot){5, 32};
    js->inv_slots[10] = (JoinInvSlot){6, 5};
    js->inv_slots[11] = (JoinInvSlot){7, 12};
    js->inv_slots[36] = (JoinInvSlot){1, 64};
    js->inv_slots[37] = (JoinInvSlot){2, 1};
    js->inv_slots[38] = (JoinInvSlot){4, 1};
    js->inv_slots[5] = (JoinInvSlot){2, 1};
    js->inv_slots[45] = (JoinInvSlot){3, 16};
    js->cursor = (JoinInvSlot){1, 3};
    js->cursor_valid = true;
    js->inv_state = 1;
    js->inv_valid = true;
    js->inv_partial = false;
    unlock(js);
}

/* ------------------------------------------------------------- NBT skip ---- */

/* Skips one NBT value, returning false on anything malformed. */
static bool nbt_skip(MrBuf *b, int depth);

static bool nbt_skip_payload(MrBuf *b, int type, int depth)
{
    int i;
    if (depth > 24) {
        return false;
    }
    switch (type) {
    case 0: /* end */
        return true;
    case 1: /* byte */
        return mr_skip(b, 1);
    case 2: /* short */
        return mr_skip(b, 2);
    case 3: /* int */
        return mr_skip(b, 4);
    case 4: /* long */
        return mr_skip(b, 8);
    case 5: /* float */
        return mr_skip(b, 4);
    case 6: /* double */
        return mr_skip(b, 8);
    case 7: { /* byte array */
        int n = mr_int(b);
        return n >= 0 && mr_skip(b, (size_t)n);
    }
    case 8: { /* string */
        int n = mr_ushort(b);
        return n >= 0 && mr_skip(b, (size_t)n);
    }
    case 9: { /* list */
        int elem = mr_byte(b);
        int n = mr_int(b);
        if (n < 0 || n > 100000) {
            return false;
        }
        for (i = 0; i < n; ++i) {
            if (!nbt_skip_payload(b, elem, depth + 1)) {
                return false;
            }
        }
        return true;
    }
    case 10: { /* compound */
        while (1) {
            int t = mr_byte(b);
            unsigned short nlen;
            if (b->bad || t == 0) {
                return !b->bad;
            }
            nlen = (unsigned short)mr_ushort(b);
            if (b->bad || !mr_skip(b, nlen)) {
                return false;
            }
            if (!nbt_skip_payload(b, t, depth + 1)) {
                return false;
            }
        }
    }
    case 11: { /* int array */
        int n = mr_int(b);
        return n >= 0 && mr_skip(b, (size_t)n * 4);
    }
    case 12: { /* long array */
        int n = mr_int(b);
        return n >= 0 && mr_skip(b, (size_t)n * 8);
    }
    default:
        return false;
    }
}

static bool nbt_skip(MrBuf *b, int depth)
{
    int type = mr_byte(b);
    return nbt_skip_payload(b, type, depth);
}

/* ------------------------------------------------------- chunk decoding ---- */

static unsigned long long bits_val(const unsigned char *p, int n)
{
    unsigned long long v = 0;
    int i;
    /* palette indices are packed little-endian: the first entry is the low
     * bits of the first long */
    for (i = n - 1; i >= 0; --i) {
        v = (v << 8) | p[i];
    }
    return v;
}

/* Reads one palette container (block states or biomes) and fills 4096 entries.
 * When follow_states is true the entries are mapped onto renderer blocks. */
static bool read_palette(MrBuf *b, unsigned short *out, int entries, bool follow_states, int *unknown)
{
    int bits = mr_byte(b);
    int i;
    if (b->bad) {
        return false;
    }
    if (bits == 0) {
        int state = mr_varint(b);
        if (follow_states && getenv("MC_DEBUG_PALETTE") != NULL && g_pal_debug < 4) {
            g_pal_debug++;
            mc_logf("join: palette bits=0 state=%d -> blk=%d", state, (int)state_to_block(state));
        }
        for (i = 0; i < entries; ++i) {
            out[i] = follow_states ? (unsigned short)state_to_block(state) : (unsigned short)0;
        }
        return !b->bad;
    }
    if (bits < 1 || bits > 32) {
        return false;
    }
    {
        int palette_len = bits > 8 ? -1 : 1 << bits;
        int *palette;
        int n;
        long long per_long = 64 / bits;
        long long needed;
        const unsigned char *raw;
        size_t raw_bytes;
        if (bits <= 8) {
            /* palette length is sent explicitly for indirect palettes */
            palette_len = mr_varint(b);
        }
        if (bits > 8) {
            palette_len = 0; /* meaningless for direct palettes */
        }
        if (b->bad) {
            return false;
        }
        n = palette_len > 0 ? palette_len : 0;
        palette = (int *)malloc(sizeof(int) * (size_t)(n > 0 ? n : 1));
        if (palette == NULL) {
            return false;
        }
        for (i = 0; i < n; ++i) {
            palette[i] = mr_varint(b);
            if (b->bad) {
                free(palette);
                return false;
            }
        }
        if (follow_states && getenv("MC_DEBUG_PALETTE") != NULL && g_pal_debug < 4) {
            g_pal_debug++;
            mc_logf("join: palette bits=%d n=%d p0=%d p1=%d p2=%d p3=%d", bits, n,
                    n > 0 ? palette[0] : -1, n > 1 ? palette[1] : -1,
                    n > 2 ? palette[2] : -1, n > 3 ? palette[3] : -1);
        }
                needed = (entries + per_long - 1) / per_long;
        raw_bytes = (size_t)needed * 8;
        if (!mr_skip(b, 0)) {
            free(palette);
            return false;
        }
        raw = (unsigned char *)b->data + b->pos;
        if (b->pos + raw_bytes > b->len) {
            free(palette);
            b->bad = true;
            return false;
        }
        b->pos += raw_bytes;
        for (i = 0; i < entries; ++i) {
            /* Minecraft's BitStorage puts 64/bits values in every long and
             * never lets a value straddle two longs. Reading it as one
             * contiguous bit stream is only equal for 4 bits - for 5, 6, ... it
             * scrambles the whole section. */
            long long li = (long long)i / per_long;
            int off = (int)(((long long)i % per_long) * bits);
            int idx;
            unsigned long long v = 0;
            int b2;
            for (b2 = 0; b2 < 8; ++b2) {
                v = (v << 8) | raw[(size_t)li * 8 + (size_t)b2];
            }
            idx = (int)((v >> off) & ((1ULL << bits) - 1ULL));
            {
                int state;
                if (n > 0) {
                    state = idx < n ? palette[idx] : palette[0];
                } else {
                    state = idx;
                }
                out[i] = follow_states ? (unsigned short)state_to_block(state) : (unsigned short)0;
                if (follow_states && unknown != NULL && state >= MC_STATE_COUNT) {
                    (*unknown)++;
                }
            }
        }
        free(palette);
        return true;
    }
}

/* Parses the section blob: block_count + palette container + biome palette per
 * section, until the blob is exhausted. Returns true only when it consumed the
 * whole blob and at least one section decoded, which is what makes layout
 * detection reliable. */
static int g_declared_blocks = 0;
static int g_section_warn = 0;

static bool parse_sections(const unsigned char *data, size_t len, unsigned short *blocks, int max_sections,
                           bool has_fluid_count, int *out_parsed, int *out_placed, int *out_unknown)
{
    MrBuf sec;
    int i;
    int parsed = 0;
    int placed = 0;
    int unknown = 0;

    mr_init(&sec, data, len);
    for (i = 0; i < max_sections && !sec.bad; ++i) {
        unsigned short *dst;
        if (mr_left(&sec) < 3) {
            break;
        }
        {
            int declared = mr_ushort(&sec);
            if (declared > 4096) {
                return false; /* misaligned header: do not trust this chunk */
            }
            if (has_fluid_count) {
                int fluid = mr_ushort(&sec);
                if (fluid > 4096) {
                    return false;
                }
            }
            dst = blocks + (size_t)i * 4096;
            if (!read_palette(&sec, dst, 4096, true, &unknown)) {
                return false;
            }
            {
                /* biomes are 4x4x4 = 64 entries per section (1.21.5+) */
                unsigned short biome_dummy[64];
                if (!read_palette(&sec, biome_dummy, 64, false, NULL)) {
                    return false;
                }
            }
            {
                int k;
                int nonair = 0;
                for (k = 0; k < 4096; ++k) {
                    if (dst[k] != BLK_AIR) {
                        nonair++;
                    }
                }
                /* 1.21.5+ only writes the sections that carry data and stops at
                 * the end of the blob, so the declared block_count is not a
                 * reliable cross-check (prismarine-chunk disagrees with it as
                 * well). Keep the numbers only for the verbose log. */
                if (g_section_warn < 4) {
                    g_section_warn++;
                    mc_logf("join: section %d blocks %d (declared %d)", i, nonair, declared);
                }
                placed += nonair;
            }
        }
        parsed++;
    }
    if (sec.bad || parsed == 0 || mr_left(&sec) != 0) {
        return false;
    }
    *out_parsed = parsed;
    *out_placed = placed;
    *out_unknown = unknown;
    return true;
}

/* Skips the heightmaps in the two layouts seen in the wild:
 *   A) 1.20.x      : one network-NBT compound
 *   B) 1.21.5+     : VarInt count of (VarInt type, VarInt long count, longs) */
static bool skip_heightmaps(MrBuf *b, int layout)
{
    if (layout == 0) {
        return nbt_skip(b, 0);
    }
    {
        int count = mr_varint(b);
        int i;
        if (b->bad || count < 0 || count > 32) {
            return false;
        }
        for (i = 0; i < count; ++i) {
            int type = mr_varint(b);
            int longs = mr_varint(b);
            if (b->bad || type < 0 || longs < 0 || longs > 4096) {
                return false;
            }
            if (!mr_skip(b, (size_t)longs * 8)) {
                return false;
            }
        }
        return true;
    }
}

/* Tries to read a chunk data packet. Returns true when the payload parsed. */
static bool read_chunk(JoinSession *js, const unsigned char *data, size_t len)
{
    MrBuf b;
    int cx;
    int cz;
    int layout;
    int sections = 0;
    int placed = 0;
    int unknown = 0;
    unsigned short *blocks = NULL;
    int chunk_index;
    int i;

    mr_init(&b, data, len);
    cx = mr_int(&b);
    cz = mr_int(&b);
    if (b.bad || cx < -3000000 || cx > 3000000 || cz < -3000000 || cz > 3000000) {
        return false;
    }

    for (layout = 0; layout < 2; ++layout) {
        MrBuf probe;
        int data_len;
        unsigned short *trial;
        int parsed = 0;
        int got_placed = 0;
        int got_unknown = 0;

        probe.data = b.data;
        probe.len = b.len;
        probe.pos = b.pos;
        probe.bad = false;
        if (!skip_heightmaps(&probe, layout)) {
            continue;
        }
        data_len = mr_varint(&probe);
        if (probe.bad || data_len <= 0 || (size_t)data_len > mr_left(&probe)) {
            continue;
        }
        trial = (unsigned short *)calloc((size_t)JOIN_SECTIONS * 4096, sizeof(unsigned short));
        if (trial == NULL) {
            continue;
        }
        if (!parse_sections(probe.data + probe.pos, (size_t)data_len, trial, JOIN_SECTIONS,
                            js->protocol >= 777, &parsed, &got_placed, &got_unknown)) {
            free(trial);
            continue;
        }
        /* Keep only the sections that were actually decoded. A 1-section test
         * chunk used to pin a full 24-section (196 KB) allocation. */
        if (parsed > 0 && parsed < JOIN_SECTIONS) {
            unsigned short *small = (unsigned short *)realloc(
                trial, (size_t)parsed * 4096 * sizeof(unsigned short));
            if (small != NULL) {
                trial = small;
            }
        }
        blocks = trial;
        sections = parsed;
        placed = got_placed;
        unknown = got_unknown;
        if (layout == 1) {
            trace_add("[join] 区块布局 B（1.21.5+ 高度图映射）");
        }
        break;
    }

    if (blocks == NULL) {
        return false;
    }

    lock(js);
    chunk_index = -1;
    for (i = 0; i < js->chunks_kept; ++i) {
        if (js->chunk[i].cx == cx && js->chunk[i].cz == cz) {
            chunk_index = i;
            break;
        }
    }
    if (chunk_index < 0 && js->chunks_kept < JOIN_CHUNK_MAX) {
        chunk_index = js->chunks_kept++;
        js->chunk[chunk_index].cx = cx;
        js->chunk[chunk_index].cz = cz;
        js->chunk[chunk_index].blocks = NULL;
        js->chunk[chunk_index].rev = 0;
    } else if (chunk_index < 0) {
        /* Cache full: evict the chunk farthest from where the player is, not
         * the oldest one and never "ignore the packet". Ignoring new chunks was
         * why the terrain at the spawn point followed the player around. */
        int fx;
        int fz;
        int best = 0;
        int best_score = -1;
        if (js->my_valid) {
            fx = (int)floor(js->my_x / 16.0);
            fz = (int)floor(js->my_z / 16.0);
        } else if (js->pos[1] != 0.0) {
            /* Before the first movement packet the server's spawn position is
             * the only reliable "where the player is" hint. */
            fx = (int)floor(js->pos[0] / 16.0);
            fz = (int)floor(js->pos[2] / 16.0);
        } else {
            fx = js->view_x;
            fz = js->view_z;
        }
        for (i = 0; i < js->chunks_kept; ++i) {
            int score = abs(js->chunk[i].cx - fx) + abs(js->chunk[i].cz - fz);
            if (score > best_score) {
                best_score = score;
                best = i;
            }
        }
        chunk_index = best;
        if (js->chunk_count % 64 == 0) {
            mc_logf("join: 区块缓存已满，淘汰 %d,%d（距玩家 %d）", js->chunk[best].cx,
                    js->chunk[best].cz, best_score);
        }
        js->chunk[chunk_index].cx = cx;
        js->chunk[chunk_index].cz = cz;
        js->chunk[chunk_index].rev = 0;
    }
    if (chunk_index >= 0) {
        free(js->chunk[chunk_index].blocks);
        js->chunk[chunk_index].blocks = blocks;
        js->chunk[chunk_index].sections = sections;
        js->chunk[chunk_index].used = sections;
        js->chunk[chunk_index].rev = ++js->chunk_rev_seq;
        blocks = NULL;
        js->chunk_count++;
        js->block_count += placed;
    }
    unlock(js);
    free(blocks);
    trace_add("[join] 区块 %d,%d · %d 段 · %d 方块%s", cx, cz, sections, placed,
              unknown > 0 ? "（含未知状态 id）" : "");
    return true;
}

/* Structural test for a chunk data packet: coords, some heightmaps, then a
 * length-prefixed section blob that has to parse. */
static bool looks_like_chunk(const unsigned char *data, size_t len)
{
    MrBuf probe;
    int cx;
    int cz;
    int layout;

    if (len < 16) {
        return false;
    }
    mr_init(&probe, data, len);
    cx = mr_int(&probe);
    cz = mr_int(&probe);
    if (probe.bad || cx < -3000000 || cx > 3000000 || cz < -3000000 || cz > 3000000) {
        return false;
    }
    for (layout = 0; layout < 2; ++layout) {
        MrBuf p;
        int data_len;
        p.data = probe.data;
        p.len = probe.len;
        p.pos = probe.pos;
        p.bad = false;
        if (!skip_heightmaps(&p, layout)) {
            continue;
        }
        data_len = mr_varint(&p);
        if (p.bad || data_len <= 0 || (size_t)data_len > mr_left(&p)) {
            continue;
        }
        /* The blob starts with block count (+ fluid count in 26.3), then a
         * palette bits byte. Accept either header length. */
        if (data_len >= 9 &&
            ((p.data[p.pos + 2] >= 1 && p.data[p.pos + 2] <= 32) ||
             (p.data[p.pos + 4] >= 1 && p.data[p.pos + 4] <= 32))) {
            return true;
        }
    }
    return false;
}


/* ------------------------------------------------------- other players ------ */

int join_entities(JoinSession *js, JoinEntity *out, int cap)
{
    int i;
    int n = 0;
    lock(js);
    /* Players first: the shell only draws a handful of entities and a busy
     * lobby also tracks items, mobs and armour stands. A player without a name
     * yet is still returned - it is a body, the name tag simply stays hidden. */
    for (i = 0; i < js->ent_count && n < cap; ++i) {
        const JoinEntity *e = &js->ent[i];
        if (!e->alive) {
            continue;
        }
        if (e->type != 149 && e->name[0] == 0) {
            continue;
        }
        out[n++] = *e;
    }
    for (i = 0; i < js->ent_count && n < cap; ++i) {
        const JoinEntity *e = &js->ent[i];
        if (!e->alive) {
            continue;
        }
        if (e->type != 149 && e->name[0] == 0) {
            out[n++] = *e;
        }
    }
    unlock(js);
    return n;
}

int join_entity_total(JoinSession *js)
{
    int n;
    lock(js);
    n = js->ent_count;
    unlock(js);
    return n;
}

bool join_has_chunks_around(JoinSession *js, int cx, int cz)
{
    int i;
    bool found = false;
    lock(js);
    for (i = 0; i < js->chunks_kept; ++i) {
        if (js->chunk[i].blocks == NULL) {
            continue;
        }
        if (abs(js->chunk[i].cx - cx) <= 4 && abs(js->chunk[i].cz - cz) <= 4) {
            found = true;
            break;
        }
    }
    unlock(js);
    return found;
}

static void chat_in_push(JoinSession *js, const char *text, const char *click)
{
    if (text == NULL || text[0] == 0) {
        return;
    }
    lock(js);
    if (js->chat_in_count >= (int)(sizeof(js->chat_in) / sizeof(js->chat_in[0]))) {
        memmove(js->chat_in[0], js->chat_in[1], sizeof(js->chat_in) - sizeof(js->chat_in[0]));
        memmove(js->chat_in_click[0], js->chat_in_click[1],
                sizeof(js->chat_in_click) - sizeof(js->chat_in_click[0]));
        js->chat_in_count--;
    }
    _snprintf(js->chat_in[js->chat_in_count], sizeof(js->chat_in[0]), "%s", text);
    js->chat_in[js->chat_in_count][sizeof(js->chat_in[0]) - 1] = 0;
    if (click != NULL) {
        _snprintf(js->chat_in_click[js->chat_in_count], sizeof(js->chat_in_click[0]), "%s", click);
    } else {
        js->chat_in_click[js->chat_in_count][0] = 0;
    }
    js->chat_in_click[js->chat_in_count][sizeof(js->chat_in_click[0]) - 1] = 0;
    js->chat_in_count++;
    unlock(js);
}

int join_take_chat(JoinSession *js, char out[][512], int cap)
{
    return join_take_chat_link(js, out, NULL, cap);
}

int join_take_chat_link(JoinSession *js, char out[][512], char links[][256], int cap)
{
    int n = 0;
    int i;
    if (out == NULL || cap <= 0) {
        return 0;
    }
    lock(js);
    for (i = 0; i < js->chat_in_count && n < cap; ++i) {
        _snprintf(out[n], 512, "%s", js->chat_in[i]);
        out[n][511] = 0;
        if (links != NULL) {
            _snprintf(links[n], 256, "%s", js->chat_in_click[i]);
            links[n][255] = 0;
        }
        n++;
    }
    js->chat_in_count = 0;
    unlock(js);
    return n;
}

int join_player_names(JoinSession *js, char out[][32], int cap)
{
    int n = 0;
    int i;
    if (out == NULL || cap <= 0) {
        return 0;
    }
    lock(js);
    for (i = 0; i < js->pname_count && n < cap; ++i) {
        if (js->pname[i][0] == 0) {
            continue;
        }
        _snprintf(out[n], 32, "%s", js->pname[i]);
        out[n][31] = 0;
        n++;
    }
    unlock(js);
    return n;
}

bool join_take_teleport(JoinSession *js, double pos[3], float *yaw, float *pitch)
{
    bool got;
    lock(js);
    got = js->teleport_pending;
    if (got) {
        pos[0] = js->teleport_pos[0];
        pos[1] = js->teleport_pos[1];
        pos[2] = js->teleport_pos[2];
        if (yaw != NULL) {
            *yaw = js->teleport_yaw;
        }
        if (pitch != NULL) {
            *pitch = js->teleport_pitch;
        }
        js->teleport_pending = false;
    }
    unlock(js);
    return got;
}



void join_send_chat(JoinSession *js, const char *text)
{
    lock(js);
    if (js->chat_pending < 2 && text != NULL && text[0] != 0) {
        _snprintf(js->chat_out[js->chat_pending], sizeof(js->chat_out[0]), "%s", text);
        js->chat_pending++;
    }
    unlock(js);
}

void join_set_movement(JoinSession *js, double x, double y, double z, float yaw, float pitch,
                       bool on_ground)
{
    lock(js);
    js->my_x = x;
    js->my_y = y;
    js->my_z = z;
    js->my_yaw = yaw;
    js->my_pitch = pitch;
    js->my_on_ground = on_ground;
    js->my_valid = true;
    unlock(js);
}

void join_set_center(JoinSession *js, int cx, int cz)
{
    lock(js);
    js->centre_cx = cx;
    js->centre_cz = cz;
    unlock(js);
}

void join_mark_loaded(JoinSession *js)
{
    if (js != NULL) {
        InterlockedExchange(&js->loaded_pending, 1);
    }
}

static const char *pname_lookup(JoinSession *js, const char *uuid)
{
    int i;
    for (i = 0; i < js->pname_count; ++i) {
        if (strcmp(js->pname_uuid[i], uuid) == 0) {
            return js->pname[i];
        }
    }
    return NULL;
}

static void pname_store(JoinSession *js, const char *uuid, const char *name)
{
    int i;
    if (uuid[0] == 0 || name[0] == 0) {
        return;
    }
    for (i = 0; i < js->pname_count; ++i) {
        if (strcmp(js->pname_uuid[i], uuid) == 0) {
            _snprintf(js->pname[i], sizeof(js->pname[i]), "%s", name);
            return;
        }
    }
    if (js->pname_count >= (int)(sizeof(js->pname) / sizeof(js->pname[0]))) {
        return;
    }
    _snprintf(js->pname_uuid[js->pname_count], sizeof(js->pname_uuid[0]), "%s", uuid);
    _snprintf(js->pname[js->pname_count], sizeof(js->pname[0]), "%s", name);
    js->pname_count++;
    /* if the entity already exists (spawn came first) name it now */
    for (i = 0; i < js->ent_count; ++i) {
        if (strcmp(js->ent[i].uuid, uuid) == 0) {
            _snprintf(js->ent[i].name, sizeof(js->ent[i].name), "%s", name);
            /* A UUID that appears in Player Info is a player, whatever its
             * numeric entity type is for this protocol version. The generated
             * type table is not reliable across versions (26.3 added entity
             * types, shifting the ids), so the UUID is the stable signal. */
            js->ent[i].type = 149;
        }
    }
}

static void mr_uuid_text(MrBuf *b, char *out, size_t cap);

static void pname_remove(JoinSession *js, const char *uuid)
{
    int i;
    for (i = 0; i < js->pname_count; ++i) {
        if (strcmp(js->pname_uuid[i], uuid) == 0) {
            int k;
            for (k = i; k + 1 < js->pname_count; ++k) {
                _snprintf(js->pname_uuid[k], sizeof(js->pname_uuid[k]), "%s",
                          js->pname_uuid[k + 1]);
                _snprintf(js->pname[k], sizeof(js->pname[k]), "%s", js->pname[k + 1]);
            }
            js->pname_count--;
            js->pname[js->pname_count][0] = 0;
            js->pname_uuid[js->pname_count][0] = 0;
            return;
        }
    }
}

static void read_player_remove(JoinSession *js, MrBuf *b)
{
    int count = mr_varint(b);
    int i;
    if (b->bad || count < 0 || count > 512) {
        return;
    }
    for (i = 0; i < count && !b->bad; ++i) {
        char uuid[40];
        mr_uuid_text(b, uuid, sizeof(uuid));
        if (!b->bad) {
            lock(js);
            pname_remove(js, uuid);
            unlock(js);
        }
    }
}


static JoinEntity *ent_find(JoinSession *js, int id)
{
    int i;
    for (i = 0; i < js->ent_count; ++i) {
        if (js->ent[i].id == id) {
            return &js->ent[i];
        }
    }
    return NULL;
}

static JoinEntity *ent_upsert(JoinSession *js, int id)
{
    JoinEntity *e = ent_find(js, id);
    int i;
    int slot = -1;
    if (e != NULL) {
        return e;
    }
    /* Recycle the slot of an entity the server already destroyed. Without this
     * the table only ever grows: a Paper lobby sends far more than
     * JOIN_ENT_MAX spawns (items, arrows, armour stands...) and once it is full
     * every later player is silently dropped. */
    for (i = 0; i < js->ent_count; ++i) {
        if (!js->ent[i].alive) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        if (js->ent_count < (int)(sizeof(js->ent) / sizeof(js->ent[0]))) {
            slot = js->ent_count++;
        } else {
            /* Last resort: evict a non-player that has been idle the longest.
             * Players (named through Player Info) are kept while any mob is
             * evictable - an idle player is exactly who we must keep drawing. */
            int oldest = -1;
            for (i = 0; i < js->ent_count; ++i) {
                if (js->ent[i].type == 149 && js->ent[i].name[0] != 0) {
                    continue;
                }
                if (oldest < 0 || js->ent[i].last_move < js->ent[oldest].last_move) {
                    oldest = i;
                }
            }
            if (oldest < 0) {
                oldest = 0;
                for (i = 1; i < js->ent_count; ++i) {
                    if (js->ent[i].last_move < js->ent[oldest].last_move) {
                        oldest = i;
                    }
                }
            }
            slot = oldest;
        }
    }
    e = &js->ent[slot];
    memset(e, 0, sizeof(*e));
    e->id = id;
    e->alive = true;
    return e;
}

static void ent_remove(JoinSession *js, int id)
{
    JoinEntity *e = ent_find(js, id);
    if (e != NULL) {
        e->alive = false; /* the slot is re-used by the next ent_upsert */
    }
}

/* Reads one UUID (16 raw bytes) as text, for matching player_info with spawns. */
static void mr_uuid_text(MrBuf *b, char *out, size_t cap)
{
    static const char *hex = "0123456789abcdef";
    unsigned char raw[16];
    size_t o = 0;
    int i;
    if (!mr_skip(b, 0) || b->pos + 16 > b->len) {
        b->bad = true;
        out[0] = 0;
        return;
    }
    memcpy(raw, b->data + b->pos, 16);
    b->pos += 16;
    for (i = 0; i < 16 && o + 3 < cap; ++i) {
        out[o++] = hex[raw[i] >> 4];
        out[o++] = hex[raw[i] & 15];
        if (i == 3 || i == 5 || i == 7 || i == 9) {
            out[o++] = '-';
        }
    }
    out[o] = 0;
}

/* Compares two UUIDs as text, ignoring dashes and case: the session keeps the
 * undashed form from Login Success while Player Info uses the dashed one. */
static bool uuid_same(const char *a, const char *b)
{
    while (*a != 0 && *b != 0) {
        char ca = *a;
        char cb = *b;
        if (ca == '-') {
            ++a;
            continue;
        }
        if (cb == '-') {
            ++b;
            continue;
        }
        if (ca >= 'A' && ca <= 'F') {
            ca = (char)(ca + 32);
        }
        if (cb >= 'A' && cb <= 'F') {
            cb = (char)(cb + 32);
        }
        if (ca != cb) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == 0 && *b == 0;
}

/* player_info (0x3F / 26.3 0x47): decode every action so multi-action
 * initial packets (add + chat + gamemode + listed + latency) stay aligned.
 * Names are kept for the Tab player list. */
static void read_player_info(JoinSession *js, MrBuf *b)
{
    int action = mr_byte(b);
    int count = mr_varint(b);
    int i;
    if (b->bad || count < 0 || count > 512) {
        return;
    }
    for (i = 0; i < count && !b->bad; ++i) {
        char uuid[40];
        char name[32];
        mr_uuid_text(b, uuid, sizeof(uuid));
        name[0] = 0;

        if ((action & 0x01) != 0) { /* add_player: name + profile properties */
            int np;
            int k;
            mr_string(b, name, sizeof(name));
            np = mr_varint(b);
            for (k = 0; k < np && !b->bad; ++k) {
                int signed_flag;
                mr_string(b, NULL, 0); /* property name */
                mr_string(b, NULL, 0); /* value */
                signed_flag = b->pos < b->len ? mr_byte(b) : 0;
                if (signed_flag) {
                    mr_string(b, NULL, 0); /* signature */
                }
            }
        }
        if ((action & 0x02) != 0) { /* initialize chat: optional session data */
            int has = b->pos < b->len ? mr_byte(b) : 0;
            if (has) {
                int klen;
                mr_skip(b, 16); /* session UUID */
                mr_skip(b, 8);  /* expiresAt (epoch millis) */
                klen = mr_varint(b);
                if (klen >= 0) {
                    mr_skip(b, (size_t)klen); /* public key bytes */
                }
                klen = mr_varint(b);
                if (klen >= 0) {
                    mr_skip(b, (size_t)klen); /* key signature */
                }
            }
        }
        if ((action & 0x04) != 0) { /* game mode */
            int mode = mr_varint(b);
            /* Our own entry is the authoritative mode at join; keeping it makes
             * the local survival/creative switch follow the server instead of
             * the hard-coded creative default. */
            char self[33];
            lock(js);
            _snprintf(self, sizeof(self), "%s", js->uuid);
            unlock(js);
            if (self[0] != 0 && uuid_same(uuid, self)) {
                lock(js);
                if (js->game_mode != mode) {
                    js->game_mode = mode;
                    js->game_mode_rev++;
                    mc_logf("join: 服务器游戏模式=%d（Player Info）", mode);
                }
                unlock(js);
            }
        }
        if ((action & 0x08) != 0) { /* listed */
            (void)mr_byte(b);
        }
        if ((action & 0x10) != 0) { /* latency */
            (void)mr_varint(b);
        }
        if ((action & 0x20) != 0) { /* display name: optional network NBT */
            int has = b->pos < b->len ? mr_byte(b) : 0;
            if (has) {
                nbt_skip(b, 0);
            }
        }
        if ((action & 0x40) != 0) { /* list order */
            (void)mr_varint(b);
        }
        if ((action & 0x80) != 0) { /* hat */
            (void)mr_byte(b);
        }
        if (name[0] != 0) {
            lock(js);
            pname_store(js, uuid, name);
            unlock(js);
        }
        if (i < 4 && name[0] != 0) {
            mc_logf("join: tab player %s", name);
        }
    }
    if (action & 0x01) {
        mc_logf("join: player_info action=0x%02x count=%d", action, count);
    }
}

/* ------------------------------------------------------------- the worker -- */

/* Tells Mojang's session server that we are joining with this hash. Online-mode
 * servers call hasJoined and kick us when this did not happen. */
static bool session_join(const char *token, const char *uuid_undashed, const char *hash)
{
    char body[4096];
    HttpResult r;
    bool ok;

    if (token == NULL || token[0] == 0) {
        trace_add("[join] 没有 Minecraft 令牌，跳过 session join");
        return false;
    }
    _snprintf(body, sizeof(body),
              "{\"accessToken\":\"%s\",\"selectedProfile\":\"%s\",\"serverId\":\"%s\"}",
              token, uuid_undashed, hash);
    body[sizeof(body) - 1] = 0;
    memset(&r, 0, sizeof(r));
    if (!http_post(L"sessionserver.mojang.com", L"/session/minecraft/join", "application/json",
                   body, strlen(body), NULL, &r)) {
        trace_add("[join] session join 连接失败：%s", r.error);
        http_free(&r);
        return false;
    }
    trace_add("[join] session join -> %d", r.status);
    mc_logf("join: session join http=%d", r.status);
    ok = (r.status >= 200 && r.status < 300);
    http_free(&r);
    if (!ok) {
        /* online-mode servers call hasJoined and kick us when this failed. The
         * 403 from the session server means the token is not a real Minecraft
         * token (an offline account, or an expired login). */
        trace_add("[join] session join 被拒绝：%d", r.status);
    }
    return ok;
}

/* Builds and sends the Encryption Response, then turns encryption on. */
static bool handle_encryption_request(JoinSession *js, int sock, int *compression,
                                      McCipher *cipher, const unsigned char *body, size_t len)
{
    MrBuf b;
    char server_id[64];
    unsigned char pubkey[1024];
    unsigned char token[256];
    size_t pub_len = 0;
    size_t token_len = 0;
    unsigned char secret[16];
    unsigned char enc_secret[256];
    unsigned char enc_token[256];
    long enc_secret_len;
    long enc_token_len;
    char hash[41];
    char uid[33];
    char token_copy[2048];
    char user[64];
    unsigned char out[600];
    MwBuf w;
    int verified = -1;

    mr_init(&b, body, len);
    memset(server_id, 0, sizeof(server_id));
    mr_string(&b, server_id, sizeof(server_id));
    if (!mr_bytes(&b, pubkey, sizeof(pubkey), &pub_len) ||
        !mr_bytes(&b, token, sizeof(token), &token_len)) {
        set_error(js, "加密请求解析失败");
        return false;
    }
    /* 1.20.5+ appends "should authenticate"; leftovers are fine to ignore */
    lock(js);
    _snprintf(user, sizeof(user), "%s", js->username);
    _snprintf(uid, sizeof(uid), "%s", js->uuid);
    _snprintf(token_copy, sizeof(token_copy), "%s", js->mc_token);
    unlock(js);

    mc_random(secret, sizeof(secret));
    mc_server_hash(server_id, secret, sizeof(secret), pubkey, pub_len, hash);
    trace_add("[join] 收到加密请求：serverId='%s' key=%u 字节 token=%u 字节 hash=%s", server_id,
              (unsigned)pub_len, (unsigned)token_len, hash);

    verified = session_join(token_copy, uid, hash) ? 1 : 0;
    if (!verified) {
        /* online-mode servers call hasJoined and kick us with a cryptic message
         * when this failed; say what is actually wrong instead. */
        set_error(js, "这个服务器要求正版验证（online-mode）：请先在客户端用 Microsoft 账号登录，再用它连接");
        trace_add("[join] 加密握手中止：session join 失败（需要正版账号）");
        return false;
    }

    enc_secret_len = mc_rsa_encrypt(pubkey, pub_len, secret, sizeof(secret), enc_secret,
                                    sizeof(enc_secret));
    enc_token_len = mc_rsa_encrypt(pubkey, pub_len, token, token_len, enc_token, sizeof(enc_token));
    if (enc_secret_len < 0 || enc_token_len < 0) {
        set_error(js, "RSA 加密失败（公钥格式不支持）");
        return false;
    }

    mw_init(&w, out, sizeof(out));
    mw_varint(&w, 0x02);
    mw_varint(&w, (int)enc_secret_len);
    mw_bytes(&w, enc_secret, (size_t)enc_secret_len);
    mw_varint(&w, (int)enc_token_len);
    mw_bytes(&w, enc_token, (size_t)enc_token_len);
    if (!mc_send_frame(sock, *compression, NULL, w.data, w.len)) {
        set_error(js, "加密响应发送失败");
        return false;
    }
    mc_cipher_begin(cipher, secret);
    lock(js);
    js->encrypted = true;
    unlock(js);
    trace_add("[join] 已启用 AES-128-CFB8（%s 账户）", token_copy[0] != 0 ? "正版" : "离线");
    mc_logf("join: encryption on (server hash %s)", hash);
    (void)user;
    return true;
}

/* Serverbound play ids (1.21.8). */
#define SRV_PLAY_TELEPORT_CONFIRM 0x00
#define SRV_PLAY_CHUNK_BATCH_RECEIVED 0x0A
#define SRV_PLAY_PLAYER_LOADED 0x2B
#define SRV_PLAY_KEEPALIVE 0x1B
#define SRV_PLAY_TICK_END 0x0C
#define SRV_PLAY_SETTINGS 0x0D

/* Serverbound ids used while configuring (1.20.5+). */
#define SRV_CONFIG_KNOWN_PACKS 0x07
#define SRV_CONFIG_RESOURCE_PACK 0x06
#define SRV_CONFIG_FINISH 0x03
#define SRV_CONFIG_KEEPALIVE 0x04
#define SRV_CONFIG_PONG 0x05

/* The server listed its known datapacks; answering with an empty list means
 * "I have none of those", so it sends the full registries (which we ignore). */
static void config_answer_known_packs(int sock, int compression, McCipher *cipher)
{
    unsigned char out[64];
    MwBuf w;
    mw_init(&w, out, sizeof(out));
    mw_varint(&w, SRV_CONFIG_KNOWN_PACKS);
    mw_varint(&w, 0);
    if (mc_send_frame(sock, compression, cipher, w.data, w.len)) {
        trace_add("[join] 回复 Select Known Packs（空列表）");
    }
}

/* 26.3 added Post Effects and shifted Known Packs from 0x0E to 0x0F.
 * Check the body (count + namespace/id/version triples) so a 26.1/26.2 server
 * with a different id is still answered instead of stalling configuration. */
static bool looks_like_known_packs(const unsigned char *data, size_t len)
{
    MrBuf b;
    int count;
    int i;
    if (len < 1 || len > 4096) {
        return false;
    }
    mr_init(&b, data, len);
    count = mr_varint(&b);
    if (b.bad || count < 0 || count > 64) {
        return false;
    }
    for (i = 0; i < count; ++i) {
        char ns[64];
        char id[64];
        char ver[64];
        if (!mr_string(&b, ns, sizeof(ns)) || !mr_string(&b, id, sizeof(id)) ||
            !mr_string(&b, ver, sizeof(ver))) {
            return false;
        }
    }
    return !b.bad && b.pos == b.len;
}

/* Declines a resource pack so the server does not wait for an answer. */
static void config_decline_pack(int sock, int compression, McCipher *cipher,
                                const unsigned char *uuid16)
{
    unsigned char out[64];
    MwBuf w;
    mw_init(&w, out, sizeof(out));
    mw_varint(&w, SRV_CONFIG_RESOURCE_PACK);
    mw_bytes(&w, uuid16, 16);
    mw_varint(&w, 4); /* DECLINED */
    if (mc_send_frame(sock, compression, cipher, w.data, w.len)) {
        trace_add("[join] 拒绝服务器资源包（DECLINED）");
    }
}


/* 1.21.2+ : the server ends the player's tick on receipt of tick_end. Without it
 * the player is "parked" and chunk tracking never starts (no chunks at all). */

/* Some servers only start chunk tracking after the play-state settings packet,
 * which carries the view distance used for streaming. */
static void play_send_settings(int sock, int compression, McCipher *cipher)
{
    unsigned char out[256];
    MwBuf w;
    mw_init(&w, out, sizeof(out));
    mw_varint(&w, SRV_PLAY_SETTINGS);
    mw_string(&w, "zh_cn");
    mw_byte(&w, 4);
    mw_varint(&w, 0);
    mw_byte(&w, 1);
    mw_byte(&w, 0x7F);
    mw_varint(&w, 1);
    mw_byte(&w, 0);
    mw_byte(&w, 1);
    mw_varint(&w, 0);
    mc_send_frame(sock, compression, cipher, w.data, w.len);
}

static void play_send_tick_end(int sock, int compression, McCipher *cipher, int id)
{
    unsigned char out[8];
    MwBuf w;
    mw_init(&w, out, sizeof(out));
    mw_varint(&w, id);
    mc_send_frame(sock, compression, cipher, w.data, w.len);
}

/* position_look: keeps us in sync with the server so other players see us move */

/* chat_message (0x08) needs a signed chat session in 1.20.5+, which offline
 * clients cannot produce; /commands still go through chat_command (0x06). */

/* MC_DUMP_CONFIG=1 records every configuration-state packet into
 * build/config_replay.bin. The LAN server replays that blob to clients so they
 * get the same registries a real server would send. */
static FILE *g_cfg_dump;
static bool g_cfg_dump_tried;

static void cfg_dump(const unsigned char *frame, size_t len)
{
    unsigned char head[8];
    if (!g_cfg_dump_tried) {
        const char *env = getenv("MC_DUMP_CONFIG");
        g_cfg_dump_tried = true;
        if (env != NULL && env[0] != '0') {
            g_cfg_dump = fopen("build/config_replay.bin", "wb");
            if (g_cfg_dump != NULL) {
                unsigned magic = 0x31474643u; /* "CFG1" */
                unsigned count = 0;
                fwrite(&magic, 4, 1, g_cfg_dump);
                fwrite(&count, 4, 1, g_cfg_dump);
            }
        }
    }
    if (g_cfg_dump == NULL || len > 0x100000) {
        return;
    }
    head[0] = (unsigned char)(len & 0xFF);
    head[1] = (unsigned char)((len >> 8) & 0xFF);
    head[2] = (unsigned char)((len >> 16) & 0xFF);
    head[3] = (unsigned char)((len >> 24) & 0xFF);
    fwrite(head, 4, 1, g_cfg_dump);
    fwrite(frame, 1, len, g_cfg_dump);
    fflush(g_cfg_dump);
}

static void cfg_dump_close(void)
{
    if (g_cfg_dump != NULL) {
        long pos = ftell(g_cfg_dump);
        unsigned count = 0;
        if (pos > 8) {
            /* count the records we wrote */
            fseek(g_cfg_dump, 8, SEEK_SET);
            {
                long p = 8;
                while (p < pos) {
                    unsigned char h[4];
                    unsigned n;
                    fseek(g_cfg_dump, p, SEEK_SET);
                    if (fread(h, 4, 1, g_cfg_dump) != 1) {
                        break;
                    }
                    n = (unsigned)h[0] | ((unsigned)h[1] << 8) | ((unsigned)h[2] << 16) |
                        ((unsigned)h[3] << 24);
                    p += 4 + (long)n;
                    count++;
                }
            }
            fseek(g_cfg_dump, 4, SEEK_SET);
            fwrite(&count, 4, 1, g_cfg_dump);
        }
        fclose(g_cfg_dump);
        g_cfg_dump = NULL;
        mc_logf("join: recorded %u config packets -> build/config_replay.bin", count);
    }
}

static void play_send_chat(JoinSession *js, int sock, int compression, McCipher *cipher)
{
    char text[CHAT_INPUT];
    bool have = false;
    lock(js);
    if (js->chat_pending > 0) {
        _snprintf(text, sizeof(text), "%s", js->chat_out[0]);
        if (js->chat_pending > 1) {
            memmove(js->chat_out[0], js->chat_out[1], sizeof(js->chat_out[0]));
        }
        js->chat_pending--;
        have = true;
    }
    unlock(js);
    if (!have) {
        return;
    }
    {
        unsigned char out[CHAT_INPUT + 64];
        MwBuf w;
        bool command = text[0] == '/';
        mw_init(&w, out, sizeof(out));
        if (command) {
            mw_varint(&w, js->protocol >= 775 ? 0x07 : 0x06); /* chat_command */
            mw_string(&w, text + 1);
        } else {
            mw_varint(&w, js->protocol >= 775 ? 0x09 : 0x08); /* chat_message */
            mw_string(&w, text);
            mw_long(&w, (long long)(time(NULL) * 1000));
            mw_long(&w, 0);
            mw_bool(&w, false); /* no signature */
            mw_varint(&w, 0);   /* offset */
            mw_byte(&w, 0);     /* acknowledged bits */
            mw_byte(&w, 0);
            mw_byte(&w, 0);
            mw_byte(&w, 0);     /* checksum */
        }
        if (mc_send_frame(sock, compression, cipher, w.data, w.len)) {
            mc_logf("join: sent chat (%s) len=%u", command ? "command" : "message",
                    (unsigned)strlen(text));
        }
    }
}

static void mw_i16(MwBuf *w, int v)
{
    mw_byte(w, (unsigned char)((v >> 8) & 0xFF));
    mw_byte(w, (unsigned char)(v & 0xFF));
}

/* Window Click (serverbound 0x12, same id in 772 and 26.x). The server does the
 * real move and answers with Set Slot/Window Items; the client sends an empty
 * changed-slot list, which vanilla accepts as "no prediction". */
static void play_send_inventory_clicks(JoinSession *js, int sock, int compression, McCipher *cipher)
{
    struct {
        int slot;
        int button;
        int mode;
    } q[8];
    int n = 0;
    int state = 0;
    int i;

    lock(js);
    n = js->click_pending;
    if (n > 8) {
        n = 8;
    }
    if (n > 0) {
        memcpy(q, js->click_out, (size_t)n * sizeof(q[0]));
        js->click_pending = 0;
    }
    state = js->inv_state;
    unlock(js);
    for (i = 0; i < n; ++i) {
        unsigned char out[32];
        MwBuf w;
        mw_init(&w, out, sizeof(out));
        mw_varint(&w, 0x12); /* window_click */
        mw_varint(&w, 0);    /* window 0: player inventory */
        mw_varint(&w, state);
        mw_i16(&w, q[i].slot);
        mw_byte(&w, (unsigned char)(q[i].button & 0xFF));
        mw_varint(&w, q[i].mode);
        mw_varint(&w, 0); /* changed slots: none */
        mw_byte(&w, 0);   /* cursor item: absent */
        if (mc_send_frame(sock, compression, cipher, w.data, w.len)) {
            mc_logf("join: window_click slot=%d button=%d mode=%d", q[i].slot, q[i].button,
                    q[i].mode);
        }
    }
}

static void play_send_position(JoinSession *js, int sock, int compression, McCipher *cipher){
    unsigned char out[64];
    MwBuf w;
    double x;
    double y;
    double z;
    float yaw;
    float pitch;
    bool ground;

    lock(js);
    if (!js->my_valid) {
        unlock(js);
        return;
    }
    x = js->my_x;
    y = js->my_y;
    z = js->my_z;
    yaw = js->my_yaw;
    pitch = js->my_pitch;
    ground = js->my_on_ground;
    unlock(js);

    mw_init(&w, out, sizeof(out));
    mw_varint(&w, js->protocol >= 775 ? 0x1F : 0x1E); /* position_look */
    mw_double(&w, x);
    mw_double(&w, y);
    mw_double(&w, z);
    mw_float(&w, yaw);
    mw_float(&w, pitch);
    /* MovementFlags: bit0 = on ground (the old separate onGround bool is gone) */
    mw_byte(&w, ground ? 0x01 : 0x00);
    mc_send_frame(sock, compression, cipher, w.data, w.len);
}


/* Packet trace: MC_PKT_TRACE=1 dumps every frame in both directions so a session
 * can be matched against the server log. */
static int g_trace_on = -1;

static void pkt_trace(const char *dir, int id, size_t len)
{
    if (g_trace_on < 0) {
        const char *env = getenv("MC_PKT_TRACE");
        g_trace_on = (env != NULL && env[0] == '0') ? 0 : 1; /* on unless disabled */
    }
    if (g_trace_on) {
        mc_logf("pkt %s id=0x%02X len=%u", dir, id, (unsigned)len);
    }
}

static bool send_packet(int sock, int compression, McCipher *cipher, MwBuf *body)
{
    MrBuf peek;
    int id = -1;
    mr_init(&peek, body->data, body->len);
    id = mr_varint(&peek);
    pkt_trace("TX", id, body->len);
    return mc_send_frame(sock, compression, cipher, body->data, body->len);
}

static DWORD WINAPI join_worker(LPVOID param)
{
    JoinSession *js = (JoinSession *)param;
    int sock = -1;
    int compression = -1;
    McCipher cipher;
    int state = 0; /* 0 login, 1 config, 2 play */
    char err[192];
    unsigned char scratch[4096];
    char user[64];
    char uuid[33];
    int guard = 0;
    DWORD last_tick_end = 0;
    DWORD deadline;
    int is26;
    int id_keep, id_pos, id_tickstate, id_health, id_spawn, id_info, id_sync;
    int id_relmove, id_relmove_look, id_look, id_tele, id_destroy, id_kick, id_login, id_view;
    int id_event, id_cursor, id_playerinv;
    int id_batch, id_s_keep, id_s_batch, id_s_cmd, id_s_tick, id_s_loaded;
    int id_info_remove;
    int id_system_chat;
    int id_experience;

    memset(&cipher, 0, sizeof(cipher));
    err[0] = 0;
    lock(js);
    _snprintf(user, sizeof(user), "%s", js->username);
    _snprintf(uuid, sizeof(uuid), "%s", js->uuid);
    unlock(js);

    /* Play-state packet ids move between versions. The login/configuration ids
     * are identical in 772 and 26.x, the play ones are not. */
    is26 = js->protocol >= 775;
    /* Protocol 777 added packets (Post Effects/Waypoint/etc.), shifting most
     * play ids by one.  The 26.1-era table below is kept for 775/776. */
    if (js->protocol >= 777) {
        id_keep = 0x2D;
        id_pos = 0x49;
        id_tickstate = 0x82;
        id_health = 0x6A;
        id_info = 0x47;
        id_relmove = 0x36;
        id_relmove_look = 0x37;
        id_look = 0x39;
        id_tele = 0x80;
        id_destroy = 0x4E;
        id_login = 0x32;
        id_view = 0x60;
        id_event = 0x27;
        id_cursor = 0x62;
        id_playerinv = 0x6E;
        id_experience = 0x69;
    } else if (is26) {
        id_keep = 0x2C;
        id_pos = 0x48;
        id_tickstate = 0x7F;
        id_health = 0x68;
        id_info = 0x46;
        id_relmove = 0x35;
        id_relmove_look = 0x36;
        id_look = 0x38;
        id_tele = 0x7D;
        id_destroy = 0x4D;
        id_login = 0x31;
        id_view = 0x5E;
        id_event = 0x26;
        id_cursor = 0x60;
        id_playerinv = 0x6C;
        id_experience = 0x67;
    } else {
        id_keep = 0x26;
        id_pos = 0x41;
        id_tickstate = 0x78;
        id_health = 0x61;
        id_info = 0x3F;
        id_relmove = 0x2E;
        id_relmove_look = 0x2F;
        id_look = 0x31;
        id_tele = 0x76;
        id_destroy = 0x46;
        id_login = 0x2B;
        id_view = 0x57;
        id_event = 0x22;
        id_cursor = 0x59;
        id_playerinv = 0x65;
        id_experience = 0x60;
    }
    id_spawn = 0x01;
    id_info_remove = js->protocol >= 777 ? 0x46 : (is26 ? 0x45 : 0x3D);
    id_system_chat = js->protocol >= 777 ? 0x7C : -1;
    id_sync = is26 ? 0x23 : 0x1F;
    id_kick = is26 ? 0x20 : 0x1C;
    id_batch = 0x0B;
    id_s_keep = is26 ? 0x1C : 0x1B;
    id_s_batch = is26 ? 0x0B : 0x0A;
    id_s_cmd = is26 ? 0x0C : 0x0B;
    id_s_tick = is26 ? 0x0D : 0x0C;
    id_s_loaded = is26 ? 0x2C : 0x2B;
    mc_logf("join: protocol %d (%s packet ids)", js->protocol, is26 ? "26.x" : "1.21.8");

    set_phase(js, JOIN_CONNECTING, NULL);
    sock = net_connect(js->host, js->port, 8000, err, sizeof(err));
    if (sock < 0) {
        set_error(js, err[0] != 0 ? err : "无法连接");
        return 0;
    }

    /* handshake with next state 2 (login) */
    {
        MwBuf w;
        mw_init(&w, scratch, sizeof(scratch));
        mw_varint(&w, 0x00);
        mw_varint(&w, js->protocol);
        mw_string(&w, js->host);
        mw_ushort(&w, js->port);
        mw_varint(&w, 2);
        if (!send_packet(sock, -1, &cipher, &w)) {
            set_error(js, "握手发送失败");
            net_close(sock);
            return 0;
        }
    }
    set_phase(js, JOIN_LOGIN, NULL);

    /* login start: name + (optional) uuid */
    {
        MwBuf w;
        unsigned char out[256];
        mw_init(&w, out, sizeof(out));
        mw_varint(&w, 0x00);
        mw_string(&w, user);
        if (strlen(uuid) == 32) {
            int i;
            for (i = 0; i < 16; ++i) {
                char hex[3] = {uuid[i * 2], uuid[i * 2 + 1], 0};
                mw_byte(&w, (unsigned char)strtol(hex, NULL, 16));
            }
        } else {
            /* offline mode servers want a zero uuid or none at all */
            for (int i = 0; i < 16; ++i) {
                mw_byte(&w, 0);
            }
        }
        if (!send_packet(sock, compression, &cipher, &w)) {
            set_error(js, "登录包发送失败");
            net_close(sock);
            return 0;
        }
    }

    deadline = GetTickCount() + 86400000u; /* 24h: stay connected while playing */

    while (InterlockedCompareExchange(&js->cancel, 1, 1) != 1 && GetTickCount() < deadline) {
        unsigned char *frame = NULL;
        size_t frame_len = 0;
        MrBuf b;
        int id;

        if (!mc_read_frame(sock, compression, NULL, &frame, &frame_len, err, sizeof(err))) {
            lock(js);
            if (state == 2 && js->chunk_count > 0) {
                js->phase = JOIN_DONE;
                unlock(js);
                mc_logf("join: 服务器关闭连接，已收到 %d 个区块", js->chunk_count);
                net_close(sock);
                return 0;
            }
            unlock(js);
            if (err[0] == 0) {
                err[0] = 0; /* no reason from the server */
            }
            set_error(js, err);
            net_close(sock);
            return 0;
        }
        InterlockedExchange(&js->last_rx, (LONG)GetTickCount());
        mr_init(&b, frame, frame_len);
        id = mr_varint(&b);
        pkt_trace("RX", id, frame_len);

        /* keep our client tick alive: once every 50 ms is plenty */
        if (state == 2) {
            DWORD now = GetTickCount();
            play_send_chat(js, sock, compression, &cipher);
            play_send_inventory_clicks(js, sock, compression, &cipher);
            if (now - last_tick_end >= 50) {
                play_send_position(js, sock, compression, &cipher);
                play_send_tick_end(sock, compression, &cipher, id_s_tick);
                last_tick_end = now;
            }
            if (InterlockedCompareExchange(&js->loaded_pending, 0, 1) == 1) {
                unsigned char out[8];
                MwBuf w;
                mw_init(&w, out, sizeof(out));
                mw_varint(&w, id_s_loaded); /* no fields */
                if (send_packet(sock, compression, &cipher, &w)) {
                    lock(js);
                    js->player_loaded = true;
                    unlock(js);
                    mc_logf("join: player_loaded sent (world is playable)");
                    trace_add("[join] 世界已可玩：补发 player_loaded");
                }
            }
        }

        if (state == 0) {
            if (id == 0x03) { /* set compression */
                compression = mr_varint(&b);
                mc_logf("join: 压缩阈值 %d", compression);
                trace_add("[join] 服务器开启压缩（阈值 %d）", compression);
            } else if (id == 0x02) { /* login success */
                char name[64];
                char got_uuid[33];
                mr_uuid(&b, got_uuid, sizeof(got_uuid));
                mr_string(&b, name, sizeof(name));
                lock(js);
                _snprintf(js->uuid, sizeof(js->uuid), "%s", got_uuid);
                unlock(js);
                mc_logf("join: 登录成功 %s", name);
                /* login acknowledged */
                {
                    unsigned char out[16];
                    MwBuf w;
                    mw_init(&w, out, sizeof(out));
                    mw_varint(&w, 0x03);
                    if (!send_packet(sock, compression, &cipher, &w)) {
                        set_error(js, "登录确认发送失败");
                        net_close(sock);
                        return 0;
                    }
                }
                state = 1;
                set_phase(js, JOIN_CONFIG, NULL);
                /* 1.20.2+ : the client sends its information proactively once
                 * the configuration state starts, the server does not ask */
                {
                    unsigned char out[256];
                    MwBuf w;
                    mw_init(&w, out, sizeof(out));
                    mw_varint(&w, 0x00);
                    mw_string(&w, "zh_cn");
                    /* The local world is 8x8 chunks, so a radius of 4 is
                     * exactly the visible window. Requesting 8 makes the
                     * server push 289 chunks and delays keep-alives for many
                     * seconds on this client. */
                    mw_byte(&w, 4);
                    mw_varint(&w, 0);
                    mw_byte(&w, 1);
                    mw_byte(&w, 0x7F);
                    mw_varint(&w, 1);   /* main hand: right */
                    mw_byte(&w, 0);     /* text filtering: off */
                    mw_byte(&w, 1);     /* allow server listings: yes */
                    mw_varint(&w, 0);   /* particle status (1.21.2+): all */
                    if (!send_packet(sock, compression, &cipher, &w)) {
                        set_error(js, "客户端信息发送失败");
                        net_close(sock);
                        return 0;
                    }
                    trace_add("[join] 已发送 Client Information");
                    {
                        /* unique client brand: the server and other players can
                         * see which client we are */
                        unsigned char out2[128];
                        MwBuf bw;
                        mw_init(&bw, out2, sizeof(out2));
                        mw_varint(&bw, 0x02); /* configuration custom_payload */
                        mw_string(&bw, "minecraft:brand");
                        mw_string(&bw, "MinecraftC/0.3.1");
                        if (send_packet(sock, compression, &cipher, &bw)) {
                            trace_add("[join] 已发送客户端标识 MinecraftC/0.3.1");
                        }
                    }
                }
            } else if (id == 0x01) { /* encryption request */
                if (!handle_encryption_request(js, sock, &compression, &cipher,
                                              frame + 1, frame_len > 0 ? frame_len - 1 : 0)) {
                    net_close(sock);
                    return 0;
                }
            } else if (id == 0x00) { /* disconnect */
                char reason[1024];
                char text[256];
                mr_string(&b, reason, sizeof(reason));
                net_text_flatten(reason, text, sizeof(text));
                trace_add("[join] 被断开：%s", reason);
                set_error(js, text[0] != 0 ? text : (reason[0] != 0 ? reason : "服务器拒绝登录"));
                net_close(sock);
                return 0;
            }
        } else if (state == 1) {
            trace_add("[join] 配置包 id=%d 长度=%d", id, (int)frame_len);
            cfg_dump(frame, (size_t)frame_len);
            if (id == 0x0E || id == 0x0F) {
                bool known = (js->protocol >= 777) ? (id == 0x0F) : (id == 0x0E);
                if (!known && looks_like_known_packs(frame + 1,
                                                    frame_len > 0 ? frame_len - 1 : 0)) {
                    known = true;
                }
                if (known) {
                    trace_add("[join] 已知数据包列表 id=0x%02X -> 空响应", id);
                    config_answer_known_packs(sock, compression, &cipher);
                    goto config_packet_done;
                }
            }
            if (id == 0x09) { /* add resource pack */
                if (frame_len >= 17) {
                    unsigned char uuid16[16];
                    memcpy(uuid16, frame + 1, 16);
                    config_decline_pack(sock, compression, &cipher, uuid16);
                }
            } else if (id == 0x04) { /* keep alive */
                if (mr_left(&b) >= 8) {
                    long long payload = mr_long(&b);
                    unsigned char out[16];
                    MwBuf w;
                    mw_init(&w, out, sizeof(out));
                    mw_varint(&w, SRV_CONFIG_KEEPALIVE);
                    mw_long(&w, payload);
                    send_packet(sock, compression, &cipher, &w);
                }
            } else if (id == 0x05) { /* ping */
                if (mr_left(&b) >= 4) {
                    int payload = mr_int(&b);
                    unsigned char out[16];
                    MwBuf w;
                    mw_init(&w, out, sizeof(out));
                    mw_varint(&w, SRV_CONFIG_PONG);
                    mw_int(&w, payload);
                    send_packet(sock, compression, &cipher, &w);
                }
            } else if (id == 0x02) { /* disconnect (NBT text component) */
                char text[256];
                nbt_text(frame + 1, frame_len > 0 ? frame_len - 1 : 0, text, sizeof(text));
                if (text[0] == 0) {
                    _snprintf(text, sizeof(text), "服务器在配置阶段断开（没有给出原因）");
                    text[sizeof(text) - 1] = 0;
                }
                trace_add("[join] 配置阶段被断开：%s", text);
                set_error(js, text);
                net_close(sock);
                return 0;
            } else if (id == 0x03) { /* finish configuration -> acknowledge */
                unsigned char out[16];
                MwBuf w;
                mw_init(&w, out, sizeof(out));
                mw_varint(&w, SRV_CONFIG_FINISH);
                if (!send_packet(sock, compression, &cipher, &w)) {
                    set_error(js, "配置确认发送失败");
                    net_close(sock);
                    return 0;
                }
                state = 2;
                set_phase(js, JOIN_PLAY, NULL);
            } else if (id == 0x07) { /* registry data */
                trace_add("[join] 注册表数据（%d 字节）", (int)frame_len);
                registry_parse_root(js, frame + 1, frame_len > 0 ? frame_len - 1 : 0);
            } else {
                trace_add("[join] 配置包 %d 忽略", id);
            }
config_packet_done:
            ;
        } else {
            /* Play state. Ids below are 1.21.8 (protocol 772) and were taken from
             * minecraft-data's protocol.json: guessing them gets us kicked. */
            if (looks_like_chunk(frame + 1, frame_len - 1)) {
                /* detection is structural, the packet id moves between versions */
                static int chunk_dumped = 0;
                if (!chunk_dumped && getenv("MC_DUMP_CHUNK") != NULL) {
                    FILE *cf = fopen("build/chunk.bin", "wb");
                    if (cf != NULL) {
                        fwrite(frame, 1, (size_t)frame_len, cf);
                        fclose(cf);
                        chunk_dumped = 1;
                        mc_logf("join: chunk dump %d bytes", (int)frame_len);
                    }
                }
                read_chunk(js, frame + 1, frame_len - 1);
            } else if (id == 0x12) { /* window items: the server's window 0 copy */
                read_window_items(js, &b);
            } else if (id == 0x14) { /* set slot */
                read_set_slot(js, &b);
            } else if (id == id_cursor) { /* set cursor item */
                read_cursor_item(js, &b);
            } else if (id == id_playerinv) { /* set player inventory */
                read_set_player_inventory(js, &b);
            } else if (id == id_event) { /* game event / game state change */
                int reason = mr_byte(&b);
                float value = mr_float(&b);
                /* reason 3 = change game mode; the value is the mode id. The
                 * server sends this on join and whenever an operator switches
                 * us, and ignoring it was why the local mode never followed. */
                if (!b.bad && reason == 3) {
                    int mode = (int)value;
                    lock(js);
                    if (js->game_mode != mode) {
                        js->game_mode = mode;
                        js->game_mode_rev++;
                    }
                    unlock(js);
                    mc_logf("join: 服务器游戏模式=%d（Game Event）", mode);
                }
            } else if (id == id_keep) { /* keep alive -> answer or be disconnected */
                if (mr_left(&b) >= 8) {
                    long long payload = mr_long(&b);
                    unsigned char out[16];
                    MwBuf w;
                    mw_init(&w, out, sizeof(out));
                    mw_varint(&w, id_s_keep); /* serverbound keep alive */
                    mw_long(&w, payload);
                    if (send_packet(sock, compression, &cipher, &w)) {
                        lock(js);
                        js->keep_alives++;
                        unlock(js);
                        trace_add("[join] 保活回应 #%d", js->keep_alives);
                    }
                }
            } else if (id == id_pos) { /* synchronize player position */
                /* 26.3: id, absolute position, delta, yaw/pitch, relative mask.
                 * The accept-teleportation packet now echoes position/rotation,
                 * not just the id. */
                int tid = mr_varint(&b);
                double px = mr_double(&b);
                double py = mr_double(&b);
                double pz = mr_double(&b);
                double dx = 0.0;
                double dy = 0.0;
                double dz = 0.0;
                float yrot = 0.0f;
                float xrot = 0.0f;
                bool echo = js->protocol >= 777;
                unsigned char out[64];
                MwBuf w;
                if (echo) {
                    dx = mr_double(&b);
                    dy = mr_double(&b);
                    dz = mr_double(&b);
                    yrot = mr_float(&b);
                    xrot = mr_float(&b);
                    (void)mr_varint(&b); /* relative flags */
                    (void)dx;
                    (void)dy;
                    (void)dz;
                }
                if (!b.bad) {
                    lock(js);
                    js->pos[0] = px;
                    js->pos[1] = py;
                    js->pos[2] = pz;
                    js->teleport_pending = true;
                    js->teleport_pos[0] = px;
                    js->teleport_pos[1] = py;
                    js->teleport_pos[2] = pz;
                    js->teleport_yaw = yrot;
                    js->teleport_pitch = xrot;
                    unlock(js);
                    mc_logf("join: position packet tid=%d pos=%.2f %.2f %.2f", tid, px, py, pz);
                    mw_init(&w, out, sizeof(out));
                    mw_varint(&w, 0x00); /* teleport confirm */
                    mw_varint(&w, tid);
                    if (echo) {
                        mw_double(&w, px);
                        mw_double(&w, py);
                        mw_double(&w, pz);
                        mw_float(&w, yrot);
                        mw_float(&w, xrot);
                    }
                    if (send_packet(sock, compression, &cipher, &w)) {
                        mc_logf("join: teleport_confirm id=%d", tid);
                        if (!js->player_loaded) {
                            unsigned char loud[8];
                            MwBuf lw;
                            mw_init(&lw, loud, sizeof(loud));
                            mw_varint(&lw, id_s_loaded); /* no fields */
                            if (send_packet(sock, compression, &cipher, &lw)) {
                                js->player_loaded = true;
                                mc_logf("join: player_loaded sent");
                                /* NOTE: do not send the play-state settings
                                 * packet here - the server treats it as a
                                 * protocol error and stops streaming chunks */

                            }
                        }
                    }
                }
            } else if (id == id_batch) { /* chunk batch finished: ack or streaming stops */
                unsigned char out[16];
                MwBuf w;
                mw_init(&w, out, sizeof(out));
                mw_varint(&w, id_s_batch);
                mw_float(&w, 4.0f); /* desired chunks per tick: gentler on the server */
                send_packet(sock, compression, &cipher, &w);
                lock(js);
                js->batches++;
                unlock(js);
            } else if (id == id_tickstate) { /* set ticking state: nothing to answer */
            } else if (id == id_health) { /* update health */
                float health = mr_float(&b);
                int food = mr_varint(&b);
                float sat = mr_float(&b);
                if (!b.bad) {
                    lock(js);
                    js->health = health;
                    js->food = (float)food;
                    js->saturation = sat;
                    js->status_valid = true;
                    js->status_rev++;
                    unlock(js);
                }
                if (health <= 0.0f && !js->respawned) {
                    /* A dead player never gets chunks: the server waits for the
                     * respawn request, exactly like the vanilla death screen. */
                    unsigned char out[8];
                    MwBuf w;
                    mw_init(&w, out, sizeof(out));
                    mw_varint(&w, id_s_cmd); /* client_command */
                    mw_varint(&w, 0);    /* perform respawn */
                    if (send_packet(sock, compression, &cipher, &w)) {
                        lock(js);
                        js->respawned = true;
                        unlock(js);
                        mc_logf("join: health=%.1f -> requested respawn", (double)health);
                    }
                }
            } else if (id == id_experience) { /* set experience */
                float bar = mr_float(&b);
                int level = mr_varint(&b);
                int total = mr_varint(&b);
                if (!b.bad) {
                    lock(js);
                    js->xp_progress = bar;
                    js->xp_level = level;
                    js->xp_total = total;
                    js->status_valid = true;
                    js->status_rev++;
                    unlock(js);
                }
            } else if (id == id_spawn) { /* spawn entity */
                int eid = mr_varint(&b);
                char uuid[40];
                int type;
                double ex;
                double ey;
                double ez;
                int yaw_byte;
                mr_uuid_text(&b, uuid, sizeof(uuid));
                type = mr_varint(&b);
                ex = mr_double(&b);
                ey = mr_double(&b);
                ez = mr_double(&b);
                /* Field order is velocity (3 x i16), pitch, yaw, headPitch
                 * (i8 each), then object data. The old code skipped "angles"
                 * before velocity, which swallowed the first velocity bytes as
                 * angles and left the real yaw at 0. */
                (void)mr_short(&b);  /* velocity x */
                (void)mr_short(&b);  /* velocity y */
                (void)mr_short(&b);  /* velocity z */
                (void)mr_byte(&b);   /* pitch */
                yaw_byte = mr_byte(&b);
                (void)mr_byte(&b);   /* head pitch */
                (void)mr_varint(&b); /* object data */
                if (getenv("MC_ENT_DBG") != NULL) {
                    mc_logf("join: spawn id=%d type=%d at %.1f %.1f %.1f", eid, type, ex, ey, ez);
                }
                if (!pos_sane(ex, ey, ez)) {
                    mc_logf("join: spawn id=%d 坐标异常 %.1f %.1f %.1f，忽略", eid, ex, ey, ez);
                } else {
                    JoinEntity *e;
                    lock(js);
                    e = ent_upsert(js, eid);
                    if (e != NULL) {
                        const char *known;
                        e->type = type;
                        e->x = ex;
                        e->y = ey;
                        e->z = ez;
                        e->px = ex;
                        e->py = ey;
                        e->pz = ez;
                        e->yaw = (float)yaw_byte * 360.0f / 256.0f;
                        e->last_move = (double)GetTickCount() / 1000.0;
                        _snprintf(e->uuid, sizeof(e->uuid), "%s", uuid);
                        known = pname_lookup(js, uuid);
                        if (known != NULL) {
                            _snprintf(e->name, sizeof(e->name), "%s", known);
                            e->type = 149; /* a real player: use the player model */
                            e->alive = true;
                            mc_logf("join: 玩家实体 id=%d 名称=%s（协议类型 %d）", eid, known,
                                    type);
                        } else if (type == 149) {
                            e->name[0] = 0; /* a player: named by player_info */
                        } else {
                            /* mobs get their type name so the client can label them */
                            const McEntityDef *def = mc_entity_def(type);
                            _snprintf(e->name, sizeof(e->name), "%s",
                                      def != NULL ? def->name : "");
                        }
                    }
                    unlock(js);
                }
            } else if (id == id_info_remove) { /* player_info_remove */
                read_player_remove(js, &b);
            } else if (id == id_info) { /* player_info: names for the entities above */
                read_player_info(js, &b);
            } else if (id == id_sync) { /* Teleport Entity / entity position sync */
                int eid = mr_varint(&b);
                int path = mr_varint(&b); /* 0 = linear, 1 = stepped (26.3) */
                double ex = 0.0;
                double ey = 0.0;
                double ez = 0.0;
                bool got_pos = false;
                if (path == 0) {
                    ex = mr_double(&b);
                    ey = mr_double(&b);
                    ez = mr_double(&b);
                    got_pos = !b.bad;
                } else if (path == 1) {
                    /* Steps: X/Y/Z doubles + a VarInt tick offset each. Only the
                     * last step is where the entity actually is now. */
                    int steps = mr_varint(&b);
                    int k;
                    for (k = 0; k < steps && !b.bad; ++k) {
                        ex = mr_double(&b);
                        ey = mr_double(&b);
                        ez = mr_double(&b);
                        (void)mr_varint(&b);
                    }
                    got_pos = !b.bad && steps > 0;
                }
                /* 26.3 sends this packet with a leading "position path type"
                 * that the old code did not skip, so every field after the
                 * entity id was read one byte off and entities jumped to the
                 * origin or to garbage coordinates. */
                if (got_pos && pos_sane(ex, ey, ez)) {
                    float yaw = mr_float(&b);
                    (void)mr_float(&b); /* pitch */
                    lock(js);
                    {
                        JoinEntity *e = ent_find(js, eid);
                        if (e != NULL) {
                            double now = (double)GetTickCount() / 1000.0;
                            double dt = now - e->last_move;
                            double dist = sqrt((ex - e->x) * (ex - e->x) +
                                               (ey - e->y) * (ey - e->y) +
                                               (ez - e->z) * (ez - e->z));
                            e->px = e->x;
                            e->py = e->y;
                            e->pz = e->z;
                            e->x = ex;
                            e->y = ey;
                            e->z = ez;
                            e->yaw = yaw;
                            e->speed = dt > 0.001 ? (float)(dist / dt) : 0.0f;
                            e->last_move = now;
                        }
                    }
                    unlock(js);
                }
            } else if (id == id_relmove || id == id_relmove_look || id == id_look) { /* relative move/look */
                int eid = mr_varint(&b);
                int dx = 0;
                int dy = 0;
                int dz = 0;
                float yaw = 0.0f;
                bool has_look = (id != id_relmove);
                if (id != id_look) {
                    dx = mr_short(&b);
                    dy = mr_short(&b);
                    dz = mr_short(&b);
                }
                if (has_look) {
                    yaw = (float)mr_byte(&b) * 360.0f / 256.0f;
                    (void)mr_byte(&b); /* pitch */
                }
                lock(js);
                {
                    JoinEntity *e = ent_find(js, eid);
                    if (e != NULL) {
                        double now = (double)GetTickCount() / 1000.0;
                        double dt = now - e->last_move;
                        double mx = (double)dx / 4096.0;
                        double my = (double)dy / 4096.0;
                        double mz = (double)dz / 4096.0;
                        if (id != id_look) {
                            e->px = e->x;
                            e->py = e->y;
                            e->pz = e->z;
                            e->x += mx;
                            e->y += my;
                            e->z += mz;
                            if (dt > 0.001) {
                                e->speed = (float)(sqrt(mx * mx + my * my + mz * mz) / dt);
                            }
                        }
                        if (has_look) {
                            e->yaw = yaw;
                        }
                        e->last_move = now;
                    }
                }
                unlock(js);
            } else if (id == id_tele) { /* teleport entity (absolute + relative flags) */
                int eid = mr_varint(&b);
                double ex = mr_double(&b);
                double ey = mr_double(&b);
                double ez = mr_double(&b);
                double dx = 0.0;
                double dy = 0.0;
                double dz = 0.0;
                float eyaw = 0.0f;
                if (js->protocol >= 775) {
                    /* 26.x: velocity, yaw/pitch, a relative-position mask and an
                     * on-ground flag follow the absolute position. */
                    dx = mr_double(&b);
                    dy = mr_double(&b);
                    dz = mr_double(&b);
                    eyaw = mr_float(&b);
                    (void)mr_float(&b);
                    (void)mr_byte(&b); /* relative mask: the end position stays absolute */
                    (void)mr_byte(&b);
                    (void)dx;
                    (void)dy;
                    (void)dz;
                }
                if (!b.bad && pos_sane(ex, ey, ez)) {
                    lock(js);
                    {
                        JoinEntity *e = ent_find(js, eid);
                        if (e != NULL) {
                            e->px = e->x;
                            e->py = e->y;
                            e->pz = e->z;
                            e->x = ex;
                            e->y = ey;
                            e->z = ez;
                            if (js->protocol >= 775) {
                                e->yaw = eyaw;
                            }
                            e->last_move = (double)GetTickCount() / 1000.0;
                        }
                    }
                    unlock(js);
                }
            } else if (id == id_destroy) { /* entity destroy */
                int n = mr_varint(&b);
                int k;
                lock(js);
                for (k = 0; k < n && !b.bad; ++k) {
                    int eid = mr_varint(&b);
                    ent_remove(js, eid);
                }
                unlock(js);
            } else if (id == id_system_chat) { /* system chat: NBT text + overlay bool */
                char text[512];
                char click[256];
                /* chat_component_nbt_ex keeps colour/style section codes and
                 * the click_event URL (server link text is often invisible). */
                chat_component_nbt_ex(frame + 1, frame_len > 0 ? frame_len - 1 : 0, text,
                                      sizeof(text), click, sizeof(click));
                if (text[0] != 0) {
                    chat_in_push(js, text, click);
                    mc_logf("join: system chat: %s", text);
                    if (click[0] != 0) {
                        mc_logf("join: system chat click: %s", click);
                    }
                }
            } else if (id == id_kick) { /* kick: NBT text component */
                char text[256];
                nbt_text(frame + 1, frame_len > 0 ? frame_len - 1 : 0, text, sizeof(text));
                if (text[0] == 0) {
                    _snprintf(text, sizeof(text), "服务器断开了连接（没有给出原因）");
                    text[sizeof(text) - 1] = 0;
                }
                trace_add("[join] 被服务器断开：%s", text);
                set_error(js, text);
                net_close(sock);
                return 0;
            } else if (id == id_login) { /* login (join game) */
                int entity = mr_int(&b);
                lock(js);
                js->entity_id = entity;
                unlock(js);
            } else if (id == id_view) { /* update view position (chunk centre) */
                int vx = mr_varint(&b);
                int vz = mr_varint(&b);
                lock(js);
                if (vx != js->view_x || vz != js->view_z) {
                    js->centre_dirty = true; /* the app re-centres the world */
                }
                js->view_x = vx;
                js->view_z = vz;
                unlock(js);
            } else {
                lock(js);
                js->ignored++;
                unlock(js);
            }
        }

        free(frame);
        guard++;

        /* keep the session open: the server sees us as a player who stays
         * connected, and chunks keep flowing while the world is displayed */
        if (guard > 20000000) { /* pure safety valve; a normal session is far below */
            break;
        }
    }

    net_close(sock);
    lock(js);
    if (js->phase != JOIN_FAILED && js->phase != JOIN_CANCELLED) {
        js->phase = JOIN_DONE;
    }
    mc_logf("join: 结束，收到 %d 个区块 / %d 方块", js->chunk_count, js->block_count);
    unlock(js);
    trace_add("[join] 会话结束：%d 区块，%d 方块", js->chunk_count, js->block_count);
    return 0;
}

bool join_start(JoinSession *js, const char *host, unsigned short port, const char *username,
                const char *uuid_undashed, const char *mc_access_token)
{
    if (!js->inited) {
        return false;
    }
    if (js->thread != NULL) {
        if (WaitForSingleObject(js->thread, 0) == WAIT_TIMEOUT) {
            return false; /* still running */
        }
        CloseHandle(js->thread);
        js->thread = NULL;
    }
    join_free_chunks(js);
    lock(js);
    InterlockedExchange(&js->cancel, 0);
    _snprintf(js->host, sizeof(js->host), "%s", host != NULL ? host : "");
    js->port = port;
    _snprintf(js->username, sizeof(js->username), "%s",
              username != NULL && username[0] != 0 ? username : "Player");
    _snprintf(js->uuid, sizeof(js->uuid), "%s", uuid_undashed != NULL ? uuid_undashed : "");
    _snprintf(js->mc_token, sizeof(js->mc_token), "%s",
              mc_access_token != NULL ? mc_access_token : "");
    js->encrypted = false;
    js->phase = JOIN_CONNECTING;
    js->error[0] = 0;
    if (js->protocol <= 0) {
        js->protocol = NET_PROTOCOL_VERSION; /* the app sets it from version.json */
    }
    js->keep_alives = 0;
    js->ignored = 0;
    js->batches = 0;
    js->inv_valid = false;
    js->inv_partial = false;
    js->inv_slot_count = 0;
    js->inv_state = 0;
    js->inv_rev++;
    js->cursor_valid = false;
    js->click_pending = 0;
    js->item_name_count = 0;
    js->pname_count = 0;
    js->teleport_pending = false;
    js->chat_in_count = 0;
    /* Entity bookkeeping is per connection: server entity ids restart at 1 on
     * every join, so keeping the old table both fills every slot and makes the
     * new ids collide with stale entries. Not resetting these was why a second
     * join never showed other players (and why we never appeared for them: the
     * server is only told "player loaded" once per process). */
    js->ent_count = 0;
    memset(js->ent, 0, sizeof(js->ent));
    js->entity_id = 0;
    js->player_loaded = false;
    InterlockedExchange(&js->loaded_pending, 0);
    js->respawned = false;
    js->health = 20.0f;
    js->food = 20.0f;
    js->saturation = 5.0f;
    js->xp_progress = 0.0f;
    js->xp_level = 0;
    js->xp_total = 0;
    js->status_valid = false;
    js->status_rev++;
    js->view_x = 0;
    js->view_z = 0;
    js->centre_dirty = false;
    js->chunks_kept = 0;
    js->chunk_rev_seq = 0;
    js->pos[0] = js->pos[1] = js->pos[2] = 0.0;
    js->game_mode = -1;
    js->game_mode_rev++;
    memset(js->pname, 0, sizeof(js->pname));
    memset(js->pname_uuid, 0, sizeof(js->pname_uuid));
    memset(js->inv_slots, 0, sizeof(js->inv_slots));
    memset(&js->cursor, 0, sizeof(js->cursor));
    memset(js->item_names, 0, sizeof(js->item_names));
    unlock(js);

    js->thread = CreateThread(NULL, 0, join_worker, js, 0, NULL);
    if (js->thread == NULL) {
        set_error(js, "无法创建连接线程");
        return false;
    }
    mc_logf("join: 开始连接 %s:%u 作为 %s", js->host, (unsigned)port, js->username);
    return true;
}

/* --------------------------------------------------------------- fill ------ */

int join_stream_world(JoinSession *js, World *w, int origin_cx, int origin_cz)
{
    int lx;
    int lz;
    int updated = 0;

    if (w == NULL || w->blocks == NULL) {
        return 0;
    }
    lock(js);
    for (lz = 0; lz < WORLD_CZ; ++lz) {
        for (lx = 0; lx < WORLD_CX; ++lx) {
            int cx = origin_cx + lx;
            int cz = origin_cz + lz;
            unsigned rev = world_chunk_rev(w, cx, cz);
            int i;
            for (i = 0; i < js->chunks_kept; ++i) {
                const JoinChunk *c = &js->chunk[i];
                if (c->cx != cx || c->cz != cz) {
                    continue;
                }
                if (c->blocks != NULL && c->rev != rev) {
                    world_apply_chunk(w, cx, cz, c->blocks, c->sections, c->rev);
                    updated++;
                }
                break;
            }
        }
    }
    unlock(js);
    return updated;
}

int join_fill_world(JoinSession *js, World *w, int *out_center_x, int *out_center_z)
{
    int i;
    int written = 0;
    int cx_sum = 0;
    int cz_sum = 0;
    int kept = 0;
    int ccx = 0;
    int ccz = 0;

    if (w == NULL || w->blocks == NULL) {
        return 0;
    }
    lock(js);
    if (js->chunks_kept <= 0) {
        unlock(js);
        return 0;
    }
    /* The caller normally passes the player's own chunk in ccx/ccz (see the
     * "world centred on .." log). Fall back to the view position the server
     * announced, then to the average of the chunk list. */
    ccx = *out_center_x;
    ccz = *out_center_z;
    if (ccx == 0 && ccz == 0) {
        if (js->view_x != 0 || js->view_z != 0) {
            ccx = js->view_x;
            ccz = js->view_z;
        }
    }
    if (ccx == 0 && ccz == 0) {
        for (i = 0; i < js->chunks_kept; ++i) {
            cx_sum += js->chunk[i].cx;
            cz_sum += js->chunk[i].cz;
            kept++;
        }
        ccx = kept > 0 ? cx_sum / kept : 0;
        ccz = kept > 0 ? cz_sum / kept : 0;
    }
    kept = 0;
    /* A teleport to another room fires before that room's chunks arrive. Wiping
     * the world then leaves the player floating in an empty void for a second,
     * so wait for at least one decoded chunk in the target window. */
    {
        int in_window = 0;
        for (i = 0; i < js->chunks_kept; ++i) {
            if (js->chunk[i].blocks != NULL && abs(js->chunk[i].cx - ccx) <= 4 &&
                abs(js->chunk[i].cz - ccz) <= 4) {
                in_window++;
            }
        }
        if (in_window == 0) {
            unlock(js);
            mc_logf("join: 中心 %d,%d 的区块还没到，保留现有世界", ccx, ccz);
            return 0;
        }
    }
    unlock(js);

    /* A one-shot fill rebuilds from scratch: clear once, anchor the window, then
     * let the incremental streamer copy every chunk revision. */
    world_clear_chunks(w);
    world_set_origin(w, ccx - WORLD_CX / 2, ccz - WORLD_CZ / 2);
    kept = join_stream_world(js, w, w->origin_cx, w->origin_cz);
    {
        size_t n = (size_t)w->sx * (size_t)w->sy * (size_t)w->sz;
        size_t k;
        for (k = 0; k < n; ++k) {
            if (w->blocks[k] != BLK_AIR) {
                written++;
            }
        }
    }
    world_compute_spawn(w);
    if (out_center_x != NULL) {
        *out_center_x = ccx;
    }
    if (out_center_z != NULL) {
        *out_center_z = ccz;
    }
    mc_logf("join: 出生点 (%.1f, %.1f, %.1f)", w->spawn.x, w->spawn.y, w->spawn.z);
    mc_logf("join: 世界填充 %d 方块（%d 区块）", written, kept);
    return written;
}

/* The server sends keep-alives (and time updates) continuously, so a long
 * silence means the link is dead even if our socket has not noticed yet. */
bool join_link_alive(JoinSession *js)
{
    DWORD now = GetTickCount();
    DWORD last = (DWORD)InterlockedCompareExchange(&js->last_rx, 0, 0);
    if (last == 0) {
        return true; /* still connecting */
    }
    return (now - last) < 35000u;
}
