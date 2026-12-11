#include "trace.h"

#include <windows.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRACE_MAX_LINES 800
#define TRACE_LINE_MAX 4096

static char *g_lines[TRACE_MAX_LINES];
static size_t g_head; /* next slot to write */
static size_t g_count;
static bool g_enabled;
static CRITICAL_SECTION g_cs;
static bool g_inited;

static void trace_clear(void);

void trace_init(void)
{
    if (g_inited) {
        return;
    }
    InitializeCriticalSection(&g_cs);
    g_inited = true;
}

void trace_shutdown(void)
{
    size_t i;
    if (!g_inited) {
        return;
    }
    trace_clear();
    for (i = 0; i < TRACE_MAX_LINES; ++i) {
        g_lines[i] = NULL;
    }
    DeleteCriticalSection(&g_cs);
    g_inited = false;
}

void trace_set_enabled(bool on)
{
    if (g_enabled == on) {
        return;
    }
    g_enabled = on;
    if (!on) {
        trace_clear();
    }
}

bool trace_enabled(void)
{
    return g_enabled;
}

static void trace_clear(void)
{
    size_t i;
    if (!g_inited) {
        return;
    }
    EnterCriticalSection(&g_cs);
    for (i = 0; i < TRACE_MAX_LINES; ++i) {
        free(g_lines[i]);
        g_lines[i] = NULL;
    }
    g_head = 0;
    g_count = 0;
    LeaveCriticalSection(&g_cs);
}

void trace_add(const char *fmt, ...)
{
    char buf[TRACE_LINE_MAX];
    va_list ap;
    int n;
    char *copy;
    size_t len;

    if (!g_enabled || !g_inited) {
        return;
    }
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
        buf[--len] = 0;
    }
    copy = (char *)malloc(len + 1);
    if (copy == NULL) {
        return;
    }
    memcpy(copy, buf, len + 1);

    EnterCriticalSection(&g_cs);
    free(g_lines[g_head]);
    g_lines[g_head] = copy;
    g_head = (g_head + 1) % TRACE_MAX_LINES;
    if (g_count < TRACE_MAX_LINES) {
        ++g_count;
    }
    LeaveCriticalSection(&g_cs);
}

size_t trace_count(void)
{
    size_t n;
    if (!g_inited) {
        return 0;
    }
    EnterCriticalSection(&g_cs);
    n = g_count;
    LeaveCriticalSection(&g_cs);
    return n;
}

const char *trace_line(size_t index)
{
    size_t slot;
    const char *p = "";
    if (!g_inited) {
        return p;
    }
    EnterCriticalSection(&g_cs);
    if (index < g_count) {
        slot = (g_head + TRACE_MAX_LINES - g_count + index) % TRACE_MAX_LINES;
        if (g_lines[slot] != NULL) {
            p = g_lines[slot];
        }
    }
    LeaveCriticalSection(&g_cs);
    return p;
}

size_t trace_copy_all(char *dst, size_t cap)
{
    size_t i;
    size_t used = 0;
    if (dst == NULL || cap == 0) {
        return 0;
    }
    dst[0] = 0;
    for (i = 0; i < trace_count(); ++i) {
        const char *line = trace_line(i);
        size_t n = strlen(line);
        if (used + n + 3 >= cap) {
            break;
        }
        memcpy(dst + used, line, n);
        used += n;
        dst[used++] = '\r';
        dst[used++] = '\n';
        dst[used] = 0;
    }
    dst[used] = 0;
    return used;
}
