/*
 * login.c - the sign-in page.
 *
 * Three modes share one card: Microsoft device code, offline nickname, or a
 * third-party skin site (authlib-injector). Everything is drawn with rounded
 * rectangles; the developer "total output" window is a scrollable clipped view
 * over the trace buffer.
 */
#include "login.h"

#include "launcher.h"
#include "log.h"
#include "os.h"
#include "trace.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PAD 40.0f
#define PAGE_TOP 104.0f
#define SEG_H 40.0f
#define CARD_PAD 24.0f
#define BTN_H 56.0f
#define FIELD_H 48.0f

static const char *T_STEPS[4][2] = {
    {"打开浏览器", "点「登录」后会自动打开微软的登录页"},
    {"输入验证码", "把窗口里显示的验证码填进去"},
    {"同意授权", "用你的微软账号确认一次"},
    {"回到游戏", "游戏会自动拿到令牌并显示账号"},
};
static const char *T_MODES[3] = {"微软账户", "离线账号", "皮肤站"};
static const char *T_OFFLINE_HINT = "UUID 由玩家名按 Java 的离线规则生成，服务器会认成同一个玩家。";
static const char *T_SKIN_HINT = "使用 Blessing Skin / LittleSkin 等站点，走 authlib-injector 接口。";
static const char *T_SKIN_DEFAULT = "littleskin.cn";
static const char *T_TRACE_TITLE = "总输出";

static float card_height(int mode)
{
    if (mode == LOGIN_MODE_OFFLINE) {
        return CARD_PAD * 2.0f + 22.0f + FIELD_H + 12.0f + 16.0f + 16.0f + BTN_H;
    }
    if (mode == LOGIN_MODE_SKIN) {
        return CARD_PAD * 2.0f + 3.0f * (22.0f + FIELD_H + 16.0f) + 16.0f + 16.0f + BTN_H;
    }
    return CARD_PAD * 2.0f + 4.0f * 44.0f + 3.0f * 10.0f + BTN_H + 16.0f;
}

void login_init(Login *l)
{
    memset(l, 0, sizeof(*l));
    btn_init(&l->btn_back, 1.0f);
    btn_init(&l->btn_msa, 1.0f);
    btn_init(&l->btn_offline, 1.0f);
    btn_init(&l->btn_skin, 1.0f);
    btn_init(&l->btn_trace, 1.0f);
    btn_init(&l->btn_copy_code, 1.0f);
    btn_init(&l->btn_browser, 1.0f);
    btn_init(&l->btn_cancel, 1.0f);
    btn_init(&l->btn_done, 1.0f);
    btn_init(&l->btn_retry, 1.0f);
    btn_init(&l->btn_code_tile, 1.0f);
    btn_init(&l->b_trace_copy, 1.0f);
    btn_init(&l->b_trace_close, 1.0f);
    {
        int i;
        for (i = 0; i < 3; ++i) {
            btn_init(&l->btn_seg[i], 1.0f);
        }
    }
    tf_init(&l->tf_name, 16, false);
    tf_init(&l->tf_host, 120, false);
    tf_init(&l->tf_user, 90, false);
    tf_init(&l->tf_pass, 90, true);
    l->s_dlg_scale = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    l->s_dlg_alpha = spring_make(0.0f, MC_EFFECTS_K_DEFAULT, MC_EFFECTS_Z);
    l->s_scrim = spring_make(0.0f, MC_EFFECTS_K_DEFAULT, MC_EFFECTS_Z);
    l->last_phase = -1;
    l->dlg_focus = 0;
    l->mode = LOGIN_MODE_MSA;
}

void login_enter(Login *l)
{
    l->code[0] = 0;
    l->verify_uri[0] = 0;
    l->browser_opened = false;
    l->browser_failed = false;
    l->copied_timer = 0.0f;
    l->dialog_open = false;
    l->request_back = false;
    l->request_msa = false;
    l->request_offline = false;
    l->request_skin = false;
    l->skin_busy = false;
    l->skin_failed = false;
    l->skin_error[0] = 0;
    l->last_phase = -1;
    l->focus = 0;
    l->focus_visible = false;
    l->trace_open = false;
    l->trace_scroll = 0.0f;
    l->tf_name.focused = false;
    l->tf_host.focused = false;
    l->tf_user.focused = false;
    l->tf_pass.focused = false;
    if (l->tf_host.len == 0) {
        /* sensible default so the skin-site form is usable at once */
        _snprintf(l->tf_host.text, sizeof(l->tf_host.text), "%s", T_SKIN_DEFAULT);
        l->tf_host.len = (int)strlen(l->tf_host.text);
    }
    spring_jump(&l->s_dlg_alpha, 0.0f);
    spring_jump(&l->s_dlg_scale, 0.0f);
    spring_jump(&l->s_scrim, 0.0f);
}

void login_open_dialog(Login *l)
{
    l->dialog_open = true;
    l->dlg_focus = 0;
    spring_jump(&l->s_dlg_scale, 0.0f);
    spring_jump(&l->s_dlg_alpha, 0.0f);
    spring_set(&l->s_dlg_alpha, 1.0f);
    spring_set(&l->s_dlg_scale, 1.0f);
    spring_set(&l->s_scrim, 1.0f);
}

static void close_dialog(Login *l)
{
    l->dialog_open = false;
    spring_set(&l->s_dlg_alpha, 0.0f);
    spring_set(&l->s_dlg_scale, 0.0f);
    spring_set(&l->s_scrim, 0.0f);
}

void login_close_dialog(Login *l)
{
    close_dialog(l);
}

void login_restart(Login *l)
{
    l->code[0] = 0;
    l->browser_opened = false;
    l->browser_failed = false;
    l->copied_timer = 0.0f;
    login_open_dialog(l);
}

static void login_open_trace(Login *l)
{
    l->trace_open = true;
    l->trace_scroll = 1e6f; /* start pinned to the newest lines */
    l->trace_copied = 0.0f;
}

/* ------------------------------------------------------------------ layout */

static void layout_page(Login *l)
{
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    const TextStyle *hl = type_style(TS_HEADLINE_LARGE, true);
    const TextStyle *bd = type_style(TS_BODY_MEDIUM, false);
    float W = ui_w();
    float H = ui_h();
    float colw = fminf(680.0f, W - PAD * 2.0f);
    float x = (W - colw) * 0.5f;
    float y = PAGE_TOP;
    float seg_w = fminf(480.0f, colw);
    float sx = x + (colw - seg_w) * 0.5f;
    float ch = card_height(l->mode);
    float inner = colw - CARD_PAD * 2.0f;
    int i;

    (void)H;
    l->back = rect(PAD, 16.0f, 48.0f, 48.0f);
    l->title = rect(PAD + 64.0f, 0.0f, 320.0f, 76.0f);

    l->overline = rect(x, y, colw, lab->line);
    y += lab->line + 8.0f;
    l->headline = rect(x, y, colw, hl->line);
    y += hl->line + 10.0f;
    l->body = rect(x, y, colw, bd->line * 2.0f);
    y += bd->line * 2.0f + 24.0f;

    for (i = 0; i < 3; ++i) {
        l->seg[i] = rect(sx + (seg_w / 3.0f) * (float)i, y, seg_w / 3.0f, SEG_H);
    }
    y += SEG_H + 20.0f;

    l->card = rect(x, y, colw, ch);
    {
        float cy = y + CARD_PAD;
        if (l->mode == LOGIN_MODE_MSA) {
            l->steps = rect(x + CARD_PAD, cy, inner, 4.0f * 44.0f + 3.0f * 10.0f);
            for (i = 0; i < 4; ++i) {
                l->step_rows[i] =
                    rect(l->steps.x, l->steps.y + (44.0f + 10.0f) * (float)i, l->steps.w, 44.0f);
            }
            l->b_msa_r = rect(x + CARD_PAD, y + ch - CARD_PAD - BTN_H, inner, BTN_H);
        } else if (l->mode == LOGIN_MODE_OFFLINE) {
            l->tf_name_r = rect(x + CARD_PAD, cy + 22.0f, inner, FIELD_H);
            l->note_offline = rect(x + CARD_PAD, l->tf_name_r.y + FIELD_H + 12.0f, inner, 16.0f);
            l->b_offline_r = rect(x + CARD_PAD, y + ch - CARD_PAD - BTN_H, inner, BTN_H);
        } else {
            l->lbl_host = rect(x + CARD_PAD, cy, inner, 16.0f);
            l->tf_host_r = rect(x + CARD_PAD, cy + 22.0f, inner, FIELD_H);
            cy += 22.0f + FIELD_H + 16.0f;
            l->lbl_user = rect(x + CARD_PAD, cy, inner, 16.0f);
            l->tf_user_r = rect(x + CARD_PAD, cy + 22.0f, inner, FIELD_H);
            cy += 22.0f + FIELD_H + 16.0f;
            l->lbl_pass = rect(x + CARD_PAD, cy, inner, 16.0f);
            l->tf_pass_r = rect(x + CARD_PAD, cy + 22.0f, inner, FIELD_H);
            l->note_skin = rect(x + CARD_PAD, y + ch - CARD_PAD - BTN_H - 12.0f - 32.0f, inner,
                                32.0f);
            l->b_skin_r = rect(x + CARD_PAD, y + ch - CARD_PAD - BTN_H, inner, BTN_H);
        }
    }
    l->btn_back.r = l->back;
    l->btn_msa.r = l->b_msa_r;
    l->btn_offline.r = l->b_offline_r;
    l->btn_skin.r = l->b_skin_r;
    {
        int i2;
        for (i2 = 0; i2 < 3; ++i2) {
            l->btn_seg[i2].r = l->seg[i2];
        }
    }

    y += ch + 14.0f;
    l->skin_status = rect(x, y, colw, 32.0f);
    y += 36.0f;
    l->b_trace = rect(x, y, 168.0f, 44.0f);
    l->btn_trace.r = l->b_trace;
    l->dlg_b_copy = l->dlg_b_copy;
}

static void layout_dialog(Login *l, const MsaSnapshot *snap)
{
    float W = ui_w();
    float H = ui_h();
    float dw = fminf(560.0f, W - 64.0f);
    float pad = 24.0f;
    float inner = dw - pad * 2.0f;
    bool success = snap->phase == MSA_SUCCESS;
    bool failed = snap->phase == MSA_FAILED || snap->phase == MSA_CANCELLED;
    float dh;
    float dx;
    float dy;
    float y;

    if (success) {
        dh = pad * 2.0f + 32.0f + 6.0f + 24.0f + 18.0f + 84.0f + 16.0f + 20.0f + 20.0f + 40.0f;
    } else if (failed) {
        dh = pad * 2.0f + 32.0f + 6.0f + 40.0f + 18.0f + 96.0f + 16.0f + 20.0f + 20.0f + 40.0f;
    } else {
        dh = pad * 2.0f + 32.0f + 6.0f + 40.0f + 18.0f + 96.0f + 14.0f + 20.0f + 14.0f + 4.0f +
             20.0f + 40.0f;
    }
    dx = (W - dw) * 0.5f;
    dy = fmaxf(20.0f, (H - dh) * 0.5f);
    l->dlg = rect(dx, dy, dw, dh);

    y = dy + pad;
    l->dlg_head = rect(dx + pad, y, inner, 32.0f);
    y += 32.0f + 6.0f;
    l->dlg_body = rect(dx + pad, y, inner, success ? 24.0f : 40.0f);
    y += (success ? 24.0f : 40.0f) + 18.0f;
    l->dlg_code = rect(dx + pad, y, inner, (success || failed) ? 84.0f : 96.0f);
    y += ((success || failed) ? 84.0f : 96.0f) + (failed ? 16.0f : 14.0f);
    l->dlg_status = rect(dx + pad, y, inner, 20.0f);
    y += 20.0f + 14.0f;
    l->dlg_progress = rect(dx + pad, y, inner, 4.0f);

    if (success) {
        l->dlg_b_done = rect(dx + dw - pad - 140.0f, dy + dh - pad - 40.0f, 140.0f, 40.0f);
    } else if (failed) {
        l->dlg_b_retry = rect(dx + dw - pad - 116.0f, dy + dh - pad - 40.0f, 116.0f, 40.0f);
        l->dlg_b_cancel = rect(l->dlg_b_retry.x - 8.0f - 88.0f, l->dlg_b_retry.y, 88.0f, 40.0f);
    } else {
        l->dlg_b_copy = rect(dx + dw - pad - 136.0f, dy + dh - pad - 40.0f, 136.0f, 40.0f);
        l->dlg_b_browser =
            rect(l->dlg_b_copy.x - 8.0f - 128.0f, l->dlg_b_copy.y, 128.0f, 40.0f);
        l->dlg_b_cancel = rect(l->dlg_b_browser.x - 8.0f - 80.0f, l->dlg_b_copy.y, 80.0f, 40.0f);
    }
}

static void layout_trace(Login *l)
{
    float W = ui_w();
    float H = ui_h();
    float tw = fminf(780.0f, W - 64.0f);
    float th = fminf(560.0f, H - 120.0f);
    float x = (W - tw) * 0.5f;
    float y = fmaxf(24.0f, (H - th) * 0.5f);

    l->trace_card = rect(x, y, tw, th);
    l->trace_head = rect(x + 20.0f, y + 14.0f, tw - 40.0f, 32.0f);
    l->trace_b_close = rect(x + tw - 20.0f - 80.0f, y + 12.0f, 80.0f, 36.0f);
    l->trace_b_copy = rect(l->trace_b_close.x - 8.0f - 104.0f, l->trace_b_close.y, 104.0f, 36.0f);
    l->trace_view = rect(x + 16.0f, y + 58.0f, tw - 32.0f, th - 58.0f - 16.0f);
    l->b_trace_copy.r = l->trace_b_copy;
    l->b_trace_close.r = l->trace_b_close;
}

/* ------------------------------------------------------------------ update */

static bool key_activate(Input *in)
{
    return in->key_pressed[VK_RETURN] || in->key_pressed[VK_SPACE];
}

static void set_mode(Login *l, int mode)
{
    if (l->mode == mode) {
        return;
    }
    l->mode = mode;
    l->focus = 0;
    l->focus_visible = false;
    l->skin_failed = false;
    l->tf_name.focused = false;
    l->tf_host.focused = false;
    l->tf_user.focused = false;
    l->tf_pass.focused = false;
}

void login_update(Login *l, Input *in, MsaSession *session)
{
    MsaSnapshot snap;
    bool hover_any = false;
    bool blocked;
    float dt = l->dt;

    msa_snapshot(session, &snap);
    layout_page(l);
    layout_dialog(l, &snap);
    layout_trace(l);

    l->time += dt;
    if (l->copied_timer > 0.0f) {
        l->copied_timer -= dt;
    }
    if (l->trace_copied > 0.0f) {
        l->trace_copied -= dt;
    }

    /* A fresh device code arrived: copy it, open the browser, show the window. */
    if (snap.user_code[0] != 0 && strcmp(snap.user_code, l->code) != 0) {
        _snprintf(l->code, sizeof(l->code), "%s", snap.user_code);
        _snprintf(l->verify_uri, sizeof(l->verify_uri), "%s", snap.verify_uri);
        os_copy_clipboard(l->code);
        l->copied_timer = 4.0f;
        if (!l->browser_opened) {
            l->browser_opened = true;
            if (!msa_open_url(l->verify_uri[0] != 0 ? l->verify_uri
                                                    : "https://www.microsoft.com/link")) {
                l->browser_failed = true;
                mc_logf("login: browser launch refused, showing the manual URL");
                trace_add("[msa] 浏览器启动失败，请手动访问 %s", l->verify_uri);
            }
        }
        if (!l->dialog_open) {
            login_open_dialog(l);
        }
        if (l->trace_available && !l->trace_open) {
            login_open_trace(l);
        }
        mc_logf("login: device code %s shown", l->code);
    }
    if ((int)snap.phase != l->last_phase) {
        mc_logf("login: phase -> %s", msa_phase_text(snap.phase));
        trace_add("[msa] 阶段 -> %s", msa_phase_text(snap.phase));
        l->last_phase = (int)snap.phase;
    }

    if (in->mouse_in && in->pressed) {
        l->focus_visible = false;
    }
    blocked = l->dialog_open || l->trace_open || snap.phase == MSA_REQUESTING ||
              snap.phase == MSA_WAITING || snap.phase == MSA_SIGNING_IN;

    /* top bar + mode segments */
    {
        bool clk_back = btn_interact(&l->btn_back, l->back, !blocked, in, false, false,
                                     &hover_any);
        int i;
        if (clk_back) {
            l->request_back = true;
        }
        for (i = 0; i < 3; ++i) {
            bool clk = btn_interact(&l->btn_seg[i], l->seg[i], !blocked, in, false, false,
                                    &hover_any);
            if (clk) {
                set_mode(l, i);
            }
        }
    }

    /* mode specific actions */
    if (!blocked) {
        if (l->mode == LOGIN_MODE_MSA) {
            if (btn_interact(&l->btn_msa, l->b_msa_r, true, in, false, false, &hover_any)) {
                l->request_msa = true;
            }
        } else if (l->mode == LOGIN_MODE_OFFLINE) {
            tf_edit(&l->tf_name, l->tf_name_r, in, dt, true, &hover_any);
            if (btn_interact(&l->btn_offline, l->b_offline_r, true, in, false, false,
                             &hover_any)) {
                const char *name = l->tf_name.text;
                if (name[0] == 0) {
                    l->skin_failed = true;
                    _snprintf(l->skin_error, sizeof(l->skin_error), "先输入玩家名");
                } else {
                    _snprintf(l->offline_name, sizeof(l->offline_name), "%s", name);
                    l->request_offline = true;
                }
            }
        } else {
            tf_edit(&l->tf_host, l->tf_host_r, in, dt, true, &hover_any);
            tf_edit(&l->tf_user, l->tf_user_r, in, dt, true, &hover_any);
            tf_edit(&l->tf_pass, l->tf_pass_r, in, dt, true, &hover_any);
            if (btn_interact(&l->btn_skin, l->b_skin_r, !l->skin_busy, in, false, false,
                             &hover_any)) {
                if (l->tf_host.len == 0 || l->tf_user.len == 0 || l->tf_pass.len == 0) {
                    l->skin_failed = true;
                    _snprintf(l->skin_error, sizeof(l->skin_error), "站点、账号、密码都要填");
                } else {
                    _snprintf(l->skin_host, sizeof(l->skin_host), "%s", l->tf_host.text);
                    _snprintf(l->skin_user, sizeof(l->skin_user), "%s", l->tf_user.text);
                    _snprintf(l->skin_pass, sizeof(l->skin_pass), "%s", l->tf_pass.text);
                    l->request_skin = true;
                    l->skin_failed = false;
                }
            }
        }

        if (l->trace_available &&
            btn_interact(&l->btn_trace, l->b_trace, true, in, false, false, &hover_any)) {
            login_open_trace(l);
        }

        if (in->key_pressed[VK_ESCAPE]) {
            l->request_back = true;
        }
        if (in->key_pressed[VK_TAB]) {
            l->focus = (l->focus + 1) % 4;
            l->focus_visible = true;
        }
    }

    /* Microsoft dialog */
    if (l->dialog_open) {
        bool success = snap.phase == MSA_SUCCESS;
        bool failed = snap.phase == MSA_FAILED || snap.phase == MSA_CANCELLED;
        bool act = key_activate(in);

        if (success) {
            if (btn_interact(&l->btn_done, l->dlg_b_done, true, in, true, act, &hover_any)) {
                close_dialog(l);
                l->request_back = true;
            }
        } else if (failed) {
            if (btn_interact(&l->btn_retry, l->dlg_b_retry, true, in, true, act, &hover_any)) {
                l->request_msa = true;
            }
            if (btn_interact(&l->btn_cancel, l->dlg_b_cancel, true, in, false, false, &hover_any)) {
                close_dialog(l);
            }
        } else {
            bool clk_copy = btn_interact(&l->btn_copy_code, l->dlg_b_copy, l->code[0] != 0, in,
                                         l->dlg_focus == 0, act && l->dlg_focus == 0, &hover_any);
            bool clk_browser = btn_interact(&l->btn_browser, l->dlg_b_browser, true, in,
                                            l->dlg_focus == 1, act && l->dlg_focus == 1,
                                            &hover_any);
            bool clk_cancel = btn_interact(&l->btn_cancel, l->dlg_b_cancel, true, in,
                                           l->dlg_focus == 2, act && l->dlg_focus == 2,
                                           &hover_any);
            bool clk_tile = btn_interact(&l->btn_code_tile, l->dlg_code, l->code[0] != 0, in,
                                         false, false, &hover_any);
            if (clk_copy || clk_tile) {
                if (l->code[0] != 0) {
                    os_copy_clipboard(l->code);
                    l->copied_timer = 4.0f;
                }
            }
            if (clk_browser) {
                if (!msa_open_url(l->verify_uri[0] != 0 ? l->verify_uri
                                                        : "https://www.microsoft.com/link")) {
                    l->browser_failed = true;
                } else {
                    l->browser_failed = false;
                }
            }
            if (clk_cancel) {
                msa_cancel(session);
                close_dialog(l);
            }
        }

        if (in->key_pressed[VK_ESCAPE] && !l->trace_open) {
            msa_cancel(session);
            close_dialog(l);
        } else if (in->key_pressed[VK_TAB] && !success && !failed) {
            l->dlg_focus = (l->dlg_focus + 1) % 3;
            l->focus_visible = true;
        }
    }

    /* total output window */
    if (l->trace_open) {
        size_t count = trace_count();
        int rows = (int)(l->trace_view.h / 16.0f) - 1;
        float max_scroll;
        if (rows < 1) {
            rows = 1;
        }
        max_scroll = (float)count - (float)rows;
        if (max_scroll < 0.0f) {
            max_scroll = 0.0f;
        }
        l->trace_scroll -= in->wheel * 3.0f;
        if (l->trace_scroll < 0.0f) {
            l->trace_scroll = 0.0f;
        }
        if (l->trace_scroll > max_scroll) {
            l->trace_scroll = max_scroll;
        }
        if (btn_interact(&l->b_trace_close, l->trace_b_close, true, in, false, false,
                         &hover_any)) {
            l->trace_open = false;
        }
        if (btn_interact(&l->b_trace_copy, l->trace_b_copy, true, in, false, false, &hover_any)) {
            static char big[1 << 20];
            size_t n = trace_copy_all(big, sizeof(big));
            os_copy_clipboard(big);
            l->trace_copied = 3.0f;
            mc_logf("login: trace copied (%u bytes)", (unsigned)n);
        }
        if (in->key_pressed[VK_ESCAPE]) {
            l->trace_open = false;
        }
    }

    /* springs + animation */
    spring_step(&l->s_dlg_alpha, dt);
    spring_step(&l->s_dlg_scale, dt);
    spring_set(&l->s_scrim, l->dialog_open ? 1.0f : 0.0f);
    spring_step(&l->s_scrim, dt);

    {
        int i;
        btn_animate(&l->btn_back, dt, false, 1.06f);
        for (i = 0; i < 3; ++i) {
            btn_animate(&l->btn_seg[i], dt, false, 1.01f);
        }
        btn_animate(&l->btn_msa, dt, false, 1.015f);
        btn_animate(&l->btn_offline, dt, false, 1.015f);
        btn_animate(&l->btn_skin, dt, false, 1.015f);
        btn_animate(&l->btn_trace, dt, false, 1.02f);
    }
    btn_animate(&l->btn_copy_code, dt, l->focus_visible, 1.02f);
    btn_animate(&l->btn_browser, dt, l->focus_visible, 1.02f);
    btn_animate(&l->btn_cancel, dt, l->focus_visible, 1.02f);
    btn_animate(&l->btn_done, dt, l->focus_visible, 1.02f);
    btn_animate(&l->btn_retry, dt, l->focus_visible, 1.02f);
    btn_animate(&l->btn_code_tile, dt, false, 1.005f);
    btn_animate(&l->b_trace_copy, dt, false, 1.02f);
    btn_animate(&l->b_trace_close, dt, false, 1.02f);

    l->wants_hand = hover_any;
}

/* -------------------------------------------------------------------- draw */

static void draw_segments(Login *l)
{
    const TextStyle *st = type_style(TS_LABEL_LARGE, true);
    int i;
    for (i = 0; i < 3; ++i) {
        Corners c;
        Color bg = color_rgba(0.0f, 0.0f, 0.0f, 0.0f);
        Color fg = g_pal.on_surface_variant;
        bool sel = (l->mode == i);
        float rad = SEG_H * 0.5f;
        float inner = 8.0f;
        c.tl = (i == 0) ? rad : inner;
        c.bl = (i == 0) ? rad : inner;
        c.tr = (i == 2) ? rad : inner;
        c.br = (i == 2) ? rad : inner;
        if (sel) {
            bg = g_pal.secondary_container;
            fg = g_pal.on_secondary_container;
        }
        ui_fill(l->seg[i], c, bg);
        ui_stroke(l->seg[i], c, 1.0f, color_alpha(g_pal.outline, sel ? 0.0f : 0.7f));
        if (l->btn_seg[i].layer > 0.0f) {
            ui_fill(l->seg[i], c, color_alpha(fg, l->btn_seg[i].layer));
        }
        ui_text_center(rect_cx(l->seg[i]), rect_cy(l->seg[i]) - st->line * 0.5f, T_MODES[i], st,
                       fg);
    }
}

static void draw_msa_card(Login *l, const MsaSnapshot *snap)
{
    const TextStyle *num = type_style(TS_LABEL_SMALL, true);
    const TextStyle *title = type_style(TS_TITLE_SMALL, false);
    const TextStyle *desc = type_style(TS_BODY_SMALL, false);
    bool busy = snap->phase == MSA_REQUESTING || snap->phase == MSA_WAITING ||
                snap->phase == MSA_SIGNING_IN;
    int i;

    for (i = 0; i < 4; ++i) {
        Rect row = l->step_rows[i];
        Rect dot = rect(row.x, rect_cy(row) - 14.0f, 28.0f, 28.0f);
        char n[8];
        _snprintf(n, sizeof(n), "%d", i + 1);
        ui_fill(dot, corners_all(14.0f), g_pal.primary_container);
        ui_text_center_in(dot, n, num, g_pal.on_primary_container);
        ui_text(row.x + 42.0f, rect_cy(row) - title->line, T_STEPS[i][0], title, g_pal.on_surface);
        ui_text(row.x + 42.0f, rect_cy(row) - title->line + title->line, T_STEPS[i][1], desc,
                g_pal.on_surface_variant);
    }
    draw_button(&l->btn_msa, busy ? "正在登录…" : "登录", BTN_FILLED, ICON_PERSON,
                type_style(TS_LABEL_LARGE, true), false);
}

static void draw_offline_card(Login *l)
{
    const TextStyle *lab = type_style(TS_LABEL_MEDIUM, false);
    const TextStyle *hint = type_style(TS_BODY_SMALL, false);

    ui_text(l->tf_name_r.x, l->tf_name_r.y - 22.0f, "玩家名", lab, g_pal.on_surface_variant);
    tf_draw(&l->tf_name, l->tf_name_r, "例如 Steve", type_style(TS_BODY_MEDIUM, false));
    ui_text_wrapped(l->note_offline.x, l->note_offline.y, l->note_offline.w, T_OFFLINE_HINT, hint,
                    g_pal.on_surface_variant);
    draw_button(&l->btn_offline, "使用离线账号进入", BTN_FILLED, ICON_PERSON,
                type_style(TS_LABEL_LARGE, true), false);
}

static void draw_skin_card(Login *l)
{
    const TextStyle *lab = type_style(TS_LABEL_MEDIUM, false);
    const TextStyle *hint = type_style(TS_BODY_SMALL, false);
    const TextStyle *body = type_style(TS_BODY_MEDIUM, false);

    ui_text(l->lbl_host.x, l->lbl_host.y, "站点地址", lab, g_pal.on_surface_variant);
    tf_draw(&l->tf_host, l->tf_host_r, "littleskin.cn", type_style(TS_BODY_MEDIUM, false));
    ui_text(l->lbl_user.x, l->lbl_user.y, "邮箱或用户名", lab, g_pal.on_surface_variant);
    tf_draw(&l->tf_user, l->tf_user_r, "you@example.com", body);
    ui_text(l->lbl_pass.x, l->lbl_pass.y, "密码", lab, g_pal.on_surface_variant);
    tf_draw(&l->tf_pass, l->tf_pass_r, "输入密码", body);

    ui_text_wrapped(l->note_skin.x, l->note_skin.y, l->note_skin.w, T_SKIN_HINT, hint,
                    g_pal.on_surface_variant);
    draw_button(&l->btn_skin, l->skin_busy ? "正在登录…" : "登录皮肤站", BTN_FILLED, ICON_BROWSER,
                type_style(TS_LABEL_LARGE, true), false);
}

static void draw_page(Login *l, const MsaSnapshot *snap)
{
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    const TextStyle *hl = type_style(TS_HEADLINE_LARGE, true);
    const TextStyle *bd = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    Rect back = l->back;
    float bs = l->btn_back.scale;
    Rect back_r = rect(rect_cx(back) - back.w * bs * 0.5f, rect_cy(back) - back.h * bs * 0.5f,
                       back.w * bs, back.h * bs);

    ui_fill(back_r, corners_all(back_r.w * 0.5f),
            color_alpha(g_pal.surface_container_high,
                        mc_clamp01(l->btn_back.layer / MC_STATE_HOVER)));
    draw_icon(ICON_BACK, rect(back_r.x + 14.0f, back_r.y + 14.0f, 20.0f, 20.0f),
              g_pal.on_surface);
    ui_text(l->title.x, l->title.y + (76.0f - type_style(TS_TITLE_LARGE, true)->line) * 0.5f,
            "登录", type_style(TS_TITLE_LARGE, true), g_pal.on_surface);

    ui_text(l->overline.x, l->overline.y, "登录 · 三种方式", lab, g_pal.primary);
    ui_text(l->headline.x, l->headline.y, "选择一种登录方式", hl, g_pal.on_surface);
    ui_text(l->body.x, l->body.y, "微软账户可以进正版服务器；离线账号不需要密码；皮肤站用于第三方皮肤服务。",
            bd, g_pal.on_surface_variant);

    draw_segments(l);

    /* white-ish card keeps the three forms visually equal */
    ui_fill(l->card, corners_all(MC_SHAPE_XL - 4.0f), g_pal.surface_container_low);
    ui_stroke(l->card, corners_all(MC_SHAPE_XL - 4.0f), 1.0f,
              color_alpha(g_pal.outline_variant, 0.5f));

    if (l->mode == LOGIN_MODE_MSA) {
        draw_msa_card(l, snap);
    } else if (l->mode == LOGIN_MODE_OFFLINE) {
        draw_offline_card(l);
    } else {
        draw_skin_card(l);
    }

    /* status line */
    if (l->skin_failed) {
        ui_text(l->skin_status.x, l->skin_status.y, l->skin_error, small, g_pal.error);
    } else if (l->mode == LOGIN_MODE_SKIN && l->skin_busy) {
        ui_text(l->skin_status.x, l->skin_status.y, "正在和皮肤站握手…", small,
                g_pal.on_surface_variant);
    } else if (l->mode == LOGIN_MODE_MSA) {
        const char *status;
        if (snap->phase == MSA_SUCCESS) {
            status = "已登录，可以在主菜单看到你的账号";
        } else if (snap->phase == MSA_FAILED) {
            status = "上次登录失败，可以再试一次";
        } else if (snap->phase == MSA_CANCELLED) {
            status = "已取消";
        } else {
            status = "点「登录」开始，浏览器会自动打开";
        }
        ui_text(l->skin_status.x, l->skin_status.y, status, small, g_pal.on_surface_variant);
    }

    if (l->trace_available) {
        draw_button(&l->btn_trace, "总输出", BTN_OUTLINED, ICON_COPY,
                    type_style(TS_LABEL_LARGE, true), false);
    }
}

static void draw_dialog(Login *l, const MsaSnapshot *snap)
{
    const TextStyle *head = type_style(TS_HEADLINE_SMALL, true);
    const TextStyle *body = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    const TextStyle *label = type_style(TS_LABEL_LARGE, true);
    float a = mc_clamp01(spring_val(&l->s_dlg_alpha));
    float slide = spring_val(&l->s_dlg_scale);
    float dy = (1.0f - slide) * 22.0f;
    bool success = snap->phase == MSA_SUCCESS;
    bool failed = snap->phase == MSA_FAILED || snap->phase == MSA_CANCELLED;

    if (!l->dialog_open && a <= 0.001f) {
        return;
    }

    ui_fill(rect(0.0f, 0.0f, ui_w(), ui_h()), corners_all(0.0f),
            color_alpha(g_pal.scrim, 0.46f * mc_clamp01(spring_val(&l->s_scrim))));
    {
        Rect dlg = rect_offset(l->dlg, 0.0f, dy);
        ui_shadow(dlg, corners_all(MC_SHAPE_XL), 32.0f, color_alpha(g_pal.shadow, 0.38f * a));
        ui_fill(dlg, corners_all(MC_SHAPE_XL), color_alpha(g_pal.surface_container_high, a));
        ui_stroke(dlg, corners_all(MC_SHAPE_XL), 1.0f, color_alpha(g_pal.outline_variant, 0.8f * a));
    }

    if (success) {
        Rect head_r = rect_offset(l->dlg_head, 0.0f, dy);
        Rect box = rect_offset(l->dlg_code, 0.0f, dy);
        Rect st = rect_offset(l->dlg_status, 0.0f, dy);
        Rect icon = rect(box.x + 20.0f, rect_cy(box) - 24.0f, 48.0f, 48.0f);
        char line[256];

        ui_text(head_r.x, head_r.y, "登录成功", head, color_alpha(g_pal.on_surface, a));
        ui_fill(box, corners_all(MC_SHAPE_L), color_alpha(g_pal.surface_container, a));
        ui_fill(icon, corners_all(24.0f), color_alpha(g_pal.primary_container, a));
        draw_icon(ICON_CHECK, rect(icon.x + 12.0f, icon.y + 12.0f, 24.0f, 24.0f),
                  color_alpha(g_pal.on_primary_container, a));
        ui_text(box.x + 84.0f, rect_cy(box) - 20.0f, snap->username, body,
                color_alpha(g_pal.on_surface, a));
        {
            char uuid_m[80];
            secret_mask(snap->uuid, uuid_m, sizeof(uuid_m));
            _snprintf(line, sizeof(line), "UUID %s", uuid_m);
            line[sizeof(line) - 1] = 0;
        }
        ui_text_ellipsis(box.x + 84.0f, rect_cy(box) - 2.0f, box.w - 104.0f, line, small,
                         color_alpha(g_pal.on_surface_variant, a));
        ui_text(st.x, st.y, "令牌只保存在内存里，关掉游戏即失效", small,
                color_alpha(g_pal.on_surface_variant, a));
        draw_button(&l->btn_done, "进入主菜单", BTN_FILLED, ICON_NONE, label, false);
        return;
    }

    ui_text(rect_offset(l->dlg_head, 0.0f, dy).x, rect_offset(l->dlg_head, 0.0f, dy).y,
            failed ? "登录没有完成" : "在浏览器中完成登录", head, color_alpha(g_pal.on_surface, a));
    ui_text_wrapped(rect_offset(l->dlg_body, 0.0f, dy).x, rect_offset(l->dlg_body, 0.0f, dy).y,
                    l->dlg_body.w,
                    failed ? "这次没有拿到令牌。可以重试，或者先关闭窗口。"
                           : "如果浏览器没有自动打开，点「打开浏览器」，然后输入下面这串验证码。",
                    body, color_alpha(g_pal.on_surface_variant, a));

    {
        Rect box = rect_offset(l->dlg_code, 0.0f, dy);
        if (failed) {
            ui_fill(box, corners_all(MC_SHAPE_L), color_alpha(g_pal.error_container, a));
            ui_text_wrapped(box.x + 18.0f, box.y + 16.0f, box.w - 36.0f,
                            snap->error[0] != 0 ? snap->error : "未知错误", body,
                            color_alpha(g_pal.on_error_container, a));
        } else {
            Rect code_r = rect_offset(l->btn_code_tile.r, 0.0f, dy);
            float code_scale = l->btn_code_tile.scale;
            Rect inner = rect(rect_cx(code_r) - code_r.w * code_scale * 0.5f,
                              rect_cy(code_r) - code_r.h * code_scale * 0.5f,
                              code_r.w * code_scale, code_r.h * code_scale);
            const TextStyle *mono = type_style(TS_DISPLAY_SMALL, true);
            ui_fill(inner, corners_all(MC_SHAPE_L), color_alpha(g_pal.surface_container, a));
            if (l->btn_code_tile.layer > 0.0f) {
                ui_fill(inner, corners_all(MC_SHAPE_L),
                        color_alpha(g_pal.primary, l->btn_code_tile.layer * a));
            }
            if (l->code[0] != 0) {
                ui_text_center(rect_cx(inner), rect_cy(inner) - mono->line * 0.5f, l->code, mono,
                               color_alpha(g_pal.on_surface, a));
            } else {
                ui_text_center(rect_cx(inner), rect_cy(inner) - body->line * 0.5f,
                               "正在申请验证码…", body,
                               color_alpha(g_pal.on_surface_variant, a));
            }
            ui_text(inner.x + 18.0f, inner.y + 10.0f, "验证码", small,
                    color_alpha(g_pal.on_surface_variant, 0.9f * a));
            ui_text_right(inner.x + inner.w - 18.0f, inner.y + 10.0f,
                          l->verify_uri[0] != 0 ? l->verify_uri : "https://www.microsoft.com/link",
                          small, color_alpha(g_pal.on_surface_variant, 0.75f * a));
        }
    }

    {
        Rect st = rect_offset(l->dlg_status, 0.0f, dy);
        Rect pr = rect_offset(l->dlg_progress, 0.0f, dy);
        char status[300];
        if (l->browser_failed) {
            _snprintf(status, sizeof(status),
                      "浏览器没能自动打开：请手动访问 www.microsoft.com/link 填入验证码");
        } else if (l->copied_timer > 0.0f) {
            _snprintf(status, sizeof(status), "验证码已复制到剪贴板，直接粘贴即可");
        } else if (snap->phase == MSA_REQUESTING) {
            _snprintf(status, sizeof(status), "正在向微软申请验证码…");
        } else if (snap->phase == MSA_SIGNING_IN) {
            _snprintf(status, sizeof(status), "%s", snap->step[0] ? snap->step : "正在登录…");
        } else if (snap->phase == MSA_WAITING) {
            _snprintf(status, sizeof(status), "等待授权 · 剩余 %d 秒 · 已查询 %d 次",
                      snap->seconds_left, snap->polls);
        } else {
            _snprintf(status, sizeof(status), "%s", snap->step);
        }
        status[sizeof(status) - 1] = 0;
        ui_text(st.x, st.y, status, small, color_alpha(g_pal.on_surface_variant, a));
        if (!failed) {
            draw_progress(pr, l->time * 0.6f, color_alpha(g_pal.surface_variant, a),
                          color_alpha(g_pal.primary, a));
        }
    }

    if (failed) {
        draw_button(&l->btn_cancel, "取消", BTN_TEXT, ICON_NONE, label, l->focus_visible);
        draw_button(&l->btn_retry, "重试", BTN_FILLED, ICON_NONE, label, l->focus_visible);
    } else {
        draw_button(&l->btn_cancel, "取消", BTN_TEXT, ICON_NONE, label, l->focus_visible);
        draw_button(&l->btn_browser, "打开浏览器", BTN_OUTLINED, ICON_BROWSER, label,
                    l->focus_visible);
        draw_button(&l->btn_copy_code, "复制验证码", BTN_FILLED, ICON_COPY, label,
                    l->focus_visible);
    }
}

static void draw_trace(Login *l)
{
    const TextStyle *head = type_style(TS_TITLE_MEDIUM, true);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    const TextStyle *label = type_style(TS_LABEL_LARGE, true);
    size_t count = trace_count();
    int rows = (int)(l->trace_view.h / 16.0f);
    int first;
    int i;
    char header[96];
    float a = 1.0f;
    Rect card = l->trace_card;
    Rect view = l->trace_view;

    ui_fill(rect(0.0f, 0.0f, ui_w(), ui_h()), corners_all(0.0f),
            color_alpha(g_pal.scrim, 0.66f));
    ui_shadow(card, corners_all(MC_SHAPE_XL - 4.0f), 36.0f, color_alpha(g_pal.shadow, 0.5f));
    ui_fill(card, corners_all(MC_SHAPE_XL - 4.0f), color_alpha(g_pal.surface_container_high, a));
    ui_stroke(card, corners_all(MC_SHAPE_XL - 4.0f), 1.0f,
              color_alpha(g_pal.outline_variant, 0.8f));

    _snprintf(header, sizeof(header), "%s · %u 行", T_TRACE_TITLE, (unsigned)count);
    ui_text(l->trace_head.x, l->trace_head.y + 6.0f, header, head, g_pal.on_surface);
    draw_button(&l->b_trace_copy, l->trace_copied > 0.0f ? "已复制" : "复制全部", BTN_FILLED,
                ICON_COPY, label, false);
    draw_button(&l->b_trace_close, "关闭", BTN_TEXT, ICON_NONE, label, false);

    /* the list */
    if (rows < 1) {
        rows = 1;
    }
    ui_clip_push(view);
    ui_fill(view, corners_all(MC_SHAPE_M), g_pal.surface_container_lowest);
    if (count == 0) {
        ui_text(view.x + 14.0f, view.y + 12.0f, "（还没有输出，去登录试试）", small,
                g_pal.on_surface_variant);
    }
    first = (int)floorf(l->trace_scroll);
    if (first < 0) {
        first = 0;
    }
    for (i = 0; i < rows && (size_t)(first + i) < count; ++i) {
        const char *line = trace_line((size_t)(first + i));
        Rect row = rect(view.x + 12.0f, view.y + 8.0f + 16.0f * (float)i, view.w - 30.0f, 16.0f);
        Color col = g_pal.on_surface_variant;
        /* \u2192 (E2 86 92) marks a request, \u2190 (E2 86 90) a response */
        if ((unsigned char)line[0] == 0xE2 && (unsigned char)line[1] == 0x86) {
            col = ((unsigned char)line[2] == 0x92) ? g_pal.primary : g_pal.tertiary;
        }
        ui_text_ellipsis(row.x, row.y, row.w, line, small, col);
    }
    ui_clip_pop();

    /* scrollbar */
    if (count > (size_t)rows) {
        Rect track = rect(rect_right(view) - 8.0f, view.y + 4.0f, 4.0f, view.h - 8.0f);
        float frac = (float)rows / (float)count;
        float thumb = fmaxf(24.0f, track.h * frac);
        float t = (float)first / (float)(count - (size_t)rows);
        ui_fill(track, corners_all(2.0f), color_alpha(g_pal.outline_variant, 0.5f));
        ui_fill(rect(track.x, track.y + (track.h - thumb) * t, 4.0f, thumb), corners_all(2.0f),
                color_alpha(g_pal.outline, 0.9f));
    }
}

void login_draw(Login *l, const MsaSnapshot *snap)
{
    float W = ui_w();
    float H = ui_h();

    ui_fill(rect(0.0f, 0.0f, W, H), corners_all(0.0f), g_pal.surface);

    draw_page(l, snap);
    if (l->trace_open) {
        draw_trace(l);
    }
    if (l->dialog_open || spring_val(&l->s_scrim) > 0.002f) {
        draw_dialog(l, snap);
    }
}
