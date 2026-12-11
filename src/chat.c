/*
 * chat.c - chat log, fade-out and the input line. Everything is drawn with the
 * rounded-rect UI batch; the section codes are handled by chatfmt.c.
 */
#include "chat.h"

#include <stdio.h>
#include <string.h>
#include <windows.h>

#include "chatfmt.h"
#include "m3.h"

#define CHAT_HOLD 8.0 /* seconds a line stays fully visible */
#define CHAT_FADE 4.0 /* then it fades out over this many seconds */
#define CHAT_SHOW 10  /* lines shown while the box is closed */

static ChatState g_chat;
static volatile LONG g_lock = 0;

static double chat_now(void)
{
    return (double)GetTickCount() / 1000.0;
}

static void chat_lock(void)
{
    while (InterlockedCompareExchange(&g_lock, 1, 0) != 0) {
        Sleep(0);
    }
}

static void chat_unlock(void)
{
    InterlockedExchange(&g_lock, 0);
}

ChatState *chat_global(void)
{
    static bool init = false;
    if (!init) {
        init = true;
        memset(&g_chat, 0, sizeof(g_chat));
    }
    return &g_chat;
}

static ChatLine *chat_at(ChatState *c, int i)
{
    return &c->line[(c->head + i) % CHAT_LINES];
}

static void chat_find_link(const char *text, char *out, int cap)
{
    const char *p;
    int n = 0;
    if (out == NULL || cap <= 1) {
        return;
    }
    out[0] = 0;
    if (text == NULL) {
        return;
    }
    p = strstr(text, "http://");
    if (p == NULL) {
        p = strstr(text, "https://");
    }
    if (p == NULL) {
        return;
    }
    while (*p != 0) {
        unsigned char c = (unsigned char)*p;
        if (c <= ' ' || c == 127) {
            break;
        }
        if (c == 0xC2 && (unsigned char)p[1] == 0xA7) {
            break;
        }
        if (n + 1 < cap) {
            out[n++] = *p;
        }
        p++;
    }
    while (n > 0 && (out[n - 1] == '.' || out[n - 1] == ',' || out[n - 1] == ')' ||
                     out[n - 1] == ']' || out[n - 1] == ';')) {
        n--;
    }
    out[n] = 0;
}

static void chat_push(ChatState *c, const char *fmt_text)
{
    ChatLine *l;
    if (fmt_text == NULL || fmt_text[0] == 0) {
        return;
    }
    if (c->count < CHAT_LINES) {
        l = chat_at(c, c->count);
        c->count++;
    } else {
        l = chat_at(c, 0);
        c->head = (c->head + 1) % CHAT_LINES;
    }
    _snprintf(l->text, sizeof(l->text), "%s", fmt_text);
    l->text[sizeof(l->text) - 1] = 0;
    chat_find_link(l->text, l->link, sizeof(l->link));
    l->stamp = chat_now();
}

void chat_push_link(ChatState *c, const char *fmt_text, const char *click)
{
    chat_push(c, fmt_text);
    if (click != NULL && click[0] != 0 && c->count > 0) {
        ChatLine *l = chat_at(c, c->count - 1);
        _snprintf(l->link, sizeof(l->link), "%s", click);
        l->link[sizeof(l->link) - 1] = 0;
    }
}

void push_chat_line(const char *fmt_text)
{
    chat_lock();
    chat_push(chat_global(), fmt_text);
    chat_unlock();
}

bool chat_key(ChatState *c, unsigned key, char ch, char *sent, int sent_cap)
{
    (void)ch; /* WM_CHAR text is appended by chat_type() */
    if (!c->open) {
        /* key is a Win32 virtual-key code. VK_F5 is 0x74, which is also ASCII
         * 't'; chat must only match uppercase VK 'T' (0x54), never lowercase. */
        if (key == 'T' || key == VK_RETURN) {
            c->open = true;
            c->composing = true;
            c->input_len = 0;
            c->input[0] = 0;
            return true;
        }
        return false;
    }
    if (key == VK_ESCAPE) {
        if (c->composing) {
            /* first Escape only leaves the text field; the chat panel stays */
            c->composing = false;
            c->input_len = 0;
            c->input[0] = 0;
        } else {
            c->open = false;
        }
        return true;
    }
    if (key == VK_RETURN) {
        if (c->composing) {
            if (c->input_len > 0 && sent != NULL && sent_cap > 1) {
                _snprintf(sent, (size_t)sent_cap, "%s", c->input);
                sent[sent_cap - 1] = 0;
            }
            c->open = false;
            c->composing = false;
            c->input_len = 0;
            c->input[0] = 0;
        } else {
            c->composing = true;
        }
        return true;
    }
    if (!c->composing) {
        if (key == 'T') {
            c->composing = true;
        }
        return true;
    }
    if (key == VK_BACK) {
        if (c->input_len > 0) {
            int i = c->input_len - 1;
            while (i > 0 && ((unsigned char)c->input[i] & 0xC0) == 0x80) {
                i--;
            }
            c->input_len = i;
            c->input[i] = 0;
        }
        return true;
    }
    /* Every other key is consumed. Printable text arrives through WM_CHAR and
     * chat_type(), so WASD can never leak into the game while composing. */
    return true;
}

void chat_type(ChatState *c, const char *utf8)
{
    size_t n;
    if (!c->open || !c->composing || utf8 == NULL) {
        return;
    }
    n = strlen(utf8);
    if (c->input_len + (int)n + 1 >= CHAT_INPUT) {
        return;
    }
    memcpy(c->input + c->input_len, utf8, n);
    c->input_len += (int)n;
    c->input[c->input_len] = 0;
}

bool chat_line_link_at(ChatState *c, float mx, float my, char *out, int cap)
{
    float x = 16.0f;
    float line_h = 20.0f;
    float bottom = ui_h() - 78.0f;
    int max_lines = c->open ? 12 : 6;
    int shown = c->count < max_lines ? c->count : max_lines;
    int first = c->count - shown;
    float y = bottom - line_h * (float)shown;
    int i;
    if (c == NULL || out == NULL || cap <= 0 || shown <= 0) {
        return false;
    }
    if (mx < x - 10.0f || my < y || my > bottom + line_h) {
        return false;
    }
    i = (int)((my - y) / line_h);
    if (i < 0 || i >= shown) {
        return false;
    }
    {
        ChatLine *l = chat_at(c, first + i);
        if (l->link[0] == 0) {
            return false;
        }
        _snprintf(out, (size_t)cap, "%s", l->link);
        out[cap - 1] = 0;
        return true;
    }
}

Rect chat_input_rect(float W, float H)
{
    float line_h = 20.0f;
    float pad = 10.0f;
    float x = 16.0f;
    float bottom = ui_h() - 78.0f;
    (void)W;
    (void)H;
    return rect(x - pad, bottom + 2.0f, ui_w() * 0.52f, line_h + pad * 0.4f);
}

void chat_draw(ChatState *c, float W, float H)
{
    const TextStyle *st = type_style(TS_BODY_SMALL, false);
    float line_h = 20.0f;
    float pad = 10.0f;
    float x = 16.0f;
    float bottom = ui_h() - 78.0f; /* dp units: sit above the hotbar */
    int max_lines = c->open ? 12 : 6;
    int shown;
    int first;
    int i;
    float y;
    double now = chat_now();

    if (c->count <= 0 && !c->open) {
        return;
    }
    shown = c->count < max_lines ? c->count : max_lines;
    first = c->count - shown;
    y = bottom - line_h * (float)shown;

    if (c->open) {
        Rect box = rect(x - pad, y - pad * 0.6f, ui_w() * 0.52f,
                        line_h * (float)shown + pad * 1.2f + line_h);
        ui_fill(box, corners_all(14.0f), color_rgba(0.05f, 0.06f, 0.05f, 0.74f));
    }

    for (i = 0; i < shown; ++i) {
        ChatLine *l = chat_at(c, first + i);
        double age = now - l->stamp;
        float alpha = 1.0f;
        if (!c->open) {
            if (age > CHAT_HOLD + CHAT_FADE) {
                continue;
            }
            if (age > CHAT_HOLD) {
                alpha = (float)(1.0 - (age - CHAT_HOLD) / CHAT_FADE);
            }
        }
        {
            char plain[CHAT_TEXT];
            chat_strip_codes(l->text, plain, sizeof(plain));
            ui_text(x + 1.0f, y + 1.0f, plain, st, color_rgba(0.0f, 0.0f, 0.0f, 0.65f * alpha));
        }
        {
            float w = chat_draw_line(x, y, l->text, alpha);
            if (l->link[0] != 0) {
                ui_fill(rect(x, y + line_h - 2.0f, w, 1.0f), corners_all(0.0f),
                        color_rgba(0.55f, 0.75f, 1.0f, alpha));
            }
        }
        y += line_h;
    }

    if (c->open) {
        Rect in = chat_input_rect(W, H);
        ui_fill(in, corners_all(14.0f),
                c->composing ? color_rgba(0.10f, 0.13f, 0.10f, 0.94f)
                             : color_rgba(0.07f, 0.08f, 0.07f, 0.82f));
        ui_text(x, in.y + 5.0f, c->input, st,
                color_rgba(0.95f, 0.98f, 0.9f, c->composing ? 1.0f : 0.7f));
        if (c->composing && ((int)(now * 2.0)) % 2 == 0) {
            float w = ui_text_width(c->input, st);
            Rect caret = rect(x + w + 2.0f, in.y + 6.0f, 2.0f, line_h - 6.0f);
            ui_fill(caret, corners_all(1.0f), color_rgba(0.95f, 0.98f, 0.9f, 0.9f));
        }
    }
}
