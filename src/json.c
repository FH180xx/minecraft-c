#include "json.h"

#include <stdlib.h>
#include <string.h>

/* Returns a pointer just past `"key"` + ':' or NULL. */
static const char *find_value(const char *json, const char *key)
{
    char pattern[128];
    const char *p;
    size_t n;

    if (json == NULL || key == NULL) {
        return NULL;
    }
    n = strlen(key);
    if (n + 3 >= sizeof(pattern)) {
        return NULL;
    }
    pattern[0] = '"';
    memcpy(pattern + 1, key, n);
    pattern[n + 1] = '"';
    pattern[n + 2] = 0;

    p = strstr(json, pattern);
    if (p == NULL) {
        return NULL;
    }
    p += n + 2;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        ++p;
    }
    if (*p != ':') {
        return NULL;
    }
    ++p;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        ++p;
    }
    return p;
}

static int put_utf8(unsigned cp, char *out)
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
}

bool json_string(const char *json, const char *key, char *out, size_t cap)
{
    const char *p = find_value(json, key);
    size_t o = 0;

    if (out == NULL || cap == 0) {
        return false;
    }
    out[0] = 0;
    if (p == NULL || *p != '"') {
        return false;
    }
    ++p;
    while (*p != 0 && *p != '"' && o + 4 < cap) {
        if (*p == '\\') {
            ++p;
            switch (*p) {
            case 'n':
                out[o++] = '\n';
                ++p;
                break;
            case 'r':
                out[o++] = '\r';
                ++p;
                break;
            case 't':
                out[o++] = '\t';
                ++p;
                break;
            case 'b':
                out[o++] = '\b';
                ++p;
                break;
            case 'f':
                out[o++] = '\f';
                ++p;
                break;
            case 'u': {
                unsigned cp = 0;
                int i;
                ++p;
                for (i = 0; i < 4 && *p != 0; ++i, ++p) {
                    char c = *p;
                    cp <<= 4;
                    if (c >= '0' && c <= '9') {
                        cp |= (unsigned)(c - '0');
                    } else if (c >= 'a' && c <= 'f') {
                        cp |= (unsigned)(c - 'a' + 10);
                    } else if (c >= 'A' && c <= 'F') {
                        cp |= (unsigned)(c - 'A' + 10);
                    }
                }
                o += (size_t)put_utf8(cp, out + o);
                break;
            }
            default:
                if (*p != 0) {
                    out[o++] = *p++;
                }
                break;
            }
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = 0;
    return *p == '"';
}

bool json_number(const char *json, const char *key, double *out)
{
    const char *p = find_value(json, key);
    char *end = NULL;
    double v;

    if (p == NULL) {
        return false;
    }
    v = strtod(p, &end);
    if (end == p) {
        return false;
    }
    if (out != NULL) {
        *out = v;
    }
    return true;
}
