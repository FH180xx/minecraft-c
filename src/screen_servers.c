#include "screen_servers.h"

#include "log.h"
#include "os.h"
#include "trace.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define ROW_H 72.0f
#define ROW_GAP 10.0f
#define PAGE_PAD 32.0f
#define SHEET_PAD 28.0f
#define BTN_H 52.0f

static const char *T_TITLE = "多人游戏";
static const char *T_CONNECT = "连接";
static const char *T_ADD = "添加服务器";
static const char *T_DIRECT = "直接连接";
static const char *T_EDIT = "编辑";
static const char *T_DEL = "删除";
static const char *T_REFRESH = "刷新";
static const char *T_HINT = "左键选中 · 双击连接 · 滚轮滚动 · Esc 返回";
static const char *T_LOG_HINT = "调试日志 · Ctrl+C 复制";

void srv_screen_init(ServerScreen *s)
{
    memset(s, 0, sizeof(*s));
    btn_init(&s->btn_back, 1.0f);
    btn_init(&s->bb_connect, 1.0f);
    btn_init(&s->bb_add, 1.0f);
    btn_init(&s->bb_direct, 1.0f);
    btn_init(&s->bb_edit, 1.0f);
    btn_init(&s->bb_del, 1.0f);
    btn_init(&s->bb_refresh, 1.0f);
    btn_init(&s->bb_form_ok, 1.0f);
    btn_init(&s->bb_form_cancel, 1.0f);
    tf_init(&s->tf_name, 32, false);
    tf_init(&s->tf_addr, 120, false);
    s->form_mode = 0;
}

void srv_screen_enter(ServerScreen *s, Servers *sv, bool auto_ping)
{
    s->request_back = false;
    s->request_connect = false;
    s->form_open = false;
    s->scroll = 0.0f;
    s->tf_name.focused = false;
    s->tf_addr.focused = false;
    if (auto_ping && servers_count(sv) > 0) {
        servers_ping_all(sv);
    }
}

static void layout(ServerScreen *s)
{
    float W = ui_w();
    float H = ui_h();
    float list_top = 96.0f;
    float sheet_h = H / 3.0f;
    float sheet_y = H - sheet_h;
    float colw = W - PAGE_PAD * 2.0f;
    float bw = fminf(190.0f, (colw - SHEET_PAD * 2.0f - 24.0f) / 2.0f);
    float by;

    s->back = rect(PAGE_PAD, 16.0f, 48.0f, 48.0f);
    s->title = rect(PAGE_PAD + 62.0f, 0.0f, 420.0f, 76.0f);
    s->count_chip = rect(s->title.x + 158.0f, 26.0f, 76.0f, 26.0f);

    s->list = rect(PAGE_PAD, list_top, colw, fmaxf(160.0f, sheet_y - list_top - 14.0f));

    s->sheet = rect(0.0f, sheet_y, W, sheet_h);
    {
        float inner = W - PAGE_PAD * 2.0f;
        float detail_w = inner - (bw * 2.0f + 24.0f + SHEET_PAD);
        s->detail = rect(PAGE_PAD, sheet_y + 78.0f, fmaxf(180.0f, detail_w), sheet_h - 104.0f);
        by = sheet_y + 20.0f + 46.0f;
        s->b_connect = rect(W - PAGE_PAD - bw * 2.0f - 12.0f, by, bw, 44.0f);
        s->b_edit = rect(rect_right(s->b_connect) + 12.0f, by, bw, 44.0f);
        by += 44.0f + 10.0f;
        s->b_add = rect(W - PAGE_PAD - bw * 2.0f - 12.0f, by, bw, 44.0f);
        s->b_direct = rect(rect_right(s->b_add) + 12.0f, by, bw, 44.0f);
        by += 44.0f + 10.0f;
        s->b_del = rect(W - PAGE_PAD - bw * 2.0f - 12.0f, by, bw, 44.0f);
        s->b_refresh = rect(rect_right(s->b_del) + 12.0f, by, bw, 44.0f);
    }

    /* debug log: lower right corner, over the list */
    {
        float lw = fminf(430.0f, W * 0.42f);
        float lh = 150.0f;
        s->log_panel = rect(rect_right(s->list) - lw, rect_bottom(s->list) - lh, lw, lh);
    }

    if (s->form_open) {
        float fw = fminf(480.0f, W - 96.0f);
        float fh = 268.0f;
        float fx = (W - fw) * 0.5f;
        float fy = (H - fh) * 0.5f;
        s->form = rect(fx, fy, fw, fh);
        s->form_title = rect(fx + 26.0f, fy + 22.0f, fw - 52.0f, 30.0f);
        s->tf_name_r = rect(fx + 26.0f, fy + 72.0f, fw - 52.0f, 48.0f);
        s->tf_addr_r = rect(fx + 26.0f, fy + 146.0f, fw - 52.0f, 48.0f);
        s->b_form_cancel = rect(fx + fw - 26.0f - 96.0f, fy + fh - 22.0f - 44.0f, 96.0f, 44.0f);
        s->b_form_ok = rect(s->b_form_cancel.x - 12.0f - 118.0f, s->b_form_cancel.y, 118.0f, 44.0f);
    }
}

static void open_form(ServerScreen *s, Servers *sv, int mode)
{
    ServerEntry e;
    s->form_open = true;
    s->form_mode = mode;
    s->tf_name.text[0] = 0;
    s->tf_name.len = 0;
    s->tf_addr.text[0] = 0;
    s->tf_addr.len = 0;
    s->tf_name.focused = true;
    s->tf_addr.focused = false;
    if (mode == 1 && servers_get(sv, servers_selected(sv), &e)) {
        _snprintf(s->tf_name.text, sizeof(s->tf_name.text), "%s", e.name);
        s->tf_name.len = (int)strlen(s->tf_name.text);
        _snprintf(s->tf_addr.text, sizeof(s->tf_addr.text), "%s:%u", e.host, (unsigned)e.port);
        s->tf_addr.len = (int)strlen(s->tf_addr.text);
    } else if (mode == 2) {
        s->tf_name.focused = false;
        s->tf_addr.focused = true;
    }
    trace_add("[srv] 打开表单 mode=%d", mode);
}

/* "host" or "host:port" -> host + port */
static void split_address(const char *in, char *host, size_t cap, unsigned short *port)
{
    const char *colon;
    size_t n;
    *port = 25565;
    if (in == NULL) {
        host[0] = 0;
        return;
    }
    colon = strrchr(in, ':');
    if (colon != NULL && strchr(in, ':') == colon) {
        n = (size_t)(colon - in);
        if (n >= cap) {
            n = cap - 1;
        }
        memcpy(host, in, n);
        host[n] = 0;
        *port = (unsigned short)atoi(colon + 1);
        if (*port == 0) {
            *port = 25565;
        }
        return;
    }
    _snprintf(host, cap, "%s", in);
    host[cap - 1] = 0;
}

void srv_screen_update(ServerScreen *s, Input *in, Servers *sv, bool dev_mode)
{
    bool hover = false;
    int count = servers_count(sv);
    int selected = servers_selected(sv);
    float row_h = ROW_H + ROW_GAP;
    float max_scroll = 0.0f;
    int i;

    s->time += s->dt;
    s->log_visible = dev_mode;
    if (s->log_copied > 0.0f) {
        s->log_copied -= s->dt;
    }
    layout(s);

    /* wheel over the list */
    if (in->mouse_in && rect_contains(s->list, in->mx_dp, in->my_dp) && in->wheel != 0.0f) {
        s->scroll -= in->wheel * (ROW_H + ROW_GAP);
    }
    max_scroll = (float)count * row_h - s->list.h;
    if (max_scroll < 0.0f) {
        max_scroll = 0.0f;
    }
    if (s->scroll < 0.0f) {
        s->scroll = 0.0f;
    }
    if (s->scroll > max_scroll) {
        s->scroll = max_scroll;
    }

    if (in->keys[VK_CONTROL] && in->key_pressed['C'] && dev_mode) {
        static char big[1 << 20];
        trace_copy_all(big, sizeof(big));
        os_copy_clipboard(big);
        s->log_copied = 3.0f;
        mc_logf("servers: debug log copied");
    }
    /* Ctrl+V is handled by the fields; Ctrl+C must not paste */
    if (s->form_open) {
        tf_edit(&s->tf_name, s->tf_name_r, in, s->dt, true, &hover);
        tf_edit(&s->tf_addr, s->tf_addr_r, in, s->dt, true, &hover);
        if (in->key_pressed[VK_TAB]) {
            s->tf_name.focused = !s->tf_name.focused;
            s->tf_addr.focused = !s->tf_addr.focused;
        }
    }

    /* rows */
    for (i = 0; i < count; ++i) {
        ServerEntry e;
        Rect r = rect(s->list.x, s->list.y + (float)i * row_h - s->scroll, s->list.w, ROW_H);
        bool inside = rect_contains(s->list, in->mx_dp, in->my_dp) && rect_contains(r, in->mx_dp, in->my_dp);
        if (!servers_get(sv, i, &e)) {
            continue;
        }
        if (!s->form_open && inside) {
            hover = true;
            if (in->pressed) {
                servers_select(sv, i);
                if (s->last_click_row == i && s->time - s->last_click < 0.45f) {
                    _snprintf(s->connect_host, sizeof(s->connect_host), "%s", e.host);
                    s->connect_port = e.port;
                    s->request_connect = true;
                }
                s->last_click = s->time;
                s->last_click_row = i;
            }
        }
    }

    if (!s->form_open) {
        if (btn_interact(&s->btn_back, s->back, true, in, false, false, &hover)) {
            s->request_back = true;
        }
        if (btn_interact(&s->bb_connect, s->b_connect, count > 0, in, false, false, &hover)) {
            ServerEntry e;
            if (servers_get(sv, selected, &e)) {
                _snprintf(s->connect_host, sizeof(s->connect_host), "%s", e.host);
                s->connect_port = e.port;
                s->request_connect = true;
            }
        }
        if (btn_interact(&s->bb_add, s->b_add, true, in, false, false, &hover)) {
            open_form(s, sv, 0);
        }
        if (btn_interact(&s->bb_direct, s->b_direct, true, in, false, false, &hover)) {
            open_form(s, sv, 2);
        }
        if (btn_interact(&s->bb_edit, s->b_edit, count > 0, in, false, false, &hover)) {
            open_form(s, sv, 1);
        }
        if (btn_interact(&s->bb_del, s->b_del, count > 0, in, false, false, &hover)) {
            servers_remove(sv, selected);
            servers_save(sv);
        }
        if (btn_interact(&s->bb_refresh, s->b_refresh, count > 0, in, false, false, &hover)) {
            servers_ping_all(sv);
        }
        if (in->key_pressed[VK_ESCAPE]) {
            s->request_back = true;
        }
    } else {
        bool ok = btn_interact(&s->bb_form_ok, s->b_form_ok, true, in, false,
                               in->key_pressed[VK_RETURN], &hover);
        bool cancel = btn_interact(&s->bb_form_cancel, s->b_form_cancel, true, in, false, false,
                                   &hover);
        if (in->key_pressed[VK_ESCAPE]) {
            cancel = true;
        }
        if (cancel) {
            s->form_open = false;
            s->tf_name.focused = false;
            s->tf_addr.focused = false;
        } else if (ok) {
            char host[NET_HOST_MAX];
            unsigned short port = 25565;
            split_address(s->tf_addr.text, host, sizeof(host), &port);
            if (host[0] != 0) {
                if (s->form_mode == 0) {
                    servers_add(sv, s->tf_name.text, host, port);
                    servers_save(sv);
                    servers_ping_all(sv);
                } else if (s->form_mode == 1) {
                    servers_edit(sv, selected, s->tf_name.text, host, port);
                    servers_save(sv);
                    servers_ping_all(sv);
                } else {
                    _snprintf(s->connect_host, sizeof(s->connect_host), "%s", host);
                    s->connect_port = port;
                    s->request_connect = true;
                }
            }
            s->form_open = false;
            s->tf_name.focused = false;
            s->tf_addr.focused = false;
        }
    }

    btn_animate(&s->btn_back, s->dt, false, 1.06f);
    btn_animate(&s->bb_connect, s->dt, false, 1.02f);
    btn_animate(&s->bb_add, s->dt, false, 1.02f);
    btn_animate(&s->bb_direct, s->dt, false, 1.02f);
    btn_animate(&s->bb_edit, s->dt, false, 1.02f);
    btn_animate(&s->bb_del, s->dt, false, 1.02f);
    btn_animate(&s->bb_refresh, s->dt, false, 1.03f);
    btn_animate(&s->bb_form_ok, s->dt, false, 1.02f);
    btn_animate(&s->bb_form_cancel, s->dt, false, 1.02f);
    s->wants_hand = hover;
}

/* ------------------------------------------------------------------ draw */

static Color latency_color(int ms)
{
    if (ms < 0) {
        return g_pal.on_surface_variant;
    }
    if (ms < 80) {
        return color_rgba(0.55f, 0.85f, 0.45f, 1.0f);
    }
    if (ms < 180) {
        return color_rgba(0.95f, 0.82f, 0.35f, 1.0f);
    }
    return color_rgba(0.95f, 0.45f, 0.40f, 1.0f);
}

static void draw_row(ServerScreen *s, Servers *sv, int idx, Rect r, bool selected)
{
    const TextStyle *name_st = type_style(TS_TITLE_SMALL, false);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    const TextStyle *label = type_style(TS_LABEL_SMALL, true);
    ServerEntry e;
    char line[256];
    char right[96];
    Corners c = corners_all(MC_SHAPE_L);
    int dots;

    if (!servers_get(sv, idx, &e)) {
        return;
    }
    if (r.y + r.h < s->list.y || r.y > rect_bottom(s->list)) {
        return;
    }
    ui_fill(r, c, selected ? g_pal.surface_container_high : g_pal.surface_container);
    if (selected) {
        ui_stroke(r, c, 2.0f, g_pal.primary);
    } else {
        ui_stroke(r, c, 1.0f, color_alpha(g_pal.outline_variant, 0.5f));
    }

    /* latency dots, left-most, like the vanilla server list */
    {
        Rect dots_r = rect(r.x + 16.0f, rect_cy(r) - 12.0f, 24.0f, 24.0f);
        Color dc = latency_color(e.state == SRV_OK ? e.ping.latency_ms : -1);
        ui_fill(rect(dots_r.x + 2.0f, dots_r.y + 12.0f, 5.0f, 12.0f), corners_all(2.0f), dc);
        ui_fill(rect(dots_r.x + 9.5f, dots_r.y + 6.0f, 5.0f, 18.0f), corners_all(2.0f), dc);
        ui_fill(rect(dots_r.x + 17.0f, dots_r.y, 5.0f, 24.0f), corners_all(2.0f), dc);
    }

    ui_text_ellipsis(r.x + 56.0f, r.y + 12.0f, r.w - 220.0f, e.name, name_st, g_pal.on_surface);
    _snprintf(line, sizeof(line), "%s:%u", e.host, (unsigned)e.port);
    line[sizeof(line) - 1] = 0;
    ui_text_ellipsis(r.x + 56.0f, r.y + 38.0f, r.w - 220.0f, line, small,
                     g_pal.on_surface_variant);

    /* right side: players + version + state */
    if (e.state == SRV_PINGING) {
        _snprintf(right, sizeof(right), "探测中…");
        ui_text_right(rect_right(r) - 18.0f, r.y + 12.0f, right, small, g_pal.on_surface_variant);
    } else if (e.state == SRV_FAIL) {
        _snprintf(right, sizeof(right), "无法连接");
        ui_text_right(rect_right(r) - 18.0f, r.y + 12.0f, right, small, g_pal.error);
        _snprintf(right, sizeof(right), "%s", e.ping.error[0] != 0 ? e.ping.error : "");
        ui_text_right(rect_right(r) - 18.0f, r.y + 32.0f, right, small,
                      color_alpha(g_pal.error, 0.75f));
    } else if (e.state == SRV_OK) {
        if (e.ping.online >= 0) {
            _snprintf(right, sizeof(right), "%d/%d", e.ping.online, e.ping.max);
        } else {
            _snprintf(right, sizeof(right), "?/?");
        }
        ui_text_right(rect_right(r) - 18.0f, r.y + 12.0f, right, small, g_pal.on_surface);
        _snprintf(right, sizeof(right), "%s · %d ms", e.ping.version, e.ping.latency_ms);
        ui_text_right(rect_right(r) - 18.0f, r.y + 32.0f, right, small,
                      g_pal.on_surface_variant);
    } else {
        _snprintf(right, sizeof(right), "未探测");
        ui_text_right(rect_right(r) - 18.0f, r.y + 12.0f, right, small,
                      color_alpha(g_pal.on_surface_variant, 0.7f));
    }
    (void)dots;
    (void)label;
}

static void draw_log(ServerScreen *s)
{
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    int rows = (int)((s->log_panel.h - 40.0f) / 16.0f);
    size_t count = trace_count();
    size_t first;
    int i;

    ui_fill(s->log_panel, corners_all(MC_SHAPE_M), color_rgba(0.0f, 0.0f, 0.0f, 0.62f));
    ui_stroke(s->log_panel, corners_all(MC_SHAPE_M), 1.0f, color_alpha(g_pal.outline, 0.4f));
    ui_text(s->log_panel.x + 12.0f, s->log_panel.y + 8.0f,
            s->log_copied > 0.0f ? "已复制全部日志" : T_LOG_HINT, small,
            s->log_copied > 0.0f ? g_pal.primary : color_rgba(1, 1, 1, 0.6f));

    if (count == 0) {
        return;
    }
    first = count > (size_t)rows ? count - (size_t)rows : 0;
    ui_clip_push(rect(s->log_panel.x + 8.0f, s->log_panel.y + 30.0f, s->log_panel.w - 16.0f,
                      s->log_panel.h - 38.0f));
    for (i = 0; first + (size_t)i < count && i < rows; ++i) {
        const char *line = trace_line(first + (size_t)i);
        ui_text_ellipsis(s->log_panel.x + 12.0f, s->log_panel.y + 30.0f + 16.0f * (float)i,
                         s->log_panel.w - 26.0f, line, small, color_rgba(0.9f, 0.95f, 0.9f, 0.85f));
    }
    ui_clip_pop();
}

void srv_screen_draw(ServerScreen *s, Servers *sv, bool dev_mode)
{
    const TextStyle *hl = type_style(TS_HEADLINE_SMALL, true);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    const TextStyle *label = type_style(TS_LABEL_LARGE, true);
    const TextStyle *body = type_style(TS_BODY_MEDIUM, false);
    float W = ui_w();
    float H = ui_h();
    int count = servers_count(sv);
    int selected = servers_selected(sv);
    char line[256];
    int i;

    ui_fill(rect(0.0f, 0.0f, W, H), corners_all(0.0f), g_pal.surface);

    /* header */
    ui_fill(s->back, corners_all(24.0f),
            color_alpha(g_pal.surface_container_high,
                        mc_clamp01(s->btn_back.layer / MC_STATE_HOVER)));
    draw_icon(ICON_BACK, rect(s->back.x + 14.0f, s->back.y + 14.0f, 20.0f, 20.0f),
              g_pal.on_surface);
    ui_text(s->title.x, s->title.y + 14.0f, T_TITLE, hl, g_pal.on_surface);
    {
        char chip[32];
        _snprintf(chip, sizeof(chip), "%d 个", count);
        ui_fill(s->count_chip, corners_all(13.0f), g_pal.secondary_container);
        ui_text_center_in(s->count_chip, chip, type_style(TS_LABEL_SMALL, true),
                          g_pal.on_secondary_container);
    }

    /* the list: no side columns, it owns the whole width */
    ui_clip_push(s->list);
    for (i = 0; i < count; ++i) {
        Rect r = rect(s->list.x, s->list.y + (float)i * (ROW_H + ROW_GAP) - s->scroll, s->list.w,
                      ROW_H);
        draw_row(s, sv, i, r, i == selected);
    }
    ui_clip_pop();
    if (count == 0) {
        ui_text_center(rect_cx(s->list), s->list.y + s->list.h * 0.4f, "还没有服务器", body,
                       g_pal.on_surface_variant);
        ui_text_center(rect_cx(s->list), s->list.y + s->list.h * 0.4f + 26.0f,
                       "用下面的「添加服务器」加一个，或直接连接", small,
                       color_alpha(g_pal.on_surface_variant, 0.8f));
    }
    ui_text_right(W - PAGE_PAD, s->title.y + 34.0f, T_HINT, small,
                  color_alpha(g_pal.on_surface_variant, 0.55f));

    /* bottom third: rounded action sheet */
    {
        Corners sheet_c;
        sheet_c.tl = MC_SHAPE_XL;
        sheet_c.tr = MC_SHAPE_XL;
        sheet_c.bl = 0.0f;
        sheet_c.br = 0.0f;
        ui_fill(s->sheet, sheet_c, g_pal.surface_container_low);
        ui_stroke(s->sheet, sheet_c, 1.0f, color_alpha(g_pal.outline_variant, 0.6f));
        ui_text(PAGE_PAD, s->sheet.y + 18.0f, "服务器操作", label, g_pal.primary);
    }
    draw_button(&s->bb_connect, T_CONNECT, BTN_FILLED, ICON_NONE, label, false);
    draw_button(&s->bb_edit, T_EDIT, BTN_OUTLINED, ICON_NONE, label, false);
    draw_button(&s->bb_add, T_ADD, BTN_TONAL, ICON_NONE, label, false);
    draw_button(&s->bb_direct, T_DIRECT, BTN_TONAL, ICON_NONE, label, false);
    draw_button(&s->bb_del, T_DEL, BTN_OUTLINED, ICON_NONE, label, false);
    draw_button(&s->bb_refresh, T_REFRESH, BTN_TEXT, ICON_NONE, label, false);

    /* details of the selection */
    {
        ServerEntry e;
        float y = s->detail.y;
        if (servers_get(sv, selected, &e)) {
            ui_text_ellipsis(s->detail.x, y, s->detail.w, e.name, body, g_pal.on_surface);
            y += 22.0f;
            _snprintf(line, sizeof(line), "%s:%u", e.host, (unsigned)e.port);
            line[sizeof(line) - 1] = 0;
            ui_text_ellipsis(s->detail.x, y, s->detail.w, line, small, g_pal.on_surface_variant);
            y += 20.0f;
            if (e.state == SRV_OK) {
                _snprintf(line, sizeof(line), "版本 %s · 协议 %d · %d/%d 人 · %d ms", e.ping.version,
                          e.ping.protocol, e.ping.online, e.ping.max, e.ping.latency_ms);
                ui_text_ellipsis(s->detail.x, y, s->detail.w, line, small,
                                 color_alpha(g_pal.on_surface_variant, 0.9f));
                y += 20.0f;
                if (e.ping.motd[0] != 0) {
                    ui_text_wrapped(s->detail.x, y, s->detail.w, e.ping.motd, small,
                                    g_pal.on_surface);
                }
            } else if (e.state == SRV_PINGING) {
                ui_text(s->detail.x, y, "正在探测…", small, g_pal.on_surface_variant);
            } else if (e.state == SRV_FAIL) {
                _snprintf(line, sizeof(line), "连接失败：%s", e.ping.error);
                line[sizeof(line) - 1] = 0;
                ui_text_wrapped(s->detail.x, y, s->detail.w, line, small, g_pal.error);
            } else {
                ui_text(s->detail.x, y, "尚未探测，点「刷新」试试", small,
                        g_pal.on_surface_variant);
            }
        } else {
            ui_text(s->detail.x, y, "选中一个服务器看详情", small, g_pal.on_surface_variant);
        }
    }

    if (dev_mode) {
        draw_log(s);
    }

    /* form overlay */
    if (s->form_open) {
        const TextStyle *ft = type_style(TS_HEADLINE_SMALL, true);
        const TextStyle *lab = type_style(TS_LABEL_MEDIUM, false);
        const char *title = s->form_mode == 0 ? T_ADD : (s->form_mode == 1 ? T_EDIT : T_DIRECT);
        ui_fill(rect(0.0f, 0.0f, W, H), corners_all(0.0f), color_alpha(g_pal.scrim, 0.55f));
        ui_shadow(s->form, corners_all(MC_SHAPE_XL - 4.0f), 40.0f,
                  color_alpha(g_pal.shadow, 0.45f));
        ui_fill(s->form, corners_all(MC_SHAPE_XL - 4.0f), g_pal.surface_container_high);
        ui_text(s->form_title.x, s->form_title.y, title, ft, g_pal.on_surface);
        if (s->form_mode != 2) {
            ui_text(s->tf_name_r.x, s->tf_name_r.y - 20.0f, "名称", lab, g_pal.on_surface_variant);
            tf_draw(&s->tf_name, s->tf_name_r, "例如 朋友的服务器", body);
        }
        ui_text(s->tf_addr_r.x, s->tf_addr_r.y - 20.0f, "地址", lab, g_pal.on_surface_variant);
        tf_draw(&s->tf_addr, s->tf_addr_r, "mc.example.com 或 1.2.3.4:25565", body);
        draw_button(&s->bb_form_cancel, "取消", BTN_TEXT, ICON_NONE, label, false);
        draw_button(&s->bb_form_ok, s->form_mode == 2 ? "连接" : "保存", BTN_FILLED, ICON_NONE,
                    label, false);
    }
}
