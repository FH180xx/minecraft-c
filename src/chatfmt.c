/*
 * chatfmt.c - flattens Minecraft text components (JSON and network NBT) into a
 * single "§"-coded string, and draws such a string with our UI text batch.
 *
 * Supported component fields: text, translate (shown as its key when the
 * fallback is missing), extra, color (16 names or #rrggbb), bold, italic,
 * underlined, strikethrough, obfuscated.
 */
#include "chatfmt.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "text.h"
#include "ui.h"

/* ------------------------------------------------------------------ output -- */

typedef struct {
    char *out;
    size_t cap;
    size_t len;
    char *click;
    size_t click_cap;
} Sink;

static void sink_add(Sink *s, const char *p, size_t n)
{
    if (s->len + n + 2 > s->cap) {
        if (s->cap < 4) {
            return;
        }
        n = s->cap - s->len - 2;
    }
    if (n == 0) {
        return;
    }
    memcpy(s->out + s->len, p, n);
    s->len += n;
    s->out[s->len] = 0;
}

static void sink_str(Sink *s, const char *p)
{
    if (p != NULL) {
        sink_add(s, p, strlen(p));
    }
}

static void sink_code(Sink *s, const char *codes)
{
    if (codes != NULL && codes[0] != 0) {
        char buf[32];
        buf[0] = (char)0xC2; /* UTF-8 for U+00A7 */
        buf[1] = (char)0xA7;
        _snprintf(buf + 2, sizeof(buf) - 2, "%s", codes);
        buf[sizeof(buf) - 1] = 0;
        sink_str(s, buf);
    }
}

static void sink_click(Sink *s, const char *url)
{
    if (s->click != NULL && s->click_cap > 1 && url != NULL && url[0] != 0) {
        _snprintf(s->click, s->click_cap, "%s", url);
        s->click[s->click_cap - 1] = 0;
    }
}

/* --------------------------------------------------------------- style ----- */

typedef struct {
    char color[32];      /* "c" 或 #rrggbb 字面量，空串表示未指定；定长避免每条消息泄漏 */
    bool bold;
    bool italic;
    bool underlined;
    bool strikethrough;
    bool obfuscated;
} Style;

static Style style_reset(void)
{
    Style s;
    memset(&s, 0, sizeof(s));
    return s;
}

static int legacy_color_index(const char *name)
{
    static const char *NAMES[] = {"black", "dark_blue", "dark_green", "dark_aqua",
                                  "dark_red", "dark_purple", "gold", "gray",
                                  "dark_gray", "blue", "green", "aqua",
                                  "red", "light_purple", "yellow", "white"};
    int i;
    for (i = 0; i < 16; ++i) {
        if (name != NULL && strcmp(name, NAMES[i]) == 0) {
            return i;
        }
    }
    return -1;
}

static void emit_style(Sink *s, const Style *st)
{
    char codes[16];
    size_t n = 0;
    int idx = legacy_color_index(st->color);
    if (idx >= 0) {
        codes[n++] = "0123456789abcdef"[idx];
    }
    if (st->bold) {
        codes[n++] = 'l';
    }
    if (st->italic) {
        codes[n++] = 'o';
    }
    if (st->underlined) {
        codes[n++] = 'n';
    }
    if (st->strikethrough) {
        codes[n++] = 'm';
    }
    if (st->obfuscated) {
        codes[n++] = 'k';
    }
    codes[n] = 0;
    if (n > 0) {
        sink_code(s, codes);
    }
}

/* ---------------------------------------------------------------- JSON ------ */

typedef struct {
    const char *p;
    const char *end;
} JP;

static void jp_ws(JP *j)
{
    while (j->p < j->end && (unsigned char)*j->p <= ' ') {
        j->p++;
    }
}

static bool jp_str(JP *j, char *out, size_t cap)
{
    size_t n = 0;
    jp_ws(j);
    if (j->p >= j->end || *j->p != '"') {
        return false;
    }
    j->p++;
    while (j->p < j->end && *j->p != '"') {
        unsigned char ch = (unsigned char)*j->p++;
        if (ch == '\\' && j->p < j->end) {
            char esc = *j->p++;
            switch (esc) {
            case 'n': ch = '\n'; break;
            case 't': ch = '\t'; break;
            case 'r': ch = '\r'; break;
            case 'u': {
                unsigned v = 0;
                int k;
                for (k = 0; k < 4 && j->p < j->end; ++k) {
                    char h = *j->p++;
                    v <<= 4;
                    if (h >= '0' && h <= '9') {
                        v |= (unsigned)(h - '0');
                    } else if (h >= 'a' && h <= 'f') {
                        v |= (unsigned)(h - 'a' + 10);
                    } else if (h >= 'A' && h <= 'F') {
                        v |= (unsigned)(h - 'A' + 10);
                    }
                }
                /* BMP only: encode as UTF-8 */
                if (v < 0x80) {
                    ch = (unsigned char)v;
                } else if (v < 0x800) {
                    if (n + 2 < cap) {
                        out[n++] = (char)(0xC0 | (v >> 6));
                        out[n++] = (char)(0x80 | (v & 0x3F));
                    }
                    continue;
                } else {
                    if (n + 3 < cap) {
                        out[n++] = (char)(0xE0 | (v >> 12));
                        out[n++] = (char)(0x80 | ((v >> 6) & 0x3F));
                        out[n++] = (char)(0x80 | (v & 0x3F));
                    }
                    continue;
                }
                break;
            }
            default: ch = (unsigned char)esc; break;
            }
        }
        if (n + 1 < cap) {
            out[n++] = (char)ch;
        }
    }
    out[n < cap ? n : cap - 1] = 0;
    if (j->p < j->end && *j->p == '"') {
        j->p++;
    }
    return true;
}

static void component_json(JP *j, Style parent, Sink *out, int depth);

static bool jp_bool_field(JP *j, bool *v)
{
    jp_ws(j);
    if (j->end - j->p >= 4 && strncmp(j->p, "true", 4) == 0) {
        j->p += 4;
        *v = true;
        return true;
    }
    if (j->end - j->p >= 5 && strncmp(j->p, "false", 5) == 0) {
        j->p += 5;
        *v = false;
        return true;
    }
    return false;
}

static void skip_value(JP *j)
{
    int depth = 0;
    jp_ws(j);
    if (j->p >= j->end) {
        return;
    }
    if (*j->p == '"') {
        char tmp[64];
        jp_str(j, tmp, sizeof(tmp));
        return;
    }
    if (*j->p == '{' || *j->p == '[') {
        char open = *j->p;
        char close = open == '{' ? '}' : ']';
        while (j->p < j->end) {
            char ch = *j->p++;
            if (ch == '"') {
                j->p--; /* let jp_str consume it */
                {
                    char tmp[64];
                    jp_str(j, tmp, sizeof(tmp));
                }
                continue;
            }
            if (ch == open) {
                depth++;
            } else if (ch == close) {
                depth--;
                if (depth == 0) {
                    return;
                }
            }
        }
        return;
    }
    while (j->p < j->end && *j->p != ',' && *j->p != '}' && *j->p != ']') {
        j->p++;
    }
}

static void json_click_event(JP *j, Sink *out)
{
    char key[32];
    jp_ws(j);
    if (j->p >= j->end || *j->p != '{') {
        skip_value(j);
        return;
    }
    j->p++;
    while (j->p < j->end) {
        jp_ws(j);
        if (*j->p == '}') {
            j->p++;
            return;
        }
        if (*j->p == ',') {
            j->p++;
            continue;
        }
        if (!jp_str(j, key, sizeof(key))) {
            return;
        }
        jp_ws(j);
        if (j->p < j->end && *j->p == ':') {
            j->p++;
        }
        if (strcmp(key, "url") == 0 || strcmp(key, "value") == 0) {
            char url[256];
            if (jp_str(j, url, sizeof(url))) {
                sink_click(out, url);
            } else {
                skip_value(j);
            }
        } else {
            skip_value(j);
        }
    }
}

/* object: read key/value pairs, applying style fields before the content */
static void component_json_object(JP *j, Style st, Sink *out, int depth)
{
    char key[32];
    jp_ws(j);
    if (j->p >= j->end || *j->p != '{') {
        return;
    }
    j->p++;
    while (j->p < j->end) {
        jp_ws(j);
        if (*j->p == '}') {
            j->p++;
            return;
        }
        if (*j->p == ',') {
            j->p++;
            continue;
        }
        if (!jp_str(j, key, sizeof(key))) {
            return;
        }
        jp_ws(j);
        if (j->p < j->end && *j->p == ':') {
            j->p++;
        }
        if (strcmp(key, "click_event") == 0 || strcmp(key, "clickEvent") == 0) {
            json_click_event(j, out);
        } else if (strcmp(key, "color") == 0) {
            char c[32];
            if (jp_str(j, c, sizeof(c))) {
                _snprintf(st.color, sizeof(st.color), "%s", c);
                st.color[sizeof(st.color) - 1] = 0;
            } else {
                skip_value(j);
            }
        } else if (strcmp(key, "bold") == 0) {
            if (!jp_bool_field(j, &st.bold)) {
                skip_value(j);
            }
        } else if (strcmp(key, "italic") == 0) {
            if (!jp_bool_field(j, &st.italic)) {
                skip_value(j);
            }
        } else if (strcmp(key, "underlined") == 0) {
            if (!jp_bool_field(j, &st.underlined)) {
                skip_value(j);
            }
        } else if (strcmp(key, "strikethrough") == 0) {
            if (!jp_bool_field(j, &st.strikethrough)) {
                skip_value(j);
            }
        } else if (strcmp(key, "obfuscated") == 0) {
            if (!jp_bool_field(j, &st.obfuscated)) {
                skip_value(j);
            }
        } else if (strcmp(key, "text") == 0) {
            char text[1024];
            if (jp_str(j, text, sizeof(text))) {
                Style s2 = st;
                if (depth < 8) {
                    emit_style(out, &s2);
                    sink_str(out, text);
                    sink_code(out, "r");
                }
            } else {
                skip_value(j);
            }
        } else if (strcmp(key, "translate") == 0) {
            char text[256];
            if (jp_str(j, text, sizeof(text))) {
                emit_style(out, &st);
                sink_str(out, text);
                sink_code(out, "r");
            } else {
                skip_value(j);
            }
        } else if (strcmp(key, "extra") == 0 || strcmp(key, "with") == 0) {
            component_json(j, st, out, depth + 1);
        } else {
            skip_value(j);
        }
    }
}

static void component_json(JP *j, Style parent, Sink *out, int depth)
{
    jp_ws(j);
    if (j->p >= j->end) {
        return;
    }
    if (depth > 12) {
        skip_value(j);
        return;
    }
    if (*j->p == '"') {
        char text[1024];
        if (jp_str(j, text, sizeof(text))) {
            emit_style(out, &parent);
            sink_str(out, text);
            sink_code(out, "r");
        }
        return;
    }
    if (*j->p == '[') {
        j->p++;
        while (j->p < j->end) {
            jp_ws(j);
            if (*j->p == ']') {
                j->p++;
                return;
            }
            if (*j->p == ',') {
                j->p++;
                continue;
            }
            component_json(j, parent, out, depth + 1);
        }
        return;
    }
    if (*j->p == '{') {
        component_json_object(j, parent, out, depth);
        return;
    }
    skip_value(j);
}

/* ----------------------------------------------------------------- NBT ------ */

typedef struct {
    const unsigned char *p;
    const unsigned char *end;
    bool bad;
} NB;

static unsigned nbt_u16(NB *b)
{
    unsigned v;
    if (b->end - b->p < 2) {
        b->bad = true;
        return 0;
    }
    v = (unsigned)((b->p[0] << 8) | b->p[1]);
    b->p += 2;
    return v;
}

static int nbt_i32(NB *b)
{
    int v;
    if (b->end - b->p < 4) {
        b->bad = true;
        return 0;
    }
    v = (int)((unsigned)b->p[0] << 24 | (unsigned)b->p[1] << 16 | (unsigned)b->p[2] << 8 |
              (unsigned)b->p[3]);
    b->p += 4;
    return v;
}

static void nbt_skip_named_payload(NB *b, int type);

static void nbt_string(NB *b, char *out, size_t cap)
{
    unsigned n = nbt_u16(b);
    size_t k;
    if (b->bad) {
        return;
    }
    if ((size_t)(b->end - b->p) < n) {
        b->bad = true;
        return;
    }
    k = n < cap - 1 ? n : cap - 1;
    memcpy(out, b->p, k);
    out[k] = 0;
    b->p += n;
}

static void nbt_payload(NB *b, int type, Sink *out, Style st, int depth);

static void nbt_click_event(NB *b, Sink *out)
{
    char key[64];
    while (!b->bad && b->p < b->end) {
        int tag = (int)*b->p++;
        if (tag == 0) {
            return;
        }
        nbt_string(b, key, sizeof(key));
        if (b->bad) {
            return;
        }
        if ((strcmp(key, "url") == 0 || strcmp(key, "value") == 0) && tag == 8) {
            char url[256];
            nbt_string(b, url, sizeof(url));
            sink_click(out, url);
        } else {
            nbt_skip_named_payload(b, tag);
        }
    }
}

static void nbt_compound(NB *b, Sink *out, Style st, int depth, bool root)
{
    while (!b->bad && b->p < b->end) {
        int tag = root ? (int)*b->p : (int)*b->p;
        char key[64];
        Style s2 = st;
        if (!root) {
            /* inside a compound every entry is: type byte, name, payload */
            tag = (int)*b->p++;
        } else {
            tag = (int)*b->p++;
        }
        if (tag == 0) {
            return; /* TAG_End */
        }
        nbt_string(b, key, sizeof(key));
        if (b->bad) {
            return;
        }
        if ((strcmp(key, "click_event") == 0 || strcmp(key, "clickEvent") == 0) && tag == 10) {
            nbt_click_event(b, out);
            continue;
        }
        if (strcmp(key, "color") == 0 && (tag == 8 || tag == 10)) {
            char c[32];
            nbt_string(b, c, sizeof(c));
            _snprintf(s2.color, sizeof(s2.color), "%s", c);
            s2.color[sizeof(s2.color) - 1] = 0;
            continue;
        }
        if (strcmp(key, "bold") == 0 && tag == 1) {
            s2.bold = b->p < b->end && *b->p++ != 0;
            continue;
        }
        if (strcmp(key, "italic") == 0 && tag == 1) {
            s2.italic = b->p < b->end && *b->p++ != 0;
            continue;
        }
        if (strcmp(key, "underlined") == 0 && tag == 1) {
            s2.underlined = b->p < b->end && *b->p++ != 0;
            continue;
        }
        if (strcmp(key, "strikethrough") == 0 && tag == 1) {
            s2.strikethrough = b->p < b->end && *b->p++ != 0;
            continue;
        }
        if (strcmp(key, "obfuscated") == 0 && tag == 1) {
            s2.obfuscated = b->p < b->end && *b->p++ != 0;
            continue;
        }
        if (strcmp(key, "text") == 0 && tag == 8) {
            char text[1024];
            nbt_string(b, text, sizeof(text));
            emit_style(out, &s2);
            sink_str(out, text);
            sink_code(out, "r");
            continue;
        }
        if (strcmp(key, "translate") == 0 && tag == 8) {
            char text[256];
            nbt_string(b, text, sizeof(text));
            emit_style(out, &s2);
            sink_str(out, text);
            sink_code(out, "r");
            continue;
        }
        if ((strcmp(key, "extra") == 0 || strcmp(key, "with") == 0) && tag == 9) {
            int elem;
            int count;
            int k;
            if (b->p >= b->end) {
                b->bad = true;
                return;
            }
            elem = (int)*b->p++;
            count = nbt_i32(b);
            if (count < 0 || b->bad || (size_t)count > (size_t)(b->end - b->p)) {
                b->bad = true;
                return;
            }
            for (k = 0; k < count && !b->bad; ++k) {
                nbt_payload(b, elem, out, s2, depth + 1);
            }
            continue;
        }
        nbt_skip_named_payload(b, tag);
    }
}

static void nbt_skip_named_payload(NB *b, int type)
{
    switch (type) {
    case 1:
        b->p += 1;
        break;
    case 2:
        b->p += 2;
        break;
    case 3:
    case 5:
        b->p += 4;
        break;
    case 4:
    case 6:
        b->p += 8;
        break;
    case 7: {
        int n = nbt_i32(b);
        if (n < 0) {
            b->bad = true;
            return;
        }
        b->p += n;
        break;
    }
    case 8: {
        char tmp[8];
        nbt_string(b, tmp, sizeof(tmp));
        break;
    }
    case 9: {
        int elem;
        int count;
        int k;
        if (b->p >= b->end) {
            b->bad = true;
            return;
        }
        elem = (int)*b->p++;
        count = nbt_i32(b);
        /* 每个元素至少占 1 字节，长度超过剩余字节即为伪造数据 */
        if (count < 0 || b->bad || (size_t)count > (size_t)(b->end - b->p)) {
            b->bad = true;
            return;
        }
        for (k = 0; k < count && !b->bad; ++k) {
            nbt_skip_named_payload(b, elem);
        }
        break;
    }
    case 10:
        while (!b->bad && b->p < b->end) {
            int tag = (int)*b->p++;
            char tmp[8];
            if (tag == 0) {
                return;
            }
            nbt_string(b, tmp, sizeof(tmp));
            nbt_skip_named_payload(b, tag);
        }
        break;
    case 11: {
        int n = nbt_i32(b);
        if (n < 0) {
            b->bad = true;
            return;
        }
        b->p += (size_t)n * 4;
        break;
    }
    case 12: {
        int n = nbt_i32(b);
        if (n < 0) {
            b->bad = true;
            return;
        }
        b->p += (size_t)n * 8;
        break;
    }
    default:
        b->bad = true;
        break;
    }
    if (b->p > b->end) {
        b->bad = true;
        b->p = b->end;
    }
}

static void nbt_payload(NB *b, int type, Sink *out, Style st, int depth)
{
    if (depth > 16) {
        /* 深层嵌套的伪造 NBT 会撑爆调用栈 */
        b->bad = true;
        return;
    }
    if (type == 8) {
        char text[1024];
        nbt_string(b, text, sizeof(text));
        emit_style(out, &st);
        sink_str(out, text);
        sink_code(out, "r");
        return;
    }
    if (type == 10) {
        nbt_compound(b, out, st, depth, false);
        return;
    }
    if (type == 9) {
        int elem;
        int count;
        int k;
        if (b->p >= b->end) {
            b->bad = true;
            return;
        }
        elem = (int)*b->p++;
        count = nbt_i32(b);
        if (count < 0 || b->bad || (size_t)count > (size_t)(b->end - b->p)) {
            b->bad = true;
            return;
        }
        for (k = 0; k < count && !b->bad; ++k) {
            nbt_payload(b, elem, out, st, depth + 1);
        }
        return;
    }
    nbt_skip_named_payload(b, type);
}

void chat_component_nbt_ex(const unsigned char *data, size_t len, char *out, size_t cap,
                           char *click, size_t click_cap)
{
    NB b;
    Sink sink;
    Style st = style_reset();
    if (out == NULL || cap < 8) {
        return;
    }
    out[0] = 0;
    if (click != NULL && click_cap > 0) {
        click[0] = 0;
    }
    if (data == NULL || len == 0) {
        return;
    }
    b.p = data;
    b.end = data + len;
    b.bad = false;
    sink.out = out;
    sink.cap = cap;
    sink.len = 0;
    sink.click = click;
    sink.click_cap = click_cap;
    /* Network NBT is a raw tag: consume the root TAG id first. */
    if (b.p < b.end) {
        int root = (int)*b.p++;
        if (root == 8) {
            char text[1024];
            nbt_string(&b, text, sizeof(text));
            sink_str(&sink, text);
        } else if (root == 10) {
            nbt_compound(&b, &sink, st, 0, false);
        } else if (root == 9 && b.p < b.end) {
            int elem = (int)*b.p++;
            int count = nbt_i32(&b);
            int k;
            if (count < 0 || b.bad || (size_t)count > (size_t)(b.end - b.p)) {
                b.bad = true;
            }
            for (k = 0; k < count && !b.bad; ++k) {
                nbt_payload(&b, elem, &sink, st, 1);
            }
        }
    }
    out[sink.len] = 0;
}

void chat_component_nbt(const unsigned char *data, size_t len, char *out, size_t cap)
{
    chat_component_nbt_ex(data, len, out, cap, NULL, 0);
}

/* ---------------------------------------------------------------- drawing --- */

/* the 16 legacy chat colours */
static Color palette_color(int idx)
{
    static const unsigned RGB[16] = {
        0x000000u, 0x0000AAu, 0x00AA00u, 0x00AAAAu, 0xAA0000u, 0xAA00AAu, 0xFFAA00u,
        0xAAAAAAu, 0x555555u, 0x5555FFu, 0x55FF55u, 0x55FFFFu, 0xFF5555u, 0xFF55FFu,
        0xFFFF55u, 0xFFFFFFu};
    unsigned v;
    if (idx < 0 || idx > 15) {
        idx = 15;
    }
    v = RGB[idx];
    return color_rgba((float)((v >> 16) & 0xFF) / 255.0f, (float)((v >> 8) & 0xFF) / 255.0f,
                      (float)(v & 0xFF) / 255.0f, 1.0f);
}

static float run_width(const char *run, const TextStyle *st)
{
    return ui_text_width(run, st);
}

float chat_draw_line(float x, float y, const char *fmt, float alpha)
{
    const char *p = fmt;
    char run[512];
    size_t n = 0;
    Color color = palette_color(15);
    bool bold = false;
    bool underline = false;
    bool strike = false;
    bool obf = false;
    float cx = x;
    const TextStyle *style = type_style(TS_BODY_SMALL, false);
    float line_h = style->size > 0.0f ? style->size : 14.0f;

    while (p != NULL && *p != 0) {
        if ((unsigned char)p[0] == 0xC2 && (unsigned char)p[1] == 0xA7 && p[2] != 0) {
            char code = (char)tolower((unsigned char)p[2]);
            p += 3;
            if (n > 0) {
                run[n] = 0;
                ui_text(cx, y, run, style, color_alpha(color, alpha));
                cx += run_width(run, style);
                n = 0;
            }
            if (code >= '0' && code <= '9') {
                color = palette_color(code - '0');
                bold = underline = strike = obf = false;
            } else if (code >= 'a' && code <= 'f') {
                color = palette_color(10 + (code - 'a'));
                bold = underline = strike = obf = false;
            } else if (code == 'l') {
                bold = true;
            } else if (code == 'n') {
                underline = true;
            } else if (code == 'm') {
                strike = true;
            } else if (code == 'k') {
                obf = true;
            } else if (code == 'r') {
                color = palette_color(15);
                bold = underline = strike = obf = false;
            }
            continue;
        }
        if (n + 1 < sizeof(run)) {
            run[n++] = *p;
        }
        p++;
        if (obf) {
            /* §k: each glyph is drawn as a random symbol that changes over time */
            run[n - 1] = (char)('!' + (rand() % 90));
        }
    }
    if (n > 0) {
        run[n] = 0;
        ui_text(cx, y, run, style, color_alpha(color, alpha));
        if (underline) {
            Rect r = rect(cx, y + line_h + 1.0f, run_width(run, style), 1.0f);
            ui_fill(r, corners_all(0.0f), color_alpha(color, alpha * 0.8f));
        }
        if (strike) {
            Rect r = rect(cx, y + line_h * 0.55f, run_width(run, style), 1.0f);
            ui_fill(r, corners_all(0.0f), color_alpha(color, alpha * 0.8f));
        }
        if (bold) {
            ui_text(cx + 1.0f, y, run, style, color_alpha(color, alpha));
        }
        cx += run_width(run, style);
    }
    return cx - x;
}

void chat_strip_codes(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    const char *p = in;
    if (out == NULL || cap == 0) {
        return;
    }
    while (p != NULL && *p != 0) {
        if ((unsigned char)p[0] == 0xC2 && (unsigned char)p[1] == 0xA7 && p[2] != 0) {
            p += 3;
            continue;
        }
        if (n + 1 < cap) {
            out[n++] = *p;
        }
        p++;
    }
    out[n] = 0;
}
