#include "screen_inventory.h"

#include "blocktable.h"
#include "entitymodel.h"
#include "entityvisual.h"
#include "gfx3d.h"
#include "itemdb.h"
#include "log.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

/* ------------------------------------------------------------------ strings */

static const char *T_OVERLINE = "INVENTORY";
static const char *T_TITLE = "背包与合成";
static const char *T_SUB = "E / Esc 关闭 · 所有改动自动保存";
static const char *T_CATALOG = "物品目录";
static const char *T_SEARCH = "搜索";
static const char *T_SEARCH_HINT = "搜索物品…";
static const char *T_ITEMS = "物品";
static const char *T_RECIPES = "配方";
static const char *T_BACKPACK = "背包";
static const char *T_ARMOR = "护甲";
static const char *T_CRAFT = "合成 2×2";
static const char *T_MAIN = "物品栏";
static const char *T_HOTBAR = "快捷栏";
static const char *T_EMPTY_TITLE = "背包还是空的";
static const char *T_EMPTY_BODY = "在左侧目录里取物品，或去世界里挖方块";
static const char *T_NO_MATCH = "没有找到物品";
static const char *T_NO_MATCH_BODY = "换个关键词，或切到「全部」分类";
static const char *T_NO_RECIPE = "没有找到配方";
static const char *T_CAT_HINT = "滚轮滚动 · 左键取一组 · 右键取一个";
static const char *T_RECIPE_HINT = "点击配方会自动把材料放进合成格";
static const char *T_SAVED = "已保存";
static const char *T_UNSAVED = "未保存";
static const char *T_SAVE = "保存";
static const char *T_SORT = "整理";
static const char *T_ARMOR_NAMES[4] = {"头盔", "胸甲", "护腿", "靴子"};
static const char *T_ARMOR_DESC[4] = {"头盔槽 · 只能放头盔", "胸甲槽 · 只能放胸甲",
                                      "护腿槽 · 只能放护腿", "靴子槽 · 只能放靴子"};
static const char *T_IMMUTABLE_HINT = "左键拿起 / 放下 · 右键取半 / 放一个 · Shift 快速移动";

/* ------------------------------------------------------------------ helpers */

static Palette g_saved_pal;
static float g_mouse_x;
static float g_mouse_y;

static void inv_pal_push(void)
{
    g_saved_pal = g_pal;
    g_pal = g_inv_pal;
}

static void inv_pal_pop(void)
{
    g_pal = g_saved_pal;
}

static bool text_match(const char *hay, const char *needle)
{
    size_t n;
    size_t len;
    size_t i;
    size_t k;

    if (needle == NULL || needle[0] == 0) {
        return true;
    }
    if (hay == NULL) {
        return false;
    }
    n = strlen(needle);
    len = strlen(hay);
    if (len < n) {
        return false;
    }
    for (i = 0; i + n <= len; ++i) {
        for (k = 0; k < n; ++k) {
            char a = hay[i + k];
            char b = needle[k];
            if (a >= 'A' && a <= 'Z') {
                a = (char)(a + 32);
            }
            if (b >= 'A' && b <= 'Z') {
                b = (char)(b + 32);
            }
            if (a != b) {
                break;
            }
        }
        if (k == n) {
            return true;
        }
    }
    return false;
}

static void set_status(InventoryScreen *s, const char *text, bool error)
{
    _snprintf(s->status, sizeof(s->status), "%s", text);
    s->status[sizeof(s->status) - 1] = 0;
    s->status_t = 3.2f;
    s->status_error = error;
}

static void add_ripple(InventoryScreen *s, float x, float y)
{
    int i;
    int slot = -1;
    for (i = 0; i < INV_RIPPLE_MAX; ++i) {
        if (!s->ripples[i].active) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        slot = 0; /* replace the oldest */
        for (i = 1; i < INV_RIPPLE_MAX; ++i) {
            if (s->ripples[i].t > s->ripples[slot].t) {
                slot = i;
            }
        }
    }
    s->ripples[slot].x = x;
    s->ripples[slot].y = y;
    s->ripples[slot].t = 0.0f;
    s->ripples[slot].active = true;
}

static void update_ripples(InventoryScreen *s, float dt)
{
    int i;
    for (i = 0; i < INV_RIPPLE_MAX; ++i) {
        if (s->ripples[i].active) {
            s->ripples[i].t += dt;
            if (s->ripples[i].t > 0.5f) {
                s->ripples[i].active = false;
            }
        }
    }
}

static float clamp01f(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

/* ------------------------------------------------------------------ springs */

static void slot_anim_init(InvSlotAnim *a)
{
    memset(a, 0, sizeof(*a));
    a->s_scale = spring_make(1.0f, MC_SPATIAL_K_FAST, MC_SPATIAL_Z_FAST);
    a->s_layer = spring_make(0.0f, MC_EFFECTS_K_FAST, MC_EFFECTS_Z);
    a->scale = 1.0f;
}

static void slot_anim_step(InvSlotAnim *a, float dt, bool hover, bool press)
{
    float scale_target = press ? 0.94f : (hover ? 1.045f : 1.0f);
    float layer_target = press ? MC_STATE_PRESS : (hover ? MC_STATE_HOVER : 0.0f);
    spring_set(&a->s_scale, scale_target);
    a->scale = spring_step(&a->s_scale, dt);
    spring_set(&a->s_layer, layer_target);
    a->layer = spring_step(&a->s_layer, dt);
    if (a->flash > 0.0f) {
        a->flash = clamp01f(a->flash - dt * 3.6f);
    }
}

static InvSlotAnim *anim_for(InventoryScreen *s, int zone, int index)
{
    if (zone == INV_ZONE_MAIN && index >= 0 && index < INV_MAIN) {
        return &s->anim[index];
    }
    if (zone == INV_ZONE_HOTBAR && index >= 0 && index < INV_HOTBAR) {
        return &s->anim[INV_MAIN + index];
    }
    if (zone == INV_ZONE_ARMOR && index >= 0 && index < INV_ARMOR) {
        return &s->anim[INV_MAIN + INV_HOTBAR + index];
    }
    if (zone == INV_ZONE_CRAFT && index >= 0 && index < INV_CRAFT) {
        return &s->anim[INV_STORAGE + index];
    }
    if (zone == INV_ZONE_OUTPUT) {
        return &s->anim[INV_STORAGE + INV_CRAFT];
    }
    return NULL;
}

/* ------------------------------------------------------------------- layout */

static void inv_layout(InventoryScreen *s)
{
    float W = ui_w();
    float H = ui_h();
    float bar_h = 88.0f;
    float avail_w = W - 32.0f;
    float avail_h = H - bar_h - 16.0f;
    float k = fminf(1.0f, fminf(avail_w / 1068.0f, avail_h / 600.0f));
    float rail_w;
    float cat_w;
    float inv_w;
    float gap;
    float total;
    float x0;
    float y0;
    float content_h;
    float dy;
    float pad;
    float slot;
    float slot_gap;
    int i;

    if (k < 0.70f) {
        k = 0.70f;
    }
    rail_w = 88.0f * k;
    cat_w = 336.0f * k;
    inv_w = 628.0f * k;
    gap = 8.0f * k;
    total = rail_w + gap + cat_w + gap + inv_w;
    x0 = (W - total) * 0.5f;
    if (x0 < 16.0f) {
        x0 = 16.0f;
    }
    content_h = 600.0f * k;
    y0 = bar_h + (avail_h - content_h) * 0.5f;
    if (y0 < bar_h + 8.0f) {
        y0 = bar_h + 8.0f;
    }

    /* The opening spring slides the whole panel row up into place; doing it in
     * the layout (not at draw time) keeps hit-testing on the visible pixels. */
    dy = (1.0f - clamp01f(spring_val(&s->s_open))) * 22.0f;
    y0 += dy;

    s->k = k;
    s->pad = 20.0f * k;
    s->slot = 56.0f * k;
    s->slot_gap = 8.0f * k;
    s->cat_slot = 68.0f * k;
    s->cat_gap = 8.0f * k;

    s->panel_rail = rect(x0, y0, rail_w, content_h);
    s->panel_cat = rect(x0 + rail_w + gap, y0 + (content_h - 592.0f * k) * 0.5f, cat_w,
                        592.0f * k);
    s->panel_inv = rect(x0 + rail_w + gap + cat_w + gap, y0, inv_w, content_h);

    /* six 88x80 category tabs; the third one deliberately overlaps the catalogue */
    for (i = 0; i < ITEMCAT_COUNT; ++i) {
        s->tabs[i] = rect(x0, y0 + (float)i * (80.0f + 8.0f) * k, 88.0f * k, 80.0f * k);
    }
    s->tabs[2].x += 26.0f * k;

    /* ------------------------------------------------------------- catalogue */
    {
        float x = s->panel_cat.x + s->pad;
        float y = s->panel_cat.y + s->pad;
        float inner_w = s->panel_cat.w - s->pad * 2.0f;
        float bottom = rect_bottom(s->panel_cat) - s->pad;

        s->search_r = rect(x, y + 44.0f * k + 8.0f * k, inner_w, 56.0f * k);
        s->search_clear = rect(rect_right(s->search_r) - 42.0f * k,
                               rect_cy(s->search_r) - 20.0f * k, 40.0f * k, 40.0f * k);
        y = rect_bottom(s->search_r) + 8.0f * k;
        s->seg_item = rect(x, y, (inner_w - 2.0f * k) * 0.5f, 34.0f * k);
        s->seg_recipe = rect(rect_right(s->seg_item) + 2.0f * k, y, (inner_w - 2.0f * k) * 0.5f,
                             34.0f * k);
        y += 34.0f * k + 10.0f * k;
        y += 1.0f + 10.0f * k;
        s->cat_grid = rect(x, y, inner_w, bottom - y - 22.0f * k);
        if (s->cat_grid.h < 20.0f) {
            s->cat_grid.h = 20.0f;
        }
        s->cat_scroll_track = rect(rect_right(s->panel_cat) - 9.0f * k, s->cat_grid.y, 4.0f * k,
                                   s->cat_grid.h);
        s->cat_scroll_thumb = s->cat_scroll_track;
    }

    /* -------------------------------------------------------------- backpack */
    {
        float x = s->panel_inv.x + s->pad;
        float y = s->panel_inv.y + s->pad;
        float inner_w = s->panel_inv.w - s->pad * 2.0f;
        float top_h = 168.0f * k;
        float grid_w = 9.0f * s->slot + 8.0f * s->slot_gap;
        float grid_x;
        float armor_x;
        float craft_x;
        float row_h = s->slot + s->slot_gap;

        pad = s->pad;
        slot = s->slot;
        slot_gap = s->slot_gap;
        grid_x = s->panel_inv.x + (s->panel_inv.w - grid_w) * 0.5f;

        s->inv_header = rect(x, y, inner_w, 40.0f * k);
        s->btn_sort = rect(rect_right(s->inv_header) - 92.0f * k, y + 4.0f * k, 92.0f * k,
                           32.0f * k);
        y += 40.0f * k + 8.0f * k;

        s->avatar = rect(x, y, 188.0f * k, top_h);
        armor_x = rect_right(s->avatar) + 16.0f * k;
        s->armor_label = rect(armor_x, y, 118.0f * k, 16.0f * k);
        for (i = 0; i < INV_ARMOR; ++i) {
            s->armor[i] = rect(armor_x + (float)(i % 2) * row_h,
                               y + 20.0f * k + (float)(i / 2) * row_h, slot, slot);
        }
        craft_x = armor_x + 118.0f * k + 20.0f * k;
        s->craft_label = rect(craft_x, y, 118.0f * k, 16.0f * k);
        for (i = 0; i < INV_CRAFT; ++i) {
            s->craft[i] = rect(craft_x + (float)(i % 2) * row_h,
                               y + 20.0f * k + (float)(i / 2) * row_h, slot, slot);
        }
        s->craft_arrow = rect(craft_x + 118.0f * k + 8.0f * k,
                              y + 20.0f * k + (118.0f * k - 24.0f * k) * 0.5f, 24.0f * k,
                              24.0f * k);
        s->craft_out = rect(rect_right(s->craft_arrow) + 8.0f * k,
                            y + 20.0f * k + (118.0f * k - slot) * 0.5f, slot, slot);
        s->craft_hint = rect(craft_x, y + 20.0f * k + 118.0f * k + 2.0f * k,
                             s->panel_inv.w - (craft_x - s->panel_inv.x) - pad, 18.0f * k);

        y += top_h + 10.0f * k;
        /* divider */
        y += 1.0f + 12.0f * k;

        /* 3 x 9 main grid */
        for (i = 0; i < INV_MAIN; ++i) {
            s->backpack[i] = rect(grid_x + (float)(i % 9) * row_h,
                                  y + 20.0f * k + (float)(i / 9) * row_h, slot, slot);
        }
        y += 20.0f * k + 3.0f * slot + 2.0f * slot_gap + 12.0f * k;
        y += 1.0f + 12.0f * k;

        /* 1 x 9 hotbar */
        for (i = 0; i < INV_HOTBAR; ++i) {
            s->hotbar[i] = rect(grid_x + (float)i * row_h, y + 18.0f * k, slot, slot);
        }
    }

    /* ------------------------------------------------------------------ app bar */
    s->btn_close = rect(W - 32.0f - 44.0f, 20.0f, 44.0f, 44.0f);
    s->btn_save = rect(s->btn_close.x - 8.0f - 96.0f, 20.0f, 96.0f, 44.0f);
}

/* ------------------------------------------------------------------- filter */

static void build_filter(InventoryScreen *s)
{
    int id;
    s->filtered_count = 0;
    s->recipe_count = 0;
    if (s->recipe_mode) {
        int i;
        int n = inventory_recipe_count();
        for (i = 0; i < n && s->recipe_count < (int)(sizeof(s->recipes) / sizeof(s->recipes[0]));
             ++i) {
            const Recipe *r = inventory_recipe(i);
            if (r == NULL) {
                continue;
            }
            if (s->search.text[0] != 0 && !text_match(r->name, s->search.text) &&
                !text_match(r->hint, s->search.text)) {
                continue;
            }
            s->recipes[s->recipe_count++] = i;
        }
        return;
    }
    for (id = 1; id < MC_KIND_COUNT && s->filtered_count < INV_FILTER_MAX; ++id) {
        ItemInfo info = item_info((unsigned short)id);
        if (s->category != ITEMCAT_ALL && info.category != s->category) {
            continue;
        }
        if (s->search.text[0] != 0 && !text_match(info.name, s->search.text) &&
            !text_match(info.desc, s->search.text)) {
            continue;
        }
        s->filtered[s->filtered_count++] = id;
    }
    for (id = ITEM_SYNTH_BASE; id < ITEM_SYNTH_END && s->filtered_count < INV_FILTER_MAX; ++id) {
        ItemInfo info = item_info((unsigned short)id);
        if (s->category != ITEMCAT_ALL && info.category != s->category) {
            continue;
        }
        if (s->search.text[0] != 0 && !text_match(info.name, s->search.text) &&
            !text_match(info.desc, s->search.text)) {
            continue;
        }
        s->filtered[s->filtered_count++] = id;
    }
}

static float cat_content_height(const InventoryScreen *s)
{
    int n = s->recipe_mode ? s->recipe_count : s->filtered_count;
    int rows;
    float pitch;
    if (s->recipe_mode) {
        int per = 1;
        rows = (n + per - 1) / per;
        pitch = s->cat_slot + s->cat_gap;
    } else {
        int cols = 4;
        rows = (n + cols - 1) / cols;
        pitch = s->cat_slot + s->cat_gap;
    }
    if (rows <= 0) {
        return 0.0f;
    }
    return (float)rows * pitch - s->cat_gap;
}

static float cat_max_scroll(const InventoryScreen *s)
{
    float content = cat_content_height(s);
    float max = content - s->cat_grid.h;
    return max > 0.0f ? max : 0.0f;
}

static void clamp_scroll(InventoryScreen *s)
{
    float max = cat_max_scroll(s);
    if (s->scroll < 0.0f) {
        s->scroll = 0.0f;
    }
    if (s->scroll > max) {
        s->scroll = max;
    }
}

/* ---------------------------------------------------------------- hit-testing */

static bool point_in(Rect r, const Input *in)
{
    return in->mouse_in && rect_contains(r, in->mx_dp, in->my_dp);
}

static int catalog_index_at(InventoryScreen *s, const Input *in)
{
    float local_y;
    float pitch;
    int row;
    int col;

    if (!point_in(s->cat_grid, in)) {
        return -1;
    }
    pitch = s->recipe_mode ? (s->cat_slot + s->cat_gap) : (s->cat_slot + s->cat_gap);
    local_y = in->my_dp - s->cat_grid.y + s->scroll;
    if (local_y < 0.0f) {
        return -1;
    }
    row = (int)(local_y / pitch);
    if (row < 0) {
        return -1;
    }
    if (local_y - (float)row * pitch > s->cat_slot) {
        return -1;
    }
    if (s->recipe_mode) {
        col = 0;
        if (row >= s->recipe_count) {
            return -1;
        }
        return row;
    }
    col = (int)((in->mx_dp - s->cat_grid.x) / pitch);
    if (col < 0 || col >= 4) {
        return -1;
    }
    if (in->mx_dp - s->cat_grid.x - (float)col * pitch > s->cat_slot) {
        return -1;
    }
    {
        int idx = row * 4 + col;
        if (idx >= s->filtered_count) {
            return -1;
        }
        return idx;
    }
}

static void hit_test(InventoryScreen *s, Input *in)
{
    int i;
    s->hover_zone = -1;
    s->hover_index = -1;
    s->hover_recipe = -1;
    s->wants_hand = false;

    if (!in->mouse_in) {
        return;
    }
    if (point_in(s->btn_close, in) || point_in(s->btn_save, in) || point_in(s->btn_sort, in) ||
        point_in(s->search_r, in) || point_in(s->search_clear, in) ||
        point_in(s->seg_item, in) || point_in(s->seg_recipe, in)) {
        s->wants_hand = true;
    }
    for (i = 0; i < ITEMCAT_COUNT; ++i) {
        if (point_in(s->tabs[i], in)) {
            s->wants_hand = true;
        }
    }
    {
        int idx = catalog_index_at(s, in);
        if (idx >= 0) {
            s->wants_hand = true;
            if (s->recipe_mode) {
                s->hover_recipe = idx;
            } else {
                s->hover_zone = INV_ZONE_CATALOG;
                s->hover_index = idx;
            }
        }
    }
    if (point_in(s->cat_scroll_track, in)) {
        s->wants_hand = true;
    }
    for (i = 0; i < INV_MAIN; ++i) {
        if (point_in(s->backpack[i], in)) {
            s->hover_zone = INV_ZONE_MAIN;
            s->hover_index = i;
            s->wants_hand = true;
        }
    }
    for (i = 0; i < INV_HOTBAR; ++i) {
        if (point_in(s->hotbar[i], in)) {
            s->hover_zone = INV_ZONE_HOTBAR;
            s->hover_index = i;
            s->wants_hand = true;
        }
    }
    for (i = 0; i < INV_ARMOR; ++i) {
        if (point_in(s->armor[i], in)) {
            s->hover_zone = INV_ZONE_ARMOR;
            s->hover_index = i;
            s->wants_hand = true;
        }
    }
    for (i = 0; i < INV_CRAFT; ++i) {
        if (point_in(s->craft[i], in)) {
            s->hover_zone = INV_ZONE_CRAFT;
            s->hover_index = i;
            s->wants_hand = true;
        }
    }
    if (point_in(s->craft_out, in)) {
        s->hover_zone = INV_ZONE_OUTPUT;
        s->hover_index = 0;
        s->wants_hand = true;
    }
    if (s->hover_zone >= 0 || s->hover_recipe >= 0) {
        s->tooltip_t += 1.0f / 60.0f;
    } else {
        s->tooltip_t = 0.0f;
    }
}

/* -------------------------------------------------------------- slot actions */

static bool armor_slot_valid(const InventoryScreen *s, int index, unsigned short id)
{
    (void)s;
    return item_armor_slot(id) == index + 1;
}

static void slot_click(InventoryScreen *s, int zone, int index, bool right, bool shift)
{
    Inventory *inv = s->inv;
    ItemStack *dst = inv_slot(inv, zone, index);
    ItemStack *cur = &inv->cursor;
    int max;

    if (dst == NULL) {
        return;
    }
    if (shift && !right) {
        inventory_quick_move(inv, zone, index);
        add_ripple(s, g_mouse_x, g_mouse_y);
        return;
    }
    if (right) {
        if (cur->id == 0 && dst->id != 0) {
            int take = (dst->count + 1) / 2;
            cur->id = dst->id;
            cur->count = (uint8_t)take;
            dst->count = (uint8_t)(dst->count - take);
            if (dst->count == 0) {
                dst->id = 0;
            }
            inv->dirty = true;
        } else if (cur->id != 0) {
            if (zone == INV_ZONE_ARMOR && !armor_slot_valid(s, index, cur->id)) {
                set_status(s, T_ARMOR_DESC[index < 4 ? index : 0], true);
                return;
            }
            if (dst->id == 0 || (dst->id == cur->id && dst->count < item_max_stack(dst->id))) {
                if (dst->id == 0) {
                    dst->id = cur->id;
                    dst->count = 1;
                } else {
                    dst->count = (uint8_t)(dst->count + 1);
                }
                cur->count = (uint8_t)(cur->count - 1);
                if (cur->count == 0) {
                    cur->id = 0;
                }
                inv->dirty = true;
            }
        }
        return;
    }

    if (cur->id == 0 && dst->id != 0) {
        *cur = *dst;
        dst->id = 0;
        dst->count = 0;
        inv->dirty = true;
        return;
    }
    if (cur->id != 0 && dst->id == 0) {
        if (zone == INV_ZONE_ARMOR && !armor_slot_valid(s, index, cur->id)) {
            set_status(s, T_ARMOR_DESC[index < 4 ? index : 0], true);
            return;
        }
        *dst = *cur;
        cur->id = 0;
        cur->count = 0;
        inv->dirty = true;
        return;
    }
    if (cur->id != 0 && dst->id == cur->id) {
        max = item_max_stack(dst->id);
        if (dst->count < max) {
            int room = max - dst->count;
            int take = cur->count < room ? cur->count : room;
            dst->count = (uint8_t)(dst->count + take);
            cur->count = (uint8_t)(cur->count - take);
            if (cur->count == 0) {
                cur->id = 0;
            }
            inv->dirty = true;
        }
        return;
    }
    if (cur->id != 0 && dst->id != 0 && cur->id != dst->id) {
        ItemStack tmp;
        if (zone == INV_ZONE_ARMOR) {
            if (!armor_slot_valid(s, index, cur->id) ||
                !armor_slot_valid(s, index, dst->id)) {
                set_status(s, T_ARMOR_DESC[index < 4 ? index : 0], true);
                return;
            }
        }
        tmp = *dst;
        *dst = *cur;
        *cur = tmp;
        inv->dirty = true;
    }
}

static void catalog_click(InventoryScreen *s, bool right)
{
    int idx = s->hover_index;
    int i;
    if (s->recipe_mode) {
        const Recipe *r;
        char msg[160];
        if (s->hover_recipe < 0) {
            return;
        }
        i = s->recipes[s->hover_recipe];
        r = inventory_recipe(i);
        inventory_fill_recipe(s->inv, r, msg, sizeof(msg));
        set_status(s, msg, false);
        s->dirty_timer = 0.0f;
        return;
    }
    if (idx < 0 || idx >= s->filtered_count) {
        return;
    }
    if (!s->inv->creative) {
        set_status(s, "生存模式：物品目录不能直接取物，请自己采集", true);
        return;
    }
    {
        int id = s->filtered[idx];
        int want = right ? 1 : item_max_stack((unsigned short)id);
        int added = inventory_add(s->inv, (unsigned short)id, want);
        char msg[160];
        if (added <= 0) {
            set_status(s, "背包已满，先整理出空位", true);
        } else if (added < want) {
            _snprintf(msg, sizeof(msg), "只装下「%s」×%d，背包快满了", item_name((unsigned short)id),
                      added);
            msg[sizeof(msg) - 1] = 0;
            set_status(s, msg, true);
        } else {
            _snprintf(msg, sizeof(msg), "已放入「%s」×%d", item_name((unsigned short)id), added);
            msg[sizeof(msg) - 1] = 0;
            set_status(s, msg, false);
        }
        s->dirty_timer = 0.0f;
    }
}

/* The mouse position is needed by the click handlers after hit-testing; keeping
 * it on the screen avoids threading Input through every small helper. */

/* ---------------------------------------------------------------- lifecycle */

void inventory_screen_init(InventoryScreen *s)
{
    int i;
    memset(s, 0, sizeof(*s));
    s->open = false;
    s->closing = false;
    s->finished = true;
    s->s_open = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    s->s_scrim = spring_make(0.0f, MC_EFFECTS_K_DEFAULT, MC_EFFECTS_Z);
    s->s_rail = spring_make(0.0f, MC_SPATIAL_K_FAST, MC_SPATIAL_Z_FAST);
    s->s_cat = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    s->s_inv = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    tf_init(&s->search, 48, false);
    btn_init(&s->b_close, 1.0f);
    btn_init(&s->b_save, 1.0f);
    btn_init(&s->b_sort, 1.0f);
    for (i = 0; i < INV_ANIM_COUNT; ++i) {
        slot_anim_init(&s->anim[i]);
    }
    for (i = 0; i < 36; ++i) {
        slot_anim_init(&s->cat_anim[i]);
    }
    for (i = 0; i < ITEMCAT_COUNT; ++i) {
        memset(&s->tab_anim[i], 0, sizeof(s->tab_anim[i]));
        s->tab_anim[i].s_scale = spring_make(1.0f, MC_SPATIAL_K_FAST, MC_SPATIAL_Z_FAST);
        s->tab_anim[i].s_layer = spring_make(0.0f, MC_EFFECTS_K_FAST, MC_EFFECTS_Z);
        s->tab_anim[i].scale = 1.0f;
    }
    s->category = ITEMCAT_ALL;
    s->hover_zone = -1;
    s->hover_index = -1;
    s->status_t = 0.0f;
    s->tooltip_t = 0.0f;
}

void inventory_screen_enter(InventoryScreen *s, Inventory *inv, const char *player)
{
    s->inv = inv;
    s->open = true;
    s->closing = false;
    s->finished = false;
    s->request_close = false;
    s->was_open = true;
    s->t = 0.0f;
    s->scroll = 0.0f;
    s->recipe_mode = false;
    s->search.focused = false;
    s->search.text[0] = 0;
    s->search.len = 0;
    s->status_t = 0.0f;
    s->status[0] = 0;
    s->dirty_timer = 0.0f;
    s->hotbar_flash = -1;
    s->hotbar_flash_t = 0.0f;
    s->tooltip_t = 0.0f;
    s->hover_zone = -1;
    s->hover_index = -1;
    s->hover_recipe = -1;
    s->wants_hand = false;
    s->player[0] = 0;
    if (player != NULL && player[0] != 0) {
        _snprintf(s->player, sizeof(s->player), "%s", player);
        s->player[sizeof(s->player) - 1] = 0;
    } else {
        _snprintf(s->player, sizeof(s->player), "%s", "玩家");
    }
    spring_jump(&s->s_open, 0.0f);
    spring_set(&s->s_open, 1.0f);
    spring_jump(&s->s_scrim, 0.0f);
    spring_set(&s->s_scrim, 1.0f);
    spring_jump(&s->s_rail, 0.0f);
    spring_set(&s->s_rail, 1.0f);
    spring_jump(&s->s_cat, 0.0f);
    spring_set(&s->s_cat, 1.0f);
    spring_jump(&s->s_inv, 0.0f);
    spring_set(&s->s_inv, 1.0f);
    {
        int i;
        for (i = 0; i < INV_RIPPLE_MAX; ++i) {
            s->ripples[i].active = false;
        }
    }
    if (s->inv != NULL) {
        inventory_return_cursor(s->inv);
    }
}

static void begin_close(InventoryScreen *s)
{
    if (s->closing || !s->open) {
        return;
    }
    inventory_return_cursor(s->inv);
    if (s->inv->cursor.id != 0) {
        set_status(s, "背包已满，先把光标里的物品放下再关闭", true);
        s->request_close = false;
        return;
    }
    s->closing = true;
    s->request_close = false;
    spring_set(&s->s_open, 0.0f);
    spring_set(&s->s_scrim, 0.0f);
    if (s->inv->dirty) {
        inventory_save(s->inv);
    }
}

/* ------------------------------------------------------------------ update */

static void update_button_anims(InventoryScreen *s, float dt)
{
    btn_animate(&s->b_close, dt, false, 1.06f);
    btn_animate(&s->b_save, dt, false, 1.03f);
    btn_animate(&s->b_sort, dt, false, 1.03f);
}

static void update_hover_anims(InventoryScreen *s, Input *in, float dt)
{
    int i;
    for (i = 0; i < INV_ANIM_COUNT; ++i) {
        bool hover = false;
        bool press = false;
        int zone = s->hover_zone;
        int index = s->hover_index;
        if (zone == INV_ZONE_MAIN) {
            hover = (i == index);
        } else if (zone == INV_ZONE_HOTBAR) {
            hover = (i == INV_MAIN + index);
        } else if (zone == INV_ZONE_ARMOR) {
            hover = (i == INV_MAIN + INV_HOTBAR + index);
        } else if (zone == INV_ZONE_CRAFT) {
            hover = (i == INV_STORAGE + index);
        } else if (zone == INV_ZONE_OUTPUT) {
            hover = (i == INV_STORAGE + INV_CRAFT);
        }
        press = hover && (in->down || s->anim[i].flash > 0.05f);
        slot_anim_step(&s->anim[i], dt, hover, press);
    }
    for (i = 0; i < 36; ++i) {
        bool hover = false;
        bool press = false;
        if (!s->recipe_mode && s->hover_zone == INV_ZONE_CATALOG && s->hover_index >= 0 &&
            (s->hover_index % 36) == i) {
            hover = true;
        }
        if (s->recipe_mode && s->hover_recipe == i) {
            hover = true;
        }
        press = hover && (in->down || s->cat_anim[i].flash > 0.05f);
        slot_anim_step(&s->cat_anim[i], dt, hover, press);
    }
    for (i = 0; i < ITEMCAT_COUNT; ++i) {
        bool hover = point_in(s->tabs[i], in);
        float target = hover ? 1.03f : 1.0f;
        spring_set(&s->tab_anim[i].s_scale, target);
        s->tab_anim[i].scale = spring_step(&s->tab_anim[i].s_scale, dt);
        spring_set(&s->tab_anim[i].s_layer, hover ? MC_STATE_HOVER : 0.0f);
        s->tab_anim[i].layer = spring_step(&s->tab_anim[i].s_layer, dt);
    }
}

void inventory_screen_update(InventoryScreen *s, Input *in, float dt)
{
    bool consumed = false;
    int i;

    if (!s->open) {
        return;
    }
    s->t += dt;
    g_mouse_x = in->mx_dp;
    g_mouse_y = in->my_dp;
    if (s->status_t > 0.0f) {
        s->status_t -= dt;
    }
    if (s->hotbar_flash_t > 0.0f) {
        s->hotbar_flash_t -= dt;
    }
    update_ripples(s, dt);

    spring_set(&s->s_open, s->closing ? 0.0f : 1.0f);
    spring_step(&s->s_open, dt);
    spring_set(&s->s_scrim, s->closing ? 0.0f : 1.0f);
    spring_step(&s->s_scrim, dt);
    spring_set(&s->s_rail, s->closing ? 0.0f : 1.0f);
    spring_step(&s->s_rail, dt);
    spring_set(&s->s_cat, s->closing ? 0.0f : 1.0f);
    spring_step(&s->s_cat, dt);
    spring_set(&s->s_inv, s->closing ? 0.0f : 1.0f);
    spring_step(&s->s_inv, dt);

    inv_layout(s);
    build_filter(s);
    clamp_scroll(s);
    hit_test(s, in);

    if (s->closing) {
        if (spring_val(&s->s_open) < 0.01f) {
            s->open = false;
            s->finished = true;
            s->closing = false;
        }
        hit_test(s, in);
        update_button_anims(s, dt);
        update_hover_anims(s, in, dt);
        return;
    }

    if (in->key_pressed[VK_ESCAPE] || in->key_pressed[VK_BROWSER_BACK]) {
        s->request_close = true;
    } else if (in->key_pressed['E'] && !s->search.focused) {
        s->request_close = true;
    }
    if ((in->keys[VK_CONTROL] && in->key_pressed['F']) || in->key_pressed[VK_OEM_2]) {
        s->search.focused = true;
    }
    if (in->keys[VK_CONTROL] && in->key_pressed['S']) {
        if (inventory_save(s->inv)) {
            set_status(s,
                       inventory_persist_enabled()
                           ? "已保存到 inventory.dat"
                           : "联机背包以服务器为准，本次不写入本地",
                       false);
        } else {
            set_status(s, "保存失败，请查看 mc.log", true);
        }
    }

    /* search field */
    {
        bool hover = false;
        if (tf_edit(&s->search, s->search_r, in, dt, true, &hover)) {
            s->scroll = 0.0f;
            build_filter(s);
            clamp_scroll(s);
        }
    }
    if (point_in(s->search_clear, in) && s->search.text[0] != 0 && in->pressed) {
        s->search.text[0] = 0;
        s->search.len = 0;
        s->search.focused = true;
        s->scroll = 0.0f;
        build_filter(s);
        clamp_scroll(s);
        add_ripple(s, in->mx_dp, in->my_dp);
        consumed = true;
    }

    /* top buttons */
    if (btn_interact(&s->b_save, s->btn_save, true, in, false, false, &s->wants_hand)) {
        if (inventory_save(s->inv)) {
            set_status(s,
                       inventory_persist_enabled()
                           ? "已保存到 inventory.dat"
                           : "联机背包以服务器为准，本次不写入本地",
                       false);
        } else {
            set_status(s, "保存失败，请查看 mc.log", true);
        }
        add_ripple(s, rect_cx(s->btn_save), rect_cy(s->btn_save));
    }
    if (btn_interact(&s->b_close, s->btn_close, true, in, false, false, &s->wants_hand)) {
        s->request_close = true;
    }

    /* category rail: drawn in front of the catalogue, so it owns these clicks */
    for (i = 0; i < ITEMCAT_COUNT; ++i) {
        if (point_in(s->tabs[i], in) && in->pressed) {
            s->category = i;
            s->recipe_mode = false;
            s->scroll = 0.0f;
            s->search.focused = false;
            add_ripple(s, in->mx_dp, in->my_dp);
            consumed = true;
        }
    }

    /* catalogue mode toggle */
    if (point_in(s->seg_item, in) && in->pressed) {
        s->recipe_mode = false;
        s->scroll = 0.0f;
        add_ripple(s, in->mx_dp, in->my_dp);
        consumed = true;
    }
    if (point_in(s->seg_recipe, in) && in->pressed) {
        s->recipe_mode = true;
        s->scroll = 0.0f;
        add_ripple(s, in->mx_dp, in->my_dp);
        consumed = true;
    }

    /* wheel over the catalogue */
    if (point_in(s->cat_grid, in) && in->wheel != 0.0f) {
        s->scroll -= in->wheel * (s->cat_slot + s->cat_gap);
        clamp_scroll(s);
    }
    /* scrollbar drag */
    if (in->pressed && point_in(s->cat_scroll_thumb, in)) {
        s->scroll_drag = true;
        s->scroll_drag_y = in->my_dp;
        s->scroll_drag_start = s->scroll;
        s->wants_hand = true;
    }
    if (!in->down) {
        s->scroll_drag = false;
    }
    if (s->scroll_drag) {
        float max = cat_max_scroll(s);
        float track = s->cat_grid.h - s->cat_scroll_thumb.h;
        if (track > 1.0f && max > 0.0f) {
            s->scroll = s->scroll_drag_start + (in->my_dp - s->scroll_drag_y) * max / track;
            clamp_scroll(s);
        }
    }

    /* catalogue card click */
    if (!consumed && s->hover_zone == INV_ZONE_CATALOG && in->pressed) {
        int fi = s->hover_index;
        catalog_click(s, in->click_right && !in->click_left);
        if (fi >= 0) {
            s->cat_anim[fi % 36].flash = 1.0f;
        }
        add_ripple(s, in->mx_dp, in->my_dp);
        consumed = true;
    } else if (!consumed && s->recipe_mode && s->hover_recipe >= 0 && in->pressed) {
        catalog_click(s, false);
        s->cat_anim[s->hover_recipe].flash = 1.0f;
        add_ripple(s, in->mx_dp, in->my_dp);
        consumed = true;
    }

    /* inventory slots */
    if (!consumed && s->hover_zone >= 0 && in->pressed) {
        int zone = s->hover_zone;
        int index = s->hover_index;
        if (zone == INV_ZONE_OUTPUT) {
            char msg[160];
            int made = inventory_craft(s->inv, in->keys[VK_SHIFT] ? 64 : 1, msg, sizeof(msg));
            set_status(s, msg, made <= 0);
            s->dirty_timer = 0.0f;
            s->anim[INV_STORAGE + INV_CRAFT].flash = 1.0f;
        } else {
            bool right = in->click_right && !in->click_left;
            bool shift = in->keys[VK_SHIFT];
            InvSlotAnim *a = anim_for(s, zone, index);
            /* Clicking the little number badge selects a hotbar slot; clicking
             * the rest of the slot still moves the stack. */
            if (zone == INV_ZONE_HOTBAR && index >= 0) {
                Rect hb = s->hotbar[index];
                Rect badge = rect(hb.x, hb.y, 16.0f * s->k, 16.0f * s->k);
                if (rect_contains(badge, in->mx_dp, in->my_dp)) {
                    s->inv->selected = index;
                    s->hotbar_flash = index;
                    s->hotbar_flash_t = 0.5f;
                    if (a != NULL) {
                        a->flash = 1.0f;
                    }
                    add_ripple(s, in->mx_dp, in->my_dp);
                    consumed = true;
                }
            }
            if (!consumed) {
                slot_click(s, zone, index, right, shift);
                if (a != NULL) {
                    a->flash = 1.0f;
                }
                add_ripple(s, in->mx_dp, in->my_dp);
            }
        }
        add_ripple(s, in->mx_dp, in->my_dp);
    }

    /* number keys select the hotbar; the same selection drives the HUD */
    for (i = 0; i < 9; ++i) {
        char key = (char)('1' + i);
        if (in->key_pressed[(unsigned char)key]) {
            s->inv->selected = i;
            s->hotbar_flash = i;
            s->hotbar_flash_t = 0.6f;
        }
    }
    if (s->inv->selected < 0 || s->inv->selected >= INV_HOTBAR) {
        s->inv->selected = 0;
    }

    /* inventory header sort button */
    if (btn_interact(&s->b_sort, s->btn_sort, true, in, false, false, &s->wants_hand)) {
        inventory_sort(s->inv);
        set_status(s, "背包已整理：相同物品合并到一起", false);
        add_ripple(s, rect_cx(s->btn_sort), rect_cy(s->btn_sort));
    }

    /* automatic save: one short debounce keeps disk writes out of the click path */
    if (s->inv->dirty) {
        s->dirty_timer += dt;
        if (s->dirty_timer > 1.4f) {
            inventory_save(s->inv);
            s->dirty_timer = 0.0f;
        }
    } else {
        s->dirty_timer = 0.0f;
    }

    if (s->request_close) {
        begin_close(s);
    }

    if (s->inv->cursor.id != 0) {
        s->tooltip_t = 0.0f;
    }
    update_button_anims(s, dt);
    update_hover_anims(s, in, dt);
}

/* ------------------------------------------------------------------- draw */

static float slot_radius(const InventoryScreen *s)
{
    float r = 10.0f * s->k;
    return r < 7.0f ? 7.0f : r;
}

static void panel_bg(const InventoryScreen *s, Rect r)
{
    float rad = 20.0f * s->k;
    if (rad < 12.0f) {
        rad = 12.0f;
    }
    ui_shadow(rect_inset(r, -2.0f), corners_all(rad + 2.0f), 30.0f * s->k,
              color_alpha(g_pal.shadow, 0.40f));
    ui_fill(r, corners_all(rad), g_pal.surface_container_low);
    ui_stroke(r, corners_all(rad), 1.0f, color_alpha(g_pal.outline_variant, 0.60f));
}

static void draw_divider(Rect panel, float y, float k)
{
    Rect r = rect(panel.x + 16.0f * k, y, panel.w - 32.0f * k, 1.0f);
    ui_fill(r, corners_all(0.5f), color_alpha(g_pal.outline_variant, 0.70f));
}

static void draw_chip(Rect r, const char *text, bool accent)
{
    const TextStyle *st = type_style(TS_LABEL_SMALL, false);
    float rad = r.h * 0.30f;
    ui_fill(r, corners_all(rad), accent ? g_pal.primary_container : g_pal.surface_container_high);
    ui_stroke(r, corners_all(rad), 1.0f,
              color_alpha(accent ? g_pal.on_primary_container : g_pal.outline_variant, 0.45f));
    ui_text_center_in(r, text, st, accent ? g_pal.on_primary_container : g_pal.on_surface_variant);
}

static bool has_ripple_in(const InventoryScreen *s, Rect r)
{
    int i;
    for (i = 0; i < INV_RIPPLE_MAX; ++i) {
        if (s->ripples[i].active && rect_contains(r, s->ripples[i].x, s->ripples[i].y)) {
            return true;
        }
    }
    return false;
}

static void draw_ripples_in(const InventoryScreen *s, Rect r, float radius)
{
    int i;
    if (!has_ripple_in(s, r)) {
        return;
    }
    ui_clip_round_push(r, radius);
    for (i = 0; i < INV_RIPPLE_MAX; ++i) {
        const InvRipple *rp = &s->ripples[i];
        float p;
        float rad;
        if (!rp->active || !rect_contains(r, rp->x, rp->y)) {
            continue;
        }
        p = clamp01f(rp->t / 0.5f);
        rad = 6.0f + p * r.w * 0.78f;
        ui_fill(rect(rp->x - rad, rp->y - rad, rad * 2.0f, rad * 2.0f), corners_all(rad),
                color_alpha(g_pal.primary, 0.20f * (1.0f - p)));
    }
    ui_clip_round_pop();
}

/* ----------------------------------------------------------------- item art */

static void draw_synth_icon(const ItemInfo *info, Rect box, float alpha)
{
    float u = box.w;
    Color base = color_hex(info->color, alpha);
    Color light = color_mix(base, color_rgba(1.0f, 1.0f, 1.0f, alpha), 0.32f);
    Color dark = color_mix(base, color_rgba(0.0f, 0.0f, 0.0f, alpha), 0.32f);

    switch (info->icon) {
    case INV_ICON_STICK: {
        Rect a = rect(box.x + u * 0.20f, box.y + u * 0.44f, u * 0.62f, u * 0.12f);
        Rect b = rect(box.x + u * 0.20f, box.y + u * 0.44f, u * 0.62f, u * 0.12f);
        ui_fill_rot(a, corners_all(u * 0.05f), mc_radians(58.0f), base);
        ui_fill_rot(b, corners_all(u * 0.05f), mc_radians(-58.0f), light);
        break;
    }
    case INV_ICON_INGOT: {
        Corners c;
        c.tl = u * 0.22f;
        c.tr = u * 0.10f;
        c.br = u * 0.10f;
        c.bl = u * 0.22f;
        ui_fill(rect(box.x + u * 0.16f, box.y + u * 0.50f, u * 0.68f, u * 0.24f), c, dark);
        c.tl = u * 0.12f;
        c.tr = u * 0.06f;
        c.br = u * 0.06f;
        c.bl = u * 0.12f;
        ui_fill(rect(box.x + u * 0.24f, box.y + u * 0.30f, u * 0.54f, u * 0.22f), c, base);
        ui_fill(rect(box.x + u * 0.30f, box.y + u * 0.34f, u * 0.26f, u * 0.05f),
                corners_all(u * 0.02f), light);
        break;
    }
    case INV_ICON_GEM: {
        Rect gem = rect(box.x + u * 0.26f, box.y + u * 0.26f, u * 0.48f, u * 0.48f);
        ui_fill_rot(gem, corners_all(u * 0.08f), mc_radians(45.0f), base);
        ui_fill_rot(rect(gem.x + u * 0.10f, gem.y + u * 0.10f, u * 0.16f, u * 0.16f),
                    corners_all(u * 0.04f), mc_radians(45.0f),
                    color_alpha(light, alpha * 0.85f));
        break;
    }
    case INV_ICON_COAL: {
        ui_fill(rect(box.x + u * 0.22f, box.y + u * 0.34f, u * 0.38f, u * 0.34f),
                corners_all(u * 0.16f), dark);
        ui_fill(rect(box.x + u * 0.40f, box.y + u * 0.26f, u * 0.34f, u * 0.30f),
                corners_all(u * 0.14f), base);
        ui_fill(rect(box.x + u * 0.34f, box.y + u * 0.52f, u * 0.30f, u * 0.26f),
                corners_all(u * 0.12f), color_mix(base, color_rgba(1, 1, 1, alpha), 0.14f));
        break;
    }
    case INV_ICON_HELMET:
    case INV_ICON_CHESTPLATE:
    case INV_ICON_LEGGINGS:
    case INV_ICON_BOOTS: {
        IconKind kind = (IconKind)(ICON_HELMET + (int)(info->icon - INV_ICON_HELMET));
        draw_icon(kind, box, base);
        break;
    }
    case INV_ICON_APPLE: {
        ui_fill(rect(box.x + u * 0.26f, box.y + u * 0.30f, u * 0.48f, u * 0.48f),
                corners_all(u * 0.22f), base);
        ui_fill(rect(box.x + u * 0.44f, box.y + u * 0.20f, u * 0.08f, u * 0.14f),
                corners_all(u * 0.03f), color_hex(0x6B4A2A, alpha));
        ui_fill_rot(rect(box.x + u * 0.52f, box.y + u * 0.20f, u * 0.20f, u * 0.10f),
                    corners_all(u * 0.05f), mc_radians(-28.0f),
                    color_hex(0x6FA84B, alpha));
        ui_fill(rect(box.x + u * 0.34f, box.y + u * 0.40f, u * 0.08f, u * 0.12f),
                corners_all(u * 0.04f), color_alpha(light, alpha * 0.7f));
        break;
    }
    case INV_ICON_BREAD: {
        ui_fill(rect(box.x + u * 0.18f, box.y + u * 0.34f, u * 0.64f, u * 0.36f),
                corners_all(u * 0.16f), base);
        ui_fill_rot(rect(box.x + u * 0.30f, box.y + u * 0.38f, u * 0.10f, u * 0.26f),
                    corners_all(u * 0.04f), mc_radians(24.0f), dark);
        ui_fill_rot(rect(box.x + u * 0.48f, box.y + u * 0.38f, u * 0.10f, u * 0.26f),
                    corners_all(u * 0.04f), mc_radians(24.0f), dark);
        ui_fill_rot(rect(box.x + u * 0.66f, box.y + u * 0.38f, u * 0.10f, u * 0.26f),
                    corners_all(u * 0.04f), mc_radians(24.0f), dark);
        break;
    }
    case INV_ICON_SWORD: {
        ui_fill_rot(rect(box.x + u * 0.24f, box.y + u * 0.56f, u * 0.52f, u * 0.09f),
                    corners_all(u * 0.03f), mc_radians(-45.0f), color_hex(0x8A6A43, alpha));
        ui_fill_rot(rect(box.x + u * 0.38f, box.y + u * 0.10f, u * 0.46f, u * 0.09f),
                    corners_all(u * 0.03f), mc_radians(-45.0f), base);
        ui_fill_rot(rect(box.x + u * 0.40f, box.y + u * 0.40f, u * 0.30f, u * 0.08f),
                    corners_all(u * 0.03f), mc_radians(-45.0f), dark);
        break;
    }
    case INV_ICON_PICKAXE: {
        ui_fill_rot(rect(box.x + u * 0.46f, box.y + u * 0.32f, u * 0.12f, u * 0.52f),
                    corners_all(u * 0.04f), mc_radians(28.0f), color_hex(0x8A6A43, alpha));
        ui_fill_rot(rect(box.x + u * 0.20f, box.y + u * 0.24f, u * 0.60f, u * 0.11f),
                    corners_all(u * 0.04f), mc_radians(8.0f), base);
        ui_fill_rot(rect(box.x + u * 0.20f, box.y + u * 0.24f, u * 0.20f, u * 0.11f),
                    corners_all(u * 0.04f), mc_radians(38.0f), dark);
        break;
    }
    case INV_ICON_AXE: {
        ui_fill_rot(rect(box.x + u * 0.46f, box.y + u * 0.28f, u * 0.12f, u * 0.56f),
                    corners_all(u * 0.04f), mc_radians(24.0f), color_hex(0x8A6A43, alpha));
        ui_fill_rot(rect(box.x + u * 0.30f, box.y + u * 0.22f, u * 0.36f, u * 0.30f),
                    corners_all(u * 0.08f), mc_radians(12.0f), base);
        ui_fill_rot(rect(box.x + u * 0.30f, box.y + u * 0.22f, u * 0.16f, u * 0.30f),
                    corners_all(u * 0.06f), mc_radians(12.0f), light);
        break;
    }
    case INV_ICON_SHOVEL:
    default: {
        ui_fill_rot(rect(box.x + u * 0.46f, box.y + u * 0.26f, u * 0.12f, u * 0.58f),
                    corners_all(u * 0.04f), mc_radians(20.0f), color_hex(0x8A6A43, alpha));
        ui_fill_rot(rect(box.x + u * 0.38f, box.y + u * 0.22f, u * 0.28f, u * 0.22f),
                    corners_all(u * 0.10f), mc_radians(20.0f), base);
        break;
    }
    }
}

static void draw_item_stack(InventoryScreen *s, const ItemStack *st, Rect box, float alpha)
{
    ItemInfo info = item_info(st->id);
    Rect icon;
    char num[12];
    const TextStyle *label = type_style(TS_LABEL_SMALL, false);
    int item_layer = -1;

    if (st->id == 0 || st->count == 0) {
        return;
    }
    icon = rect_inset(box, box.w * (info.kind == ITEMK_BLOCK ? 0.16f : 0.10f));
    if (info.kind != ITEMK_BLOCK) {
        const char *tex_name = item_texture_name(st->id);
        if (tex_name != NULL) {
            item_layer = itemdb_layer(tex_name);
        }
    }
    if (info.kind == ITEMK_BLOCK && info.block != 0) {
        ui_set_texture_array(tex_block_array());
        ui_tex(icon, corners_all(box.w * 0.10f), (float)info.tex, color_rgba(1, 1, 1, alpha));
        ui_fill_grad(icon, corners_all(box.w * 0.10f), color_rgba(0, 0, 0, 0.02f),
                     color_rgba(0, 0, 0, 0.18f * alpha));
        ui_stroke(icon, corners_all(box.w * 0.10f), 1.0f,
                  color_alpha(g_pal.outline_variant, 0.30f * alpha));
    } else if (item_layer >= 0 && itemdb_texture() != 0) {
        ui_set_texture_array(itemdb_texture());
        ui_tex(icon, corners_all(box.w * 0.08f), (float)item_layer,
               color_rgba(1, 1, 1, alpha));
        ui_set_texture_array(tex_block_array());
    } else {
        ui_set_texture_array(tex_block_array());
        draw_synth_icon(&info, icon, alpha);
    }
    if (st->count > 1) {
        float tw;
        Rect badge;
        _snprintf(num, sizeof(num), "%d", (int)st->count);
        num[sizeof(num) - 1] = 0;
        tw = ui_text_width(num, label);
        badge = rect(rect_right(box) - tw - 10.0f, rect_bottom(box) - 15.0f, tw + 7.0f, 13.0f);
        ui_fill(badge, corners_all(4.0f), color_alpha(g_pal.surface_container_lowest, 0.88f));
        ui_text(badge.x + 3.5f, badge.y - 1.0f, num, label, g_pal.on_surface);
    }
    (void)s;
}

static IconKind armor_placeholder(int index)
{
    switch (index) {
    case 0:
        return ICON_HELMET;
    case 1:
        return ICON_CHESTPLATE;
    case 2:
        return ICON_LEGGINGS;
    default:
        return ICON_BOOTS;
    }
}

static void draw_slot(InventoryScreen *s, Rect base, ItemStack *st, InvSlotAnim *a, bool selected,
                      bool output, int placeholder, int hotbar_no)
{
    float sc = a != NULL ? a->scale : 1.0f;
    float rad = slot_radius(s);
    Rect r = rect(rect_cx(base) - base.w * sc * 0.5f, rect_cy(base) - base.h * sc * 0.5f,
                  base.w * sc, base.h * sc);
    bool matched = false;
    unsigned short out = 0;
    int out_count = 0;
    int times = 0;
    char name[64];

    if (output) {
        matched = inventory_recipe_match(s->inv, &out, &out_count, name, sizeof(name), &times);
    }

    if (selected) {
        ui_fill(r, corners_all(rad),
                color_mix(g_pal.surface_container_high, g_pal.primary_container, 0.55f));
    } else {
        ui_fill(r, corners_all(rad), g_pal.surface_container_high);
    }
    if (a != NULL && a->layer > 0.0f) {
        ui_fill(r, corners_all(rad), color_alpha(g_pal.on_surface, a->layer));
    }
    if (selected) {
        ui_stroke(r, corners_all(rad), 2.0f, g_pal.primary);
    } else if (output && matched) {
        ui_stroke(r, corners_all(rad), 2.0f, g_pal.primary);
    } else if (a != NULL && a->layer > 0.0f) {
        ui_stroke(r, corners_all(rad), 1.5f, color_alpha(g_pal.primary, 0.65f));
    } else {
        ui_stroke(r, corners_all(rad), 1.0f, color_alpha(g_pal.outline_variant, 0.45f));
    }

    draw_ripples_in(s, r, rad);

    if (st != NULL && st->id != 0) {
        draw_item_stack(s, st, r, 1.0f);
    } else if (placeholder >= 0) {
        draw_icon(armor_placeholder(placeholder), rect_inset(r, r.w * 0.28f),
                  color_alpha(g_pal.outline, 0.60f));
    } else if (output && matched) {
        ItemStack sample;
        sample.id = out;
        sample.count = (uint8_t)out_count;
        draw_item_stack(s, &sample, r, 1.0f);
    } else if (output) {
        draw_icon(ICON_ARROW_RIGHT, rect_inset(r, r.w * 0.31f),
                  color_alpha(g_pal.outline, 0.35f));
    } else if (!output) {
        draw_icon(ICON_PLUS, rect_inset(r, r.w * 0.37f),
                  color_alpha(g_pal.outline, 0.22f));
    }

    if (hotbar_no >= 0) {
        char num[4];
        const TextStyle *stn = type_style(TS_LABEL_SMALL, false);
        _snprintf(num, sizeof(num), "%d", hotbar_no + 1);
        ui_text(r.x + 4.0f, r.y + 2.0f, num, stn,
                selected ? g_pal.primary : color_alpha(g_pal.on_surface_variant, 0.55f));
        if (selected) {
            ui_fill(rect(rect_cx(r) - 7.0f, rect_bottom(r) - 4.0f, 14.0f, 2.0f),
                    corners_all(1.0f), g_pal.primary);
        }
    }
}

/* ------------------------------------------------------------------ catalogue */

static void draw_search(InventoryScreen *s)
{
    Rect r = s->search_r;
    float rad = 14.0f * s->k;
    bool floating = s->search.focused || s->search.text[0] != 0;
    const TextStyle *body = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    float text_x = r.x + 46.0f * s->k;

    if (rad < 10.0f) {
        rad = 10.0f;
    }
    ui_fill(r, corners_all(rad), g_pal.surface_container);
    ui_stroke(r, corners_all(rad), s->search.focused ? 2.0f : 1.0f,
              s->search.focused ? g_pal.primary : color_alpha(g_pal.outline, 0.65f));
    draw_icon(ICON_SEARCH, rect(r.x + 15.0f * s->k, rect_cy(r) - 10.0f * s->k, 20.0f * s->k,
                                20.0f * s->k),
              s->search.focused ? g_pal.primary : g_pal.on_surface_variant);

    if (floating) {
        ui_fill(rect(r.x + 36.0f * s->k, r.y - 6.0f * s->k, 62.0f * s->k, 12.0f * s->k),
                corners_all(3.0f * s->k), g_pal.surface_container_low);
        ui_text(r.x + 38.0f * s->k, r.y - 7.0f * s->k, T_SEARCH, lab,
                s->search.focused ? g_pal.primary : g_pal.on_surface_variant);
    }
    if (s->search.text[0] == 0 && !s->search.focused) {
        ui_text(text_x, rect_cy(r) - body->line * 0.5f, T_SEARCH_HINT, body,
                color_alpha(g_pal.on_surface_variant, 0.75f));
    } else {
        ui_text_ellipsis(text_x, rect_cy(r) - body->line * 0.5f,
                         r.w - 46.0f * s->k - 44.0f * s->k, s->search.text, body,
                         g_pal.on_surface);
    }
    if (s->search.text[0] != 0) {
        Rect clr = s->search_clear;
        draw_icon(ICON_X, rect(clr.x + 12.0f * s->k, clr.y + 12.0f * s->k, 16.0f * s->k,
                               16.0f * s->k),
                  g_pal.on_surface_variant);
    }
    if (s->search.focused && fmodf(s->search.blink, 1.0f) < 0.55f) {
        float tw = ui_text_width(s->search.text, body);
        float cx = text_x + tw + 1.0f;
        if (cx < rect_right(r) - 44.0f * s->k) {
            ui_fill(rect(cx, rect_cy(r) - 10.0f * s->k, 2.0f, 20.0f * s->k),
                    corners_all(1.0f), g_pal.primary);
        }
    }
}

static unsigned short planks_sample(void)
{
    return BLK_PLANKS;
}

static unsigned short recipe_ingredient_icon(const Recipe *r, int i)
{
    if (r->tag[i] == INV_TAG_LOG) {
        unsigned short log = inventory_find_block("橡木原木");
        return log != 0 ? log : BLK_LOG;
    }
    if (r->tag[i] == INV_TAG_PLANKS) {
        return BLK_PLANKS;
    }
    return r->in[i];
}

static void draw_recipe_ingredients(InventoryScreen *s, const Recipe *r, Rect row)
{
    int i;
    float cell = row.h;
    float gap = 3.0f * s->k;
    for (i = 0; i < INV_CRAFT; ++i) {
        Rect c = rect(row.x + (float)i * (cell + gap), row.y, cell, cell);
        unsigned short id = recipe_ingredient_icon(r, i);
        ui_fill(c, corners_all(4.0f * s->k), color_alpha(g_pal.surface_container_lowest, 0.45f));
        if (id != 0) {
            ItemStack sample;
            sample.id = id;
            sample.count = 1;
            draw_item_stack(s, &sample, c, 0.95f);
        } else {
            ui_stroke(c, corners_all(4.0f * s->k), 1.0f,
                      color_alpha(g_pal.outline_variant, 0.40f));
        }
    }
}

static void draw_segment(Rect r, bool active, const char *label)
{
    const TextStyle *st = type_style(TS_LABEL_LARGE, true);
    float rad = r.h * 0.28f;
    if (active) {
        ui_fill(r, corners_all(rad), g_pal.secondary_container);
        ui_stroke(r, corners_all(rad), 1.0f, color_alpha(g_pal.primary, 0.35f));
        ui_text_center_in(r, label, st, g_pal.on_secondary_container);
    } else {
        ui_text_center_in(r, label, st, g_pal.on_surface_variant);
    }
}

static void draw_catalog_empty(InventoryScreen *s)
{
    float cx = rect_cx(s->cat_grid);
    float y = s->cat_grid.y + s->cat_grid.h * 0.5f - 44.0f * s->k;
    const TextStyle *title = type_style(TS_BODY_LARGE, true);
    const TextStyle *body = type_style(TS_BODY_SMALL, false);
    ui_fill(rect(cx - 26.0f * s->k, y - 10.0f * s->k, 52.0f * s->k, 52.0f * s->k),
            corners_all(16.0f * s->k), g_pal.surface_container_high);
    draw_icon(ICON_SEARCH, rect(cx - 13.0f * s->k, y + 3.0f * s->k, 26.0f * s->k,
                                26.0f * s->k),
              g_pal.on_surface_variant);
    ui_text_center(cx, y + 52.0f * s->k, s->recipe_mode ? T_NO_RECIPE : T_NO_MATCH, title,
                   g_pal.on_surface);
    ui_text_center(cx, y + 52.0f * s->k + title->line + 4.0f, T_NO_MATCH_BODY, body,
                   g_pal.on_surface_variant);
}

static void draw_catalog(InventoryScreen *s)
{
    Rect panel = s->panel_cat;
    float x = panel.x + s->pad;
    float y = panel.y + s->pad;
    float inner_w = panel.w - s->pad * 2.0f;
    const TextStyle *title = type_style(TS_TITLE_MEDIUM, true);
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    char count[64];
    int i;

    panel_bg(s, panel);
    ui_text(x, y + 4.0f * s->k, T_CATALOG, title, g_pal.on_surface);
    _snprintf(count, sizeof(count), "%d 项", s->recipe_mode ? s->recipe_count : s->filtered_count);
    count[sizeof(count) - 1] = 0;
    {
        Rect chip = rect(rect_right(panel) - s->pad - 76.0f * s->k, y + 6.0f * s->k,
                         76.0f * s->k, 24.0f * s->k);
        draw_chip(chip, count, false);
    }
    draw_search(s);
    draw_segment(s->seg_item, !s->recipe_mode, T_ITEMS);
    draw_segment(s->seg_recipe, s->recipe_mode, T_RECIPES);
    {
        float div_y = s->seg_item.y + s->seg_item.h + 10.0f * s->k;
        draw_divider(panel, div_y, s->k);
    }

    if ((s->recipe_mode ? s->recipe_count : s->filtered_count) == 0) {
        draw_catalog_empty(s);
    } else {
        ui_clip_round_push(rect_inset(s->cat_grid, -2.0f * s->k), 4.0f * s->k);
        if (s->recipe_mode) {
            for (i = 0; i < s->recipe_count; ++i) {
                float ry = s->cat_grid.y + (float)i * (s->cat_slot + s->cat_gap) - s->scroll;
                Rect card = rect(s->cat_grid.x, ry, s->cat_grid.w, s->cat_slot);
                const Recipe *r = inventory_recipe(s->recipes[i]);
                InvSlotAnim *a = &s->cat_anim[i % 36];
                float sc = a->scale;
                Rect rr;
                unsigned short sample_id;
                if (r == NULL || rect_bottom(card) < s->cat_grid.y - 4.0f ||
                    card.y > rect_bottom(s->cat_grid) + 4.0f) {
                    continue;
                }
                rr = rect(rect_cx(card) - card.w * sc * 0.5f,
                          rect_cy(card) - card.h * sc * 0.5f, card.w * sc, card.h * sc);
                if (a->layer > 0.0f) {
                    ui_fill(rr, corners_all(10.0f * s->k), g_pal.surface_container_high);
                    ui_fill(rr, corners_all(10.0f * s->k), color_alpha(g_pal.on_surface, a->layer));
                } else {
                    ui_fill(rr, corners_all(10.0f * s->k), g_pal.surface_container_high);
                }
                ui_stroke(rr, corners_all(10.0f * s->k), 1.0f,
                          color_alpha(g_pal.outline_variant, 0.45f));
                draw_ripples_in(s, rr, 10.0f * s->k);
                sample_id = r->dynamic_planks ? planks_sample() : r->out;
                if (sample_id != 0) {
                    ItemStack sample;
                    sample.id = sample_id;
                    sample.count = r->out_count;
                    draw_item_stack(s, &sample,
                                    rect(rr.x + 10.0f * s->k, rr.y + 10.0f * s->k,
                                         48.0f * s->k, 48.0f * s->k), 1.0f);
                }
                ui_text_ellipsis(rr.x + 66.0f * s->k, rr.y + 9.0f * s->k,
                                 rr.w - 190.0f * s->k, r->name, type_style(TS_TITLE_SMALL, true),
                                 g_pal.on_surface);
                ui_text_ellipsis(rr.x + 66.0f * s->k, rr.y + 31.0f * s->k,
                                 rr.w - 190.0f * s->k, r->hint, small, g_pal.on_surface_variant);
                draw_recipe_ingredients(s, r, rect(rect_right(rr) - 112.0f * s->k,
                                                   rect_cy(rr) - 11.0f * s->k,
                                                   102.0f * s->k, 22.0f * s->k));
            }
        } else {
            int cols = 4;
            int rows = (s->filtered_count + cols - 1) / cols;
            int row;
            for (row = 0; row < rows; ++row) {
                float ry = s->cat_grid.y + (float)row * (s->cat_slot + s->cat_gap) - s->scroll;
                if (ry + s->cat_slot < s->cat_grid.y - 4.0f ||
                    ry > rect_bottom(s->cat_grid) + 4.0f) {
                    continue;
                }
                for (i = 0; i < cols; ++i) {
                    int idx = row * cols + i;
                    Rect card;
                    InvSlotAnim *a;
                    float sc;
                    Rect rr;
                    unsigned short id;
                    if (idx >= s->filtered_count) {
                        break;
                    }
                    card = rect(s->cat_grid.x + (float)i * (s->cat_slot + s->cat_gap), ry,
                                s->cat_slot, s->cat_slot);
                    a = &s->cat_anim[idx % 36];
                    sc = a->scale;
                    rr = rect(rect_cx(card) - card.w * sc * 0.5f,
                              rect_cy(card) - card.h * sc * 0.5f, card.w * sc, card.h * sc);
                    id = (unsigned short)s->filtered[idx];
                    if (a->layer > 0.0f) {
                        ui_fill(rr, corners_all(slot_radius(s)), g_pal.surface_container_high);
                        ui_fill(rr, corners_all(slot_radius(s)),
                                color_alpha(g_pal.on_surface, a->layer * 0.8f));
                    } else {
                        ui_fill(rr, corners_all(slot_radius(s)), g_pal.surface_container_high);
                    }
                    if (a->layer > 0.0f) {
                        ui_stroke(rr, corners_all(slot_radius(s)), 1.5f,
                                  color_alpha(g_pal.primary, 0.7f));
                    } else {
                        ui_stroke(rr, corners_all(slot_radius(s)), 1.0f,
                                  color_alpha(g_pal.outline_variant, 0.35f));
                    }
                    draw_ripples_in(s, rr, slot_radius(s));
                    {
                        ItemStack sample;
                        sample.id = id;
                        sample.count = 1;
                        draw_item_stack(s, &sample, rr, 1.0f);
                    }
                    if (a->layer > 0.3f) {
                        draw_icon(ICON_PLUS,
                                  rect(rect_right(rr) - 14.0f * s->k, rr.y + 4.0f * s->k,
                                       10.0f * s->k, 10.0f * s->k),
                                  color_alpha(g_pal.primary, 0.8f));
                    }
                }
            }
        }
        ui_clip_round_pop();
    }

    /* scrollbar */
    {
        float content = cat_content_height(s);
        float max = cat_max_scroll(s);
        if (max > 0.001f) {
            float frac = s->cat_grid.h / (content > 1.0f ? content : 1.0f);
            float thumb_h = s->cat_grid.h * frac;
            float t = max > 0.0f ? s->scroll / max : 0.0f;
            Rect tr = s->cat_scroll_track;
            Rect th;
            if (thumb_h < 18.0f * s->k) {
                thumb_h = 18.0f * s->k;
            }
            th = rect(tr.x, tr.y + (tr.h - thumb_h) * t, tr.w, thumb_h);
            s->cat_scroll_thumb = th;
            ui_fill(tr, corners_all(tr.w * 0.5f), color_alpha(g_pal.outline_variant, 0.35f));
            ui_fill(th, corners_all(th.w * 0.5f), color_alpha(g_pal.primary, 0.75f));
        } else {
            s->cat_scroll_thumb = rect(0, 0, 0, 0);
        }
    }

    {
        const TextStyle *hint = type_style(TS_LABEL_SMALL, false);
        ui_text(x, rect_bottom(panel) - s->pad - hint->line,
                s->recipe_mode ? T_RECIPE_HINT : T_CAT_HINT, hint,
                color_alpha(g_pal.on_surface_variant, 0.7f));
    }
    (void)lab;
    (void)inner_w;
}

/* --------------------------------------------------------------- inventory */

static void draw_avatar_2d(InventoryScreen *s)
{
    Rect c = s->avatar;
    float u = c.w / 188.0f;
    float cx = rect_cx(c);
    float bob = sinf(s->t * 1.7f) * 1.4f * u;
    float base = rect_bottom(c) - 24.0f * u + bob;
    Color skin = g_pal.secondary;
    Color skin_dark = color_mix(skin, g_pal.surface, 0.28f);
    Color shirt = g_pal.primary_container;
    Color sleeve = g_pal.primary;
    Color pants = g_pal.tertiary_container;
    Color shoe = color_mix(g_pal.tertiary_container, g_pal.surface, 0.42f);
    Color hair = color_mix(g_pal.secondary_container, g_pal.surface, 0.25f);
    Color steel = color_mix(g_pal.secondary, g_pal.outline, 0.28f);
    Color steel_dark = color_mix(steel, g_pal.surface, 0.30f);
    Color steel_edge = color_alpha(g_pal.outline, 0.9f);
    bool helmet = s->inv->slots[INV_MAIN + INV_HOTBAR + 0].id != 0;
    bool chest = s->inv->slots[INV_MAIN + INV_HOTBAR + 1].id != 0;
    bool legs = s->inv->slots[INV_MAIN + INV_HOTBAR + 2].id != 0;
    bool boots = s->inv->slots[INV_MAIN + INV_HOTBAR + 3].id != 0;
    int armor = item_total_armor(s->inv);
    char line[96];

    ui_fill(c, corners_all(12.0f * s->k), g_pal.surface_container_high);
    ui_stroke(c, corners_all(12.0f * s->k), 1.0f,
              color_alpha(g_pal.outline_variant, 0.45f));
    ui_soft(rect(cx - 66.0f * u, base - 138.0f * u, 132.0f * u, 126.0f * u),
            corners_all(50.0f * u), 32.0f * u, color_alpha(g_pal.primary, 0.10f));
    ui_soft(rect(cx - 38.0f * u, base - 4.0f * u, 76.0f * u, 11.0f * u),
            corners_all(5.0f * u), 8.0f * u, color_alpha(g_pal.shadow, 0.35f));

    /* legs and boots */
    ui_fill(rect(cx - 18.0f * u, base - 40.0f * u, 16.0f * u, 38.0f * u),
            corners_all(6.0f * u), pants);
    ui_fill(rect(cx + 2.0f * u, base - 40.0f * u, 16.0f * u, 38.0f * u),
            corners_all(6.0f * u), pants);
    ui_fill(rect(cx - 19.0f * u, base - 8.0f * u, 18.0f * u, 9.0f * u),
            corners_all(4.0f * u), shoe);
    ui_fill(rect(cx + 1.0f * u, base - 8.0f * u, 18.0f * u, 9.0f * u),
            corners_all(4.0f * u), shoe);

    /* body, arms, neck */
    ui_fill(rect(cx - 24.0f * u, base - 94.0f * u, 48.0f * u, 56.0f * u),
            corners_all(9.0f * u), shirt);
    ui_fill(rect(cx - 38.0f * u, base - 90.0f * u, 14.0f * u, 50.0f * u),
            corners_all(7.0f * u), sleeve);
    ui_fill(rect(cx + 24.0f * u, base - 90.0f * u, 14.0f * u, 50.0f * u),
            corners_all(7.0f * u), sleeve);
    ui_fill(rect(cx - 7.0f * u, base - 101.0f * u, 14.0f * u, 10.0f * u),
            corners_all(3.0f * u), skin_dark);

    /* head, hair, eyes */
    ui_fill(rect(cx - 21.0f * u, base - 141.0f * u, 42.0f * u, 42.0f * u),
            corners_all(10.0f * u), skin);
    {
        Corners hc;
        hc.tl = 10.0f * u;
        hc.tr = 10.0f * u;
        hc.br = 3.0f * u;
        hc.bl = 3.0f * u;
        ui_fill(rect(cx - 21.0f * u, base - 143.0f * u, 42.0f * u, 14.0f * u), hc, hair);
    }
    ui_fill(rect(cx - 12.0f * u, base - 122.0f * u, 5.0f * u, 7.0f * u),
            corners_all(2.0f * u), g_pal.surface);
    ui_fill(rect(cx + 7.0f * u, base - 122.0f * u, 5.0f * u, 7.0f * u),
            corners_all(2.0f * u), g_pal.surface);

    /* equipped armour overlays */
    if (helmet) {
        ui_fill(rect(cx - 24.0f * u, base - 147.0f * u, 48.0f * u, 17.0f * u),
                corners_all(8.0f * u), color_alpha(steel, 0.96f));
        ui_fill(rect(cx - 24.0f * u, base - 133.0f * u, 48.0f * u, 5.0f * u),
                corners_all(2.0f * u), color_alpha(steel_dark, 0.95f));
        ui_stroke(rect(cx - 24.0f * u, base - 147.0f * u, 48.0f * u, 17.0f * u),
                  corners_all(8.0f * u), 1.0f * u, steel_edge);
    }
    if (chest) {
        Corners cc;
        cc.tl = 10.0f * u;
        cc.tr = 10.0f * u;
        cc.br = 7.0f * u;
        cc.bl = 7.0f * u;
        ui_fill(rect(cx - 27.0f * u, base - 97.0f * u, 54.0f * u, 58.0f * u), cc,
                color_alpha(steel, 0.94f));
        ui_stroke(rect(cx - 27.0f * u, base - 97.0f * u, 54.0f * u, 58.0f * u), cc, 1.5f * u,
                  steel_edge);
        ui_fill(rect(cx - 19.0f * u, base - 83.0f * u, 38.0f * u, 3.0f * u),
                corners_all(1.5f * u), color_alpha(steel_dark, 0.9f));
    }
    if (legs) {
        ui_fill(rect(cx - 19.0f * u, base - 42.0f * u, 18.0f * u, 28.0f * u),
                corners_all(5.0f * u), color_alpha(steel, 0.92f));
        ui_fill(rect(cx + 1.0f * u, base - 42.0f * u, 18.0f * u, 28.0f * u),
                corners_all(5.0f * u), color_alpha(steel, 0.92f));
    }
    if (boots) {
        ui_fill(rect(cx - 20.0f * u, base - 22.0f * u, 20.0f * u, 22.0f * u),
                corners_all(5.0f * u), color_alpha(steel_dark, 0.96f));
        ui_fill(rect(cx, base - 22.0f * u, 20.0f * u, 22.0f * u),
                corners_all(5.0f * u), color_alpha(steel_dark, 0.96f));
    }

    /* name + total armour */
    _snprintf(line, sizeof(line), "%s%s", s->player, armor > 0 ? " · 护甲已装备" : "");
    line[sizeof(line) - 1] = 0;
    ui_text_center(cx, rect_bottom(c) - 17.0f * s->k, s->player,
                   type_style(TS_LABEL_MEDIUM, true), g_pal.on_surface);
    if (armor > 0) {
        Rect chip = rect(c.x + 8.0f * s->k, c.y + 8.0f * s->k, 62.0f * s->k, 20.0f * s->k);
        char pts[24];
        _snprintf(pts, sizeof(pts), "护甲 %d", armor);
        draw_chip(chip, pts, true);
    }
    (void)line;
}

/* The avatar panel gets a real vanilla player model rendered straight into the
 * panel rectangle. UI is flushed first so the 3D pass only clears depth (the
 * panel background stays), and the scissor keeps the model inside the panel. */
static void draw_avatar_panel3d(InventoryScreen *s, Rect c)
{
    float u = c.w / 188.0f;
    float cx = rect_cx(c);
    float base = rect_bottom(c) - 24.0f * u;

    ui_fill(c, corners_all(12.0f * s->k), g_pal.surface_container_high);
    ui_stroke(c, corners_all(12.0f * s->k), 1.0f, color_alpha(g_pal.outline_variant, 0.45f));
    ui_soft(rect(cx - 66.0f * u, base - 138.0f * u, 132.0f * u, 126.0f * u),
            corners_all(50.0f * u), 32.0f * u, color_alpha(g_pal.primary, 0.10f));
    ui_soft(rect(cx - 38.0f * u, base - 4.0f * u, 76.0f * u, 11.0f * u),
            corners_all(5.0f * u), 8.0f * u, color_alpha(g_pal.shadow, 0.35f));
}

static void draw_avatar_labels(InventoryScreen *s, Rect c)
{
    int armor = item_total_armor(s->inv);
    ui_text_center(rect_cx(c), rect_bottom(c) - 17.0f * s->k, s->player,
                   type_style(TS_LABEL_MEDIUM, true), g_pal.on_surface);
    if (armor > 0) {
        Rect chip = rect(c.x + 8.0f * s->k, c.y + 8.0f * s->k, 62.0f * s->k, 20.0f * s->k);
        char pts[24];
        _snprintf(pts, sizeof(pts), "护甲 %d", armor);
        draw_chip(chip, pts, true);
    }
}

static bool draw_avatar_model(InventoryScreen *s, Rect c, McEntityModel *model,
                              const char *texture)
{
    float scale = ui_scale();
    int win_w = (int)(ui_w() * scale + 0.5f);
    int win_h = (int)(ui_h() * scale + 0.5f);
    int x = (int)floorf(c.x * scale + 0.5f);
    int y = (int)floorf(c.y * scale + 0.5f);
    int w = (int)ceilf(c.w * scale);
    int h = (int)ceilf(c.h * scale);
    Mat4 proj;
    Mat4 view;
    Mat4 vp;
    McEntityAnim anim;
    bool ok;

    if (model == NULL || w < 1 || h < 1 || win_w < 1 || win_h < 1) {
        return false;
    }
    glViewport(x, win_h - y - h, w, h);
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, win_h - y - h, w, h);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);

    proj = mat4_perspective(30.0f, (float)w / (float)h, 0.08f, 12.0f);
    view = mat4_look_at(vec3(0.0f, 1.0f, 4.8f), vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f));
    vp = mat4_mul(proj, view);
    memset(&anim, 0, sizeof(anim));
    anim.walk = s->t * 1.6f;
    anim.speed = 0.0f;
    anim.time = s->t;
    /* The avatar head follows the player's cursor while it is over the panel;
     * outside the panel it settles back to facing the viewer. */
    {
        float nx = 0.0f;
        float ny = 0.0f;
        if (rect_contains(c, g_mouse_x, g_mouse_y)) {
            nx = (g_mouse_x - rect_cx(c)) / (c.w * 0.5f);
            ny = (rect_cy(c) - g_mouse_y) / (c.h * 0.5f);
            if (nx > 1.0f) nx = 1.0f;
            if (nx < -1.0f) nx = -1.0f;
            if (ny > 1.0f) ny = 1.0f;
            if (ny < -1.0f) ny = -1.0f;
        }
        anim.head_yaw = nx * 0.8f;
        anim.head_pitch = ny * 0.45f;
    }
    ok = entity_model_draw(model, vp, vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f, &anim, texture);

    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, win_w, win_h);
    return ok;
}

static void draw_avatar(InventoryScreen *s)
{
    Rect c = s->avatar;
    const McEntityVisual *vis = mc_entity_visual("player");
    McEntityModel *model = vis != NULL ? entity_model_find(vis->layer) : NULL;

    if (model == NULL) {
        draw_avatar_2d(s);
        return;
    }
    draw_avatar_panel3d(s, c);
    ui_flush();
    if (!draw_avatar_model(s, c, model, vis->texture)) {
        draw_avatar_2d(s); /* texture pack not ready: keep the old sketch */
        return;
    }
    draw_avatar_labels(s, c);
}

static void draw_rail(InventoryScreen *s)
{
    int i;
    const TextStyle *lab = type_style(TS_LABEL_SMALL, true);
    static const IconKind ICONS[ITEMCAT_COUNT] = {ICON_GRID, ICON_BLOCK, ICON_LEAF, ICON_GEAR,
                                                  ICON_PALETTE, ICON_INGOT};
    for (i = 0; i < ITEMCAT_COUNT; ++i) {
        Rect base = s->tabs[i];
        float sc = s->tab_anim[i].scale;
        Rect r = rect(rect_cx(base) - base.w * sc * 0.5f, rect_cy(base) - base.h * sc * 0.5f,
                      base.w * sc, base.h * sc);
        bool active = !s->recipe_mode && s->category == i;
        Color fg = active ? g_pal.on_secondary_container : g_pal.on_surface_variant;
        ui_fill(r, corners_all(12.0f * s->k),
                active ? g_pal.secondary_container : g_pal.surface_container);
        if (s->tab_anim[i].layer > 0.0f) {
            ui_fill(r, corners_all(12.0f * s->k),
                    color_alpha(g_pal.on_surface, s->tab_anim[i].layer * 0.7f));
        }
        ui_stroke(r, corners_all(12.0f * s->k), 1.0f,
                  color_alpha(active ? g_pal.primary : g_pal.outline_variant, active ? 0.55f : 0.4f));
        if (active) {
            ui_fill(rect(r.x + 5.0f * s->k, rect_cy(r) - 15.0f * s->k, 3.0f * s->k, 30.0f * s->k),
                    corners_all(1.5f * s->k), g_pal.primary);
        }
        draw_icon(ICONS[i], rect(rect_cx(r) - 14.0f * s->k, r.y + 13.0f * s->k, 28.0f * s->k,
                                 28.0f * s->k),
                  fg);
        ui_text_center(rect_cx(r), r.y + 47.0f * s->k, item_category_name(i), lab, fg);
        draw_ripples_in(s, r, 12.0f * s->k);
    }
}

static void draw_bar_button(Btn *b, const char *label, IconKind icon, bool filled)
{
    const TextStyle *st = type_style(TS_LABEL_LARGE, true);
    float sc = b->scale;
    Rect base = b->r;
    Rect r = rect(rect_cx(base) - base.w * sc * 0.5f, rect_cy(base) - base.h * sc * 0.5f,
                  base.w * sc, base.h * sc);
    float rad = 10.0f;
    Color bg = filled ? g_pal.primary : g_pal.surface_container_high;
    Color fg = filled ? g_pal.on_primary : g_pal.on_surface;
    float icon_sz = 18.0f;
    float gap = icon != ICON_NONE ? 8.0f : 0.0f;
    float tw = ui_text_width(label, st);
    float content = (icon != ICON_NONE ? icon_sz : 0.0f) + gap + tw;
    float x0;

    ui_fill(r, corners_all(rad), bg);
    if (!filled) {
        ui_stroke(r, corners_all(rad), 1.0f, color_alpha(g_pal.outline_variant, 0.55f));
    }
    if (b->layer > 0.0f) {
        ui_fill(r, corners_all(rad), color_alpha(fg, b->layer));
    }
    x0 = rect_cx(r) - content * 0.5f;
    if (icon != ICON_NONE) {
        draw_icon(icon, rect(x0, rect_cy(r) - icon_sz * 0.5f, icon_sz, icon_sz), fg);
    }
    ui_text(x0 + (icon != ICON_NONE ? icon_sz + gap : 0.0f), rect_cy(r) - st->line * 0.5f, label,
            st, fg);
}

static void draw_close_button(InventoryScreen *s)
{
    Btn *b = &s->b_close;
    float sc = b->scale;
    Rect base = b->r;
    Rect r = rect(rect_cx(base) - base.w * sc * 0.5f, rect_cy(base) - base.h * sc * 0.5f,
                  base.w * sc, base.h * sc);
    ui_fill(r, corners_all(12.0f), g_pal.surface_container_high);
    ui_stroke(r, corners_all(12.0f), 1.0f, color_alpha(g_pal.outline_variant, 0.55f));
    if (b->layer > 0.0f) {
        ui_fill(r, corners_all(12.0f), color_alpha(g_pal.on_surface, b->layer));
    }
    draw_icon(ICON_X, rect(rect_cx(r) - 10.0f, rect_cy(r) - 10.0f, 20.0f, 20.0f),
              g_pal.on_surface);
}

static void draw_appbar(InventoryScreen *s)
{
    const TextStyle *over = type_style(TS_LABEL_SMALL, false);
    const TextStyle *title = type_style(TS_HEADLINE_SMALL, true);
    const TextStyle *sub = type_style(TS_BODY_SMALL, false);
    const TextStyle *chip_st = type_style(TS_LABEL_SMALL, true);
    Rect chip;
    char chip_text[48];

    ui_text(32.0f, 12.0f, T_OVERLINE, over, g_pal.primary);
    ui_text(32.0f, 26.0f, T_TITLE, title, g_pal.on_surface);
    if (ui_w() > 980.0f) {
        ui_text(32.0f, 60.0f, T_SUB, sub, g_pal.on_surface_variant);
    }

    chip = rect(s->btn_save.x - 8.0f - 116.0f, 26.0f, 108.0f, 32.0f);
    if (s->inv->dirty) {
        ui_fill(chip, corners_all(9.0f), g_pal.surface_container_high);
        ui_stroke(chip, corners_all(9.0f), 1.0f, color_alpha(g_pal.outline_variant, 0.55f));
        ui_fill(rect(chip.x + 12.0f, rect_cy(chip) - 4.0f, 8.0f, 8.0f), corners_all(4.0f),
                g_pal.tertiary);
        _snprintf(chip_text, sizeof(chip_text), "%s", T_UNSAVED);
        ui_text(chip.x + 28.0f, rect_cy(chip) - chip_st->line * 0.5f, chip_text, chip_st,
                g_pal.on_surface_variant);
    } else {
        ui_fill(chip, corners_all(9.0f), g_pal.primary_container);
        ui_text(chip.x + 12.0f, rect_cy(chip) - chip_st->line * 0.5f, T_SAVED, chip_st,
                g_pal.on_primary_container);
        draw_icon(ICON_CHECK,
                  rect(chip.x + 12.0f + ui_text_width(T_SAVED, chip_st) + 5.0f,
                       rect_cy(chip) - 6.0f, 12.0f, 12.0f),
                  g_pal.on_primary_container);
    }

    draw_bar_button(&s->b_save, T_SAVE, ICON_SAVE, true);
    draw_close_button(s);
}

static void draw_backpack_empty(InventoryScreen *s)
{
    Rect grid = rect(s->backpack[0].x, s->backpack[0].y,
                     9.0f * s->slot + 8.0f * s->slot_gap,
                     3.0f * s->slot + 2.0f * s->slot_gap);
    Rect box = rect(rect_cx(grid) - 138.0f * s->k, rect_cy(grid) - 38.0f * s->k,
                    276.0f * s->k, 76.0f * s->k);
    const TextStyle *title = type_style(TS_BODY_MEDIUM, true);
    const TextStyle *body = type_style(TS_BODY_SMALL, false);
    ui_fill(box, corners_all(12.0f * s->k), color_alpha(g_pal.surface_container_low, 0.94f));
    ui_stroke(box, corners_all(12.0f * s->k), 1.0f,
              color_alpha(g_pal.outline_variant, 0.45f));
    draw_icon(ICON_GRID, rect(box.x + 18.0f * s->k, rect_cy(box) - 12.0f * s->k, 24.0f * s->k,
                              24.0f * s->k),
              color_alpha(g_pal.primary, 0.85f));
    ui_text(box.x + 52.0f * s->k, box.y + 17.0f * s->k, T_EMPTY_TITLE, title, g_pal.on_surface);
    ui_text(box.x + 52.0f * s->k, box.y + 41.0f * s->k, T_EMPTY_BODY, body,
            g_pal.on_surface_variant);
}

static void draw_inventory(InventoryScreen *s)
{
    Rect panel = s->panel_inv;
    const TextStyle *title = type_style(TS_TITLE_MEDIUM, true);
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    int i;
    char text[96];

    panel_bg(s, panel);

    /* header */
    ui_text(s->inv_header.x, s->inv_header.y + 3.0f * s->k, T_BACKPACK, title,
            g_pal.on_surface);
    _snprintf(text, sizeof(text), "%d / %d",
              (INV_MAIN - inventory_empty_slots(s->inv, INV_ZONE_MAIN)) +
                  (INV_HOTBAR - inventory_empty_slots(s->inv, INV_ZONE_HOTBAR)),
              INV_MAIN + INV_HOTBAR);
    text[sizeof(text) - 1] = 0;
    {
        Rect chip = rect(rect_right(s->inv_header) - 92.0f * s->k - 80.0f * s->k,
                         s->inv_header.y + 8.0f * s->k, 72.0f * s->k, 24.0f * s->k);
        draw_chip(chip, text, false);
    }
    draw_bar_button(&s->b_sort, T_SORT, ICON_SORT, false);

    draw_avatar(s);

    /* armour */
    _snprintf(text, sizeof(text), "%s %d", T_ARMOR, item_total_armor(s->inv));
    text[sizeof(text) - 1] = 0;
    ui_text(s->armor_label.x, s->armor_label.y, text, lab, g_pal.on_surface_variant);
    for (i = 0; i < INV_ARMOR; ++i) {
        ItemStack *st = inv_slot(s->inv, INV_ZONE_ARMOR, i);
        draw_slot(s, s->armor[i], st, &s->anim[INV_MAIN + INV_HOTBAR + i], false, false, i, -1);
    }

    /* crafting */
    ui_text(s->craft_label.x, s->craft_label.y, T_CRAFT, lab, g_pal.on_surface_variant);
    for (i = 0; i < INV_CRAFT; ++i) {
        ItemStack *st = inv_slot(s->inv, INV_ZONE_CRAFT, i);
        draw_slot(s, s->craft[i], st, &s->anim[INV_STORAGE + i], false, false, -1, -1);
    }
    draw_icon(ICON_ARROW_RIGHT, s->craft_arrow, color_alpha(g_pal.outline, 0.8f));
    {
        unsigned short out = 0;
        int out_count = 0;
        int times = 0;
        char name[64];
        bool match = inventory_recipe_match(s->inv, &out, &out_count, name, sizeof(name), &times);
        draw_slot(s, s->craft_out, NULL, &s->anim[INV_STORAGE + INV_CRAFT], false, true, -1, -1);
        if (match) {
            _snprintf(text, sizeof(text), "%s · 可合成 %d 次", item_name(out), times);
            text[sizeof(text) - 1] = 0;
            ui_text_ellipsis(s->craft_hint.x, s->craft_hint.y, s->craft_hint.w, text, small,
                             g_pal.primary);
        } else {
            ui_text_ellipsis(s->craft_hint.x, s->craft_hint.y, s->craft_hint.w,
                             "放入原料以合成，配方页可以自动摆放", small,
                             color_alpha(g_pal.on_surface_variant, 0.8f));
        }
    }

    /* main grid */
    draw_divider(panel, s->backpack[0].y - 33.0f * s->k, s->k);
    ui_text(s->backpack[0].x - 2.0f * s->k, s->backpack[0].y - 20.0f * s->k, T_MAIN, lab,
            g_pal.on_surface_variant);
    {
        int occupied = INV_MAIN - inventory_empty_slots(s->inv, INV_ZONE_MAIN);
        _snprintf(text, sizeof(text), "%d / %d", occupied, INV_MAIN);
        text[sizeof(text) - 1] = 0;
        ui_text_right(rect_right(s->backpack[8]), s->backpack[0].y - 20.0f * s->k, text, lab,
                      color_alpha(g_pal.on_surface_variant, 0.7f));
    }
    for (i = 0; i < INV_MAIN; ++i) {
        ItemStack *st = inv_slot(s->inv, INV_ZONE_MAIN, i);
        draw_slot(s, s->backpack[i], st, &s->anim[i], false, false, -1, -1);
    }
    if (inventory_empty_slots(s->inv, INV_ZONE_MAIN) == INV_MAIN) {
        draw_backpack_empty(s);
    }

    /* hotbar */
    draw_divider(panel, s->hotbar[0].y - 31.0f * s->k, s->k);
    ui_text(s->hotbar[0].x - 2.0f * s->k, s->hotbar[0].y - 18.0f * s->k, T_HOTBAR, lab,
            g_pal.on_surface_variant);
    {
        ItemStack *sel = inv_slot(s->inv, INV_ZONE_HOTBAR, s->inv->selected);
        const char *name = (sel != NULL && sel->id != 0) ? item_name(sel->id) : "空手";
        ui_text_right(rect_right(s->hotbar[8]), s->hotbar[0].y - 18.0f * s->k, name, lab,
                      color_alpha(g_pal.on_surface_variant, 0.8f));
    }
    for (i = 0; i < INV_HOTBAR; ++i) {
        ItemStack *st = inv_slot(s->inv, INV_ZONE_HOTBAR, i);
        draw_slot(s, s->hotbar[i], st, &s->anim[INV_MAIN + i], s->inv->selected == i, false, -1,
                  i);
    }
}

/* ------------------------------------------------------------------ overlays */

static void draw_cursor_item(InventoryScreen *s, const Input *in)
{
    Rect box;
    if (s->inv->cursor.id == 0) {
        return;
    }
    box = rect(in->mx_dp + 10.0f, in->my_dp + 8.0f, 42.0f, 42.0f);
    ui_shadow(rect_inset(box, -2.0f), corners_all(10.0f), 10.0f,
              color_alpha(g_pal.shadow, 0.45f));
    draw_item_stack(s, &s->inv->cursor, box, 1.0f);
}

static bool tooltip_target(InventoryScreen *s, unsigned short *id, int *count, int *kind,
                           char *title, size_t title_cap, char *desc, size_t desc_cap,
                           char *hint, size_t hint_cap)
{
    int zone = s->hover_zone;
    int index = s->hover_index;
    *id = 0;
    *count = 0;
    *kind = 0;
    title[0] = 0;
    desc[0] = 0;
    hint[0] = 0;

    if (s->recipe_mode && s->hover_recipe >= 0) {
        const Recipe *r = inventory_recipe(s->recipes[s->hover_recipe]);
        if (r == NULL) {
            return false;
        }
        _snprintf(title, title_cap, "%s", r->name);
        _snprintf(desc, desc_cap, "%s", r->hint);
        _snprintf(hint, hint_cap, "%s", "点击这张配方卡自动摆好材料");
        *kind = 3;
        return true;
    }
    if (zone == INV_ZONE_CATALOG) {
        if (index < 0 || index >= s->filtered_count) {
            return false;
        }
        *id = (unsigned short)s->filtered[index];
        *count = 0;
        *kind = 1;
        _snprintf(title, title_cap, "%s", item_name(*id));
        _snprintf(desc, desc_cap, "%s", item_info(*id).desc);
        _snprintf(hint, hint_cap, "%s", "左键取一组 · 右键取一个");
        return true;
    }
    if (zone == INV_ZONE_OUTPUT) {
        unsigned short out = 0;
        int out_count = 0;
        int times = 0;
        char name[64];
        if (!inventory_recipe_match(s->inv, &out, &out_count, name, sizeof(name), &times)) {
            _snprintf(title, title_cap, "%s", "输出格");
            _snprintf(desc, desc_cap, "%s", "把材料按配方摆进 2×2 合成格，这里会显示结果。");
            _snprintf(hint, hint_cap, "%s", "点击输出格合成一个，Shift+点击合成全部");
            *kind = 2;
            return true;
        }
        *id = out;
        *count = out_count;
        *kind = 1;
        _snprintf(title, title_cap, "%s", item_name(out));
        _snprintf(desc, desc_cap, "合成结果 · 当前材料可以合成 %d 次", times);
        _snprintf(hint, hint_cap, "%s", "点击合成一个 · Shift 点击全部合成");
        return true;
    }
    if (zone == INV_ZONE_ARMOR) {
        ItemStack *st = inv_slot(s->inv, INV_ZONE_ARMOR, index);
        if (st == NULL || st->id == 0) {
            _snprintf(title, title_cap, "%s", T_ARMOR_NAMES[index < 4 ? index : 0]);
            _snprintf(desc, desc_cap, "%s", T_ARMOR_DESC[index < 4 ? index : 0]);
            _snprintf(hint, hint_cap, "%s", "从背包里拖一件护甲放进来");
            *kind = 2;
            return true;
        }
    }
    if (zone == INV_ZONE_MAIN || zone == INV_ZONE_HOTBAR || zone == INV_ZONE_ARMOR ||
        zone == INV_ZONE_CRAFT) {
        ItemStack *st = inv_slot(s->inv, zone, index);
        if (st == NULL || st->id == 0) {
            return false;
        }
        *id = st->id;
        *count = st->count;
        *kind = 1;
        _snprintf(title, title_cap, "%s", item_name(st->id));
        _snprintf(desc, desc_cap, "%s", item_info(st->id).desc);
        if (item_armor_points(st->id) > 0) {
            _snprintf(hint, hint_cap, "护甲 +%d · 左键拿起 / 放下 · 右键取半",
                      item_armor_points(st->id));
        } else {
            _snprintf(hint, hint_cap, "%s", T_IMMUTABLE_HINT);
        }
        return true;
    }
    return false;
}

static void draw_tooltip(InventoryScreen *s, const Input *in)
{
    unsigned short id = 0;
    int count = 0;
    int kind = 0;
    char title[96];
    char desc[256];
    char hint[160];
    const TextStyle *tt = type_style(TS_TITLE_SMALL, true);
    const TextStyle *body = type_style(TS_BODY_SMALL, false);
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    float w = 264.0f;
    float pad = 14.0f;
    float text_x;
    float desc_h;
    float h;
    float tx;
    float ty;
    Rect box;
    char line2[160];

    if (!in->mouse_in || s->tooltip_t < 0.12f || s->inv->cursor.id != 0) {
        return;
    }
    if (!tooltip_target(s, &id, &count, &kind, title, sizeof(title), desc, sizeof(desc), hint,
                        sizeof(hint))) {
        return;
    }
    text_x = pad + (kind == 1 ? 44.0f : 0.0f);
    desc_h = desc[0] != 0 ? ui_text_height_wrapped(w - pad * 2.0f, desc, body) : 0.0f;
    h = pad * 2.0f + tt->line + 3.0f + lab->line + 4.0f + desc_h + 8.0f + lab->line;
    if (text_x + 20.0f > w) {
        text_x = pad;
    }
    tx = in->mx_dp + 18.0f;
    ty = in->my_dp + 18.0f;
    if (tx + w > ui_w() - 8.0f) {
        tx = in->mx_dp - w - 18.0f;
    }
    if (ty + h > ui_h() - 8.0f) {
        ty = in->my_dp - h - 18.0f;
    }
    if (tx < 8.0f) {
        tx = 8.0f;
    }
    if (ty < 8.0f) {
        ty = 8.0f;
    }
    box = rect(tx, ty, w, h);
    ui_shadow(box, corners_all(12.0f), 20.0f, color_alpha(g_pal.shadow, 0.45f));
    ui_fill(box, corners_all(12.0f), g_pal.surface_container_highest);
    ui_stroke(box, corners_all(12.0f), 1.0f, color_alpha(g_pal.outline, 0.55f));

    if (kind == 1 && id != 0) {
        ItemStack sample;
        sample.id = id;
        sample.count = count > 0 ? (uint8_t)count : 1;
        draw_item_stack(s, &sample, rect(tx + pad, ty + pad, 32.0f, 32.0f), 1.0f);
    }
    ui_text_ellipsis(tx + text_x, ty + pad, w - text_x - pad, title, tt, g_pal.on_surface);
    {
        const char *cat = (kind == 1 && id != 0) ? item_category_name(item_info(id).category)
                                                 : "提示";
        if (kind == 1 && id != 0 && count > 0) {
            _snprintf(line2, sizeof(line2), "%s · 数量 %d / %d", cat, count,
                      item_max_stack(id));
        } else if (kind == 1 && id != 0) {
            _snprintf(line2, sizeof(line2), "%s · 目录物品", cat);
        } else {
            _snprintf(line2, sizeof(line2), "%s", kind == 3 ? "合成配方" : "操作");
        }
        line2[sizeof(line2) - 1] = 0;
        ui_text_ellipsis(tx + text_x, ty + pad + tt->line + 3.0f, w - text_x - pad, line2, lab,
                         color_alpha(g_pal.on_surface_variant, 0.85f));
    }
    if (desc[0] != 0) {
        ui_text_wrapped(tx + pad, ty + pad + tt->line + 3.0f + lab->line + 4.0f,
                        w - pad * 2.0f, desc, body, g_pal.on_surface_variant);
    }
    if (hint[0] != 0) {
        ui_text_ellipsis(tx + pad,
                         ty + h - pad - lab->line, w - pad * 2.0f, hint, lab,
                         color_alpha(g_pal.primary, 0.9f));
    }
}

static void draw_status(InventoryScreen *s)
{
    const TextStyle *st = type_style(TS_LABEL_LARGE, true);
    float a;
    float tw;
    float w;
    Rect r;
    if (s->status_t <= 0.0f || s->status[0] == 0) {
        return;
    }
    a = clamp01f(s->status_t * 2.5f);
    tw = ui_text_width(s->status, st);
    w = tw + 40.0f;
    if (w > ui_w() - 64.0f) {
        w = ui_w() - 64.0f;
    }
    r = rect((ui_w() - w) * 0.5f, ui_h() - 50.0f, w, 40.0f);
    ui_shadow(r, corners_all(12.0f), 18.0f, color_alpha(g_pal.shadow, 0.45f * a));
    ui_fill(r, corners_all(12.0f),
            color_alpha(s->status_error ? g_pal.error_container : g_pal.inverse_surface, a));
    ui_text_center_in(r, s->status, st,
                      color_alpha(s->status_error ? g_pal.on_error_container
                                                  : g_pal.inverse_on_surface,
                                  a));
}

void inventory_screen_draw(InventoryScreen *s)
{
    Input in;
    float scrim;

    if (!s->open || s->inv == NULL) {
        return;
    }
    /* draw uses the mouse position only for the cursor + tooltip */
    memset(&in, 0, sizeof(in));
    in.mouse_in = true;
    in.mx_dp = g_mouse_x;
    in.my_dp = g_mouse_y;

    inv_layout(s);
    inv_pal_push();

    scrim = clamp01f(spring_val(&s->s_scrim));
    ui_fill(rect(0.0f, 0.0f, ui_w(), ui_h()), corners_all(0.0f),
            color_alpha(g_pal.scrim, 0.80f * scrim));

    draw_appbar(s);
    draw_catalog(s);
    draw_inventory(s);
    draw_rail(s);
    draw_cursor_item(s, &in);
    draw_tooltip(s, &in);
    draw_status(s);

    inv_pal_pop();
}


