/* Text field widget, appended to widgets.c by tools/append_tf.py (see history);
 * kept in its own file for clarity. */
#include "widgets.h"

#include "os.h"
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>

static int utf8_len_at(const char *s, int i)
{
    unsigned char c = (unsigned char)s[i];
    if ((c & 0xE0) == 0xC0) {
        return 2;
    }
    if ((c & 0xF0) == 0xE0) {
        return 3;
    }
    if ((c & 0xF8) == 0xF0) {
        return 4;
    }
    return 1;
}

static int codepoint_count(const char *s)
{
    int i = 0;
    int n = 0;
    while (s[i] != 0) {
        i += utf8_len_at(s, i);
        ++n;
    }
    return n;
}

void tf_init(TextField *f, int max_len, bool masked)
{
    memset(f, 0, sizeof(*f));
    f->max_len = max_len > 0 && max_len < (int)sizeof(f->text) ? max_len
                                                               : (int)sizeof(f->text) - 1;
    f->masked = masked;
}

static void tf_append(TextField *f, const char *bytes, int n)
{
    if (n <= 0) {
        return;
    }
    if (f->len + n >= f->max_len) {
        return;
    }
    memcpy(f->text + f->len, bytes, (size_t)n);
    f->len += n;
    f->text[f->len] = 0;
}

static void tf_backspace(TextField *f)
{
    int i = 0;
    int last = 0;
    if (f->len <= 0) {
        return;
    }
    while (i < f->len) {
        last = i;
        i += utf8_len_at(f->text, i);
    }
    f->len = last;
    f->text[f->len] = 0;
}

static void tf_paste(TextField *f)
{
    char clip[512];
    char clean[512];
    int i;
    int n = 0;

    os_get_clipboard_utf8(clip, sizeof(clip));
    for (i = 0; clip[i] != 0 && n < (int)sizeof(clean) - 1; ++i) {
        unsigned char c = (unsigned char)clip[i];
        if (c == '\r' || c == '\n' || c == '\t') {
            continue;
        }
        clean[n++] = (char)c;
    }
    clean[n] = 0;
    tf_append(f, clean, n);
}

bool tf_edit(TextField *f, Rect r, Input *in, float dt, bool enabled, bool *hover_any)
{
    bool inside = enabled && in->mouse_in && rect_contains(r, in->mx_dp, in->my_dp);
    bool changed = false;

    f->blink += dt;
    if (inside) {
        *hover_any = true;
    }
    if (in->pressed) {
        f->focused = enabled && inside;
    }
    if (!f->focused) {
        return false;
    }
    if (in->key_pressed[VK_BACK]) {
        tf_backspace(f);
        changed = true;
        f->blink = 0.0f;
    }
    if (in->keys[VK_CONTROL] && in->key_pressed['V']) {
        tf_paste(f);
        changed = true;
        f->blink = 0.0f;
    }
    if (in->chars_len > 0) {
        tf_append(f, in->chars, in->chars_len);
        changed = true;
        f->blink = 0.0f;
    }
    return changed;
}

void tf_draw(TextField *f, Rect r, const char *placeholder, const TextStyle *st)
{
    Corners c = corners_all(MC_SHAPE_M);
    float pad = 14.0f;
    float cy = rect_cy(r);
    char shown[160];
    Color fg = g_pal.on_surface;
    float text_w;
    Rect caret;

    ui_fill(r, c, g_pal.surface_container_high);
    if (f->focused) {
        ui_stroke(r, c, 2.0f, g_pal.primary);
    } else {
        ui_stroke(r, c, 1.0f, color_alpha(g_pal.outline, 0.6f));
    }

    if (f->masked) {
        int n = codepoint_count(f->text);
        int k;
        int o = 0;
        shown[0] = 0;
        for (k = 0; k < n && o + 3 < (int)sizeof(shown) - 1; ++k) {
            memcpy(shown + o, "\xE2\x80\xA2", 3); /* • */
            o += 3;
            shown[o] = 0;
        }
    } else {
        _snprintf(shown, sizeof(shown), "%s", f->text);
        shown[sizeof(shown) - 1] = 0;
    }

    if (shown[0] == 0) {
        ui_text(r.x + pad, cy - st->line * 0.5f, placeholder != NULL ? placeholder : "", st,
                color_alpha(g_pal.on_surface_variant, 0.7f));
    } else {
        ui_text(r.x + pad, cy - st->line * 0.5f, shown, st, fg);
    }

    text_w = ui_text_width(shown, st);
    caret = rect(r.x + pad + text_w + 1.0f, cy - 10.0f, 2.0f, 20.0f);
    if (f->focused && fmodf(f->blink, 1.0f) < 0.55f) {
        ui_fill(caret, corners_all(1.0f), g_pal.primary);
    }
}
