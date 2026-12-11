/*
 * menu.c - the main menu (phase 1) plus the login-message dialog.
 *
 * Visual language: Material Design 3 Expressive. Every shape in this file is a
 * rounded rectangle (per-corner radii, rotation allowed) and every icon is a
 * composition of that primitive. Typography, radii, springs and state-layer
 * opacities come from the M3 token set; layout numbers marked "design decision"
 * are mine, because M3 publishes no screen-specific layout for a game menu.
 */
#include "menu.h"

#include "log.h"
#include "os.h"
#include "text.h"
#include "ui.h"
#include "version.h"
#include "widgets.h"

#include <windows.h>

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------ layout */

#define PAD 40.0f
#define TOP_H 76.0f
#define COL_W 456.0f
#define BTN_W 384.0f
#define BTN_H 56.0f
#define BTN_QUIT_H 48.0f
#define BTN_GAP 12.0f
#define ACC_H 78.0f
#define ICON_BTN 48.0f
#define HERO_GAP 56.0f

static const char *T_HEADLINE = "开启你的世界";
static const char *T_BODY =
    "选择一种方式进入。单人世界已经能进去走走了：方块地形、贴图、第一人称视角。";
static const char *T_SINGLE = "单人世界";
static const char *T_MULTI = "多人游戏";
static const char *T_SETTINGS = "设置";
static const char *T_QUIT = "退出游戏";
static const char *T_BRAND = "MINECRAFT";
static const char *T_PHASE_CHIP = "第 3 阶段";
static const char *T_HERO_CHIP = "世界预览";
static const char *T_DLG_TITLE = "登录消息";
static const char *T_DLG_BODY =
    "启动器不通过文件传账号，而是把下面这些参数拼进命令行交给游戏。本页读取的就是同一组参数，"
    "令牌、UUID、XUID 一律只保留首尾各一个字符。";
/* the dialog explains where *this* account came from, not a fixed story */
static const char *T_DLG_BODY_MSA =
    "这个账号通过微软设备码登录得到：令牌只保存在内存和本机加密凭证里，服务器会拿它向 Mojang 验证。";
static const char *T_DLG_BODY_OFFLINE =
    "离线账号不需要密码：UUID 由玩家名按 Java 的离线规则生成，能进离线服务器；正版服务器会拒绝。"
    "想进正版服务器或 LAN 世界，请点「切换账号」用微软账户登录。";
static const char *T_DLG_BODY_SKIN =
    "这个账号来自第三方皮肤站（authlib-injector）：令牌由该站点签发，用于该站点认证的服务器。";

static const char *dlg_body_for(const Account *acct)
{
    if (acct->source == ACCT_MSA) {
        return T_DLG_BODY_MSA;
    }
    if (acct->source == ACCT_OFFLINE) {
        return T_DLG_BODY_OFFLINE;
    }
    if (acct->source == ACCT_SKIN) {
        return T_DLG_BODY_SKIN;
    }
    return T_DLG_BODY;
}

static const char *T_LOGIN = "登录";

#define TOAST_DEFERRED_WORLD "多人联机在第四阶段接入"
#define TOAST_DEFERRED_SETTINGS "设置将在第三阶段实现"
#define TOAST_COPIED "账户信息已复制到剪贴板"

/* --------------------------------------------------------------- small util */

static Color fade(Color c, float a)
{
    return col_fade(c, a);
}

static void intro_spring(Spring *s, float t, float delay, float dt)
{
    spring_set(s, t >= delay ? 1.0f : 0.0f);
    spring_step(s, dt);
}

/* First UTF-8 sequence of a string, uppercased when it is ASCII. */
static void first_glyph(const char *s, char *out, size_t cap)
{
    unsigned char c;
    size_t n = 1;
    if (s == NULL || *s == 0 || cap < 2) {
        out[0] = '?';
        out[1] = 0;
        return;
    }
    c = (unsigned char)s[0];
    if ((c & 0xE0) == 0xC0) {
        n = 2;
    } else if ((c & 0xF0) == 0xE0) {
        n = 3;
    } else if ((c & 0xF8) == 0xF0) {
        n = 4;
    }
    if (n == 1) {
        out[0] = (char)toupper((int)c);
        out[1] = 0;
        return;
    }
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(out, s, n);
    out[n] = 0;
}

/* Same masking rule as LoginDump.java: first 5 + ***** + last 5. */
static void mask_token(const char *token, bool full, char *out, size_t cap)
{
    (void)full; /* there is deliberately no way to show a whole token on screen */
    secret_mask(token, out, cap);
}

static void mask_uuid(const char *uuid, char *out, size_t cap)
{
    secret_mask(uuid, out, cap);
}

/* -------------------------------------------------------------- the "block" */

typedef struct {
    Rect block;
    float rot;
} BlockFrame;

static void block_part(BlockFrame bf, Rect local, Corners c, Color col)
{
    float cx = rect_cx(bf.block);
    float cy = rect_cy(bf.block);
    float lx = rect_cx(local) - cx;
    float ly = rect_cy(local) - cy;
    float s = sinf(bf.rot);
    float co = cosf(bf.rot);
    float wx = cx + lx * co - ly * s;
    float wy = cy + lx * s + ly * co;
    ui_fill_rot(rect(wx - local.w * 0.5f, wy - local.h * 0.5f, local.w, local.h), c, bf.rot, col);
}

static void draw_block(Rect body, float radius, float grass_frac, Color grass, Color dirt,
                       Color speck, float rot, float detail)
{
    BlockFrame bf;
    float cap_h = body.h * grass_frac;
    float cr = radius * 0.32f;
    Corners cc;
    Corners topc;
    Corners bottomc;
    int i;

    bf.block = body;
    bf.rot = rot;

    block_part(bf, body, corners_all(radius), dirt);

    bottomc.tl = 0.0f;
    bottomc.tr = 0.0f;
    bottomc.br = radius;
    bottomc.bl = radius;
    block_part(bf, rect(body.x, rect_bottom(body) - body.h * 0.22f, body.w, body.h * 0.22f),
               bottomc, color_alpha(color_rgba(0.0f, 0.0f, 0.0f, 1.0f), 0.16f));

    cc.tl = radius;
    cc.tr = radius;
    cc.br = cr;
    cc.bl = cr;
    block_part(bf, rect(body.x, body.y, body.w, cap_h), cc, grass);

    topc.tl = radius * 0.11f;
    topc.tr = radius * 0.11f;
    topc.br = radius * 0.11f;
    topc.bl = radius * 0.11f;
    block_part(bf,
               rect(body.x + radius * 0.6f, body.y + radius * 0.18f, body.w - radius * 1.2f,
                    radius * 0.22f),
               topc,
               color_alpha(color_mix(grass, color_rgba(1.0f, 1.0f, 1.0f, 1.0f), 0.55f), 0.30f));

    {
        static const float xs[3] = {0.24f, 0.52f, 0.79f};
        static const float ws[3] = {0.10f, 0.13f, 0.09f};
        static const float hs[3] = {0.15f, 0.22f, 0.12f};
        for (i = 0; i < 3; ++i) {
            Rect drip = rect(body.x + body.w * xs[i], body.y + cap_h - body.h * 0.03f,
                             body.w * ws[i], body.h * hs[i]);
            Corners dc;
            dc.tl = cr * 0.4f;
            dc.tr = cr * 0.4f;
            dc.br = drip.w * 0.45f;
            dc.bl = drip.w * 0.45f;
            block_part(bf, drip, dc, grass);
        }
    }

    if (detail > 0.0f) {
        static const float px[3] = {0.20f, 0.52f, 0.74f};
        static const float py[3] = {0.54f, 0.72f, 0.60f};
        for (i = 0; i < 3; ++i) {
            Rect peb = rect(body.x + body.w * px[i], body.y + body.h * py[i], body.w * 0.075f,
                            body.w * 0.075f);
            block_part(bf, peb, corners_all(peb.w * 0.32f),
                       color_alpha(speck, speck.a * detail));
        }
    }
}

/* ------------------------------------------------------------------- layout */

static void layout_menu(Menu *m, const Account *acct)
{
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    const TextStyle *hl = type_style(TS_HEADLINE_LARGE, true);
    const TextStyle *bd = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *chip = type_style(TS_LABEL_MEDIUM, false);
    const TextStyle *brand = type_style(TS_TITLE_LARGE, true);
    const TextStyle *pill_st = type_style(TS_LABEL_LARGE, true);
    float W = ui_w();
    float H = ui_h();
    float left_x;
    float hero_w = 0.0f;
    float y0;
    float y;
    float stack;
    float hl_h = ui_text_height_wrapped(COL_W, T_HEADLINE, hl);
    float bd_h = ui_text_height_wrapped(COL_W, T_BODY, bd);
    float chip_w = ui_text_width(T_PHASE_CHIP, lab) + 22.0f;
    float hero_chip_w = ui_text_width(T_HERO_CHIP, chip) + 26.0f;
    float pill_w = ui_text_width(T_LOGIN, pill_st) + 34.0f;

    (void)acct;
    m->wide = false;
    if (W >= 1120.0f) {
        hero_w = W - PAD * 2.0f - COL_W - HERO_GAP;
        if (hero_w > 680.0f) {
            hero_w = 680.0f;
        }
        if (hero_w >= 400.0f) {
            m->wide = true;
        }
    }
    {
        float group_w = COL_W + (m->wide ? HERO_GAP + hero_w : 0.0f);
        left_x = m->wide ? fmaxf(PAD, (W - group_w) * 0.5f) : (W - COL_W) * 0.5f;
        if (left_x < PAD) {
            left_x = PAD;
        }
    }

    m->topbar = rect(0.0f, 0.0f, W, TOP_H);
    m->mark = rect(PAD, (TOP_H - 40.0f) * 0.5f, 40.0f, 40.0f);
    m->wordmark = rect(PAD + 40.0f + 14.0f, 0.0f, 240.0f, TOP_H);
    m->icon_quit = rect(W - PAD - ICON_BTN, (TOP_H - ICON_BTN) * 0.5f, ICON_BTN, ICON_BTN);
    m->icon_acct = rect(m->icon_quit.x - 8.0f - ICON_BTN, m->icon_quit.y, ICON_BTN, ICON_BTN);
    m->chip_phase = rect(m->wordmark.x + ui_text_width(T_BRAND, brand) + 12.0f,
                         (TOP_H - 26.0f) * 0.5f, chip_w, 26.0f);

    stack = lab->line + 10.0f + hl_h + 10.0f + bd_h + 30.0f +
            (BTN_H * 3.0f + BTN_GAP * 2.0f) + 4.0f + BTN_QUIT_H + 22.0f + ACC_H;
    {
        float top = TOP_H + 20.0f;
        float bottom = H - 60.0f;
        y0 = top + fmaxf(0.0f, (bottom - top - stack) * 0.5f);
    }

    y = y0;
    m->overline = rect(left_x, y, COL_W, lab->line);
    y += lab->line + 10.0f;
    m->headline = rect(left_x, y, COL_W, hl_h);
    y += hl_h + 10.0f;
    m->body = rect(left_x, y, COL_W, bd_h);
    y += bd_h + 30.0f;
    m->btn[0] = rect(left_x, y, BTN_W, BTN_H);
    y += BTN_H + BTN_GAP;
    m->btn[1] = rect(left_x, y, BTN_W, BTN_H);
    y += BTN_H + BTN_GAP;
    m->btn[2] = rect(left_x, y, BTN_W, BTN_H);
    y += BTN_H + 4.0f;
    m->btn[3] = rect(left_x, y, BTN_W, BTN_QUIT_H);
    y += BTN_QUIT_H + 22.0f;
    m->account = rect(left_x, y, BTN_W, ACC_H);

    /* Signed out: the tag-chip slot holds a real "登录" button instead. */
    m->login_pill = rect(rect_right(m->account) - 20.0f - 16.0f - 10.0f - pill_w,
                         rect_cy(m->account) - 14.0f, pill_w, 28.0f);

    if (m->wide) {
        float hh = stack;
        float max_h = H - 60.0f - y0;
        if (hh > max_h) {
            hh = max_h;
        }
        if (hh > 560.0f) {
            hh = 560.0f;
        }
        m->hero = rect(left_x + COL_W + HERO_GAP, y0, hero_w, hh);
        m->scene = rect_inset(m->hero, 14.0f);
        m->hero_chip = rect(m->scene.x + 18.0f, m->scene.y + 18.0f, hero_chip_w, 30.0f);
    } else {
        m->hero = rect(0.0f, 0.0f, 0.0f, 0.0f);
        m->scene = rect(0.0f, 0.0f, 0.0f, 0.0f);
        m->hero_chip = rect(0.0f, 0.0f, 0.0f, 0.0f);
    }

    m->footer_l = rect(PAD, H - 46.0f, 420.0f, 16.0f);
    m->footer_r = rect(W - PAD - 420.0f, H - 46.0f, 420.0f, 16.0f);
}

static int dialog_rows(const LoginInfo *li, const Account *acct)
{
    if (acct->online) {
        return 4 + (acct->xuid[0] != 0 ? 1 : 0);
    }
    return 4 + (li->has_xuid ? 1 : 0) + (li->has_client_id ? 1 : 0);
}

static void layout_dialog(Menu *m, const LoginInfo *li, const Account *acct)
{
    const TextStyle *head = type_style(TS_HEADLINE_SMALL, true);
    const TextStyle *body = type_style(TS_BODY_MEDIUM, false);
    float W = ui_w();
    float H = ui_h();
    float dw = fminf(588.0f, W - 64.0f);
    /* M3 dialogs use 24dp container padding. */
    float pad = 24.0f;
    float inner = dw - pad * 2.0f;
    float body_h = ui_text_height_wrapped(inner, dlg_body_for(acct), body);
    int rows = dialog_rows(li, acct);
    float info_h = 16.0f * 2.0f + (float)rows * 30.0f + (float)(rows - 1) * 8.0f;
    float verdict_h = 60.0f;
    float actions_h = 40.0f;
    float dh = pad * 2.0f + head->line + 6.0f + body_h + 20.0f + info_h + 16.0f + verdict_h +
               24.0f + actions_h;
    float dx = (W - dw) * 0.5f;
    float dy = fmaxf(20.0f, (H - dh) * 0.5f);
    float btn_h = 40.0f;
    float close_w = 96.0f;
    float copy_w = 100.0f;
    float out_w = 108.0f;
    float y;

    m->dlg = rect(dx, dy, dw, dh);
    y = dy + pad;
    m->dlg_head = rect(dx + pad, y, inner, head->line);
    y += head->line + 6.0f;
    m->dlg_body = rect(dx + pad, y, inner, body_h);
    y += body_h + 20.0f;
    m->dlg_info = rect(dx + pad, y, inner, info_h);
    y += info_h + 16.0f;
    m->dlg_verdict = rect(dx + pad, y, inner, verdict_h);

    m->dlg_close = rect(dx + dw - pad - close_w, dy + dh - pad - btn_h, close_w, btn_h);
    m->dlg_copy = rect(m->dlg_close.x - 8.0f - copy_w, m->dlg_close.y, copy_w, btn_h);
    if (acct->online) {
        float sw_w = 108.0f;
        m->dlg_signout = rect(m->dlg_copy.x - 8.0f - out_w, m->dlg_copy.y, out_w, btn_h);
        m->dlg_switch = rect(m->dlg_signout.x - 8.0f - sw_w, m->dlg_signout.y, sw_w, btn_h);
    } else {
        m->dlg_switch = rect(0.0f, 0.0f, 0.0f, 0.0f);
        m->dlg_signout = rect(0.0f, 0.0f, 0.0f, 0.0f);
    }
}

/* -------------------------------------------------------------------- toast */

void menu_toast(Menu *m, const char *text)
{
    if (text == NULL) {
        return;
    }
    strncpy(m->snack, text, sizeof(m->snack) - 1);
    m->snack[sizeof(m->snack) - 1] = 0;
    m->snack_timer = 3.0f;
}

/* --------------------------------------------------------------------- init */

void menu_init(Menu *m)
{
    int i;
    memset(m, 0, sizeof(*m));
    btn_init(&m->b_account, 1.0f);
    btn_init(&m->b_icon_acct, 1.0f);
    btn_init(&m->b_icon_quit, 1.0f);
    btn_init(&m->b_login, 1.0f);
    btn_init(&m->b_dlg_copy, 1.0f);
    btn_init(&m->b_dlg_close, 1.0f);
    btn_init(&m->b_dlg_signout, 1.0f);
    btn_init(&m->b_dlg_switch, 1.0f);
    for (i = 0; i < 4; ++i) {
        btn_init(&m->b_btn[i], 1.0f);
    }
    m->intro_top = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    m->intro_title = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    m->intro_account = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    m->intro_hero = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    for (i = 0; i < 4; ++i) {
        m->intro_btn[i] = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    }
    m->s_dlg_scale = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    m->s_dlg_alpha = spring_make(0.0f, MC_EFFECTS_K_DEFAULT, MC_EFFECTS_Z);
    m->s_scrim = spring_make(0.0f, MC_EFFECTS_K_DEFAULT, MC_EFFECTS_Z);
    m->s_snack_y = spring_make(0.0f, MC_SPATIAL_K_DEFAULT, MC_SPATIAL_Z_DEFAULT);
    m->s_snack_alpha = spring_make(0.0f, MC_EFFECTS_K_DEFAULT, MC_EFFECTS_Z);
    m->focus_index = 0;
    m->dialog_focus = 1;
    m->time = 0.0f;
}

/* ------------------------------------------------------------------- update */

static void open_dialog(Menu *m)
{
    if (m->dialog_open) {
        return;
    }
    m->dialog_open = true;
    m->dialog_focus = 1;
    spring_jump(&m->s_dlg_scale, 0.0f);
    spring_jump(&m->s_dlg_alpha, 0.0f);
    spring_set(&m->s_dlg_alpha, 1.0f);
    spring_set(&m->s_dlg_scale, 1.0f);
    spring_set(&m->s_scrim, 1.0f);
}

static void close_dialog(Menu *m)
{
    if (!m->dialog_open) {
        return;
    }
    m->dialog_open = false;
    spring_set(&m->s_dlg_alpha, 0.0f);
    spring_set(&m->s_dlg_scale, 0.0f);
    spring_set(&m->s_scrim, 0.0f);
}

void menu_update(Menu *m, Input *in, const LoginInfo *li, const Account *acct)
{
    bool hover_any = false;
    bool key_activate = in->key_pressed[VK_RETURN] || in->key_pressed[VK_SPACE];
    bool focus_next = in->key_pressed[VK_DOWN] || in->key_pressed[VK_RIGHT];
    bool focus_prev = in->key_pressed[VK_UP] || in->key_pressed[VK_LEFT];
    bool tab = in->key_pressed[VK_TAB];
    int i;

    layout_menu(m, acct);
    if (m->dialog_open) {
        layout_dialog(m, li, acct);
    }

    /* Entrance: one spatial spring per group, 40ms stagger (design decision;
     * M3 publishes no stagger values). */
    m->intro_t += m->dt;
    intro_spring(&m->intro_top, m->intro_t, 0.0f, m->dt);
    intro_spring(&m->intro_title, m->intro_t, 0.04f, m->dt);
    for (i = 0; i < 4; ++i) {
        intro_spring(&m->intro_btn[i], m->intro_t, 0.10f + 0.04f * (float)i, m->dt);
    }
    intro_spring(&m->intro_account, m->intro_t, 0.30f, m->dt);
    intro_spring(&m->intro_hero, m->intro_t, 0.08f, m->dt);

    /* Keyboard focus */
    if (tab || focus_next || focus_prev) {
        m->focus_visible = true;
    }
    if (in->mouse_in && in->pressed) {
        m->focus_visible = false;
    }
    if (m->dialog_open) {
        if (in->key_pressed[VK_ESCAPE]) {
            close_dialog(m);
        } else if (tab || focus_next || focus_prev) {
            m->dialog_focus = (m->dialog_focus + 1) & 1;
        }
    } else {
        if (focus_next) {
            m->focus_index = (m->focus_index + 1) % 5;
        } else if (focus_prev) {
            m->focus_index = (m->focus_index + 4) % 5;
        }
        if (tab) {
            m->focus_index = (m->focus_index + 1) % 5;
        }
    }

    /* Menu buttons (blocked while the dialog is open) */
    {
        bool blocked = m->dialog_open;
        bool act = key_activate && !blocked;
        bool clk[5];
        bool clk_pill;
        bool clk_signout = false;

        clk[0] = btn_interact(&m->b_btn[0], m->btn[0], !blocked, in, m->focus_index == 0,
                              act && m->focus_index == 0, &hover_any);
        clk[1] = btn_interact(&m->b_btn[1], m->btn[1], !blocked, in, m->focus_index == 1,
                              act && m->focus_index == 1, &hover_any);
        clk[2] = btn_interact(&m->b_btn[2], m->btn[2], !blocked, in, m->focus_index == 2,
                              act && m->focus_index == 2, &hover_any);
        clk[3] = btn_interact(&m->b_btn[3], m->btn[3], !blocked, in, m->focus_index == 3,
                              act && m->focus_index == 3, &hover_any);
        clk[4] = btn_interact(&m->b_account, m->account, !blocked, in, m->focus_index == 4,
                              act && m->focus_index == 4, &hover_any);
        clk_pill = btn_interact(&m->b_login, m->login_pill, !blocked && !acct->online, in, false,
                                false, &hover_any);

        if (clk_pill) {
            m->request_login = true;
        } else if (clk[0]) {
            m->request_world = true;
        } else if (clk[1]) {
            m->request_servers = true;
        } else if (clk[2]) {
            m->request_settings = true;
        } else if (clk[3]) {
            m->request_quit = true;
        } else if (clk[4]) {
            if (acct->online) {
                open_dialog(m);
            } else {
                m->request_login = true;
            }
        }

        /* Top bar icon buttons */
        {
            bool clk_acct = btn_interact(&m->b_icon_acct, m->icon_acct, !blocked, in, false,
                                         false, &hover_any);
            bool clk_quit = btn_interact(&m->b_icon_quit, m->icon_quit, !blocked, in, false,
                                         false, &hover_any);
            if (clk_acct) {
                if (acct->online) {
                    open_dialog(m);
                } else {
                    m->request_login = true;
                }
            }
            if (clk_quit) {
                m->request_quit = true;
            }
        }

        /* Dialog buttons */
        {
            bool on = m->dialog_open;
            bool c_copy = btn_interact(&m->b_dlg_copy, m->dlg_copy, on, in,
                                       on && m->dialog_focus == 0,
                                       key_activate && on && m->dialog_focus == 0, &hover_any);
            bool c_close = btn_interact(&m->b_dlg_close, m->dlg_close, on, in,
                                        on && m->dialog_focus == 1,
                                        key_activate && on && m->dialog_focus == 1, &hover_any);
            if (acct->online) {
                clk_signout = btn_interact(&m->b_dlg_signout, m->dlg_signout, on, in, false,
                                           false, &hover_any);
                if (btn_interact(&m->b_dlg_switch, m->dlg_switch, on, in, false, false,
                                 &hover_any)) {
                    close_dialog(m);
                    m->request_switch = true;
                }
            }
            if (c_copy) {
                char report[4096];
                char masked[1100];
                if (acct->online) {
                    char uuid_masked[80];
                    mask_token(acct->token, li->full_token, masked, sizeof(masked));
                    mask_uuid(acct->uuid, uuid_masked, sizeof(uuid_masked));
                    {
                        const char *how = acct->source == ACCT_MSA
                                              ? "微软账户（设备码 OAuth 2.0）"
                                              : (acct->source == ACCT_OFFLINE ? "离线账号"
                                                                              : "第三方皮肤站");
                        char xuid_masked[80];
                        secret_mask(acct->xuid, xuid_masked, sizeof(xuid_masked));
                        _snprintf(report, sizeof(report),
                                  "===== MinecraftC : 账户信息 =====\n"
                                  "用户名     : %s\n"
                                  "UUID       : %s（已掩码）\n"
                                  "登录方式   : %s\n"
                                  "访问令牌   : %s（已掩码）\n"
                                  "XUID       : %s（已掩码）\n",
                                  acct->username, uuid_masked, how, masked, xuid_masked);
                    }
                    report[sizeof(report) - 1] = 0;
                } else {
                    launcher_report(li, report, sizeof(report));
                }
                os_copy_clipboard(report);
                menu_toast(m, TOAST_COPIED);
            }
            if (c_close) {
                close_dialog(m);
            }
            if (clk_signout) {
                close_dialog(m);
                m->request_signout = true;
            }
            if (on && in->pressed &&
                rect_contains(rect(0.0f, 0.0f, ui_w(), ui_h()), in->mx_dp, in->my_dp) &&
                !rect_contains(m->dlg, in->mx_dp, in->my_dp)) {
                close_dialog(m);
            }
        }
    }

    /* Animations */
    for (i = 0; i < 4; ++i) {
        btn_animate(&m->b_btn[i], m->dt, m->focus_visible, 1.015f);
    }
    btn_animate(&m->b_account, m->dt, m->focus_visible, 1.008f);
    btn_animate(&m->b_icon_acct, m->dt, m->focus_visible, 1.06f);
    btn_animate(&m->b_icon_quit, m->dt, m->focus_visible, 1.06f);
    btn_animate(&m->b_login, m->dt, m->focus_visible, 1.03f);
    btn_animate(&m->b_dlg_copy, m->dt, m->focus_visible, 1.02f);
    btn_animate(&m->b_dlg_close, m->dt, m->focus_visible, 1.02f);
    btn_animate(&m->b_dlg_signout, m->dt, m->focus_visible, 1.02f);
    btn_animate(&m->b_dlg_switch, m->dt, m->focus_visible, 1.02f);

    m->time += m->dt;
    spring_step(&m->s_dlg_alpha, m->dt);
    spring_step(&m->s_dlg_scale, m->dt);
    spring_set(&m->s_scrim, m->dialog_open ? 1.0f : 0.0f);
    spring_step(&m->s_scrim, m->dt);

    if (m->snack_timer > 0.0f) {
        m->snack_timer -= m->dt;
    }
    spring_set(&m->s_snack_alpha, (m->snack_timer > 0.0f && !m->dialog_open) ? 1.0f : 0.0f);
    spring_set(&m->s_snack_y, m->snack_timer > 0.0f ? 1.0f : 0.0f);
    spring_step(&m->s_snack_alpha, m->dt);
    spring_step(&m->s_snack_y, m->dt);

    m->wants_hand = hover_any;
}

/* --------------------------------------------------------------------- draw */

static void draw_background(void)
{
    /* flat surface only: the old green/blue radial glows are gone for good */
    ui_fill(rect(0.0f, 0.0f, ui_w(), ui_h()), corners_all(0.0f), g_pal.surface);
}

static void draw_top_bar(Menu *m)
{
    const TextStyle *brand = type_style(TS_TITLE_LARGE, true);
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    float v = spring_val(&m->intro_top);
    float a = mc_clamp01(v);
    float dy = (1.0f - v) * 14.0f;
    Color fg = fade(g_pal.on_surface, a);
    Rect mark = rect_offset(m->mark, 0.0f, dy);
    Rect chip = rect_offset(m->chip_phase, 0.0f, dy);

    draw_block(rect(mark.x, mark.y, mark.w, mark.h), 12.0f, 0.36f, fade(g_pal.primary, a),
               fade(g_pal.secondary_container, a), fade(g_pal.on_secondary_container, a), 0.0f,
               0.0f);

    ui_text(m->wordmark.x, m->wordmark.y + (TOP_H - brand->line) * 0.5f + dy, T_BRAND, brand, fg);

    ui_fill(chip, corners_all(chip.h * 0.5f), fade(g_pal.primary_container, a));
    ui_text_center_in(chip, T_PHASE_CHIP, lab, fade(g_pal.on_primary_container, a));

    {
        Btn *b = &m->b_icon_acct;
        Rect rr = b->r;
        float s = b->scale;
        float hv = mc_clamp01(b->layer / MC_STATE_HOVER);
        Rect br = rect(rect_cx(rr) - rr.w * s * 0.5f, rect_cy(rr) - rr.h * s * 0.5f, rr.w * s,
                       rr.h * s);
        ui_fill(br, corners_all(br.w * 0.5f), fade(g_pal.surface_container_high, a * hv));
        draw_icon(ICON_PERSON, rect(br.x + 14.0f, br.y + 14.0f, 20.0f, 20.0f),
                  fade(color_mix(g_pal.on_surface_variant, g_pal.on_surface, hv), a));
    }
    {
        Btn *b = &m->b_icon_quit;
        Rect rr = b->r;
        float s = b->scale;
        float hv = mc_clamp01(b->layer / MC_STATE_HOVER);
        Rect br = rect(rect_cx(rr) - rr.w * s * 0.5f, rect_cy(rr) - rr.h * s * 0.5f, rr.w * s,
                       rr.h * s);
        ui_fill(br, corners_all(br.w * 0.5f), fade(g_pal.surface_container_high, a * hv));
        draw_icon(ICON_X, rect(br.x + 14.0f, br.y + 14.0f, 20.0f, 20.0f),
                  fade(color_mix(g_pal.on_surface_variant, g_pal.on_surface, hv), a));
    }
}

static void draw_account_card(Menu *m, const LoginInfo *li, const Account *acct)
{
    const TextStyle *name = type_style(TS_TITLE_SMALL, true);
    const TextStyle *sub = type_style(TS_BODY_SMALL, false);
    const TextStyle *tag_st = type_style(TS_LABEL_SMALL, true);
    const TextStyle *pill_st = type_style(TS_LABEL_LARGE, true);
    float v = spring_val(&m->intro_account);
    float a = mc_clamp01(v);
    float dy = (1.0f - v) * 20.0f;
    Btn *b = &m->b_account;
    Rect card = rect_offset(b->r, 0.0f, dy);
    Corners c = corners_all(MC_SHAPE_L_INC);
    char initial[8];
    const char *display_name = acct->online ? acct->username : li->username;
    const char *display_sub = launcher_kind_name(li);
    const char *tag = launcher_tag(li);
    Color tag_bg = g_pal.secondary_container;
    Color tag_fg = g_pal.on_secondary_container;

    if (acct->online) {
        if (acct->source == ACCT_MSA) {
            display_sub = "微软账户 · 已登录";
            tag = "正版";
            tag_bg = g_pal.primary_container;
            tag_fg = g_pal.on_primary_container;
        } else if (acct->source == ACCT_OFFLINE) {
            display_sub = "离线账号";
            tag = "离线";
        } else {
            display_sub = "第三方皮肤站";
            tag = "皮肤站";
            tag_bg = g_pal.tertiary_container;
            tag_fg = g_pal.on_tertiary_container;
        }
    }
    float tag_w = ui_text_width(tag, tag_st) + 20.0f;
    float trail_w = acct->online ? tag_w : m->login_pill.w;
    float max_w = card.w - 76.0f - 20.0f - 16.0f - 10.0f - trail_w - 12.0f;

    ui_shadow(card, c, 24.0f, fade(color_alpha(g_pal.shadow, 0.35f), a));
    ui_fill(card, c, fade(g_pal.surface_container_high, a));
    if (b->layer > 0.0f) {
        ui_fill(card, c, fade(color_alpha(g_pal.on_surface, b->layer), a));
    }

    first_glyph(display_name, initial, sizeof(initial));
    {
        Rect av = rect(card.x + 16.0f, rect_cy(card) - 23.0f, 46.0f, 46.0f);
        ui_fill(av, corners_all(14.0f), fade(g_pal.primary_container, a));
        ui_text_center_in(av, initial, type_style(TS_TITLE_LARGE, true),
                          fade(g_pal.on_primary_container, a));
    }

    {
        float tx = card.x + 76.0f;
        ui_text_ellipsis(tx, rect_cy(card) - 19.0f, max_w, display_name, name,
                         fade(g_pal.on_surface, a));
        ui_text(tx, rect_cy(card) - 19.0f + name->line, display_sub, sub,
                fade(g_pal.on_surface_variant, a));
    }

    if (acct->online) {
        Rect chipr = rect(rect_right(card) - 20.0f - 16.0f - 10.0f - tag_w,
                          rect_cy(card) - 12.0f, tag_w, 24.0f);
        ui_fill(chipr, corners_all(12.0f), fade(tag_bg, a));
        ui_text_center_in(chipr, tag, tag_st, fade(tag_fg, a));
        draw_icon(ICON_CHEVRON,
                  rect(rect_right(card) - 20.0f - 16.0f, rect_cy(card) - 8.0f, 16.0f, 16.0f),
                  fade(g_pal.on_surface_variant, a));
    } else {
        /* the "登录" pill is a real button, so it gets its own state layer */
        Btn *pb = &m->b_login;
        Rect pr = rect_offset(m->login_pill, 0.0f, dy);
        Corners pc = corners_all(pr.h * 0.5f);
        Color bg = fade(g_pal.secondary_container, a);
        Color fg = fade(g_pal.on_secondary_container, a);
        ui_fill(pr, pc, bg);
        if (pb->layer > 0.0f) {
            ui_fill(pr, pc, color_alpha(fg, pb->layer * a));
        }
        ui_text_center_in(pr, T_LOGIN, pill_st, fg);
    }
}

static void draw_hero(Menu *m)
{
    const TextStyle *chip = type_style(TS_LABEL_MEDIUM, false);
    const TextStyle *cap = type_style(TS_BODY_SMALL, false);
    float v = spring_val(&m->intro_hero);
    float a = mc_clamp01(v);
    float dy = (1.0f - v) * 26.0f;
    Rect hero;
    Rect scene;
    float t;
    float bob;
    float rot;
    Color sky_top;
    Color sky_bot;
    float block_sz;
    float ground_top;

    if (m->hero.w <= 1.0f) {
        return;
    }
    hero = rect_offset(m->hero, 0.0f, dy);
    scene = rect_inset(hero, 14.0f);
    t = m->time;
    bob = sinf(t * 1.1f) * 6.0f;
    rot = sinf(t * 0.7f) * 0.035f;
    sky_top = color_mix(g_pal.surface_container_low, g_pal.tertiary, 0.40f);
    sky_bot = color_mix(g_pal.surface_container_low, g_pal.primary, 0.22f);
    ground_top = rect_bottom(scene) - scene.h * 0.34f;

    ui_shadow(hero, corners_all(MC_SHAPE_XL_INC), 34.0f,
              fade(color_alpha(g_pal.shadow, 0.34f), a));
    ui_fill_grad(hero, corners_all(MC_SHAPE_XL_INC), fade(g_pal.surface_container_low, a),
                 fade(g_pal.surface_container, a));
    ui_stroke(hero, corners_all(MC_SHAPE_XL_INC), 1.0f,
              fade(color_alpha(g_pal.outline_variant, 0.6f), a));

    /* The scene is nested in the card: inner radius = outer radius - padding.
     * The rounded clip keeps sky, hills and ground inside those corners. */
    ui_clip_round_push(scene, MC_SHAPE_XL_INC - 14.0f);
    ui_fill_grad(scene, corners_all(MC_SHAPE_XL_INC - 14.0f), fade(sky_top, a), fade(sky_bot, a));

    {
        Rect glow = rect(rect_right(scene) - 200.0f, scene.y - 40.0f, 220.0f, 220.0f);
        Rect sun = rect(rect_right(scene) - 150.0f, scene.y + 34.0f, 64.0f, 64.0f);
        ui_soft(glow, corners_all(110.0f), 70.0f, fade(color_alpha(g_pal.tertiary, 0.28f), a));
        ui_fill(sun, corners_all(32.0f), fade(color_alpha(g_pal.tertiary, 0.92f), a));
    }

    {
        Rect c1 = rect(scene.x + scene.w * 0.08f, scene.y + scene.h * 0.18f, scene.w * 0.19f,
                       16.0f);
        Rect c2 = rect(scene.x + scene.w * 0.13f, scene.y + scene.h * 0.12f, scene.w * 0.11f,
                       13.0f);
        Rect c3 = rect(scene.x + scene.w * 0.46f, scene.y + scene.h * 0.30f, scene.w * 0.15f,
                       13.0f);
        ui_fill(c1, corners_all(8.0f), fade(color_alpha(g_pal.on_surface, 0.10f), a));
        ui_fill(c2, corners_all(6.5f), fade(color_alpha(g_pal.on_surface, 0.12f), a));
        ui_fill(c3, corners_all(6.5f), fade(color_alpha(g_pal.on_surface, 0.08f), a));
    }

    {
        Color hill_far = color_mix(g_pal.surface_container_low, g_pal.primary, 0.24f);
        Color hill_near = color_mix(g_pal.surface_container_low, g_pal.primary, 0.38f);
        Rect hill1 = rect(scene.x - scene.w * 0.16f, ground_top - scene.h * 0.30f,
                          scene.w * 0.62f, scene.h * 0.60f);
        Rect hill2 = rect(rect_right(scene) - scene.w * 0.62f, ground_top - scene.h * 0.20f,
                          scene.w * 0.78f, scene.h * 0.44f);
        ui_fill(hill1, corners_all(hill1.w * 0.30f), fade(hill_far, a));
        ui_fill(hill2, corners_all(hill2.w * 0.26f), fade(hill_near, a));
    }

    {
        Rect ground = rect(scene.x - 24.0f, ground_top, scene.w + 48.0f, scene.h * 0.30f + 40.0f);
        Color g_top = color_mix(g_pal.surface_container_low, g_pal.primary, 0.58f);
        Color g_bot = color_mix(g_pal.surface_container_low, g_pal.primary, 0.40f);
        Corners gc;
        gc.tl = 48.0f;
        gc.tr = 48.0f;
        gc.br = 0.0f;
        gc.bl = 0.0f;
        ui_fill_grad(ground, gc, fade(g_top, a), fade(g_bot, a));
        ui_fill(rect(ground.x, ground.y, ground.w, 5.0f), gc,
                fade(color_alpha(g_pal.on_surface, 0.07f), a));
    }

    /* The floating block: the one hero moment on this screen. */
    block_sz = scene.h * 0.42f;
    if (block_sz < 96.0f) {
        block_sz = 96.0f;
    }
    if (block_sz > 220.0f) {
        block_sz = 220.0f;
    }
    {
        Rect block = rect(rect_cx(scene) - block_sz * 0.5f - scene.w * 0.04f,
                          ground_top - 20.0f - block_sz + bob, block_sz, block_sz);
        Rect shadow = rect(rect_cx(block) - block_sz * 0.40f, ground_top + 3.0f,
                           block_sz * 0.80f, 14.0f);
        float sa = 0.30f - bob * 0.006f;
        Rect mini;
        Rect mini2;

        ui_soft(shadow, corners_all(8.0f), 16.0f, fade(color_alpha(g_pal.shadow, sa), a));
        draw_block(block, block_sz * 0.22f, 0.34f, fade(g_pal.primary, a),
                   fade(g_pal.secondary_container, a), fade(g_pal.on_secondary_container, a),
                   rot, a);

        mini = rect(rect_right(block) + scene.w * 0.05f,
                    block.y + block_sz * 0.04f + sinf(t * 1.4f + 1.2f) * 8.0f,
                    block_sz * 0.26f, block_sz * 0.26f);
        mini2 = rect(block.x - scene.w * 0.09f,
                     block.y + block_sz * 0.62f + sinf(t * 1.7f + 2.4f) * 7.0f,
                     block_sz * 0.19f, block_sz * 0.19f);
        draw_block(mini, mini.w * 0.24f, 0.36f,
                   fade(color_mix(g_pal.primary, g_pal.surface, 0.35f), a),
                   fade(color_mix(g_pal.secondary_container, g_pal.surface, 0.30f), a),
                   fade(g_pal.on_secondary_container, a), -rot * 1.4f, a * 0.35f);
        draw_block(mini2, mini2.w * 0.26f, 0.34f,
                   fade(color_mix(g_pal.tertiary, g_pal.surface, 0.30f), a),
                   fade(color_mix(g_pal.tertiary_container, g_pal.surface, 0.40f), a),
                   fade(g_pal.on_tertiary_container, a), rot * 2.0f, a * 0.30f);
    }
    ui_clip_round_pop();

    {
        Rect chipr = rect_offset(m->hero_chip, 0.0f, dy);
        ui_fill(chipr, corners_all(15.0f), fade(color_alpha(g_pal.surface, 0.55f), a));
        ui_fill(chipr, corners_all(15.0f),
                fade(color_alpha(g_pal.surface_container_highest, 0.35f), a));
        ui_text(chipr.x + 13.0f, rect_cy(chipr) - chip->line * 0.5f, T_HERO_CHIP, chip,
                fade(g_pal.on_surface, a));
    }

    ui_text(scene.x + 18.0f, rect_bottom(scene) - 12.0f - cap->line, "地形生成 · 方块世界已就绪",
            cap, fade(color_alpha(g_pal.on_surface, 0.55f), a));
}

static void draw_dialog(Menu *m, const LoginInfo *li, const Account *acct)
{
    const TextStyle *head = type_style(TS_HEADLINE_SMALL, true);
    const TextStyle *body = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *row_key = type_style(TS_LABEL_MEDIUM, false);
    const TextStyle *row_val = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    float sa = mc_clamp01(spring_val(&m->s_scrim));
    float a = mc_clamp01(spring_val(&m->s_dlg_alpha));
    float slide = spring_val(&m->s_dlg_scale);
    float dy = (1.0f - slide) * 22.0f;
    Rect dlg;
    Rect info;
    char token[1100];
    char uuid_masked[80];
    char line[512];
    char rows[6][512];
    const char *keys[6];
    int nrows = 0;
    int r;

    if (!m->dialog_open && sa <= 0.001f) {
        return;
    }

    ui_fill(rect(0.0f, 0.0f, ui_w(), ui_h()), corners_all(0.0f),
            fade(color_alpha(g_pal.scrim, 0.46f), sa));

    dlg = rect_offset(m->dlg, 0.0f, dy);
    info = rect_offset(m->dlg_info, 0.0f, dy);

    ui_shadow(dlg, corners_all(MC_SHAPE_XL), 44.0f, fade(color_alpha(g_pal.shadow, 0.55f), a));
    ui_fill(dlg, corners_all(MC_SHAPE_XL), fade(g_pal.surface_container_high, a));
    ui_stroke(dlg, corners_all(MC_SHAPE_XL), 1.0f,
              fade(color_alpha(g_pal.outline_variant, 0.8f), a));

    ui_text(dlg.x + 24.0f, dlg.y + 24.0f, acct->online ? "账户信息" : T_DLG_TITLE, head,
            fade(g_pal.on_surface, a));
    ui_text_wrapped(dlg.x + 24.0f, dlg.y + 24.0f + head->line + 6.0f, info.w,
                    dlg_body_for(acct),
                    body, fade(g_pal.on_surface_variant, a));

    ui_fill(info, corners_all(MC_SHAPE_L), fade(g_pal.surface_container, a));

    if (acct->online) {
        mask_token(acct->token, li->full_token, token, sizeof(token));
        keys[nrows] = "用户名";
        _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", acct->username);
        nrows++;
        keys[nrows] = "UUID";
        mask_uuid(acct->uuid, uuid_masked, sizeof(uuid_masked));
        _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", uuid_masked);
        nrows++;
        keys[nrows] = "登录方式";
        if (acct->source == ACCT_MSA) {
            _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", "微软账户（设备码）");
        } else if (acct->source == ACCT_OFFLINE) {
            _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", "离线账号（UUID 由名字生成）");
        } else {
            _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", "第三方皮肤站");
        }
        nrows++;
        if (acct->source == ACCT_SKIN && acct->site[0] != 0) {
            keys[nrows] = "站点";
            _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", acct->site);
            nrows++;
        }
        keys[nrows] = "访问令牌";
        _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", token);
        nrows++;
        if (acct->xuid[0] != 0) {
            keys[nrows] = "XUID";
            secret_mask(acct->xuid, uuid_masked, sizeof(uuid_masked));
            _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", uuid_masked);
            nrows++;
        }
    } else {
        launcher_token_masked(li, token, sizeof(token));
        keys[nrows] = "用户名";
        _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", li->username);
        nrows++;
        keys[nrows] = "UUID";
        launcher_uuid_masked(li, uuid_masked, sizeof(uuid_masked));
        _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", uuid_masked);
        nrows++;
        keys[nrows] = "登录方式";
        _snprintf(rows[nrows], sizeof(rows[nrows]), "%s（%s）", launcher_kind_name(li),
                 li->has_user_type ? li->user_type : "无 userType");
        nrows++;
        keys[nrows] = "访问令牌";
        _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", token);
        nrows++;
        if (li->has_xuid) {
            keys[nrows] = "XUID";
            secret_mask(li->xuid, uuid_masked, sizeof(uuid_masked));
            _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", uuid_masked);
            nrows++;
        }
        if (li->has_client_id) {
            keys[nrows] = "客户端 ID";
            _snprintf(rows[nrows], sizeof(rows[nrows]), "%s", li->client_id);
            nrows++;
        }
    }

    {
        float y = info.y + 16.0f;
        for (r = 0; r < nrows; ++r) {
            ui_text(info.x + 16.0f, y + (30.0f - row_key->line) * 0.5f, keys[r], row_key,
                    fade(g_pal.on_surface_variant, a));
            ui_text_ellipsis(info.x + 16.0f + 88.0f, y + (30.0f - row_val->line) * 0.5f,
                             info.w - 16.0f - 88.0f - 16.0f, rows[r], row_val,
                             fade(g_pal.on_surface, a));
            y += 30.0f + 8.0f;
        }
    }

    {
        Rect vb = rect_offset(m->dlg_verdict, 0.0f, dy);
        bool good = acct->online || (li->has_user_type && (_stricmp(li->user_type, "msa") == 0 ||
                                                           _stricmp(li->user_type, "mojang") == 0));
        Color bg = good ? g_pal.primary_container : g_pal.secondary_container;
        Color fg = good ? g_pal.on_primary_container : g_pal.on_secondary_container;
        ui_fill(vb, corners_all(MC_SHAPE_M), fade(bg, a));
        if (acct->online) {
            if (acct->source == ACCT_MSA) {
                _snprintf(line, sizeof(line), "已登录 · 微软账户");
            } else if (acct->source == ACCT_OFFLINE) {
                _snprintf(line, sizeof(line), "已登录 · 离线账号");
            } else {
                _snprintf(line, sizeof(line), "已登录 · 第三方皮肤站");
            }
            ui_text(vb.x + 16.0f, vb.y + 10.0f, line, small, fade(fg, a));
            if (acct->source == ACCT_MSA) {
                _snprintf(line, sizeof(line), "设备码 OAuth 2.0 · 令牌仅存内存");
            } else if (acct->source == ACCT_OFFLINE) {
                _snprintf(line, sizeof(line), "accessToken = UUID · 无网络令牌");
            } else {
                _snprintf(line, sizeof(line), "authlib-injector · %s",
                          acct->site[0] != 0 ? acct->site : "第三方站点");
            }
            ui_text(vb.x + 16.0f, vb.y + 10.0f + small->line, line, small,
                    fade(color_alpha(fg, 0.78f), a));
        } else {
            _snprintf(line, sizeof(line), "%s登录 · %s", launcher_tag(li), launcher_kind_name(li));
            ui_text(vb.x + 16.0f, vb.y + 10.0f, line, small, fade(fg, a));
            _snprintf(line, sizeof(line), "原始参数 %d 个 · %s", li->arg_count,
                     li->token_equals_uuid ? "accessToken = UUID（离线）" : "令牌已掩码");
            ui_text(vb.x + 16.0f, vb.y + 10.0f + small->line, line, small,
                    fade(color_alpha(fg, 0.78f), a));
        }
    }

    if (acct->online) {
        draw_button(&m->b_dlg_switch, "切换账号", BTN_OUTLINED, ICON_NONE,
                    type_style(TS_LABEL_LARGE, true), m->focus_visible);
        draw_button(&m->b_dlg_signout, "退出登录", BTN_TEXT, ICON_NONE,
                    type_style(TS_LABEL_LARGE, true), m->focus_visible);
    }
    draw_button(&m->b_dlg_copy, "复制全部", BTN_TEXT, ICON_NONE,
                type_style(TS_LABEL_LARGE, true), m->focus_visible);
    draw_button(&m->b_dlg_close, "关闭", BTN_FILLED, ICON_NONE,
                type_style(TS_LABEL_LARGE, true), m->focus_visible);
}

static void draw_snackbar(Menu *m)
{
    const TextStyle *st = type_style(TS_BODY_MEDIUM, false);
    float a = mc_clamp01(spring_val(&m->s_snack_alpha));
    float yv = spring_val(&m->s_snack_y);
    float dy = (1.0f - yv) * 18.0f;
    float tw;
    Rect bar;

    if (a <= 0.001f) {
        return;
    }
    tw = ui_text_width(m->snack, st);
    bar = rect(ui_w() * 0.5f - (tw + 40.0f) * 0.5f, ui_h() - 96.0f + dy, tw + 40.0f, 48.0f);
    ui_shadow(bar, corners_all(MC_SHAPE_S), 20.0f, fade(color_alpha(g_pal.shadow, 0.4f), a));
    ui_fill(bar, corners_all(MC_SHAPE_S), fade(g_pal.inverse_surface, a));
    ui_text(bar.x + 20.0f, rect_cy(bar) - st->line * 0.5f, m->snack, st,
            fade(g_pal.inverse_on_surface, a));
}

void menu_draw(Menu *m, const LoginInfo *li, const Account *acct)
{
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    const TextStyle *hl = type_style(TS_HEADLINE_LARGE, true);
    const TextStyle *bd = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *bst = type_style(TS_LABEL_LARGE, true);
    const char *labels[4];
    BtnStyle styles[4];
    IconKind icons[4];
    float vt = spring_val(&m->intro_title);
    float at = mc_clamp01(vt);
    float dyt = (1.0f - vt) * 22.0f;
    int i;

    labels[0] = T_SINGLE;
    labels[1] = T_MULTI;
    labels[2] = T_SETTINGS;
    labels[3] = T_QUIT;
    styles[0] = BTN_FILLED;
    styles[1] = BTN_TONAL;
    styles[2] = BTN_OUTLINED;
    styles[3] = BTN_TEXT;
    icons[0] = ICON_BLOCK;
    icons[1] = ICON_PEOPLE;
    icons[2] = ICON_TUNE;
    icons[3] = ICON_DOOR;

    draw_background();
    draw_top_bar(m);

    ui_text(m->overline.x, m->overline.y + dyt, "第三阶段 · 方块世界", lab,
            fade(g_pal.on_surface_variant, at));
    ui_text(m->headline.x, m->headline.y + dyt, T_HEADLINE, hl, fade(g_pal.on_surface, at));
    ui_text_wrapped(m->body.x, m->body.y + dyt, m->body.w, T_BODY, bd,
                    fade(g_pal.on_surface_variant, at));

    for (i = 0; i < 4; ++i) {
        float v = spring_val(&m->intro_btn[i]);
        float a = mc_clamp01(v);
        float dy = (1.0f - v) * 24.0f;
        Btn tmp = m->b_btn[i];
        tmp.r = rect_offset(m->b_btn[i].r, 0.0f, dy);
        tmp.layer *= a;
        tmp.focused = m->b_btn[i].focused && m->focus_visible;
        draw_button(&tmp, labels[i], styles[i], icons[i], bst, m->focus_visible);
    }

    draw_account_card(m, li, acct);
    draw_hero(m);

    ui_text(m->footer_l.x, m->footer_l.y, "MINECRAFT C · v" MC_VERSION, lab,
            color_alpha(g_pal.on_surface_variant, 0.70f));
    ui_text_right(rect_right(m->footer_r), m->footer_r.y, "F2 截图   Esc 关闭弹窗", lab,
                  color_alpha(g_pal.on_surface_variant, 0.55f));

    if (m->dialog_open || spring_val(&m->s_scrim) > 0.002f) {
        draw_dialog(m, li, acct);
    }
    draw_snackbar(m);
}
