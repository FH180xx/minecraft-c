#include "screen_assets.h"

#include "log.h"
#include "text.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PAD 40.0f

static const char *T_TITLE = "游戏资源";
static const char *T_OVERLINE = "版权合规 · 第一步";
static const char *T_HEAD = "放入你自己的客户端 jar";
static const char *T_BODY =
    "本程序不内置任何 Mojang 贴图或模型。请把《我的世界》Java 版 26.2（兼容 26.3）的客户端 jar "
    "放进下面的文件夹，再在右边的输入框里填文件名。读取后只会在本机生成缓存和模型目录，不会上传。";
static const char *T_DIR = "资源文件夹";
static const char *T_OPEN = "打开文件夹";
static const char *T_SCAN = "重新扫描";
static const char *T_FIELD = "jar 文件名";
static const char *T_LOAD = "读取资源";
static const char *T_QUIT = "退出";
static const char *T_CONTINUE = "进入主菜单";
static const char *T_FOUND = "文件夹里找到的 jar（点一下填入）";
static const char *T_NONE = "文件夹里还没有 jar —— 先点“打开文件夹”把 jar 放进去";

static Color fade(Color c, float a)
{
    return col_fade(c, a);
}

static void layout(AssetScreen *s)
{
    float W = ui_w();
    float H = ui_h();
    float cw = fminf(860.0f, W - PAD * 2.0f);
    float ch = fminf(600.0f, H - 96.0f);
    float x = (W - cw) * 0.5f;
    float y = fmaxf(64.0f, (H - ch) * 0.5f);
    float pad = 28.0f;
    float inner = cw - pad * 2.0f;

    s->card = rect(x, y, cw, ch);
    s->path_r = rect(x + pad, y + 192.0f, inner, 44.0f);
    s->open_r = rect(rect_right(s->path_r) - 132.0f, s->path_r.y + 6.0f, 124.0f, 32.0f);
    s->field = rect(x + pad, y + 262.0f, inner - 148.0f, 48.0f);
    s->scan_r = rect(rect_right(s->field) + 10.0f, s->field.y + 6.0f, 132.0f, 36.0f);
    s->rows[0] = rect(x + pad, y + 336.0f, inner, 30.0f * 4.0f + 8.0f);
    s->row_count = s->g->found_count < 4 ? s->g->found_count : 4;
    {
        int i;
        for (i = 0; i < s->row_count; ++i) {
            s->row_rect[i] = rect(x + pad, s->rows[0].y + (float)i * 30.0f, inner, 28.0f);
        }
    }
    s->progress = rect(x + pad, rect_bottom(s->card) - 112.0f, inner, 6.0f);
    s->load_r = rect(rect_right(s->card) - pad - 152.0f, rect_bottom(s->card) - pad - 48.0f, 152.0f,
                     48.0f);
    s->quit_r = rect(s->load_r.x - 12.0f - 92.0f, s->load_r.y, 92.0f, 48.0f);
    s->continue_r = s->load_r;
}

void assets_screen_init(AssetScreen *s, AssetGate *g)
{
    int i;
    memset(s, 0, sizeof(*s));
    s->g = g;
    tf_init(&s->tf, 220, false);
    if (g->found_count > 0) {
        _snprintf(s->tf.text, sizeof(s->tf.text), "%s", g->found[0]);
        s->tf.len = (int)strlen(s->tf.text);
    }
    btn_init(&s->b_open, 1.0f);
    btn_init(&s->b_scan, 1.0f);
    btn_init(&s->b_load, 1.0f);
    btn_init(&s->b_quit, 1.0f);
    btn_init(&s->b_continue, 1.0f);
    for (i = 0; i < 8; ++i) {
        s->row_text[i][0] = 0;
    }
    s->t = 0.0f;
}

static void sync_rows(AssetScreen *s)
{
    int i;
    s->row_count = s->g->found_count < 4 ? s->g->found_count : 4;
    for (i = 0; i < s->row_count; ++i) {
        _snprintf(s->row_text[i], sizeof(s->row_text[i]), "%s", s->g->found[i]);
    }
}

void assets_screen_update(AssetScreen *s, Input *in, float dt)
{
    bool hover_any = false;
    bool loading = s->g->phase == ASSET_LOADING;
    bool ready = s->g->phase == ASSET_OK;
    bool activate = in->key_pressed[VK_RETURN];

    layout(s);
    sync_rows(s);
    s->t += dt;

    if (in->key_pressed[VK_ESCAPE] && !loading) {
        s->request_quit = true;
    }

    if (!loading) {
        s->tf.focused = true;
        tf_edit(&s->tf, s->field, in, dt, true, &hover_any);
    }

    if (btn_interact(&s->b_open, s->open_r, !loading, in, false, false, &hover_any)) {
        assets_open_folder(s->g);
    }
    if (btn_interact(&s->b_scan, s->scan_r, !loading, in, false, false, &hover_any)) {
        assets_rescan(s->g);
        sync_rows(s);
        if (s->tf.len == 0 && s->g->found_count > 0) {
            _snprintf(s->tf.text, sizeof(s->tf.text), "%s", s->g->found[0]);
            s->tf.len = (int)strlen(s->tf.text);
        }
    }
    if (!loading && !ready) {
        int i;
        for (i = 0; i < s->row_count; ++i) {
            if (in->mouse_in && rect_contains(s->row_rect[i], in->mx_dp, in->my_dp)) {
                hover_any = true;
                if (in->released) {
                    _snprintf(s->tf.text, sizeof(s->tf.text), "%s", s->row_text[i]);
                    s->tf.len = (int)strlen(s->tf.text);
                }
            }
        }
    }
    if (!ready &&
        btn_interact(&s->b_load, s->load_r, !loading && !ready, in, false,
                     activate && !loading && !ready, &hover_any)) {
        if (!assets_start(s->g, s->tf.text)) {
            _snprintf(s->hint, sizeof(s->hint), "%s", s->g->error);
        } else {
            s->hint[0] = 0;
        }
    }
    if (btn_interact(&s->b_quit, s->quit_r, true, in, false, false, &hover_any)) {
        s->request_quit = true;
    }
    if (ready) {
        s->done_t += dt;
        if (btn_interact(&s->b_continue, s->continue_r, true, in, false, false, &hover_any)) {
            s->request_done = true;
        }
        if (s->done_t > 1.2f) {
            s->request_done = true;
        }
    } else {
        s->done_t = 0.0f;
    }

    btn_animate(&s->b_open, dt, false, 1.03f);
    btn_animate(&s->b_scan, dt, false, 1.03f);
    btn_animate(&s->b_load, dt, false, 1.02f);
    btn_animate(&s->b_quit, dt, false, 1.03f);
    btn_animate(&s->b_continue, dt, false, 1.02f);
    s->wants_hand = hover_any;
}

static void draw_card(AssetScreen *s)
{
    const TextStyle *lab = type_style(TS_LABEL_SMALL, false);
    const TextStyle *body = type_style(TS_BODY_MEDIUM, false);
    const TextStyle *small = type_style(TS_BODY_SMALL, false);
    const TextStyle *head = type_style(TS_HEADLINE_LARGE, true);
    const TextStyle *title = type_style(TS_TITLE_MEDIUM, true);
    const TextStyle *mono = type_style(TS_BODY_SMALL, false);
    float x = s->card.x + 28.0f;
    float y = s->card.y + 28.0f;

    ui_fill(s->card, corners_all(MC_SHAPE_XL), g_pal.surface_container);
    ui_stroke(s->card, corners_all(MC_SHAPE_XL), 1.0f,
              color_alpha(g_pal.outline_variant, 0.55f));

    ui_text(x, y, T_OVERLINE, lab, g_pal.primary);
    y += lab->line + 8.0f;
    ui_text(x, y, T_HEAD, head, g_pal.on_surface);
    y += head->line + 10.0f;
    y += ui_text_wrapped(x, y, s->card.w - 56.0f, T_BODY, body, g_pal.on_surface_variant) + 14.0f;

    /* folder */
    ui_text(x, y - 18.0f, T_DIR, lab, g_pal.on_surface_variant);
    ui_fill(s->path_r, corners_all(12.0f), g_pal.surface_container_low);
    ui_text_ellipsis(s->path_r.x + 14.0f, rect_cy(s->path_r) - mono->line * 0.5f,
                     s->path_r.w - 160.0f, s->g->dir, mono, g_pal.on_surface);

    ui_text(x, s->field.y - 20.0f, T_FIELD, lab, g_pal.on_surface_variant);
    tf_draw(&s->tf, s->field, "例如 26.2.jar", body);

    /* found jars */
    {
        float ly = s->rows[0].y - 18.0f;
        int i;
        ui_text(x, ly, T_FOUND, lab, g_pal.on_surface_variant);
        if (s->row_count == 0) {
            ui_text_ellipsis(x, s->rows[0].y, s->rows[0].w, T_NONE, small,
                             color_alpha(g_pal.on_surface_variant, 0.65f));
        }
        for (i = 0; i < s->row_count; ++i) {
            Rect r = s->row_rect[i];
            bool hover = false;
            ui_fill(r, corners_all(10.0f), g_pal.surface_container_low);
            if (s->g->found_count > 0) {
                hover = s->tf.len > 0 && strcmp(s->tf.text, s->row_text[i]) == 0;
            }
            if (hover) {
                ui_stroke(r, corners_all(10.0f), 1.0f, g_pal.primary);
            }
            ui_text_ellipsis(r.x + 12.0f, rect_cy(r) - small->line * 0.5f, r.w - 24.0f,
                             s->row_text[i], small, g_pal.on_surface);
        }
    }

    /* status line */
    {
        float sy = s->rows[0].y + 4.0f * 30.0f + 8.0f;
        if (s->g->phase == ASSET_FAILED) {
            ui_text_ellipsis(x, sy, s->card.w - 56.0f, s->g->error[0] != 0 ? s->g->error
                                                                          : s->hint,
                             small, g_pal.error);
        } else if (s->g->phase == ASSET_LOADING) {
            ui_text_ellipsis(x, sy, s->card.w - 56.0f, s->g->status, small, g_pal.on_surface);
        } else if (s->g->phase == ASSET_OK) {
            char line[256];
            _snprintf(line, sizeof(line), "已读取 %s · %d 张方块贴图 · %d 个物品图标 · %d 个方块模型",
                      s->g->version, s->g->block_textures, s->g->item_textures,
                      s->g->block_models);
            ui_text_ellipsis(x, sy, s->card.w - 56.0f, line, small, g_pal.primary);
        } else {
            ui_text_ellipsis(x, sy, s->card.w - 56.0f,
                             s->g->found_count > 0 ? "填好文件名后点“读取资源”"
                                                   : "先打开文件夹放入 jar",
                             small, g_pal.on_surface_variant);
        }
    }

    /* progress */
    if (s->g->phase == ASSET_LOADING) {
        float p = 0.0f;
        long total = (long)s->g->total;
        long done = (long)s->g->progress;
        if (total > 1) {
            p = (float)done / (float)total;
        }
        p = mc_clamp01(p);
        ui_fill(s->progress, corners_all(3.0f), g_pal.surface_container_highest);
        if (total > 1) {
            ui_fill(rect(s->progress.x, s->progress.y, s->progress.w * p, s->progress.h),
                    corners_all(3.0f), g_pal.primary);
        } else {
            draw_progress(s->progress, s->t * 1.6f, g_pal.surface_container_highest,
                          g_pal.primary);
        }
    }

    draw_button(&s->b_open, T_OPEN, BTN_TONAL, ICON_BROWSER, type_style(TS_LABEL_LARGE, true),
                false);
    draw_button(&s->b_scan, T_SCAN, BTN_TONAL, ICON_SEARCH, type_style(TS_LABEL_LARGE, true),
                false);
    if (s->g->phase == ASSET_OK) {
        draw_button(&s->b_continue, T_CONTINUE, BTN_FILLED, ICON_CHECK,
                    type_style(TS_LABEL_LARGE, true), false);
    } else {
        draw_button(&s->b_load, T_LOAD, BTN_FILLED, ICON_SAVE,
                    type_style(TS_LABEL_LARGE, true), false);
    }
    draw_button(&s->b_quit, T_QUIT, BTN_OUTLINED, ICON_DOOR, type_style(TS_LABEL_LARGE, true),
                false);
    if (s->g->phase == ASSET_OK) {
        ui_text_ellipsis(x, rect_bottom(s->card) - 36.0f, s->card.w - 56.0f,
                         "资源只在本机缓存；删除 resources 文件夹里的 textures.pack 可重新读取",
                         small, color_alpha(g_pal.on_surface_variant, 0.7f));
    }
    (void)title;
}

void assets_screen_draw(AssetScreen *s)
{
    float W = ui_w();
    float H = ui_h();

    ui_fill(rect(0.0f, 0.0f, W, H), corners_all(0.0f), g_pal.surface);
    /* a soft brand block behind the card so the gate still feels like M3 */
    ui_fill(rect(0.0f, 0.0f, W, 8.0f), corners_all(4.0f), g_pal.primary);
    ui_text(PAD, 18.0f, T_TITLE, type_style(TS_TITLE_LARGE, true), g_pal.on_surface);
    draw_card(s);
    (void)fade;
}
