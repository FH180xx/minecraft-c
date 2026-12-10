#include "svgpath.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The icons are drawn in a 24x24 design box. */

#define SVG_MAX_EDGES 4096
#define SVG_SUBROWS 8

typedef struct {
    float x0, y0, x1, y1;
} SvgEdge;

typedef struct {
    SvgEdge edges[SVG_MAX_EDGES];
    int count;
    bool overflow;
} SvgEdges;

typedef struct {
    const char *p;
} SvgLex;

static void svg_skip_sep(SvgLex *lx)
{
    while (*lx->p == ' ' || *lx->p == '\t' || *lx->p == '\r' || *lx->p == '\n' ||
           *lx->p == ',') {
        lx->p++;
    }
}

static bool svg_read_num(SvgLex *lx, float *out)
{
    char *end = NULL;
    float v;
    svg_skip_sep(lx);
    if (*lx->p == 0) {
        return false;
    }
    v = strtof(lx->p, &end);
    if (end == lx->p) {
        return false;
    }
    *out = v;
    lx->p = end;
    return true;
}

static void svg_add_edge(SvgEdges *e, float x0, float y0, float x1, float y1)
{
    if (e->overflow) {
        return;
    }
    if (fabsf(x0 - x1) < 1e-6f && fabsf(y0 - y1) < 1e-6f) {
        return;
    }
    if (e->count >= SVG_MAX_EDGES) {
        e->overflow = true;
        return;
    }
    e->edges[e->count].x0 = x0;
    e->edges[e->count].y0 = y0;
    e->edges[e->count].x1 = x1;
    e->edges[e->count].y1 = y1;
    e->count++;
}

static void svg_line(SvgEdges *e, float *cx, float *cy, float x, float y)
{
    svg_add_edge(e, *cx, *cy, x, y);
    *cx = x;
    *cy = y;
}

static void svg_cubic(SvgEdges *e, float *cx, float *cy, float x1, float y1, float x2,
                      float y2, float x3, float y3)
{
    float start_x = *cx;
    float start_y = *cy;
    float len = fabsf(x1 - start_x) + fabsf(y1 - start_y) + fabsf(x2 - x1) +
                fabsf(y2 - y1) + fabsf(x3 - x2) + fabsf(y3 - y2);
    int steps = (int)(len * 1.4f);
    int i;
    if (steps < 6) {
        steps = 6;
    }
    if (steps > 48) {
        steps = 48;
    }
    for (i = 1; i <= steps; ++i) {
        float t = (float)i / (float)steps;
        float u = 1.0f - t;
        float x = u * u * u * start_x + 3.0f * u * u * t * x1 + 3.0f * u * t * t * x2 +
                  t * t * t * x3;
        float y = u * u * u * start_y + 3.0f * u * u * t * y1 + 3.0f * u * t * t * y2 +
                  t * t * t * y3;
        svg_add_edge(e, *cx, *cy, x, y);
        *cx = x;
        *cy = y;
    }
}

static void svg_quad(SvgEdges *e, float *cx, float *cy, float x1, float y1, float x2, float y2)
{
    float start_x = *cx;
    float start_y = *cy;
    float len = fabsf(x1 - start_x) + fabsf(y1 - start_y) + fabsf(x2 - x1) + fabsf(y2 - y1);
    int steps = (int)(len * 1.4f);
    int i;
    if (steps < 5) {
        steps = 5;
    }
    if (steps > 32) {
        steps = 32;
    }
    for (i = 1; i <= steps; ++i) {
        float t = (float)i / (float)steps;
        float u = 1.0f - t;
        float x = u * u * start_x + 2.0f * u * t * x1 + t * t * x2;
        float y = u * u * start_y + 2.0f * u * t * y1 + t * t * y2;
        svg_add_edge(e, *cx, *cy, x, y);
        *cx = x;
        *cy = y;
    }
}

static void svg_add_span(float *cov, int size, int py, float xa, float xb, float weight)
{
    int px;
    if (xb <= xa) {
        return;
    }
    if (xb < 0.0f || xa > (float)size) {
        return;
    }
    if (xa < 0.0f) {
        xa = 0.0f;
    }
    if (xb > (float)size) {
        xb = (float)size;
    }
    for (px = (int)floorf(xa); px < size && (float)px < xb; ++px) {
        float left = (float)px;
        float right = left + 1.0f;
        float a = xa > left ? xa : left;
        float b = xb < right ? xb : right;
        if (b > a) {
            cov[(size_t)py * size + px] += (b - a) * weight;
        }
    }
}

static bool svg_fill(const SvgEdges *e, int size, float *cov)
{
    int sub;
    float *xs = (float *)malloc(sizeof(float) * (size_t)(e->count + 2));
    int *dirs = (int *)malloc(sizeof(int) * (size_t)(e->count + 2));
    if (xs == NULL || dirs == NULL) {
        free(xs);
        free(dirs);
        return false;
    }
    memset(cov, 0, sizeof(float) * (size_t)size * size);
    for (sub = 0; sub < size * SVG_SUBROWS; ++sub) {
        float y = ((float)sub + 0.5f) / (float)SVG_SUBROWS;
        int n = 0;
        int i;
        int wind = 0;
        float span_start = 0.0f;
        for (i = 0; i < e->count; ++i) {
            const SvgEdge *ed = &e->edges[i];
            float lo = ed->y0 < ed->y1 ? ed->y0 : ed->y1;
            float hi = ed->y0 < ed->y1 ? ed->y1 : ed->y0;
            if (y < lo || y >= hi) {
                continue;
            }
            xs[n] = ed->x0 + (y - ed->y0) * (ed->x1 - ed->x0) / (ed->y1 - ed->y0);
            dirs[n] = (ed->y1 > ed->y0) ? 1 : -1;
            n++;
        }
        if (n < 2) {
            continue;
        }
        /* insertion sort: n is small */
        for (i = 1; i < n; ++i) {
            float xv = xs[i];
            int dv = dirs[i];
            int j = i - 1;
            while (j >= 0 && xs[j] > xv) {
                xs[j + 1] = xs[j];
                dirs[j + 1] = dirs[j];
                j--;
            }
            xs[j + 1] = xv;
            dirs[j + 1] = dv;
        }
        for (i = 0; i < n; ++i) {
            if (wind == 0) {
                span_start = xs[i];
            }
            wind += dirs[i];
            if (wind == 0) {
                svg_add_span(cov, size, sub / SVG_SUBROWS, span_start, xs[i],
                             1.0f / (float)SVG_SUBROWS);
            }
        }
    }
    free(xs);
    free(dirs);
    return true;
}

bool svg_fill_path(const char *d, int size, unsigned char *rgba)
{
    SvgEdges e;
    SvgLex lx;
    float cx = 0.0f;
    float cy = 0.0f;
    float sx = 0.0f;
    float sy = 0.0f;
    float cubic_x = 0.0f;
    float cubic_y = 0.0f;
    float quad_x = 0.0f;
    float quad_y = 0.0f;
    bool has_cubic = false;
    bool has_quad = false;
    char cmd = 0;
    float *cov;
    int x;
    int y;

    if (d == NULL || rgba == NULL || size <= 0) {
        return false;
    }
    memset(&e, 0, sizeof(e));
    lx.p = d;

    while (1) {
        char c;
        svg_skip_sep(&lx);
        if (*lx.p == 0) {
            break;
        }
        c = *lx.p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
            cmd = c;
            lx.p++;
        } else if (cmd == 0) {
            return false;
        }
        switch (cmd) {
        case 'M':
        case 'm': {
            float x;
            float y;
            if (!svg_read_num(&lx, &x) || !svg_read_num(&lx, &y)) {
                return false;
            }
            if (cmd == 'm') {
                x += cx;
                y += cy;
            }
            cx = x;
            cy = y;
            sx = cx;
            sy = cy;
            has_cubic = has_quad = false;
            cmd = (cmd == 'm') ? 'l' : 'L'; /* implicit lineto for following pairs */
            break;
        }
        case 'L':
        case 'l': {
            float x;
            float y;
            if (!svg_read_num(&lx, &x) || !svg_read_num(&lx, &y)) {
                return false;
            }
            if (cmd == 'l') {
                x += cx;
                y += cy;
            }
            svg_line(&e, &cx, &cy, x, y);
            has_cubic = has_quad = false;
            break;
        }
        case 'H':
        case 'h': {
            float x;
            if (!svg_read_num(&lx, &x)) {
                return false;
            }
            if (cmd == 'h') {
                x += cx;
            }
            svg_line(&e, &cx, &cy, x, cy);
            has_cubic = has_quad = false;
            break;
        }
        case 'V':
        case 'v': {
            float y;
            if (!svg_read_num(&lx, &y)) {
                return false;
            }
            if (cmd == 'v') {
                y += cy;
            }
            svg_line(&e, &cx, &cy, cx, y);
            has_cubic = has_quad = false;
            break;
        }
        case 'C':
        case 'c': {
            float x1, y1, x2, y2, x3, y3;
            if (!svg_read_num(&lx, &x1) || !svg_read_num(&lx, &y1) || !svg_read_num(&lx, &x2) ||
                !svg_read_num(&lx, &y2) || !svg_read_num(&lx, &x3) || !svg_read_num(&lx, &y3)) {
                return false;
            }
            if (cmd == 'c') {
                x1 += cx;
                y1 += cy;
                x2 += cx;
                y2 += cy;
                x3 += cx;
                y3 += cy;
            }
            svg_cubic(&e, &cx, &cy, x1, y1, x2, y2, x3, y3);
            cubic_x = x2;
            cubic_y = y2;
            has_cubic = true;
            has_quad = false;
            break;
        }
        case 'S':
        case 's': {
            float x2, y2, x3, y3;
            float x1 = cx;
            float y1 = cy;
            if (has_cubic) {
                x1 = 2.0f * cx - cubic_x;
                y1 = 2.0f * cy - cubic_y;
            }
            if (!svg_read_num(&lx, &x2) || !svg_read_num(&lx, &y2) || !svg_read_num(&lx, &x3) ||
                !svg_read_num(&lx, &y3)) {
                return false;
            }
            if (cmd == 's') {
                x2 += cx;
                y2 += cy;
                x3 += cx;
                y3 += cy;
            }
            svg_cubic(&e, &cx, &cy, x1, y1, x2, y2, x3, y3);
            has_cubic = true;
            has_quad = false;
            break;
        }
        case 'Q':
        case 'q': {
            float x1, y1, x2, y2;
            if (!svg_read_num(&lx, &x1) || !svg_read_num(&lx, &y1) || !svg_read_num(&lx, &x2) ||
                !svg_read_num(&lx, &y2)) {
                return false;
            }
            if (cmd == 'q') {
                x1 += cx;
                y1 += cy;
                x2 += cx;
                y2 += cy;
            }
            svg_quad(&e, &cx, &cy, x1, y1, x2, y2);
            quad_x = x1;
            quad_y = y1;
            has_quad = true;
            has_cubic = false;
            break;
        }
        case 'T':
        case 't': {
            float x1 = cx;
            float y1 = cy;
            float x2, y2;
            if (has_quad) {
                x1 = 2.0f * cx - quad_x;
                y1 = 2.0f * cy - quad_y;
            }
            if (!svg_read_num(&lx, &x2) || !svg_read_num(&lx, &y2)) {
                return false;
            }
            if (cmd == 't') {
                x2 += cx;
                y2 += cy;
            }
            svg_quad(&e, &cx, &cy, x1, y1, x2, y2);
            has_quad = true;
            has_cubic = false;
            break;
        }
        case 'Z':
        case 'z':
            svg_add_edge(&e, cx, cy, sx, sy);
            cx = sx;
            cy = sy;
            has_cubic = has_quad = false;
            cmd = 0;
            break;
        default:
            return false;
        }
    }

    if (e.overflow || e.count < 3) {
        return false;
    }
    /* Design space is 24x24; the bitmap can be any size. */
    {
        float sc = (float)size / 24.0f;
        int k;
        for (k = 0; k < e.count; ++k) {
            e.edges[k].x0 *= sc;
            e.edges[k].y0 *= sc;
            e.edges[k].x1 *= sc;
            e.edges[k].y1 *= sc;
        }
    }
    cov = (float *)malloc(sizeof(float) * (size_t)size * size);
    if (cov == NULL) {
        return false;
    }
    if (!svg_fill(&e, size, cov)) {
        free(cov);
        return false;
    }
    for (y = 0; y < size; ++y) {
        for (x = 0; x < size; ++x) {
            float a = cov[(size_t)y * size + x];
            unsigned char v;
            if (a < 0.0f) {
                a = 0.0f;
            }
            if (a > 1.0f) {
                a = 1.0f;
            }
            v = (unsigned char)(a * 255.0f + 0.5f);
            /* The bitmap stays white so the UI tint decides the colour. */
            rgba[((size_t)y * size + x) * 4 + 0] = 255;
            rgba[((size_t)y * size + x) * 4 + 1] = 255;
            rgba[((size_t)y * size + x) * 4 + 2] = 255;
            rgba[((size_t)y * size + x) * 4 + 3] = v;
        }
    }
    free(cov);
    return true;
}
