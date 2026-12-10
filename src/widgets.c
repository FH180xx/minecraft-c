#include "widgets.h"

#include "ui.h"

#include <math.h>
#include <string.h>

Color col_fade(Color c, float a)
{
    c.a *= mc_clamp01(a);
    return c;
}

void btn_init(Btn *b, float scale)
{
    memset(b, 0, sizeof(*b));
    b->s_scale = spring_make(scale, MC_SPATIAL_K_FAST, MC_SPATIAL_Z_FAST);
    b->s_morph = spring_make(0.0f, MC_SPATIAL_K_FAST, MC_SPATIAL_Z_FAST);
    b->s_layer = spring_make(0.0f, MC_EFFECTS_K_FAST, MC_EFFECTS_Z);
    b->scale = scale;
    b->enabled = true;
}

bool btn_interact(Btn *b, Rect r, bool enabled, Input *in, bool focused, bool key_activate,
                  bool *hover_any)
{
    bool inside;
    bool clicked = false;

    b->r = r;
    b->enabled = enabled;
    b->focused = focused;
    inside = enabled && in->mouse_in && rect_contains(r, in->mx_dp, in->my_dp);
    b->hover = inside;
    if (inside) {
        *hover_any = true;
    }

    if (inside && in->pressed) {
        b->held = true;
    }
    if (in->released) {
        if (b->held && inside) {
            clicked = true;
        }
        b->held = false;
    }
    if (focused && key_activate && enabled) {
        clicked = true;
        b->press_flash = 1.0f;
    }
    return clicked;
}

void btn_animate(Btn *b, float dt, bool focus_visible, float hover_scale)
{
    bool pressed = b->enabled && (b->held || b->press_flash > 0.05f);
    float layer_target = 0.0f;
    float scale_target = 1.0f;
    float morph_target = 0.0f;

    if (pressed) {
        layer_target = MC_STATE_PRESS;
        scale_target = 0.965f;
        morph_target = 1.0f;
    } else if (b->hover) {
        layer_target = MC_STATE_HOVER;
        scale_target = hover_scale;
    } else if (b->focused && focus_visible) {
        layer_target = MC_STATE_FOCUS;
    }

    spring_set(&b->s_scale, scale_target);
    b->scale = spring_step(&b->s_scale, dt);
    spring_set(&b->s_morph, morph_target);
    b->morph = spring_step(&b->s_morph, dt);
    spring_set(&b->s_layer, layer_target);
    b->layer = spring_step(&b->s_layer, dt);
    if (b->press_flash > 0.0f) {
        b->press_flash = mc_clamp01(b->press_flash - dt * 3.0f);
    }
}

void draw_icon(IconKind kind, Rect box, Color col)
{
    float u = box.w;
    Color faint = color_alpha(col, col.a * 0.45f);
    Color soft = color_alpha(col, col.a * 0.65f);

    switch (kind) {
    case ICON_BLOCK: {
        Rect face = rect(box.x + u * 0.08f, box.y + u * 0.08f, u * 0.84f, u * 0.84f);
        Rect cap = rect(face.x, face.y, face.w, face.h * 0.34f);
        Corners cc;
        ui_fill(face, corners_all(u * 0.16f), faint);
        cc.tl = u * 0.16f;
        cc.tr = u * 0.16f;
        cc.br = u * 0.05f;
        cc.bl = u * 0.05f;
        ui_fill(cap, cc, col);
        break;
    }
    case ICON_PEOPLE: {
        Rect back = rect(box.x + u * 0.30f, box.y + u * 0.14f, u * 0.62f, u * 0.62f);
        Rect front = rect(box.x + u * 0.06f, box.y + u * 0.30f, u * 0.62f, u * 0.62f);
        Rect bh = rect(back.x + back.w * 0.24f, back.y + back.h * 0.02f, back.w * 0.52f,
                       back.w * 0.52f);
        Rect bb = rect(back.x + back.w * 0.08f, back.y + back.h * 0.60f, back.w * 0.84f,
                       back.h * 0.40f);
        Rect fh = rect(front.x + front.w * 0.24f, front.y + front.h * 0.02f, front.w * 0.52f,
                       front.w * 0.52f);
        Rect fb = rect(front.x + front.w * 0.08f, front.y + front.h * 0.60f, front.w * 0.84f,
                       front.h * 0.40f);
        Corners bodyc;
        bodyc.tl = bb.w * 0.5f;
        bodyc.tr = bb.w * 0.5f;
        bodyc.br = bb.h * 0.30f;
        bodyc.bl = bb.h * 0.30f;
        ui_fill(bh, corners_all(bh.w * 0.5f), faint);
        ui_fill(bb, bodyc, faint);
        bodyc.tl = fb.w * 0.5f;
        bodyc.tr = fb.w * 0.5f;
        bodyc.br = fb.h * 0.30f;
        bodyc.bl = fb.h * 0.30f;
        ui_fill(fh, corners_all(fh.w * 0.5f), col);
        ui_fill(fb, bodyc, col);
        break;
    }
    case ICON_TUNE: {
        static const float ys[3] = {0.18f, 0.50f, 0.82f};
        static const float knob[3] = {0.66f, 0.34f, 0.72f};
        int i;
        for (i = 0; i < 3; ++i) {
            Rect bar = rect(box.x + u * 0.08f, box.y + u * ys[i] - u * 0.055f, u * 0.84f,
                            u * 0.11f);
            Rect kn = rect(box.x + u * knob[i] - u * 0.12f, box.y + u * ys[i] - u * 0.12f,
                           u * 0.24f, u * 0.24f);
            ui_fill(bar, corners_all(u * 0.055f), faint);
            ui_fill(kn, corners_all(u * 0.12f), col);
        }
        break;
    }
    case ICON_DOOR: {
        Rect frame = rect(box.x + u * 0.22f, box.y + u * 0.10f, u * 0.56f, u * 0.80f);
        Rect knob = rect(box.x + u * 0.58f, box.y + u * 0.46f, u * 0.10f, u * 0.10f);
        ui_stroke(frame, corners_all(u * 0.16f), u * 0.10f, col);
        ui_fill(knob, corners_all(u * 0.05f), col);
        break;
    }
    case ICON_X: {
        Rect a = rect(rect_cx(box) - u * 0.34f, rect_cy(box) - u * 0.055f, u * 0.68f, u * 0.11f);
        ui_fill_rot(a, corners_all(u * 0.055f), mc_radians(45.0f), col);
        ui_fill_rot(a, corners_all(u * 0.055f), mc_radians(-45.0f), col);
        break;
    }
    case ICON_PERSON: {
        Rect head = rect(rect_cx(box) - u * 0.20f, box.y + u * 0.12f, u * 0.40f, u * 0.40f);
        Rect body = rect(box.x + u * 0.14f, box.y + u * 0.62f, u * 0.72f, u * 0.30f);
        Corners bc;
        bc.tl = u * 0.30f;
        bc.tr = u * 0.30f;
        bc.br = u * 0.06f;
        bc.bl = u * 0.06f;
        ui_fill(head, corners_all(u * 0.20f), col);
        ui_fill(body, bc, soft);
        break;
    }
    case ICON_CHEVRON: {
        /* ">" from two strokes meeting at the right point */
        float hh = u * 0.24f;
        float w = u * 0.20f;
        float len = sqrtf(w * w + hh * hh);
        float ang = atan2f(hh, w);
        Rect top = rect(rect_cx(box) - len * 0.5f, rect_cy(box) - hh * 0.5f - u * 0.05f, len,
                        u * 0.10f);
        Rect bot = rect(rect_cx(box) - len * 0.5f, rect_cy(box) + hh * 0.5f - u * 0.05f, len,
                        u * 0.10f);
        ui_fill_rot(top, corners_all(u * 0.05f), ang, col);
        ui_fill_rot(bot, corners_all(u * 0.05f), -ang, col);
        break;
    }
    case ICON_BACK: {
        /* "<" from two strokes meeting at the left point */
        float hh = u * 0.24f;
        float w = u * 0.20f;
        float len = sqrtf(w * w + hh * hh);
        float ang = atan2f(hh, w);
        Rect top = rect(rect_cx(box) - len * 0.5f, rect_cy(box) - hh * 0.5f - u * 0.05f, len,
                        u * 0.10f);
        Rect bot = rect(rect_cx(box) - len * 0.5f, rect_cy(box) + hh * 0.5f - u * 0.05f, len,
                        u * 0.10f);
        ui_fill_rot(top, corners_all(u * 0.05f), -ang, col);
        ui_fill_rot(bot, corners_all(u * 0.05f), ang, col);
        break;
    }
    case ICON_COPY: {
        Rect back = rect(box.x + u * 0.34f, box.y + u * 0.10f, u * 0.52f, u * 0.60f);
        Rect front = rect(box.x + u * 0.14f, box.y + u * 0.30f, u * 0.52f, u * 0.60f);
        ui_stroke(back, corners_all(u * 0.10f), u * 0.09f, faint);
        ui_fill(front, corners_all(u * 0.10f), col);
        break;
    }
    case ICON_BROWSER: {
        Rect body = rect(box.x + u * 0.10f, box.y + u * 0.18f, u * 0.80f, u * 0.64f);
        Rect bar = rect(box.x + u * 0.10f, box.y + u * 0.30f, u * 0.80f, u * 0.08f);
        Rect dot1 = rect(box.x + u * 0.18f, box.y + u * 0.22f, u * 0.06f, u * 0.06f);
        Rect dot2 = rect(box.x + u * 0.28f, box.y + u * 0.22f, u * 0.06f, u * 0.06f);
        ui_stroke(body, corners_all(u * 0.12f), u * 0.09f, col);
        ui_fill(bar, corners_all(u * 0.04f), faint);
        ui_fill(dot1, corners_all(u * 0.03f), faint);
        ui_fill(dot2, corners_all(u * 0.03f), faint);
        break;
    }
    case ICON_CHECK: {
        Rect a = rect(rect_cx(box) - u * 0.30f, rect_cy(box) - u * 0.04f, u * 0.40f, u * 0.10f);
        ui_fill_rot(rect(a.x, a.y + u * 0.20f, a.w * 0.62f, a.h), corners_all(u * 0.05f),
                    mc_radians(45.0f), col);
        ui_fill_rot(rect(a.x + u * 0.14f, a.y + u * 0.02f, a.w * 1.05f, a.h),
                    corners_all(u * 0.05f), mc_radians(-45.0f), col);
        break;
    }
    case ICON_SEARCH: {
        Rect ring = rect(box.x + u * 0.10f, box.y + u * 0.10f, u * 0.58f, u * 0.58f);
        Rect handle = rect(box.x + u * 0.58f, box.y + u * 0.62f, u * 0.30f, u * 0.10f);
        ui_stroke(ring, corners_all(u * 0.29f), u * 0.09f, col);
        ui_fill_rot(handle, corners_all(u * 0.05f), mc_radians(45.0f), col);
        break;
    }
    case ICON_SAVE: {
        Rect body = rect(box.x + u * 0.14f, box.y + u * 0.10f, u * 0.72f, u * 0.80f);
        Rect slot = rect(box.x + u * 0.32f, box.y + u * 0.14f, u * 0.36f, u * 0.24f);
        Rect label = rect(box.x + u * 0.28f, box.y + u * 0.58f, u * 0.44f, u * 0.24f);
        ui_stroke(body, corners_all(u * 0.12f), u * 0.08f, col);
        ui_fill(slot, corners_all(u * 0.05f), faint);
        ui_fill(label, corners_all(u * 0.05f), col);
        break;
    }
    case ICON_SORT: {
        Rect a = rect(box.x + u * 0.12f, box.y + u * 0.20f, u * 0.64f, u * 0.10f);
        Rect b = rect(box.x + u * 0.12f, box.y + u * 0.45f, u * 0.46f, u * 0.10f);
        Rect c = rect(box.x + u * 0.12f, box.y + u * 0.70f, u * 0.78f, u * 0.10f);
        ui_fill(a, corners_all(u * 0.05f), col);
        ui_fill(b, corners_all(u * 0.05f), soft);
        ui_fill(c, corners_all(u * 0.05f), faint);
        break;
    }
    case ICON_LEAF: {
        Rect leaf = rect(box.x + u * 0.22f, box.y + u * 0.14f, u * 0.56f, u * 0.64f);
        Rect stem = rect(box.x + u * 0.46f, box.y + u * 0.58f, u * 0.10f, u * 0.28f);
        ui_fill_rot(leaf, corners_all(u * 0.34f), mc_radians(45.0f), col);
        ui_fill(stem, corners_all(u * 0.05f), soft);
        break;
    }
    case ICON_GEAR: {
        Rect ring = rect(box.x + u * 0.24f, box.y + u * 0.24f, u * 0.52f, u * 0.52f);
        Rect hole = rect(box.x + u * 0.42f, box.y + u * 0.42f, u * 0.16f, u * 0.16f);
        int i;
        ui_stroke(ring, corners_all(u * 0.26f), u * 0.12f, col);
        ui_fill(hole, corners_all(u * 0.08f), g_pal.surface_container);
        for (i = 0; i < 4; ++i) {
            float ang = mc_radians(45.0f + 90.0f * (float)i);
            float cx = rect_cx(box) + cosf(ang) * u * 0.30f;
            float cy = rect_cy(box) + sinf(ang) * u * 0.30f;
            Rect tooth = rect(cx - u * 0.09f, cy - u * 0.09f, u * 0.18f, u * 0.18f);
            ui_fill_rot(tooth, corners_all(u * 0.05f), ang, col);
        }
        break;
    }
    case ICON_PALETTE: {
        Rect body = rect(box.x + u * 0.10f, box.y + u * 0.14f, u * 0.80f, u * 0.72f);
        static const float dx[3] = {0.30f, 0.50f, 0.70f};
        int i;
        ui_stroke(body, corners_all(u * 0.34f), u * 0.09f, col);
        for (i = 0; i < 3; ++i) {
            Rect dot = rect(box.x + u * dx[i] - u * 0.055f, box.y + u * 0.42f, u * 0.11f,
                            u * 0.11f);
            ui_fill(dot, corners_all(u * 0.055f), i == 1 ? soft : col);
        }
        break;
    }
    case ICON_INGOT: {
        Rect bottom = rect(box.x + u * 0.12f, box.y + u * 0.52f, u * 0.68f, u * 0.22f);
        Rect top = rect(box.x + u * 0.20f, box.y + u * 0.30f, u * 0.58f, u * 0.22f);
        Corners c;
        c.tl = u * 0.14f;
        c.tr = u * 0.08f;
        c.br = u * 0.08f;
        c.bl = u * 0.14f;
        ui_fill(bottom, c, soft);
        ui_fill_rot(top, corners_all(u * 0.06f), mc_radians(-4.0f), col);
        break;
    }
    case ICON_GRID: {
        int x;
        int y;
        for (y = 0; y < 2; ++y) {
            for (x = 0; x < 2; ++x) {
                Rect cell = rect(box.x + u * (0.14f + 0.38f * (float)x),
                                 box.y + u * (0.14f + 0.38f * (float)y), u * 0.32f, u * 0.32f);
                ui_fill(cell, corners_all(u * 0.06f), (x + y) == 0 ? col : soft);
            }
        }
        break;
    }
    case ICON_ARROW_RIGHT: {
        float len = u * 0.56f;
        Rect shaft = rect(box.x + u * 0.16f, rect_cy(box) - u * 0.06f, len, u * 0.12f);
        Rect a = rect(box.x + u * 0.52f, box.y + u * 0.28f, u * 0.26f, u * 0.10f);
        Rect b = rect(box.x + u * 0.52f, box.y + u * 0.62f, u * 0.26f, u * 0.10f);
        ui_fill(shaft, corners_all(u * 0.05f), col);
        ui_fill_rot(a, corners_all(u * 0.05f), mc_radians(45.0f), col);
        ui_fill_rot(b, corners_all(u * 0.05f), mc_radians(-45.0f), col);
        break;
    }
    case ICON_HELMET: {
        Rect dome = rect(box.x + u * 0.16f, box.y + u * 0.22f, u * 0.68f, u * 0.46f);
        Rect brim = rect(box.x + u * 0.12f, box.y + u * 0.58f, u * 0.76f, u * 0.18f);
        Corners dc;
        dc.tl = u * 0.34f;
        dc.tr = u * 0.34f;
        dc.br = u * 0.10f;
        dc.bl = u * 0.10f;
        ui_fill(dome, dc, col);
        ui_fill(brim, corners_all(u * 0.08f), soft);
        break;
    }
    case ICON_CHESTPLATE: {
        Rect body = rect(box.x + u * 0.24f, box.y + u * 0.24f, u * 0.52f, u * 0.58f);
        Rect arm_l = rect(box.x + u * 0.10f, box.y + u * 0.26f, u * 0.18f, u * 0.34f);
        Rect arm_r = rect(box.x + u * 0.72f, box.y + u * 0.26f, u * 0.18f, u * 0.34f);
        Corners bc;
        bc.tl = u * 0.16f;
        bc.tr = u * 0.16f;
        bc.br = u * 0.08f;
        bc.bl = u * 0.08f;
        ui_fill(body, bc, col);
        ui_fill(arm_l, corners_all(u * 0.08f), soft);
        ui_fill(arm_r, corners_all(u * 0.08f), soft);
        break;
    }
    case ICON_LEGGINGS: {
        Rect waist = rect(box.x + u * 0.24f, box.y + u * 0.18f, u * 0.52f, u * 0.16f);
        Rect leg_l = rect(box.x + u * 0.24f, box.y + u * 0.30f, u * 0.20f, u * 0.52f);
        Rect leg_r = rect(box.x + u * 0.56f, box.y + u * 0.30f, u * 0.20f, u * 0.52f);
        Corners lc;
        lc.tl = u * 0.06f;
        lc.tr = u * 0.06f;
        lc.br = u * 0.10f;
        lc.bl = u * 0.10f;
        ui_fill(waist, corners_all(u * 0.08f), soft);
        ui_fill(leg_l, lc, col);
        ui_fill(leg_r, lc, col);
        break;
    }
    case ICON_BOOTS: {
        Rect shaft_l = rect(box.x + u * 0.22f, box.y + u * 0.22f, u * 0.20f, u * 0.40f);
        Rect foot_l = rect(box.x + u * 0.22f, box.y + u * 0.56f, u * 0.32f, u * 0.20f);
        Rect shaft_r = rect(box.x + u * 0.58f, box.y + u * 0.22f, u * 0.20f, u * 0.40f);
        Rect foot_r = rect(box.x + u * 0.46f, box.y + u * 0.56f, u * 0.32f, u * 0.20f);
        Corners sc;
        sc.tl = u * 0.06f;
        sc.tr = u * 0.06f;
        sc.br = u * 0.10f;
        sc.bl = u * 0.10f;
        ui_fill(shaft_l, sc, col);
        ui_fill(foot_l, corners_all(u * 0.08f), soft);
        ui_fill(shaft_r, sc, col);
        ui_fill(foot_r, corners_all(u * 0.08f), soft);
        break;
    }
    case ICON_PLUS: {
        Rect a = rect(rect_cx(box) - u * 0.30f, rect_cy(box) - u * 0.06f, u * 0.60f, u * 0.12f);
        Rect b = rect(rect_cx(box) - u * 0.06f, rect_cy(box) - u * 0.30f, u * 0.12f, u * 0.60f);
        ui_fill(a, corners_all(u * 0.05f), col);
        ui_fill(b, corners_all(u * 0.05f), col);
        break;
    }
    default:
        break;
    }
}

void draw_button(Btn *b, const char *label, BtnStyle style, IconKind icon, const TextStyle *st,
                 bool show_focus)
{
    float sc = b->scale;
    Rect base = b->r;
    float w = base.w * sc;
    float h = base.h * sc;
    Rect rr = rect(rect_cx(base) - w * 0.5f, rect_cy(base) - h * 0.5f, w, h);
    float rad = mc_lerp(h * 0.5f, h * 0.30f, mc_clamp01(b->morph));
    Corners c = corners_all(rad);
    Color bg = color_rgba(0.0f, 0.0f, 0.0f, 0.0f);
    Color fg = g_pal.primary;

    switch (style) {
    case BTN_FILLED:
        bg = g_pal.primary;
        fg = g_pal.on_primary;
        break;
    case BTN_TONAL:
        bg = g_pal.secondary_container;
        fg = g_pal.on_secondary_container;
        break;
    case BTN_OUTLINED:
        fg = g_pal.primary;
        break;
    case BTN_TEXT:
    default:
        fg = g_pal.primary;
        break;
    }

    if (!b->enabled) {
        bg = color_alpha(bg, bg.a * 0.38f);
        fg = color_alpha(fg, fg.a * 0.38f);
    }

    if (bg.a > 0.0f) {
        ui_fill(rr, c, bg);
    }
    if (style == BTN_OUTLINED) {
        ui_stroke(rr, c, 1.0f, color_alpha(g_pal.outline, b->enabled ? 1.0f : 0.38f));
    }
    if (b->layer > 0.0f) {
        ui_fill(rr, c, color_alpha(fg, b->layer));
    }

    {
        float icon_sz = 20.0f;
        float gap = icon != ICON_NONE ? 10.0f : 0.0f;
        float tw = ui_text_width(label, st);
        float content_w = (icon != ICON_NONE ? icon_sz : 0.0f) + gap + tw;
        float x0 = rect_cx(rr) - content_w * 0.5f;
        if (icon != ICON_NONE) {
            draw_icon(icon, rect(x0, rect_cy(rr) - icon_sz * 0.5f, icon_sz, icon_sz), fg);
        }
        ui_text(x0 + (icon != ICON_NONE ? icon_sz + gap : 0.0f), rect_cy(rr) - st->line * 0.5f,
                label, st, fg);
    }

    if (show_focus && b->focused && b->enabled) {
        ui_stroke(rect_inset(rr, -4.0f), corners_all(rad + 4.0f), 2.0f, g_pal.primary);
    }
}

void draw_switch(Rect track, float pos, float state_layer)
{
    float h = track.h;
    float cr = h * 0.5f;
    float p = mc_clamp01(pos);
    Color tc = color_mix(g_pal.surface_container_highest, g_pal.primary, p);
    Color th = color_mix(g_pal.outline, g_pal.on_primary, p);
    float tw = mc_lerp(16.0f, 24.0f, p);
    float cx = mc_lerp(track.x + 16.0f, rect_right(track) - 20.0f, p);
    float cy = rect_cy(track);

    ui_fill(track, corners_all(cr), tc);
    if (p < 0.999f) {
        ui_stroke(track, corners_all(cr), 1.0f, color_alpha(g_pal.outline, 1.0f - p));
    }
    if (state_layer > 0.0f) {
        ui_fill(rect(cx - 20.0f, cy - 20.0f, 40.0f, 40.0f), corners_all(20.0f),
                color_alpha(th, state_layer));
    }
    ui_fill(rect(cx - tw * 0.5f, cy - tw * 0.5f, tw, tw), corners_all(tw * 0.5f), th);
}

void draw_progress(Rect track, float phase, Color track_col, Color active_col)
{
    float h = track.h;
    float w = track.w;
    Corners c = corners_all(h * 0.5f);
    float t = phase - floorf(phase);
    float seg = w * 0.32f;
    float pos = mc_smooth(mc_clamp01(t * 1.5f - 0.25f));
    float pos2 = mc_smooth(mc_clamp01(t * 1.5f - 0.95f));

    ui_fill(track, c, track_col);
    /* M3 indeterminate linear: one indicator travels while a second trails it. */
    ui_fill(rect(track.x + (w - seg) * pos, track.y, seg, h), c, active_col);
    ui_fill(rect(track.x + (w - seg * 0.45f) * pos2, track.y, seg * 0.45f, h), c,
            color_alpha(active_col, active_col.a * 0.65f));
}
