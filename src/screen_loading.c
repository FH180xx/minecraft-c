#include "screen_loading.h"

#include "log.h"
#include "m3.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const char *T_STEPS[LOAD_STEP_COUNT] = {"建立连接", "账号登录", "加密握手",
                                               "服务器配置", "加载区块", "生成世界"};
static const char *T_TITLE = "正在连接";
static const char *T_TITLE_FAIL = "连接失败";
static const char *T_OVERLINE = "多人游戏";
static const char *T_CANCEL = "取消";
static const char *T_RETRY = "重试";
static const char *T_CLOSE = "关闭";
static const char *T_HINT = "Esc 取消";

static float g_spin = 0.0f;

#define CARD_W 560.0f
#define CARD_PAD 32.0f
#define ROW_H 34.0f

void load_screen_init(LoadScreen *ls)
{
    memset(ls, 0, sizeof(*ls));
    btn_init(&ls->b_cancel, 1.0f);
    btn_init(&ls->b_retry, 1.0f);
    btn_init(&ls->b_close, 1.0f);
}

void load_screen_begin(LoadScreen *ls, const char *name, const char *host, unsigned short port)
{
    ls->active = true;
    ls->failed = false;
    ls->cancelled = false;
    ls->phase = JOIN_CONNECTING;
    ls->chunks = 0;
    ls->blocks = 0;
    ls->encrypted = 0;
    ls->progress = 0.04f;
    ls->shown = 0.0f;
    ls->fail_anim = 0.0f;
    ls->error[0] = 0;
    ls->request_cancel = false;
    ls->request_retry = false;
    ls->request_close = false;
    _snprintf(ls->name, sizeof(ls->name), "%s", name != NULL ? name : "");
    _snprintf(ls->host, sizeof(ls->host), "%s", host != NULL ? host : "");
    ls->port = port;
    _snprintf(ls->status, sizeof(ls->status), "%s", T_STEPS[LOAD_STEP_CONNECT]);
}

void load_screen_demo(LoadScreen *ls)
{
    load_screen_begin(ls, "DeerFolia 26.3", "frp-web.com", 57765);
    ls->progress = 0.62f;
    ls->shown = 0.62f;
    ls->chunks = 5;
    ls->blocks = 163840;
    ls->encrypted = 1;
    ls->phase = JOIN_PLAY;
    _snprintf(ls->status, sizeof(ls->status), "加载区块 5/8");
}

void load_screen_fail(LoadScreen *ls, const char *error)
{
    ls->failed = true;
    ls->progress = 1.0f;
    _snprintf(ls->error, sizeof(ls->error), "%s", error != NULL ? error : "未知错误");
    ls->error[sizeof(ls->error) - 1] = 0;
    _snprintf(ls->status, sizeof(ls->status), "%s", "连接中断");
}

/* Which step the session is on, and how far along it is. */
void load_screen_sync(LoadScreen *ls, const JoinSnapshot *snap, float dt)
{
    float target = ls->progress;

    if (!ls->active || ls->failed) {
        return;
    }
    ls->time += dt;
    ls->spin += dt;
    ls->phase = snap->phase;
    ls->chunks = snap->chunk_count;
    ls->blocks = snap->block_count;
    if (snap->error[0] != 0) {
        load_screen_fail(ls, snap->error);
        return;
    }
    switch (snap->phase) {
    case JOIN_CONNECTING:
        target = 0.06f;
        _snprintf(ls->status, sizeof(ls->status), "%s", "正在建立 TCP 连接…");
        break;
    case JOIN_LOGIN:
        target = 0.22f;
        _snprintf(ls->status, sizeof(ls->status), "%s", "正在登录服务器…");
        break;
    case JOIN_CONFIG:
        target = 0.42f;
        _snprintf(ls->status, sizeof(ls->status), "%s", "正在同步服务器配置…");
        break;
    case JOIN_PLAY:
        /* the interesting part: chunks arrive one by one */
        target = 0.55f + 0.35f * fminf((float)snap->chunk_count / 8.0f, 1.0f);
        _snprintf(ls->status, sizeof(ls->status), "加载区块 %d/8 · %d 方块",
                  snap->chunk_count < 8 ? snap->chunk_count : 8, snap->block_count);
        break;
    case JOIN_DONE:
        target = 0.94f;
        _snprintf(ls->status, sizeof(ls->status), "%s", "正在生成世界…");
        break;
    default:
        break;
    }
    if (target > ls->progress) {
        ls->progress = target;
    }
    ls->shown += (ls->progress - ls->shown) * fminf(1.0f, dt * 8.0f);
}

static void layout(LoadScreen *ls)
{
    float W = ui_w();
    float H = ui_h();
    float w = fminf(CARD_W, W - 80.0f);
    float h = 468.0f;
    float bw = 132.0f;

    ls->card = rect((W - w) * 0.5f, (H - h) * 0.5f, w, h);
    ls->btn_cancel = rect(ls->card.x + CARD_PAD, rect_bottom(ls->card) - 68.0f, bw, 44.0f);
    ls->btn_retry = rect(rect_right(ls->card) - CARD_PAD - bw * 2.0f - 12.0f,
                         rect_bottom(ls->card) - 68.0f, bw, 44.0f);
    ls->btn_close = rect(rect_right(ls->card) - CARD_PAD - bw, rect_bottom(ls->card) - 68.0f, bw,
                         44.0f);
}

void load_screen_update(LoadScreen *ls, Input *in, float dt)
{
    bool hover = false;
    float dl = dt;

    if (!ls->active) {
        return;
    }
    ls->time += dt;
    g_spin += dt * 6.0f;
    layout(ls);
    ls->fail_anim += ((ls->failed ? 1.0f : 0.0f) - ls->fail_anim) * fminf(1.0f, dt * 10.0f);

    if (ls->failed) {
        if (btn_interact(&ls->b_retry, ls->btn_retry, true, in, true, in->key_pressed[VK_RETURN],
                         &hover)) {
            ls->request_retry = true;
        }
        if (btn_interact(&ls->b_close, ls->btn_close, true, in, false, false, &hover)) {
            ls->request_close = true;
        }
    } else {
        if (btn_interact(&ls->b_cancel, ls->btn_cancel, true, in, false, false, &hover)) {
            ls->request_cancel = true;
        }
    }
    if (in->key_pressed[VK_ESCAPE]) {
        if (ls->failed) {
            ls->request_close = true;
        } else {
            ls->request_cancel = true;
        }
    }
    btn_animate(&ls->b_cancel, dl, false, 1.02f);
    btn_animate(&ls->b_retry, dl, false, 1.02f);
    btn_animate(&ls->b_close, dl, false, 1.02f);
}

/* Small rounded-rect indicator: done tick, active pulse, or pending dot. */
static void step_marker(float cx, float cy, int done, int active)
{
    float s = 8.0f;
    if (done) {
        ui_fill(rect(cx - s, cy - s, s * 2.0f, s * 2.0f), corners_all(6.0f), g_pal.primary);
    } else if (active) {
        float k = 0.75f + 0.25f * sinf(g_spin);
        ui_fill(rect(cx - s, cy - s, s * 2.0f, s * 2.0f), corners_all(6.0f),
                color_alpha(g_pal.primary, 0.35f + 0.4f * k));
        ui_stroke(rect(cx - s - 2.0f, cy - s - 2.0f, s * 2.0f + 4.0f, s * 2.0f + 4.0f),
                  corners_all(8.0f), 2.0f, color_alpha(g_pal.primary, 0.9f));
    } else {
        ui_stroke(rect(cx - s, cy - s, s * 2.0f, s * 2.0f), corners_all(6.0f), 1.5f,
                  color_alpha(g_pal.on_surface_variant, 0.35f));
    }
}

void load_screen_draw(LoadScreen *ls)
{
    float W = ui_w();
    float H = ui_h();
    const TextStyle *hl = type_style(TS_HEADLINE_SMALL, true);
    const TextStyle *body = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    int i;
    int step_now = LOAD_STEP_CONNECT;
    float y;

    if (!ls->active) {
        return;
    }
    layout(ls);

    /* scrim */
    ui_fill(rect(0.0f, 0.0f, W, H), corners_all(0.0f), color_alpha(g_pal.scrim, 0.62f));

    /* card */
    ui_shadow(ls->card, corners_all(28.0f), 26.0f, color_alpha(g_pal.shadow, 0.55f));
    ui_fill(ls->card, corners_all(28.0f), g_pal.surface_container_high);
    ui_stroke(ls->card, corners_all(28.0f), 1.0f, color_alpha(g_pal.outline_variant, 0.5f));

    /* error tint behind the header once it failed */
    if (ls->fail_anim > 0.01f) {
        Rect band = rect(ls->card.x, ls->card.y, ls->card.w, 96.0f);
        ui_fill(band, corners_all(28.0f), color_alpha(g_pal.error_container,
                                                          0.35f * ls->fail_anim));
    }

    ui_text(ls->card.x + CARD_PAD, ls->card.y + 26.0f, T_OVERLINE,
            type_style(TS_LABEL_SMALL, true), g_pal.on_surface_variant);
    ui_text(ls->card.x + CARD_PAD, ls->card.y + 50.0f, ls->failed ? T_TITLE_FAIL : T_TITLE, hl,
            ls->failed ? g_pal.error : g_pal.on_surface);
    {
        char where[160];
        _snprintf(where, sizeof(where), "%s%s%s", ls->name[0] != 0 ? ls->name : "服务器", " · ",
                  ls->host);
        where[sizeof(where) - 1] = 0;
        ui_text(ls->card.x + CARD_PAD, ls->card.y + 88.0f, where, small, g_pal.on_surface_variant);
    }

    /* overall progress bar */
    {
        Rect track = rect(ls->card.x + CARD_PAD, ls->card.y + 120.0f, ls->card.w - CARD_PAD * 2.0f,
                          8.0f);
        ui_fill(track, corners_all(4.0f), color_alpha(g_pal.surface_variant, 0.9f));
        if (ls->failed) {
            ui_fill(track, corners_all(4.0f), color_alpha(g_pal.error, 0.85f));
        } else {
            float w = fmaxf(10.0f, track.w * ls->shown);
            ui_fill(rect(track.x, track.y, w, track.h), corners_all(4.0f), g_pal.primary);
            /* a soft highlight at the leading edge */
            ui_fill(rect(track.x + w - 18.0f, track.y, 18.0f, track.h), corners_all(4.0f),
                    color_alpha(g_pal.on_primary, 0.35f));
        }
        ui_text(ls->card.x + CARD_PAD, ls->card.y + 136.0f, ls->status, body, g_pal.on_surface);
        {
            char pct[16];
            _snprintf(pct, sizeof(pct), "%d%%", (int)(ls->shown * 100.0f + 0.5f));
            ui_text_right(rect_right(ls->card) - CARD_PAD, ls->card.y + 136.0f, pct, small,
                          g_pal.on_surface_variant);
        }
    }

    /* the step list */
    if (ls->failed) {
        Rect panel = rect(ls->card.x + CARD_PAD, ls->card.y + 172.0f,
                          ls->card.w - CARD_PAD * 2.0f, 96.0f);
        ui_fill(panel, corners_all(16.0f), g_pal.error_container);
        ui_text(panel.x + 16.0f, panel.y + 14.0f, "服务器返回的错误", small,
                color_alpha(g_pal.on_error_container, 0.8f));
        ui_text_wrapped(panel.x + 16.0f, panel.y + 38.0f, panel.w - 32.0f, ls->error, small,
                        g_pal.on_error_container);
    } else {
        for (i = 0; i < LOAD_STEP_COUNT; ++i) {
            if (ls->phase == JOIN_CONNECTING && i == LOAD_STEP_CONNECT) {
                step_now = i;
                break;
            }
            if (ls->phase == JOIN_LOGIN && i == LOAD_STEP_LOGIN) {
                step_now = i;
                break;
            }
            if (ls->phase == JOIN_PLAY) {
                step_now = (ls->chunks > 0) ? LOAD_STEP_CHUNKS : LOAD_STEP_CONFIG;
                break;
            }
            if (ls->phase == JOIN_DONE) {
                step_now = LOAD_STEP_WORLD;
                break;
            }
        }
        y = ls->card.y + 188.0f;
        for (i = 0; i < LOAD_STEP_COUNT; ++i) {
            int done = i < step_now;
            int active = i == step_now;
            step_marker(ls->card.x + CARD_PAD + 9.0f, y + 9.0f, done, active);
            ui_text(ls->card.x + CARD_PAD + 32.0f, y, T_STEPS[i], small,
                    active ? g_pal.on_surface
                           : (done ? g_pal.on_surface_variant
                                   : color_alpha(g_pal.on_surface_variant, 0.55f)));
            if (i == LOAD_STEP_CHUNKS && ls->chunks > 0) {
                char n[32];
                _snprintf(n, sizeof(n), "%d 区块", ls->chunks);
                ui_text_right(rect_right(ls->card) - CARD_PAD, y, n, small,
                              g_pal.on_surface_variant);
            }
            if (i == LOAD_STEP_CRYPTO && ls->encrypted) {
                ui_text_right(rect_right(ls->card) - CARD_PAD, y, "AES-128", small,
                              color_alpha(g_pal.primary, 0.9f));
            }
            y += ROW_H;
        }
    }

    /* actions */
    if (ls->failed) {
        draw_button(&ls->b_retry, T_RETRY, BTN_FILLED, ICON_NONE, small, false);
        draw_button(&ls->b_close, T_CLOSE, BTN_TEXT, ICON_NONE, small, false);
    } else {
        draw_button(&ls->b_cancel, T_CANCEL, BTN_OUTLINED, ICON_NONE, small, false);
        ui_text_right(rect_right(ls->card) - CARD_PAD, ls->card.y + 26.0f, T_HINT, small,
                      color_alpha(g_pal.on_surface_variant, 0.7f));
    }
}
