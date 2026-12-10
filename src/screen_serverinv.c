#include "screen_serverinv.h"

#include "itemdb.h"
#include "log.h"
#include "text.h"
#include "texture.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define COLS 9
#define ROWS 5
#define SLOT 50.0f
#define GAP 6.0f
#define PAD 24.0f

static const char *T_TITLE = "服务器物品栏";
static const char *T_SUB = "左键拾取/放下 · 右键单个 · Q 丢弃 · I / Esc 关闭";
static const char *T_WAIT = "等待服务器发送物品栏…";
static const char *T_PARTIAL = "部分物品带有组件，后面的格子暂未解析";

static int row_slot(int row, int col)
{
    if (row < 0 || row >= ROWS || col < 0 || col >= COLS) {
        return -1;
    }
    if (row < 3) {
        return 9 + row * 9 + col; /* main inventory */
    }
    if (row == 3) {
        return 36 + col; /* hotbar */
    }
    if (col < 4) {
        return 5 + col; /* armour: helmet, chest, legs, boots */
    }
    if (col == 4) {
        return 45; /* offhand */
    }
    return -1;
}

void serverinv_init(ServerInvScreen *s)
{
    memset(s, 0, sizeof(*s));
    btn_init(&s->b_close, 1.0f);
    s->hover = -1;
}

void serverinv_open(ServerInvScreen *s, JoinSession *js)
{
    int row;
    int col;
    float W = ui_w();
    float H = ui_h();
    float pw = (float)COLS * SLOT + (float)(COLS - 1) * GAP + PAD * 2.0f;
    float ph = 74.0f + (float)ROWS * SLOT + (float)(ROWS - 1) * GAP + 64.0f;
    (void)js;
    s->open = true;
    s->request_close = false;
    s->hover = -1;
    s->t = 0.0f;
    s->status[0] = 0;
    s->status_t = 0.0f;
    s->panel = rect((W - pw) * 0.5f, fmaxf(24.0f, (H - ph) * 0.5f), pw, ph);
    s->close = rect(rect_right(s->panel) - PAD - 40.0f, s->panel.y + 18.0f, 40.0f, 40.0f);
    s->title = rect(s->panel.x + PAD, s->panel.y + 18.0f, pw - PAD * 2.0f - 56.0f, 40.0f);
    s->sub = rect(s->panel.x + PAD, s->panel.y + 56.0f, pw - PAD * 2.0f, 18.0f);
    for (row = 0; row < ROWS; ++row) {
        for (col = 0; col < COLS; ++col) {
            int i = row * COLS + col;
            s->grid[i] = rect(s->panel.x + PAD + (SLOT + GAP) * (float)col,
                              s->panel.y + 86.0f + (SLOT + GAP) * (float)row, SLOT, SLOT);
            s->grid_slot[i] = row_slot(row, col);
        }
    }
}

static Rect slot_rect(ServerInvScreen *s, int slot)
{
    int i;
    for (i = 0; i < 45; ++i) {
        if (s->grid_slot[i] == slot) {
            return s->grid[i];
        }
    }
    return s->grid[0];
}

static void draw_stack(Rect r, const char *item_name, int count, float alpha)
{
    int layer = item_name != NULL && item_name[0] != 0 ? itemdb_layer(item_name) : -1;
    char num[16];
    const TextStyle *label = type_style(TS_LABEL_SMALL, false);

    if (layer >= 0 && itemdb_texture() != 0) {
        unsigned int keep = ui_texture_array();
        ui_set_texture_array(itemdb_texture());
        ui_tex(rect_inset(r, 7.0f), corners_all(6.0f), (float)layer, color_rgba(1, 1, 1, alpha));
        ui_set_texture_array(keep != 0 ? keep : tex_block_array());
    } else if (item_name != NULL && item_name[0] != 0) {
        ui_fill(rect_inset(r, 12.0f), corners_all(6.0f), color_rgba(0.45f, 0.48f, 0.42f, alpha));
        ui_text_center_in(r, "?", type_style(TS_TITLE_MEDIUM, true),
                          color_alpha(g_pal.on_surface, alpha));
    }
    if (count > 1) {
        _snprintf(num, sizeof(num), "%d", count);
        ui_text_right(rect_right(r) - 4.0f, rect_bottom(r) - 15.0f, num, label,
                      color_rgba(1, 1, 1, 0.92f * alpha));
    }
}

void serverinv_update(ServerInvScreen *s, JoinSession *js, Input *in, float dt)
{
    bool valid = false;
    bool partial = false;
    JoinInvSlot buf[46];
    JoinInvSlot cursor;
    int i;
    bool hover_any = false;

    s->t += dt;
    s->mx = in->mx_dp;
    s->my = in->my_dp;
    if (s->status_t > 0.0f) {
        s->status_t -= dt;
    }
    if (in->key_pressed[VK_ESCAPE] || in->key_pressed['I']) {
        s->request_close = true;
        return;
    }
    if (btn_interact(&s->b_close, s->close, true, in, false, false, &hover_any)) {
        s->request_close = true;
        return;
    }
    s->hover = -1;
    for (i = 0; i < 45; ++i) {
        if (s->grid_slot[i] >= 0 && in->mouse_in &&
            rect_contains(s->grid[i], in->mx_dp, in->my_dp)) {
            s->hover = s->grid_slot[i];
            hover_any = true;
            break;
        }
    }
    join_inventory(js, buf, 46, &cursor, &valid, &partial);
    if (!valid) {
        s->wants_hand = hover_any;
        return;
    }
    /* clicks are requests to the server; no local prediction */
    if (s->hover >= 0 && in->pressed) {
        if (in->click_right) {
            join_inventory_click(js, s->hover, 1, 0);
            _snprintf(s->status, sizeof(s->status), "右键：已发给服务器");
        } else if (in->click_left) {
            join_inventory_click(js, s->hover, 0, 0);
            _snprintf(s->status, sizeof(s->status), "左键：已发给服务器");
        }
        s->status_t = 1.6f;
    }
    if (s->hover >= 0 && (in->key_pressed['Q'] || in->key_pressed['q'])) {
        join_inventory_click(js, s->hover, in->keys[VK_SHIFT] ? 1 : 0, 4);
        _snprintf(s->status, sizeof(s->status), "丢弃：已发给服务器");
        s->status_t = 1.6f;
    }
    /* clicking the panel outside the grid drops the cursor stack */
    if (in->pressed && s->hover < 0 && in->click_left &&
        rect_contains(s->panel, in->mx_dp, in->my_dp)) {
        join_inventory_click(js, -999, 0, 0);
        _snprintf(s->status, sizeof(s->status), "放下光标物品：已发给服务器");
        s->status_t = 1.6f;
    }
    s->wants_hand = hover_any;
}

void serverinv_draw(ServerInvScreen *s, JoinSession *js)
{
    bool valid = false;
    bool partial = false;
    JoinInvSlot buf[46];
    JoinInvSlot cursor;
    const TextStyle *head = type_style(TS_HEADLINE_SMALL, true);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    const TextStyle *title = type_style(TS_TITLE_MEDIUM, true);
    const TextStyle *label = type_style(TS_LABEL_SMALL, false);
    int i;
    int n;

    if (!s->open) {
        return;
    }
    n = join_inventory(js, buf, 46, &cursor, &valid, &partial);
    (void)n;
    (void)partial;

    ui_fill(rect(0.0f, 0.0f, ui_w(), ui_h()), corners_all(0.0f),
            color_rgba(0.02f, 0.03f, 0.02f, 0.55f));
    ui_shadow(s->panel, corners_all(MC_SHAPE_XL - 4.0f), 40.0f,
              color_alpha(g_pal.shadow, 0.40f));
    ui_fill(s->panel, corners_all(MC_SHAPE_XL - 4.0f), g_pal.surface_container);
    ui_stroke(s->panel, corners_all(MC_SHAPE_XL - 4.0f), 1.0f,
              color_alpha(g_pal.outline_variant, 0.55f));

    ui_text(s->title.x, s->title.y + 2.0f, T_TITLE, head, g_pal.on_surface);
    ui_text_ellipsis(s->sub.x, s->sub.y, s->sub.w, T_SUB, small, g_pal.on_surface_variant);
    draw_icon(ICON_X, rect(s->close.x + 10.0f, s->close.y + 10.0f, 20.0f, 20.0f),
              g_pal.on_surface);

    for (i = 0; i < 45; ++i) {
        Rect r = s->grid[i];
        int slot = s->grid_slot[i];
        if (slot < 0) {
            continue;
        }
        ui_fill(r, corners_all(10.0f), color_rgba(0.14f, 0.16f, 0.15f, 0.92f));
        ui_stroke(r, corners_all(10.0f), 1.0f, color_alpha(g_pal.outline_variant, 0.25f));
        if (valid && buf[slot].id > 0) {
            const char *name = join_item_name(js, buf[slot].id);
            draw_stack(r, name, buf[slot].count, 1.0f);
        }
        if (slot == s->hover) {
            ui_stroke(rect_inset(r, -2.0f), corners_all(12.0f), 2.0f, g_pal.primary);
        }
    }

    if (!valid) {
        ui_text_center(rect_cx(s->panel), s->panel.y + s->panel.h - 46.0f, T_WAIT, small,
                       g_pal.on_surface_variant);
    } else if (partial) {
        ui_text_center(rect_cx(s->panel), s->panel.y + s->panel.h - 30.0f, T_PARTIAL, small,
                       g_pal.error);
    } else if (s->status_t > 0.0f) {
        ui_text_center(rect_cx(s->panel), s->panel.y + s->panel.h - 30.0f, s->status, small,
                       g_pal.primary);
    }

    /* tooltip */
    if (s->hover >= 0 && valid && buf[s->hover].id > 0) {
        const char *name = join_item_name(js, buf[s->hover].id);
        const char *show = itemdb_name(name);
        char line[128];
        float w;
        Rect hr = slot_rect(s, s->hover);
        Rect tip;
        _snprintf(line, sizeof(line), "%s ×%d", show[0] != 0 ? show : name, buf[s->hover].count);
        line[sizeof(line) - 1] = 0;
        w = ui_text_width(line, label) + 20.0f;
        tip = rect(fminf(fmaxf(8.0f, s->mx - w * 0.5f), ui_w() - w - 8.0f),
                   fmaxf(8.0f, hr.y - 34.0f), w, 26.0f);
        ui_fill(tip, corners_all(8.0f), color_alpha(g_pal.inverse_surface, 0.94f));
        ui_text_in(tip, 10.0f, line, label, g_pal.inverse_on_surface);
    }

    /* server cursor stack follows the mouse */
    if (cursor.id > 0 && cursor.count > 0) {
        Rect cr = rect(s->mx - 20.0f, s->my - 20.0f, 40.0f, 40.0f);
        const char *name = join_item_name(js, cursor.id);
        ui_fill(cr, corners_all(8.0f), color_rgba(0.14f, 0.16f, 0.15f, 0.92f));
        ui_stroke(cr, corners_all(8.0f), 1.0f, color_alpha(g_pal.outline_variant, 0.35f));
        draw_stack(cr, name, cursor.count, 0.95f);
    }
    (void)title;
}
