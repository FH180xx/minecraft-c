/* screen_saves.c - five-slot single-player save picker. */
#include "screen_saves.h"

#include "log.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <windows.h>

static const char *T_TITLE = "单人存档";
static const char *T_SUB = "选择一个槽位进入世界；空槽位会生成新的随机世界";
static const char *T_BACK = "返回";
static const char *T_PLAY = "进入";
static const char *T_NEW = "新建";
static const char *T_DEL = "删除";
static const char *T_EMPTY = "空槽位";

static void layout(SaveScreen *s)
{
    float W = ui_w();
    float H = ui_h();
    float pw = fminf(720.0f, W - 48.0f);
    float ph = fminf(560.0f, H - 80.0f);
    float x = (W - pw) * 0.5f;
    float y = (H - ph) * 0.5f;
    float row_h = 64.0f;
    float gap = 8.0f;
    int i;

    s->panel = rect(x, y, pw, ph);
    s->title = rect(x + 28.0f, y + 22.0f, pw - 56.0f, 34.0f);
    s->sub = rect(x + 28.0f, y + 58.0f, pw - 56.0f, 22.0f);
    for (i = 0; i < SAVE_SLOTS; ++i) {
        float ry = y + 100.0f + (float)i * (row_h + gap);
        s->row[i] = rect(x + 24.0f, ry, pw - 48.0f, row_h);
        s->b_main[i] = rect(rect_right(s->row[i]) - 108.0f, ry + 12.0f, 92.0f, 40.0f);
        s->b_del[i] = rect(s->b_main[i].x - 80.0f, ry + 12.0f, 68.0f, 40.0f);
    }
    s->b_back = rect(rect_right(s->panel) - 24.0f - 108.0f, rect_bottom(s->panel) - 24.0f - 40.0f,
                     108.0f, 40.0f);
}

void save_screen_enter(SaveScreen *s, const char *dir)
{
    int i;
    memset(s, 0, sizeof(*s));
    _snprintf(s->dir, sizeof(s->dir), "%s", dir != NULL ? dir : "");
    s->dir[sizeof(s->dir) - 1] = 0;
    s->request_load = -1;
    s->request_new = -1;
    s->request_delete = -1;
    s->request_back = false;
    for (i = 0; i < SAVE_SLOTS; ++i) {
        btn_init(&s->bb_main[i], 1.0f);
        btn_init(&s->bb_del[i], 1.0f);
    }
    btn_init(&s->bb_back, 1.0f);
    saves_scan(s->dir, s->slot_info);
}

void save_screen_update(SaveScreen *s, Input *in, float dt)
{
    bool hover_any = false;
    int i;

    s->dt = dt;
    s->time += dt;
    s->request_load = -1;
    s->request_new = -1;
    s->request_delete = -1;
    s->request_back = false;
    saves_scan(s->dir, s->slot_info);
    layout(s);

    if (in->key_pressed[VK_ESCAPE]) {
        s->request_back = true;
        s->wants_hand = false;
        return;
    }

    for (i = 0; i < SAVE_SLOTS; ++i) {
        bool exists = s->slot_info[i].exists;
        bool main_clk;
        bool del_clk = false;
        main_clk = btn_interact(&s->bb_main[i], s->b_main[i], true, in, false, false, &hover_any);
        btn_animate(&s->bb_main[i], dt, false, 1.0f);
        if (exists) {
            del_clk = btn_interact(&s->bb_del[i], s->b_del[i], true, in, false, false, &hover_any);
            btn_animate(&s->bb_del[i], dt, false, 1.0f);
        }
        if (main_clk) {
            if (exists) {
                s->request_load = i;
            } else {
                s->request_new = i;
            }
        } else if (del_clk) {
            s->request_delete = i;
        }
    }
    {
        bool back = btn_interact(&s->bb_back, s->b_back, true, in, false, false, &hover_any);
        btn_animate(&s->bb_back, dt, false, 1.0f);
        if (back) {
            s->request_back = true;
        }
    }
    s->wants_hand = hover_any;
}

void save_screen_draw(SaveScreen *s)
{
    const TextStyle *head = type_style(TS_HEADLINE_MEDIUM, true);
    const TextStyle *sub = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *label = type_style(TS_LABEL_LARGE, true);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    int i;

    ui_fill(rect(0.0f, 0.0f, ui_w(), ui_h()), corners_all(0.0f),
            color_alpha(g_pal.scrim, 0.78f));
    ui_soft(rect(s->panel.x - 18.0f, s->panel.y + 16.0f, s->panel.w + 36.0f,
                 s->panel.h + 24.0f),
            corners_all(34.0f), 42.0f, color_alpha(g_pal.shadow, 0.35f));
    ui_fill(s->panel, corners_all(28.0f), g_pal.surface_container_high);
    ui_stroke(s->panel, corners_all(28.0f), 1.0f, color_alpha(g_pal.outline_variant, 0.55f));

    ui_text(s->title.x, s->title.y, T_TITLE, head, g_pal.on_surface);
    ui_text(s->sub.x, s->sub.y, T_SUB, sub, color_alpha(g_pal.on_surface_variant, 0.9f));

    for (i = 0; i < SAVE_SLOTS; ++i) {
        const SaveInfo *info = &s->slot_info[i];
        char name[32];
        char detail[128];
        ui_fill(s->row[i], corners_all(16.0f), g_pal.surface_container);
        _snprintf(name, sizeof(name), "存档 %d", i + 1);
        ui_text(s->row[i].x + 20.0f, s->row[i].y + 9.0f, name, label,
                info->exists ? g_pal.on_surface : color_alpha(g_pal.on_surface, 0.55f));
        if (info->exists) {
            time_t t = (time_t)info->stamp;
            struct tm tmv;
            localtime_s(&tmv, &t);
            _snprintf(detail, sizeof(detail), "种子 %u · %04d-%02d-%02d %02d:%02d",
                      info->seed, tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                      tmv.tm_hour, tmv.tm_min);
        } else {
            _snprintf(detail, sizeof(detail), "%s · 点击「新建」生成世界", T_EMPTY);
        }
        detail[sizeof(detail) - 1] = 0;
        ui_text(s->row[i].x + 20.0f, s->row[i].y + 34.0f, detail, small,
                color_alpha(g_pal.on_surface_variant, 0.85f));

        draw_button(&s->bb_main[i], info->exists ? T_PLAY : T_NEW,
                    info->exists ? BTN_FILLED : BTN_TONAL, ICON_NONE,
                    type_style(TS_LABEL_LARGE, true), false);
        if (info->exists) {
            draw_button(&s->bb_del[i], T_DEL, BTN_TEXT, ICON_NONE,
                        type_style(TS_LABEL_LARGE, true), false);
        }
    }

    draw_button(&s->bb_back, T_BACK, BTN_TONAL, ICON_BACK,
                type_style(TS_LABEL_LARGE, true), false);
    ui_text(s->panel.x + 24.0f, rect_bottom(s->panel) - 40.0f,
            "Esc / 返回：主菜单", small, color_alpha(g_pal.on_surface_variant, 0.75f));
    (void)sub;
    (void)small;
}
