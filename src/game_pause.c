/* Pause overlay implementation, appended to game.c by the build (see game.c). */
#include "game.h"

#include "log.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

static const char *P_TITLE = "已暂停";
static const char *P_MISC_TITLE = "杂七杂八";
static const char *P_BTN[3] = {"继续", "设置", "退出游戏"};
static const char *P_MISC_BTN[3] = {"重新生成世界", "回到主菜单", "返回"};
static const char *P_ROW[3] = {"飞行模式", "调试信息（F3）", "创造模式"};
static const char *P_ROW_DESC[3] = {"开启后可以离地飞行", "显示坐标、朝向、三角形数",
                                    "生存：消耗方块、掉落物；创造：无限放置、可飞行"};

void game_pause_open(Game *g)
{
    Pause *p = &g->pause;
    int i;
    g->paused = true;
    p->submenu = false;
    p->focus = 0;
    p->action = PAUSE_NONE;
    p->t = 0.0f;
    for (i = 0; i < 3; ++i) {
        btn_init(&p->bb_main[i], 1.0f);
        btn_init(&p->misc_bb[i], 1.0f);
    }
    btn_init(&p->bb_respawn, 1.0f);
}

static void pause_layout(Pause *p)
{
    float W = ui_w();
    float H = ui_h();
    float w = fminf(440.0f, W - 72.0f);
    float pad = 28.0f;
    float x = (W - w) * 0.5f;
    float h;
    float y;
    int i;

    if (!p->submenu) {
        h = pad + 34.0f + 8.0f + 20.0f + 22.0f + 3.0f * 56.0f + 2.0f * 12.0f + 12.0f +
            40.0f + pad;
        p->panel = rect(x, (H - h) * 0.5f, w, h);
        y = p->panel.y + pad;
        p->title = rect(x + pad, y, w - pad * 2.0f, 34.0f);
        y += 34.0f + 8.0f;
        p->sub = rect(x + pad, y, w - pad * 2.0f, 20.0f);
        y += 20.0f + 22.0f;
        for (i = 0; i < 3; ++i) {
            p->b_main[i] = rect(x + pad, y, w - pad * 2.0f, 56.0f);
            y += 56.0f + 12.0f;
        }
        p->b_respawn = rect(x + pad, y + 2.0f, w - pad * 2.0f, 40.0f);
    } else {
        h = pad + 30.0f + 14.0f + 3.0f * 68.0f + 12.0f + 3.0f * 46.0f + 2.0f * 8.0f + pad;
        p->misc = rect(x, (H - h) * 0.5f, w, h);
        y = p->misc.y + pad;
        p->misc_title = rect(x + pad, y, w - pad * 2.0f, 30.0f);
        y += 30.0f + 14.0f;
        for (i = 0; i < 3; ++i) {
            p->misc_rows[i] = rect(x + pad, y, w - pad * 2.0f, 68.0f);
            p->misc_sw[i] = rect(rect_right(p->misc_rows[i]) - 52.0f - 16.0f,
                                 rect_cy(p->misc_rows[i]) - 16.0f, 52.0f, 32.0f);
            y += 68.0f;
        }
        y += 12.0f;
        for (i = 0; i < 3; ++i) {
            p->misc_b[i] = rect(x + pad, y, w - pad * 2.0f, 46.0f);
            y += 46.0f + 8.0f;
        }
    }
}

bool game_pause_update(Game *g, Input *in)
{
    Pause *p = &g->pause;
    bool hover = false;
    bool act = in->key_pressed[VK_RETURN] || in->key_pressed[VK_SPACE];
    int i;

    p->t += g->dt;
    p->action = PAUSE_NONE;
    pause_layout(p);

    if (in->key_pressed[VK_ESCAPE]) {
        p->action = p->submenu ? PAUSE_MISC_CLOSE : PAUSE_RESUME;
        return true;
    }

    if (!p->submenu) {
        for (i = 0; i < 3; ++i) {
            if (btn_interact(&p->bb_main[i], p->b_main[i], true, in, p->focus == i,
                             act && p->focus == i, &hover)) {
                p->action = (i == 0) ? PAUSE_RESUME
                                     : (i == 1 ? PAUSE_SETTINGS : PAUSE_MAIN_MENU);
            }
        }
        if (btn_interact(&p->bb_respawn, p->b_respawn, true, in, false, false, &hover)) {
            p->action = PAUSE_RESPAWN;
        }
    } else {
        for (i = 0; i < 3; ++i) {
            if (btn_interact(&p->misc_bb[i], p->misc_b[i], true, in, p->focus == i,
                             act && p->focus == i, &hover)) {
                p->action = (i == 0) ? PAUSE_REGENERATE
                                     : (i == 1 ? PAUSE_MAIN_MENU : PAUSE_MISC_CLOSE);
            }
        }
        /* the three switches (hit-tested directly: rows are not buttons) */
        if (in->pressed && rect_contains(p->misc_sw[0], in->mx_dp, in->my_dp)) {
            if (g->mode == GAME_MODE_SURVIVAL) {
                game_status(g, "生存模式不能飞行");
            } else {
                g->flying = !g->flying;
                mc_logf("game: pause -> flying %s", g->flying ? "on" : "off");
            }
        }
        if (in->pressed && rect_contains(p->misc_sw[1], in->mx_dp, in->my_dp)) {
            g->show_debug = !g->show_debug;
            mc_logf("game: pause -> debug %s", g->show_debug ? "on" : "off");
        }
        if (in->pressed && rect_contains(p->misc_sw[2], in->mx_dp, in->my_dp)) {
            if (g->mode_locked) {
                game_status(g, "联机时模式由服务器决定");
            } else {
                game_set_mode(g, g->mode == GAME_MODE_CREATIVE ? GAME_MODE_SURVIVAL
                                                               : GAME_MODE_CREATIVE);
            }
        }
        if (in->mouse_in && (rect_contains(p->misc_sw[0], in->mx_dp, in->my_dp) ||
                             rect_contains(p->misc_sw[1], in->mx_dp, in->my_dp) ||
                             rect_contains(p->misc_sw[2], in->mx_dp, in->my_dp))) {
            hover = true;
        }
    }

    if (in->key_pressed[VK_TAB] || in->key_pressed[VK_DOWN]) {
        p->focus = (p->focus + 1) % 3;
    }
    if (in->key_pressed[VK_UP]) {
        p->focus = (p->focus + 2) % 3;
    }

    for (i = 0; i < 3; ++i) {
        btn_animate(&p->bb_main[i], g->dt, false, 1.02f);
        btn_animate(&p->misc_bb[i], g->dt, false, 1.02f);
    }
    btn_animate(&p->bb_respawn, g->dt, false, 1.01f);
    return hover;
}

static void draw_switch_row(Rect row, Rect sw, int i, bool on)
{
    const TextStyle *title = type_style(TS_TITLE_SMALL, false);
    const TextStyle *desc = type_style(TS_BODY_SMALL, false);
    Color bg = g_pal.surface_container_high;

    ui_fill(row, corners_all(MC_SHAPE_L), bg);
    ui_text(row.x + 20.0f, rect_cy(row) - title->line, P_ROW[i], title, g_pal.on_surface);
    ui_text_ellipsis(row.x + 20.0f, rect_cy(row) + 2.0f, row.w - 40.0f, P_ROW_DESC[i], desc,
                     g_pal.on_surface_variant);
    draw_switch(sw, on ? 1.0f : 0.0f, 0.0f);
}

void game_pause_draw(Game *g)
{
    Pause *p = &g->pause;
    const TextStyle *head = type_style(TS_HEADLINE_SMALL, true);
    const TextStyle *body = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    const TextStyle *label = type_style(TS_LABEL_LARGE, true);
    char line[160];

    /* the only background: a neutral scrim over the frozen world */
    ui_fill(rect(0.0f, 0.0f, ui_w(), ui_h()), corners_all(0.0f),
            color_rgba(0.02f, 0.03f, 0.03f, 0.62f));

    if (!p->submenu) {
        ui_shadow(p->panel, corners_all(MC_SHAPE_XL - 4.0f), 40.0f,
                  color_alpha(g_pal.shadow, 0.45f));
        ui_fill(p->panel, corners_all(MC_SHAPE_XL - 4.0f), g_pal.surface_container);
        ui_stroke(p->panel, corners_all(MC_SHAPE_XL - 4.0f), 1.0f,
                  color_alpha(g_pal.outline_variant, 0.7f));

        ui_text(p->title.x, p->title.y + 2.0f, P_TITLE, head, g_pal.on_surface);
        _snprintf(line, sizeof(line), "种子 %u · XYZ %.1f %.1f %.1f · %d 三角形", g->world.seed,
                  g->pos.x, g->pos.y, g->pos.z, g->tris);
        line[sizeof(line) - 1] = 0;
        ui_text_ellipsis(p->sub.x, p->sub.y, p->sub.w, line, small, g_pal.on_surface_variant);

        draw_button(&p->bb_main[0], P_BTN[0], BTN_FILLED, ICON_NONE, label, false);
        draw_button(&p->bb_main[1], P_BTN[1], BTN_TONAL, ICON_NONE, label, false);
        draw_button(&p->bb_main[2], P_BTN[2], BTN_OUTLINED, ICON_NONE, label, false);
        draw_button(&p->bb_respawn, "回到出生点", BTN_TEXT, ICON_NONE, body, false);
    } else {
        ui_shadow(p->misc, corners_all(MC_SHAPE_XL - 4.0f), 40.0f,
                  color_alpha(g_pal.shadow, 0.45f));
        ui_fill(p->misc, corners_all(MC_SHAPE_XL - 4.0f), g_pal.surface_container);
        ui_stroke(p->misc, corners_all(MC_SHAPE_XL - 4.0f), 1.0f,
                  color_alpha(g_pal.outline_variant, 0.7f));

        ui_text(p->misc_title.x, p->misc_title.y, P_MISC_TITLE, head, g_pal.on_surface);
        draw_switch_row(p->misc_rows[0], p->misc_sw[0], 0, g->flying && g->mode == GAME_MODE_CREATIVE);
        draw_switch_row(p->misc_rows[1], p->misc_sw[1], 1, g->show_debug);
        draw_switch_row(p->misc_rows[2], p->misc_sw[2], 2, g->mode == GAME_MODE_CREATIVE);
        draw_button(&p->misc_bb[0], P_MISC_BTN[0], BTN_OUTLINED, ICON_NONE, label, false);
        draw_button(&p->misc_bb[1], P_MISC_BTN[1], BTN_TONAL, ICON_NONE, label, false);
        draw_button(&p->misc_bb[2], P_MISC_BTN[2], BTN_TEXT, ICON_NONE, label, false);
    }
}
