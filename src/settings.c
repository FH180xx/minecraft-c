/*
 * settings.c - the settings page: render distance and boundary fog sliders,
 * developer verification mode with its red warning panel, and LAN hosting.
 */
#include "settings.h"

#include "log.h"
#include "text.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PAD 40.0f

static const char *T_BACK = "设置";
static const char *T_OVERLINE = "设置";
static const char *T_HEADLINE = "游戏设置";
static const char *T_BODY = "调整区块渲染、边界雾，以及日志与调试选项。";
static const char *T_LAN_TITLE = "开放局域网";
static const char *T_LAN_DESC = "把本地世界开放到局域网，原版客户端也能进来";
static const char *T_LAN_BUSY = "端口被占用，请换一个";
static const char *T_LAN_OPEN = "开放";
static const char *T_LAN_CLOSE = "关闭";

static const char *T_VIEW_TITLE = "渲染与边界雾";
static const char *T_VIEW_DESC = "远处区块可以提前停画；雾从开始距离平滑过渡到结束距离";
static const char *T_RD_LABEL = "区块渲染距离";
static const char *T_FS_LABEL = "雾开始";
static const char *T_FE_LABEL = "雾结束";

static const char *T_ROW_TITLE = "开发者验证模式";
static const char *T_ROW_DESC = "开启后日志会输出完整的登录信息（含账号凭证），仅用于排查问题";
static const char *T_ROW2_TITLE = "登录总输出";
static const char *T_ROW2_DESC = "登录时显示总输出窗口：记录每一次请求与响应（不限于 JSON），可一键复制";
static const char *T_WARN_ON = "调试输出已开启：日志里会出现完整令牌，请勿录屏或公开发布。";
static const char *T_NOTE = "更多设置会在第三阶段加入。";
static const char *T_DLG_TITLE = "开发者验证模式";
static const char *T_DLG_BODY =
    "警告：开启调试模式后，日志或其他部分输出可能会输出您的账号凭证。请勿开启 OBS 或其他录屏软件并发布到视频平台及其他平台上，这么做可能会导致您的账号凭证泄露。";

static Color fade(Color c, float a)
{
    return col_fade(c, a);
}

/* Rounded-rect exclamation mark. */
static void draw_warn_icon(Rect box, Color col)
{
    float u = box.w;
    Rect bar = rect(rect_cx(box) - u * 0.07f, box.y + u * 0.16f, u * 0.14f, u * 0.44f);
    Rect dot = rect(rect_cx(box) - u * 0.07f, box.y + u * 0.68f, u * 0.14f, u * 0.14f);
    ui_fill(bar, corners_all(u * 0.07f), col);
    ui_fill(dot, corners_all(u * 0.07f), col);
    (void)fade;
}

void settings_init(Settings *s)
{
    memset(s, 0, sizeof(*s));
    btn_init(&s->btn_back, 1.0f);
    btn_init(&s->btn_row, 1.0f);
    btn_init(&s->btn_lan_minus, 1.0f);
    btn_init(&s->btn_lan_plus, 1.0f);
    btn_init(&s->btn_lan_toggle, 1.0f);
    btn_init(&s->btn_row2, 1.0f);
    btn_init(&s->btn_cancel, 1.0f);
    btn_init(&s->btn_confirm, 1.0f);
    s->render_distance = 8;
    s->fog_start = 70;
    s->fog_end = 170;
    s->s_switch = spring_make(0.0f, MC_SPATIAL_K_FAST, MC_SPATIAL_Z_FAST);
    s->s_dlg_scale = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    s->s_dlg_alpha = spring_make(0.0f, MC_EFFECTS_K_DEFAULT, MC_EFFECTS_Z);
    s->s_scrim = spring_make(0.0f, MC_EFFECTS_K_DEFAULT, MC_EFFECTS_Z);
    s->focus = 0;
}

void settings_load(Settings *s, const char *path)
{
    FILE *f;
    char line[256];

    if (path != NULL) {
        _snprintf(s->path, sizeof(s->path), "%s", path);
        s->path[sizeof(s->path) - 1] = 0;
    }
    if (s->path[0] == 0) {
        return;
    }
    f = fopen(s->path, "rb");
    if (f == NULL) {
        return;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        int v;
        if (sscanf(line, "render_distance=%d", &v) == 1) {
            s->render_distance = v < 2 ? 2 : (v > 8 ? 8 : v);
        } else if (sscanf(line, "fog_start=%d", &v) == 1) {
            s->fog_start = v < 8 ? 8 : (v > 180 ? 180 : v);
        } else if (sscanf(line, "fog_end=%d", &v) == 1) {
            s->fog_end = v < 32 ? 32 : (v > 240 ? 240 : v);
        }
    }
    fclose(f);
    if (s->fog_end < s->fog_start + 16) {
        s->fog_end = s->fog_start + 16;
    }
    if (s->fog_start > s->fog_end - 16) {
        s->fog_start = s->fog_end - 16;
    }
    if (s->fog_start < 8) {
        s->fog_start = 8;
    }
}

void settings_save(Settings *s)
{
    FILE *f;
    if (s->path[0] == 0) {
        return;
    }
    f = fopen(s->path, "wb");
    if (f == NULL) {
        return;
    }
    fprintf(f, "render_distance=%d\n", s->render_distance);
    fprintf(f, "fog_start=%d\n", s->fog_start);
    fprintf(f, "fog_end=%d\n", s->fog_end);
    fclose(f);
    mc_logf("settings: saved view (distance=%d, fog=%d..%d)", s->render_distance,
            s->fog_start, s->fog_end);
}

void settings_enter(Settings *s)
{
    s->dialog_open = false;
    s->request_back = false;
    s->request_lan_toggle = false;
    if (s->lan_port <= 0) {
        s->lan_port = 25565;
    }
    s->lan_busy = false;
    s->lan_open = false;
    s->just_enabled = false;
    s->focus_visible = false;
    s->time = 0.0f;
    spring_jump(&s->s_dlg_alpha, 0.0f);
    spring_jump(&s->s_dlg_scale, 0.0f);
    spring_jump(&s->s_scrim, 0.0f);
    spring_jump(&s->s_switch, s->dev_mode ? 1.0f : 0.0f);
}

bool settings_dev_mode(const Settings *s)
{
    return s->dev_mode;
}

bool settings_take_just_enabled(Settings *s)
{
    bool v = s->just_enabled;
    s->just_enabled = false;
    return v;
}

void settings_open_warning(Settings *s)
{
    s->dialog_open = true;
    s->focus = 0;
    s->focus_visible = false;
    spring_jump(&s->s_dlg_scale, 0.0f);
    spring_jump(&s->s_dlg_alpha, 0.0f);
    spring_set(&s->s_dlg_alpha, 1.0f);
    spring_set(&s->s_dlg_scale, 1.0f);
    spring_set(&s->s_scrim, 1.0f);
}

static void close_warning(Settings *s)
{
    s->dialog_open = false;
    spring_set(&s->s_dlg_alpha, 0.0f);
    spring_set(&s->s_dlg_scale, 0.0f);
    spring_set(&s->s_scrim, 0.0f);
}

/* ------------------------------------------------------------------ layout */

static void layout_page(Settings *s)
{
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    const TextStyle *hl = type_style(TS_HEADLINE_LARGE, true);
    const TextStyle *bd = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    float W = ui_w();
    float H = ui_h();
    float colw = fminf(720.0f, W - PAD * 2.0f);
    float x = (W - colw) * 0.5f;
    float body_h = ui_text_height_wrapped(colw, T_BODY, bd);
    float total = lab->line + 10.0f + hl->line + 12.0f + body_h + 28.0f + 96.0f + 14.0f +
                  214.0f + 12.0f + small->line + 22.0f + small->line;
    if (s->dev_mode) {
        total += 96.0f + 12.0f;
    }
    float y = fmaxf(112.0f, (H - total) * 0.5f);

    s->back = rect(PAD, 16.0f, 48.0f, 48.0f);
    s->title = rect(PAD + 64.0f, 0.0f, 320.0f, 76.0f);

    s->overline = rect(x, y, colw, lab->line);
    y += lab->line + 10.0f;
    s->headline = rect(x, y, colw, hl->line);
    y += hl->line + 12.0f;
    s->body = rect(x, y, colw, body_h);
    y += body_h + 28.0f;

    s->card = rect(x, y, colw, 96.0f);
    s->card_switch = rect(x + 20.0f, rect_cy(s->card) - 16.0f, 52.0f, 32.0f);
    s->row_title = rect(s->card_switch.x + 76.0f, rect_cy(s->card) - 22.0f,
                        colw - 76.0f - 40.0f, 24.0f);
    s->row_desc = rect(s->row_title.x, rect_cy(s->card) + 2.0f, s->row_title.w, 16.0f);
    y += 96.0f + 12.0f;

    /* LAN hosting card */
    s->card3 = rect(x, y, colw, 96.0f);
    s->row3_title = rect(x + 20.0f, rect_cy(s->card3) - 22.0f, colw - 260.0f, 24.0f);
    s->row3_desc = rect(x + 20.0f, rect_cy(s->card3) + 2.0f, colw - 260.0f, 16.0f);
    s->lan_toggle = rect(rect_right(s->card3) - 124.0f, rect_cy(s->card3) - 20.0f, 104.0f, 40.0f);
    s->lan_plus = rect(s->lan_toggle.x - 8.0f - 32.0f, rect_cy(s->card3) - 16.0f, 32.0f, 32.0f);
    s->lan_minus = rect(s->lan_plus.x - 40.0f, s->lan_plus.y, 32.0f, 32.0f);
    y += 96.0f + 12.0f;

    /* render distance + boundary fog */
    s->card_view = rect(x, y, colw, 214.0f);
    s->view_title = rect(x + 20.0f, y + 16.0f, colw - 40.0f, 24.0f);
    s->view_desc = rect(x + 20.0f, y + 42.0f, colw - 40.0f, 18.0f);
    {
        float tx = x + 190.0f;
        float tw = fmaxf(120.0f, colw - 330.0f);
        s->rd_label = rect(x + 20.0f, y + 76.0f, 160.0f, 20.0f);
        s->rd_track = rect(tx, y + 82.0f, tw, 8.0f);
        s->rd_value = rect(x + colw - 118.0f, y + 76.0f, 98.0f, 20.0f);
        s->fs_label = rect(x + 20.0f, y + 116.0f, 160.0f, 20.0f);
        s->fs_track = rect(tx, y + 122.0f, tw, 8.0f);
        s->fs_value = rect(x + colw - 118.0f, y + 116.0f, 98.0f, 20.0f);
        s->fe_label = rect(x + 20.0f, y + 156.0f, 160.0f, 20.0f);
        s->fe_track = rect(tx, y + 162.0f, tw, 8.0f);
        s->fe_value = rect(x + colw - 118.0f, y + 156.0f, 98.0f, 20.0f);
    }
    y += 214.0f + 12.0f;

    /* second option only exists while developer mode is on */
    if (s->dev_mode) {
        s->card2 = rect(x, y, colw, 96.0f);
        s->card2_switch = rect(x + 20.0f, rect_cy(s->card2) - 16.0f, 52.0f, 32.0f);
        s->row2_title = rect(s->card2_switch.x + 76.0f, rect_cy(s->card2) - 22.0f,
                             colw - 76.0f - 40.0f, 24.0f);
        s->row2_desc = rect(s->row2_title.x, rect_cy(s->card2) + 2.0f, s->row2_title.w, 16.0f);
        y += 96.0f + 12.0f;
    } else {
        s->card2 = rect(0.0f, 0.0f, 0.0f, 0.0f);
        s->card2_switch = rect(0.0f, 0.0f, 0.0f, 0.0f);
        s->row2_title = rect(0.0f, 0.0f, 0.0f, 0.0f);
        s->row2_desc = rect(0.0f, 0.0f, 0.0f, 0.0f);
    }
    y += 2.0f;

    s->warn = rect(x, y, colw, small->line);
    y += small->line + 22.0f;
    s->note = rect(x, y, colw, small->line);
}

static void layout_dialog(Settings *s)
{
    const TextStyle *head = type_style(TS_HEADLINE_SMALL, true);
    const TextStyle *body = type_style(TS_BODY_MEDIUM, false);
    float W = ui_w();
    float H = ui_h();
    float dw = fminf(560.0f, W - 64.0f);
    float pad = 24.0f;
    float inner = dw - pad * 2.0f;
    float body_h = ui_text_height_wrapped(inner, T_DLG_BODY, body);
    float dh = pad * 2.0f + 40.0f + 12.0f + body_h + 24.0f + 40.0f;
    float dx = (W - dw) * 0.5f;
    float dy = fmaxf(20.0f, (H - dh) * 0.5f);
    float y = dy + pad;

    s->dlg = rect(dx, dy, dw, dh);
    s->dlg_icon = rect(dx + pad, y, 40.0f, 40.0f);
    s->dlg_head = rect(dx + pad + 56.0f, y + 8.0f, inner - 56.0f, head->line);
    y += 40.0f + 12.0f;
    s->dlg_body = rect(dx + pad, y, inner, body_h);

    s->dlg_b_confirm = rect(dx + dw - pad - 152.0f, dy + dh - pad - 40.0f, 152.0f, 40.0f);
    s->dlg_b_cancel = rect(s->dlg_b_confirm.x - 8.0f - 84.0f, s->dlg_b_confirm.y, 84.0f, 40.0f);
}

/* ------------------------------------------------------------------ update */

static void switch_on(Settings *s)
{
    if (s->dev_mode) {
        return;
    }
    s->dev_mode = true;
    s->just_enabled = true;
    mc_logf("settings: developer verification mode ON");
}

static void switch_off(Settings *s)
{
    if (!s->dev_mode) {
        return;
    }
    s->dev_mode = false;
    mc_logf("settings: developer verification mode OFF");
}

/* One mouse-draggable slider. Returns true when the integer value changed. */
static bool slider_update(Rect track, bool *drag, Input *in, int *value, int min, int max,
                          int step, bool *hover)
{
    bool changed = false;
    bool over = in->mouse_in && rect_contains(track, in->mx_dp, in->my_dp);
    if (over) {
        *hover = true;
    }
    if (in->pressed && over) {
        *drag = true;
    }
    if (!in->down) {
        *drag = false;
    }
    if (*drag && track.w > 1.0f) {
        float t = (in->mx_dp - track.x) / track.w;
        int v;
        if (t < 0.0f) {
            t = 0.0f;
        }
        if (t > 1.0f) {
            t = 1.0f;
        }
        v = min + (int)lroundf(t * (float)(max - min));
        if (step > 1) {
            v = min + ((v - min + step / 2) / step) * step;
        }
        if (v < min) {
            v = min;
        }
        if (v > max) {
            v = max;
        }
        if (v != *value) {
            *value = v;
            changed = true;
        }
    }
    return changed;
}

void settings_update(Settings *s, Input *in)
{
    bool hover_any = false;
    bool activate = in->key_pressed[VK_RETURN] || in->key_pressed[VK_SPACE];
    bool blocked = s->dialog_open;
    float dt = s->dt;

    layout_page(s);
    layout_dialog(s);

    s->time += dt;
    if (in->mouse_in && in->pressed) {
        s->focus_visible = false;
    }
    if (in->key_pressed[VK_TAB]) {
        s->focus_visible = true;
        s->focus = (s->focus + 1) % 2;
    }

    if (!blocked) {
        bool hover = false;

        bool changed = false;
        int fs_max = s->fog_end - 16;
        int fe_min = s->fog_start + 16;
        changed |= slider_update(s->rd_track, &s->drag_rd, in, &s->render_distance, 2, 8, 1,
                                 &hover);
        changed |= slider_update(s->fs_track, &s->drag_fs, in, &s->fog_start, 8, fs_max, 2,
                                 &hover);
        changed |= slider_update(s->fe_track, &s->drag_fe, in, &s->fog_end, fe_min, 240, 2,
                                 &hover);
        if (changed) {
            s->view_dirty = true;
        }
        if (s->view_dirty && in->released) {
            settings_save(s);
            s->view_dirty = false;
        }
        if (hover) {
            hover_any = true;
        }
    }

    /* The whole card is the target; the switch sits on its left. */
    {
        bool row_focused = !blocked && s->focus == 0 && s->focus_visible;
        bool hover = false;
        {
        bool on = !blocked;
        if (btn_interact(&s->btn_lan_minus, s->lan_minus, on, in, false, false, &hover)) {
            s->lan_port = (s->lan_port > 1024) ? s->lan_port - 1 : 65535;
            s->lan_busy = false;
        }
        if (btn_interact(&s->btn_lan_plus, s->lan_plus, on, in, false, false, &hover)) {
            s->lan_port = (s->lan_port < 65535) ? s->lan_port + 1 : 1024;
            s->lan_busy = false;
        }
        if (!s->lan_busy &&
            btn_interact(&s->btn_lan_toggle, s->lan_toggle, on, in, false, false, &hover)) {
            s->request_lan_toggle = true;
        }
    }
    bool clk_row = btn_interact(&s->btn_row, s->card, !blocked, in, row_focused,
                                    row_focused && activate, &hover_any);
        bool clk_back = btn_interact(&s->btn_back, s->back, !blocked, in, false, false,
                                     &hover_any);
        if (clk_row) {
            if (s->dev_mode) {
                switch_off(s);
            } else {
                settings_open_warning(s);
            }
        }
        if (clk_back) {
            settings_save(s);
            s->request_back = true;
        }
        if (!blocked && in->key_pressed[VK_ESCAPE]) {
            settings_save(s);
            s->request_back = true;
        }
    }

    if (blocked) {
        bool clk_cancel = btn_interact(&s->btn_cancel, s->dlg_b_cancel, true, in,
                                       !s->focus_visible, false, &hover_any);
        bool clk_confirm = btn_interact(&s->btn_confirm, s->dlg_b_confirm, true, in,
                                        s->focus_visible, s->focus_visible && activate,
                                        &hover_any);
        if (clk_cancel || in->key_pressed[VK_ESCAPE]) {
            close_warning(s);
        } else if (clk_confirm) {
            switch_on(s);
            close_warning(s);
        }
    }

    if (s->dev_mode) {
        bool row2_focused = !blocked && s->focus == 1 && s->focus_visible;
        if (btn_interact(&s->btn_row2, s->card2, !blocked, in, row2_focused,
                         row2_focused && activate, &hover_any)) {
            s->trace_window = !s->trace_window;
            mc_logf("settings: login trace window %s", s->trace_window ? "ON" : "OFF");
        }
    } else {
        s->trace_window = false;
    }

    spring_set(&s->s_switch, s->dev_mode ? 1.0f : 0.0f);
    spring_step(&s->s_switch, dt);
    spring_step(&s->s_dlg_alpha, dt);
    spring_step(&s->s_dlg_scale, dt);
    spring_set(&s->s_scrim, s->dialog_open ? 1.0f : 0.0f);
    spring_step(&s->s_scrim, dt);

    btn_animate(&s->btn_back, dt, s->focus_visible, 1.06f);
    btn_animate(&s->btn_row, dt, s->focus_visible, 1.004f);
    btn_animate(&s->btn_row2, dt, s->focus_visible, 1.004f);
    btn_animate(&s->btn_cancel, dt, s->focus_visible, 1.02f);
    btn_animate(&s->btn_confirm, dt, s->focus_visible, 1.02f);

    s->wants_hand = hover_any;
}

/* -------------------------------------------------------------------- draw */

static void draw_dialog_button(Btn *b, const char *label, bool primary)
{
    float sc = b->scale;
    Rect base = b->r;
    float w = base.w * sc;
    float h = base.h * sc;
    Rect rr = rect(rect_cx(base) - w * 0.5f, rect_cy(base) - h * 0.5f, w, h);
    float rad = mc_lerp(h * 0.5f, h * 0.30f, mc_clamp01(b->morph));
    Corners c = corners_all(rad);
    Color bg = primary ? g_pal.on_error_container : color_rgba(0.0f, 0.0f, 0.0f, 0.0f);
    Color fg = primary ? g_pal.error_container : g_pal.on_error_container;
    const TextStyle *st = type_style(TS_LABEL_LARGE, true);

    if (bg.a > 0.0f) {
        ui_fill(rr, c, bg);
    }
    if (b->layer > 0.0f) {
        ui_fill(rr, c, color_alpha(fg, b->layer * (primary ? 1.0f : 1.6f)));
    }
    ui_text_center(rect_cx(rr), rect_cy(rr) - st->line * 0.5f, label, st, fg);
}

static void draw_slider(Rect label_r, Rect track, Rect value_r, const char *label, int value,
                        int min, int max, const char *unit, const TextStyle *st)
{
    char buf[48];
    float t = max > min ? (float)(value - min) / (float)(max - min) : 0.0f;
    float kx;
    ui_text(label_r.x, label_r.y, label, st, g_pal.on_surface_variant);
    ui_fill(track, corners_all(4.0f), color_alpha(g_pal.on_surface, 0.14f));
    ui_fill(rect(track.x, track.y, track.w * t, track.h), corners_all(4.0f), g_pal.primary);
    kx = track.x + track.w * t;
    ui_fill(rect(kx - 7.0f, track.y - 6.0f, 14.0f, 20.0f), corners_all(7.0f), g_pal.primary);
    _snprintf(buf, sizeof(buf), "%d %s", value, unit);
    buf[sizeof(buf) - 1] = 0;
    ui_text_right(value_r.x + value_r.w, value_r.y, buf, st, g_pal.on_surface);
}

static void draw_page(Settings *s)
{
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    const TextStyle *hl = type_style(TS_HEADLINE_LARGE, true);
    const TextStyle *bd = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    const TextStyle *title = type_style(TS_TITLE_MEDIUM, true);
    float pos = spring_val(&s->s_switch);
    float hv = mc_clamp01(s->btn_row.layer / MC_STATE_HOVER);
    Rect back = s->back;
    float bs = s->btn_back.scale;
    Rect back_r = rect(rect_cx(back) - back.w * bs * 0.5f, rect_cy(back) - back.h * bs * 0.5f,
                       back.w * bs, back.h * bs);

    /* top bar */
    ui_fill(back_r, corners_all(back_r.w * 0.5f),
            color_alpha(g_pal.surface_container_high, mc_clamp01(s->btn_back.layer / MC_STATE_HOVER)));
    draw_icon(ICON_BACK, rect(back_r.x + 14.0f, back_r.y + 14.0f, 20.0f, 20.0f),
              g_pal.on_surface);
    ui_text(s->title.x, s->title.y + (76.0f - type_style(TS_TITLE_LARGE, true)->line) * 0.5f,
            T_BACK, type_style(TS_TITLE_LARGE, true), g_pal.on_surface);

    ui_text(s->overline.x, s->overline.y, T_OVERLINE, lab, g_pal.primary);
    ui_text(s->headline.x, s->headline.y, T_HEADLINE, hl, g_pal.on_surface);
    ui_text_wrapped(s->body.x, s->body.y, s->body.w, T_BODY, bd, g_pal.on_surface_variant);

    /* the switch card */
    ui_fill(s->card, corners_all(MC_SHAPE_XL - 4.0f), g_pal.surface_container);
    ui_stroke(s->card, corners_all(MC_SHAPE_XL - 4.0f), 1.0f,
              color_alpha(g_pal.outline_variant, 0.55f));
    if (s->btn_row.layer > 0.0f) {
        ui_fill(s->card, corners_all(MC_SHAPE_XL - 4.0f),
                color_alpha(g_pal.on_surface, s->btn_row.layer));
    }
    if (s->focus_visible && s->btn_row.focused) {
        ui_stroke(rect_inset(s->card, -4.0f), corners_all(MC_SHAPE_XL), 2.0f, g_pal.primary);
    }

    draw_switch(s->card_switch, pos,
                mc_clamp01(s->btn_row.layer / MC_STATE_HOVER) * 0.5f + hv * 0.2f);
    ui_text(s->row_title.x, s->row_title.y, T_ROW_TITLE, title, g_pal.on_surface);
    ui_text_ellipsis(s->row_desc.x, s->row_desc.y, s->row_desc.w, T_ROW_DESC, small,
                     g_pal.on_surface_variant);

    /* LAN card: the port, steppers and an open/close button */
    {
        char port[32];
        _snprintf(port, sizeof(port), "%d", s->lan_port);
        ui_fill(s->card3, corners_all(MC_SHAPE_XL - 4.0f), g_pal.surface_container);
        ui_stroke(s->card3, corners_all(MC_SHAPE_XL - 4.0f), 1.0f,
                  color_alpha(g_pal.outline_variant, 0.55f));
        ui_text(s->row3_title.x, s->row3_title.y, T_LAN_TITLE, title, g_pal.on_surface);
        ui_text_ellipsis(s->row3_desc.x, s->row3_desc.y, s->row3_desc.w,
                         s->lan_busy ? T_LAN_BUSY
                                     : (s->lan_hint[0] != 0 ? s->lan_hint : T_LAN_DESC),
                         small,
                         s->lan_busy ? color_rgba(0.92f, 0.42f, 0.38f, 1.0f)
                                     : g_pal.on_surface_variant);
        ui_text_center_in(s->lan_minus, "-", type_style(TS_TITLE_MEDIUM, true), g_pal.on_surface);
        ui_text_center_in(s->lan_plus, "+", type_style(TS_TITLE_MEDIUM, true), g_pal.on_surface);
        {
            Rect pl = rect(s->lan_minus.x - 100.0f, rect_cy(s->card3) - 12.0f, 92.0f, 24.0f);
            ui_text_center_in(pl, port, type_style(TS_TITLE_SMALL, true), g_pal.on_surface);
        }
        if (!s->lan_busy) {
            ui_fill(s->lan_toggle, corners_all(s->lan_toggle.h * 0.5f),
                    s->lan_open ? g_pal.error : g_pal.primary);
            ui_text_center_in(s->lan_toggle, s->lan_open ? T_LAN_CLOSE : T_LAN_OPEN,
                              type_style(TS_LABEL_LARGE, true),
                              s->lan_open ? g_pal.on_error : g_pal.on_primary);
        }
    }

    /* render distance + boundary fog card */
    {
        ui_fill(s->card_view, corners_all(MC_SHAPE_XL - 4.0f), g_pal.surface_container);
        ui_stroke(s->card_view, corners_all(MC_SHAPE_XL - 4.0f), 1.0f,
                  color_alpha(g_pal.outline_variant, 0.55f));
        ui_text(s->view_title.x, s->view_title.y, T_VIEW_TITLE, title, g_pal.on_surface);
        ui_text_ellipsis(s->view_desc.x, s->view_desc.y, s->view_desc.w, T_VIEW_DESC, small,
                         g_pal.on_surface_variant);
        draw_slider(s->rd_label, s->rd_track, s->rd_value, T_RD_LABEL, s->render_distance, 2, 8,
                    "区块", small);
        draw_slider(s->fs_label, s->fs_track, s->fs_value, T_FS_LABEL, s->fog_start, 8,
                    s->fog_end - 16, "格", small);
        draw_slider(s->fe_label, s->fe_track, s->fe_value, T_FE_LABEL, s->fog_end,
                    s->fog_start + 16, 240, "格", small);
    }

    if (s->dev_mode) {
        ui_fill(s->card2, corners_all(MC_SHAPE_XL - 4.0f), g_pal.surface_container);
        ui_stroke(s->card2, corners_all(MC_SHAPE_XL - 4.0f), 1.0f,
                  color_alpha(g_pal.outline_variant, 0.55f));
        if (s->btn_row2.layer > 0.0f) {
            ui_fill(s->card2, corners_all(MC_SHAPE_XL - 4.0f),
                    color_alpha(g_pal.on_surface, s->btn_row2.layer));
        }
        if (s->focus_visible && s->btn_row2.focused) {
            ui_stroke(rect_inset(s->card2, -4.0f), corners_all(MC_SHAPE_XL), 2.0f, g_pal.primary);
        }
        draw_switch(s->card2_switch, s->trace_window ? 1.0f : 0.0f,
                    mc_clamp01(s->btn_row2.layer / MC_STATE_HOVER) * 0.5f);
        ui_text(s->row2_title.x, s->row2_title.y, T_ROW2_TITLE, title, g_pal.on_surface);
        ui_text_ellipsis(s->row2_desc.x, s->row2_desc.y, s->row2_desc.w, T_ROW2_DESC, small,
                         g_pal.on_surface_variant);
    }

    if (s->dev_mode) {
        ui_text(s->warn.x, s->warn.y, T_WARN_ON, small, g_pal.error);
    }
    ui_text(s->note.x, s->note.y, T_NOTE, lab, color_alpha(g_pal.on_surface_variant, 0.6f));
}

static void draw_warning(Settings *s)
{
    const TextStyle *head = type_style(TS_HEADLINE_SMALL, true);
    const TextStyle *body = type_style(TS_BODY_MEDIUM, false);
    float sa = mc_clamp01(spring_val(&s->s_scrim));
    float a = mc_clamp01(spring_val(&s->s_dlg_alpha));
    float slide = spring_val(&s->s_dlg_scale);
    float dy = (1.0f - slide) * 22.0f;
    Rect dlg;
    Color top = g_pal.error_container;
    Color bot = color_mix(g_pal.error_container, color_rgba(0.0f, 0.0f, 0.0f, 1.0f), 0.52f);
    Color fg = g_pal.on_error_container;

    if (!s->dialog_open && sa <= 0.001f) {
        return;
    }

    /* black backdrop */
    ui_fill(rect(0.0f, 0.0f, ui_w(), ui_h()), corners_all(0.0f),
            color_alpha(g_pal.scrim, 0.78f * sa));

    dlg = rect_offset(s->dlg, 0.0f, dy);
    ui_soft(rect_inset(dlg, -8.0f), corners_all(MC_SHAPE_XL + 8.0f), 34.0f,
            color_alpha(g_pal.error, 0.22f * a));
    ui_fill_grad(dlg, corners_all(MC_SHAPE_XL), color_alpha(top, a), color_alpha(bot, a));
    ui_stroke(dlg, corners_all(MC_SHAPE_XL), 1.0f, color_alpha(fg, 0.18f * a));

    ui_fill(rect_offset(s->dlg_icon, 0.0f, dy), corners_all(20.0f), color_alpha(fg, 0.16f * a));
    {
        Rect ir = rect_offset(s->dlg_icon, 0.0f, dy);
        draw_warn_icon(rect(ir.x + 11.0f, ir.y + 11.0f, 18.0f, 18.0f), color_alpha(fg, a));
    }
    {
        Rect hr = rect_offset(s->dlg_head, 0.0f, dy);
        ui_text(hr.x, hr.y, T_DLG_TITLE, head, color_alpha(fg, a));
    }
    {
        Rect br = rect_offset(s->dlg_body, 0.0f, dy);
        ui_text_wrapped(br.x, br.y, br.w, T_DLG_BODY, body, color_alpha(fg, 0.96f * a));
    }

    draw_dialog_button(&s->btn_cancel, "取消", false);
    draw_dialog_button(&s->btn_confirm, "我已了解，开启", true);
}

void settings_draw(Settings *s)
{
    float W = ui_w();
    float H = ui_h();

    ui_fill(rect(0.0f, 0.0f, W, H), corners_all(0.0f), g_pal.surface);

    draw_page(s);
    if (s->dialog_open || spring_val(&s->s_scrim) > 0.002f) {
        draw_warning(s);
    }
}
