#include "log.h"

#include <windows.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static char g_log_path[MAX_PATH] = {0};

static const char *log_path(void)
{
    if (g_log_path[0] == 0) {
        wchar_t exe[MAX_PATH];
        DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) {
            snprintf(g_log_path, sizeof(g_log_path), "mc.log");
        } else {
            wchar_t *slash = wcsrchr(exe, L'\\');
            if (slash != NULL) {
                *slash = 0;
            }
            _snprintf(g_log_path, sizeof(g_log_path), "%ls\\mc.log", exe);
            g_log_path[sizeof(g_log_path) - 1] = 0;
        }
    }
    return g_log_path;
}

/* Use the wide API so a Chinese install path still works; the bytes stay UTF-8. */
void mc_logf(const char *fmt, ...)
{
    char line[2048];
    char stamped[2200];
    SYSTEMTIME st;
    va_list ap;
    int n;
    FILE *f;

    va_start(ap, fmt);
    n = vsnprintf(line, sizeof(line) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if ((size_t)n > sizeof(line) - 2) {
        n = (int)(sizeof(line) - 2);
    }
    line[n] = '\n';
    line[n + 1] = 0;

    GetLocalTime(&st);
    _snprintf(stamped, sizeof(stamped), "[%02d:%02d:%02d.%03d] %s", st.wHour, st.wMinute,
              st.wSecond, st.wMilliseconds, line);
    stamped[sizeof(stamped) - 1] = 0;

    fputs(stamped, stderr);
    fflush(stderr);

    {
        wchar_t wpath[MAX_PATH];
        MultiByteToWideChar(CP_UTF8, 0, log_path(), -1, wpath, MAX_PATH);
        f = _wfopen(wpath, L"ab");
        if (f != NULL) {
            fwrite(stamped, 1, strlen(stamped), f);
            fclose(f);
        }
    }
}
