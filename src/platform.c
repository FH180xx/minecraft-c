/*
 * platform.c - Win32 window, OpenGL 3.3 core context, input pump, clipboard,
 * screenshots and the frame loop. Everything platform-specific lives here so
 * the rest of the game stays portable C11.
 */
#include "app.h"

#include "gl_loader.h"
#include "log.h"
#include "os.h"
#include "pngsave.h"

#include <shellapi.h>
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
#define DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 ((DPI_AWARENESS_CONTEXT)-4)
#endif

#define MC_TITLE L"Minecraft C · v0.3.1 · 第三阶段"

static App *g_app = NULL;
static bool g_hand_cursor = false;
static bool g_mouse_captured = false;
static HWND g_cap_hwnd = NULL;

static void apply_capture(void);
static int g_win_w = 1280;
static int g_win_h = 800;

typedef struct {
    int width;
    int height;
    const char *screenshot;
    int frames;
    bool full_token;
    float pointer_x;
    float pointer_y;
    bool pointer_valid;
    bool open_dialog;
    bool selftest;
    bool chatdemo;
    bool mobs_demo;
    bool start_third;
    bool start_saves;
    bool save_test;
    bool entity_gallery;
    bool sinv_demo;
    bool host_lan;
    int host_port;
    char host_ip[64];
    int focus_index;
    bool start_login;
    int login_mode;
    bool trace;
    bool start_world;
    bool world_test;
    bool inv_test;
    bool inv_ui_test;
    bool inventory_demo;
    bool start_inventory;
    bool roundtrip;
    bool start_servers;
    bool show_loading;
    bool loading_failed;
    const char *join_addr;
    const char *username;
    const char *uuid;
    bool start_pause;
    int pause_panel;
    const char *fake_code;
    bool msa_probe;
    const char *fake_account;
    const char *fake_error;
    bool start_settings;
    bool dev_warning;
    bool dev_mode;
    char **launcher_argv;
    int launcher_argc;
} ParsedArgs;

/* --------------------------------------------------------------- utilities */

static char *wide_to_utf8(const wchar_t *w)
{
    int n;
    char *s;
    if (w == NULL) {
        return NULL;
    }
    n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) {
        return NULL;
    }
    s = (char *)malloc((size_t)n);
    if (s == NULL) {
        return NULL;
    }
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

static void show_error_box(const char *msg)
{
    wchar_t wbuf[2048];
    MultiByteToWideChar(CP_UTF8, 0, msg, -1, wbuf, 2048);
    MessageBoxW(NULL, wbuf, MC_TITLE, MB_OK | MB_ICONERROR);
}

static void set_dpi_aware(void)
{
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    typedef BOOL(WINAPI * SetCtxProc)(DPI_AWARENESS_CONTEXT);
    typedef BOOL(WINAPI * SetAwareProc)(void);

    if (user32 != NULL) {
        SetCtxProc set_ctx =
            (SetCtxProc)(void *)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
        if (set_ctx != NULL && set_ctx(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            return;
        }
        {
            SetAwareProc set_aware =
                (SetAwareProc)(void *)GetProcAddress(user32, "SetProcessDPIAware");
            if (set_aware != NULL) {
                set_aware();
            }
        }
    }
}

static float window_dpi(HWND hwnd)
{
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    typedef UINT(WINAPI * GetDpiProc)(HWND);

    if (user32 != NULL) {
        GetDpiProc get_dpi = (GetDpiProc)(void *)GetProcAddress(user32, "GetDpiForWindow");
        if (get_dpi != NULL) {
            UINT d = get_dpi(hwnd);
            if (d > 0) {
                return (float)d / 96.0f;
            }
        }
    }
    return 1.0f;
}

/* ------------------------------------------------------------------- input */

static void input_key_down(App *app, WPARAM vk)
{
    if (vk >= 256) {
        return;
    }
    if (!app->in.keys[vk]) {
        app->in.key_pressed[vk] = true;
    }
    app->in.keys[vk] = true;
}

static void input_key_up(App *app, WPARAM vk)
{
    if (vk >= 256) {
        return;
    }
    app->in.keys[vk] = false;
}

static void track_mouse_leave(HWND hwnd)
{
    TRACKMOUSEEVENT tme;
    tme.cbSize = sizeof(tme);
    tme.dwFlags = TME_LEAVE;
    tme.hwndTrack = hwnd;
    tme.dwHoverTime = HOVER_DEFAULT;
    TrackMouseEvent(&tme);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    App *app = g_app;

    switch (msg) {
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        ClipCursor(NULL);
        g_mouse_captured = false;
        PostQuitMessage(0);
        return 0;
    case WM_KILLFOCUS:
        if (g_mouse_captured) {
            ClipCursor(NULL);
        }
        return 0;
    case WM_SETFOCUS:
        if (g_mouse_captured) {
            apply_capture();
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lp;
        mmi->ptMinTrackSize.x = 900;
        mmi->ptMinTrackSize.y = 600;
        return 0;
    }
    case WM_SIZE:
        if (app != NULL && wp != SIZE_MINIMIZED) {
            app_apply_size(app, (int)LOWORD(lp), (int)HIWORD(lp));
        }
        return 0;
    case WM_DPICHANGED:
        if (app != NULL) {
            RECT *r = (RECT *)lp;
            SetWindowPos(hwnd, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            app->dpi_scale = window_dpi(hwnd);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (app != NULL) {
            int mx = (int)(short)LOWORD(lp);
            int my = (int)(short)HIWORD(lp);
            if (g_mouse_captured) {
                RECT rc;
                POINT tl;
                int cx;
                int cy;
                GetClientRect(hwnd, &rc);
                tl.x = 0;
                tl.y = 0;
                ClientToScreen(hwnd, &tl);
                cx = (rc.right - rc.left) / 2;
                cy = (rc.bottom - rc.top) / 2;
                app->in.mdx += (float)(mx - cx);
                app->in.mdy += (float)(my - cy);
                if (mx != cx || my != cy) {
                    SetCursorPos(tl.x + cx, tl.y + cy);
                }
                app->in.x = (float)cx;
                app->in.y = (float)cy;
                app->in.mouse_in = true;
            } else {
                app->in.x = (float)mx;
                app->in.y = (float)my;
                app->in.mouse_in = true;
                track_mouse_leave(hwnd);
            }
        }
        return 0;
    case WM_MOUSELEAVE:
        if (app != NULL) {
            app->in.mouse_in = false;
            app->in.down = false;
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (app != NULL) {
            if (g_mouse_captured) {
                app->in.click_left = true;
            }
            SetCapture(hwnd);
            app->in.x = (float)(short)LOWORD(lp);
            app->in.y = (float)(short)HIWORD(lp);
            app->in.down = true;
            app->in.pressed = true;
        }
        return 0;
    case WM_RBUTTONDOWN:
        if (app != NULL) {
            if (g_mouse_captured) {
                app->in.click_right = true;
            } else {
                /* UI screens (inventory / menus) use the right button too. */
                SetCapture(hwnd);
                app->in.x = (float)(short)LOWORD(lp);
                app->in.y = (float)(short)HIWORD(lp);
                app->in.down = true;
                app->in.pressed = true;
                app->in.click_right = true;
            }
        }
        return 0;
    case WM_RBUTTONUP:
        if (app != NULL && !g_mouse_captured) {
            ReleaseCapture();
            app->in.x = (float)(short)LOWORD(lp);
            app->in.y = (float)(short)HIWORD(lp);
            app->in.down = false;
            app->in.released = true;
        }
        return 0;
    case WM_LBUTTONUP:
        if (app != NULL) {
            ReleaseCapture();
            app->in.x = (float)(short)LOWORD(lp);
            app->in.y = (float)(short)HIWORD(lp);
            app->in.down = false;
            app->in.released = true;
        }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            if (g_mouse_captured) {
                SetCursor(NULL);
            } else {
                SetCursor(LoadCursorW(NULL, (LPCWSTR)(g_hand_cursor ? IDC_HAND : IDC_ARROW)));
            }
            return TRUE;
        }
        break;
    case WM_KEYDOWN:
        if (app != NULL) {
            if (wp == VK_F2 || wp == VK_F12) {
                app_handle_screenshot_key(app);
            }
            if ((lp & (1 << 30)) == 0) { /* ignore auto-repeat */
                input_key_down(app, wp);
            }
        }
        return 0;
    case WM_CHAR:
        if (app != NULL && wp >= 32 && wp != 127 && wp < 0xD800) {
            char tmp[4];
            int n;
            if (wp < 0x80) {
                tmp[0] = (char)wp;
                n = 1;
            } else if (wp < 0x800) {
                tmp[0] = (char)(0xC0 | (wp >> 6));
                tmp[1] = (char)(0x80 | (wp & 0x3F));
                n = 2;
            } else {
                tmp[0] = (char)(0xE0 | (wp >> 12));
                tmp[1] = (char)(0x80 | ((wp >> 6) & 0x3F));
                tmp[2] = (char)(0x80 | (wp & 0x3F));
                n = 3;
            }
            if (app->in.chars_len + n < (int)sizeof(app->in.chars) - 1) {
                memcpy(app->in.chars + app->in.chars_len, tmp, (size_t)n);
                app->in.chars_len += n;
                app->in.chars[app->in.chars_len] = 0;
            }
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (app != NULL) {
            app->in.wheel += (float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA;
        }
        return 0;
    case WM_KEYUP:
        if (app != NULL) {
            input_key_up(app, wp);
        }
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ---------------------------------------------------------------------- GL */

static bool create_gl_context(HWND hwnd, HDC dc, HGLRC *out)
{
    PIXELFORMATDESCRIPTOR pfd;
    HGLRC legacy;
    HGLRC ctx = NULL;
    int fmt;

    (void)hwnd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cAlphaBits = 8;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;
    fmt = ChoosePixelFormat(dc, &pfd);
    if (fmt == 0 || !SetPixelFormat(dc, fmt, &pfd)) {
        mc_logf("gl: SetPixelFormat failed");
        return false;
    }

    legacy = wglCreateContext(dc);
    if (legacy == NULL) {
        mc_logf("gl: wglCreateContext failed");
        return false;
    }
    if (!wglMakeCurrent(dc, legacy)) {
        mc_logf("gl: wglMakeCurrent failed");
        wglDeleteContext(legacy);
        return false;
    }
    if (!gl_load_procs()) {
        mc_logf("gl: gl_load_procs failed");
        wglDeleteContext(legacy);
        return false;
    }
    if (glp_wglCreateContextAttribsARB != NULL) {
        const int attribs[] = {
            WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
            WGL_CONTEXT_MINOR_VERSION_ARB, 3,
            WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
            0
        };
        ctx = glp_wglCreateContextAttribsARB(dc, NULL, attribs);
    }
    if (ctx == NULL) {
        ctx = legacy;
        legacy = NULL;
        mc_logf("gl: 3.3 core context unavailable, using the driver default");
    }
    if (!wglMakeCurrent(dc, ctx)) {
        mc_logf("gl: wglMakeCurrent (3.3) failed");
        return false;
    }
    if (legacy != NULL) {
        wglDeleteContext(legacy);
    }
    *out = ctx;
    mc_logf("gl: %s | %s | %s", (const char *)glGetString(GL_RENDERER),
            (const char *)glGetString(GL_VENDOR), (const char *)glGetString(GL_VERSION));
    return true;
}

/* -------------------------------------------------------------- os services */

static void apply_capture(void)
{
    if (g_mouse_captured && g_cap_hwnd != NULL) {
        RECT rc;
        POINT tl;
        GetClientRect(g_cap_hwnd, &rc);
        tl.x = 0;
        tl.y = 0;
        ClientToScreen(g_cap_hwnd, &tl);
        SetRect(&rc, tl.x, tl.y, tl.x + (rc.right - rc.left), tl.y + (rc.bottom - rc.top));
        ClipCursor(&rc);
        SetCursorPos(tl.x + (rc.right - rc.left) / 2, tl.y + (rc.bottom - rc.top) / 2);
    } else {
        ClipCursor(NULL);
    }
}

void os_capture_mouse(bool on)
{
    if (g_app != NULL) {
        g_cap_hwnd = g_app->hwnd;
    }
    if (on == g_mouse_captured) {
        apply_capture();
        return;
    }
    g_mouse_captured = on;
    if (on) {
        SetCursor(NULL);
    } else {
        SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_ARROW));
    }
    apply_capture();
}

const char *os_exe_dir(void)
{
    static char dir[MAX_PATH] = {0};
    wchar_t exe[MAX_PATH];
    DWORD n;
    if (dir[0] != 0) {
        return dir;
    }
    n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return ".";
    }
    {
        wchar_t *slash = wcsrchr(exe, L'\\');
        if (slash != NULL) {
            *slash = 0;
        }
    }
    WideCharToMultiByte(CP_UTF8, 0, exe, -1, dir, (int)sizeof(dir), NULL, NULL);
    return dir;
}

void os_set_hand_cursor(bool hand)
{
    if (hand == g_hand_cursor) {
        return;
    }
    g_hand_cursor = hand;
    SetCursor(LoadCursorW(NULL, (LPCWSTR)(hand ? IDC_HAND : IDC_ARROW)));
}

void os_copy_clipboard(const char *utf8)
{
    int n;
    HGLOBAL mem;
    void *dst;

    if (utf8 == NULL) {
        return;
    }
    n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (n <= 0) {
        return;
    }
    mem = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)n * sizeof(wchar_t));
    if (mem == NULL) {
        return;
    }
    dst = GlobalLock(mem);
    if (dst == NULL) {
        GlobalFree(mem);
        return;
    }
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, (wchar_t *)dst, n);
    GlobalUnlock(mem);

    if (OpenClipboard(NULL)) {
        EmptyClipboard();
        if (SetClipboardData(CF_UNICODETEXT, mem) == NULL) {
            GlobalFree(mem);
        }
        CloseClipboard();
    } else {
        GlobalFree(mem);
    }
}

const char *os_get_clipboard_utf8(char *buf, size_t cap)
{
    HANDLE h;
    const wchar_t *w;
    if (buf == NULL || cap == 0) {
        return "";
    }
    buf[0] = 0;
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(NULL)) {
        return buf;
    }
    h = GetClipboardData(CF_UNICODETEXT);
    if (h != NULL) {
        w = (const wchar_t *)GlobalLock(h);
        if (w != NULL) {
            WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, (int)cap, NULL, NULL);
            buf[cap - 1] = 0;
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return buf;
}

void os_request_quit(void)
{
    if (g_app != NULL && g_app->hwnd != NULL) {
        PostMessageW(g_app->hwnd, WM_CLOSE, 0, 0);
    }
}

void os_show_error(const char *msg)
{
    show_error_box(msg);
}

static void ensure_parent_dir(const char *path)
{
    char dir[512];
    const char *slash;
    size_t n;
    wchar_t wdir[512];

    slash = strrchr(path, '/');
    if (slash == NULL) {
        slash = strrchr(path, '\\');
    }
    if (slash == NULL) {
        return;
    }
    n = (size_t)(slash - path);
    if (n == 0 || n >= sizeof(dir)) {
        return;
    }
    memcpy(dir, path, n);
    dir[n] = 0;
    MultiByteToWideChar(CP_UTF8, 0, dir, -1, wdir, 512);
    CreateDirectoryW(wdir, NULL);
}

bool os_save_screenshot(int w, int h, const char *path_utf8)
{
    unsigned char *pixels;
    unsigned char *flipped;
    int y;
    int row;
    int i;
    bool ok;

    if (path_utf8 == NULL || w <= 0 || h <= 0) {
        return false;
    }
    row = w * 4;
    pixels = (unsigned char *)malloc((size_t)row * (size_t)h);
    flipped = (unsigned char *)malloc((size_t)row * (size_t)h);
    if (pixels == NULL || flipped == NULL) {
        mc_logf("shot: malloc failed");
        free(pixels);
        free(flipped);
        return false;
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    mc_logf("shot: read back %dx%d, gl error %u", w, h, (unsigned)glGetError());
    for (y = 0; y < h; ++y) {
        memcpy(flipped + (size_t)y * row, pixels + (size_t)(h - 1 - y) * row, (size_t)row);
    }
    /* the window is opaque: force alpha to 255 before encoding */
    for (i = 0; i < w * h; ++i) {
        flipped[i * 4 + 3] = 255;
    }
    ensure_parent_dir(path_utf8);
    ok = png_save_rgba(path_utf8, w, h, flipped);
    mc_logf("shot: png_save_rgba(%s) -> %s", path_utf8, ok ? "ok" : "failed");
    free(pixels);
    free(flipped);
    return ok;
}

/* ---------------------------------------------------------------- arguments */

static bool arg_is(const char *a, const char *name)
{
    return strcmp(a, name) == 0;
}

static int parse_int(const char *s, int fallback)
{
    int v = atoi(s);
    return v > 0 ? v : fallback;
}

static void print_usage(void)
{
    const char *msg =
        "Minecraft C — 第一阶段（主菜单）\n"
        "\n"
        "用法: MinecraftC.exe [启动器参数] [选项]\n"
        "\n"
        "启动器参数（与 LoginDump.java 完全一致）:\n"
        "  --username <名字> --uuid <uuid> --accessToken <令牌>\n"
        "  --userType <msa|mojang|legacy> --xuid <xuid> --clientId <id>\n"
        "\n"
        "本程序选项:\n"
        "  --width <像素> --height <像素>      窗口客户区大小\n"
        "  --screenshot <文件.png> --frames <帧数>\n"
        "                                      离线渲染若干帧、截图后退出\n"
        "  --inventory                        直接进世界并打开背包/合成界面\n"
        "  --inventory-demo                   背包演示数据（仅截图）\n"
        "  --inv-test / --inv-ui-test         背包模型 / 界面点击自检\n"
        "  --full                              显示未打码的 accessToken\n"
        "\n"
        "界面操作: Tab/方向键切换焦点，Enter 确认，Esc 关闭弹窗，F2 截图。";
    show_error_box(msg);
}

static void parse_args(int argc, char **argv, ParsedArgs *out)
{
    int i;

    memset(out, 0, sizeof(*out));
    out->width = g_win_w;
    out->height = g_win_h;
    out->frames = 90;
    out->focus_index = -1;
    out->login_mode = -1;
    out->launcher_argv = (char **)calloc((size_t)argc + 2, sizeof(char *));
    out->launcher_argc = 0;
    if (out->launcher_argv == NULL) {
        return;
    }
    /* argv[0] is the dummy program name launcher_parse expects. */
    out->launcher_argv[out->launcher_argc++] = (char *)"MinecraftC";

    for (i = 1; i < argc; ++i) {
        const char *a = argv[i];
        if (arg_is(a, "--width") && i + 1 < argc) {
            out->width = parse_int(argv[++i], out->width);
        } else if (arg_is(a, "--height") && i + 1 < argc) {
            out->height = parse_int(argv[++i], out->height);
        } else if (arg_is(a, "--screenshot") && i + 1 < argc) {
            out->screenshot = argv[++i];
        } else if (arg_is(a, "--frames") && i + 1 < argc) {
            out->frames = parse_int(argv[++i], out->frames);
        } else if (arg_is(a, "--full")) {
            out->full_token = true;
        } else if (arg_is(a, "--dialog")) {
            out->open_dialog = true;
        } else if (arg_is(a, "--selftest")) {
            out->selftest = true;
        } else if (arg_is(a, "--focus") && i + 1 < argc) {
            out->focus_index = atoi(argv[++i]);
        } else if (arg_is(a, "--login")) {
            out->start_login = true;
        } else if (arg_is(a, "--login-mode") && i + 1 < argc) {
            out->login_mode = atoi(argv[++i]);
            out->start_login = true;
        } else if (arg_is(a, "--host-lan")) {
            out->host_lan = true;
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') {
                out->host_port = atoi(argv[++i]);
            }
        } else if (arg_is(a, "--host-ip") && i + 1 < argc) {
            _snprintf(out->host_ip, sizeof(out->host_ip), "%s", argv[++i]);
        } else if (arg_is(a, "--mobs")) {
            out->mobs_demo = true;
        } else if (arg_is(a, "--third-person")) {
            out->start_third = true;
        } else if (arg_is(a, "--saves")) {
            out->start_saves = true;
        } else if (arg_is(a, "--save-test")) {
            out->save_test = true;
        } else if (arg_is(a, "--entity-gallery")) {
            out->entity_gallery = true;
            out->start_world = true;
        } else if (arg_is(a, "--chatdemo")) {
            out->chatdemo = true;
        } else if (arg_is(a, "--sinv-demo")) {
            out->sinv_demo = true;
            out->start_world = true;
        } else if (arg_is(a, "--pause")) {
            out->start_world = true;
            out->start_pause = true;
        } else if (arg_is(a, "--pause-misc")) {
            out->start_world = true;
            out->start_pause = true;
            out->pause_panel = 1;
        } else if (arg_is(a, "--loading")) {
            out->show_loading = true;
        } else if (arg_is(a, "--loading-fail")) {
            out->show_loading = true;
            out->loading_failed = true;
        } else if (arg_is(a, "--join") && i + 1 < argc) {
            out->join_addr = argv[++i];
            out->start_servers = true;
        } else if (arg_is(a, "--username") && i + 1 < argc) {
            out->username = argv[++i];
        } else if (arg_is(a, "--uuid") && i + 1 < argc) {
            out->uuid = argv[++i];
        } else if (arg_is(a, "--servers")) {
            out->start_servers = true;
        } else if (arg_is(a, "--roundtrip")) {
            out->start_world = true;
            out->roundtrip = true;
        } else if (arg_is(a, "--world-test")) {
            out->world_test = true;
        } else if (arg_is(a, "--inv-test")) {
            out->inv_test = true;
        } else if (arg_is(a, "--inv-ui-test")) {
            out->start_world = true;
            out->start_inventory = true;
            out->inv_ui_test = true;
        } else if (arg_is(a, "--inventory")) {
            out->start_world = true;
            out->start_inventory = true;
        } else if (arg_is(a, "--inventory-demo")) {
            out->start_world = true;
            out->start_inventory = true;
            out->inventory_demo = true;
        } else if (arg_is(a, "--world")) {
            out->start_world = true;
        } else if (arg_is(a, "--trace")) {
            out->trace = true;
        } else if (arg_is(a, "--fake-code") && i + 1 < argc) {
            out->fake_code = argv[++i];
            out->start_login = true;
        } else if (arg_is(a, "--msa-probe")) {
            out->msa_probe = true;
        } else if (arg_is(a, "--fake-account") && i + 1 < argc) {
            out->fake_account = argv[++i];
        } else if (arg_is(a, "--fake-error") && i + 1 < argc) {
            out->fake_error = argv[++i];
            out->start_login = true;
        } else if (arg_is(a, "--settings")) {
            out->start_settings = true;
        } else if (arg_is(a, "--dev-warning")) {
            out->dev_warning = true;
        } else if (arg_is(a, "--dev-mode")) {
            out->dev_mode = true;
        } else if (arg_is(a, "--pointer") && i + 1 < argc) {
            const char *v = argv[++i];
            const char *comma = strchr(v, ',');
            if (comma != NULL) {
                out->pointer_x = (float)atof(v);
                out->pointer_y = (float)atof(comma + 1);
                out->pointer_valid = true;
            }
        } else if (arg_is(a, "--help") || arg_is(a, "-h") || arg_is(a, "/?")) {
            print_usage();
            exit(0);
        } else {
            out->launcher_argv[out->launcher_argc++] = (char *)a;
        }
    }
}

/* -------------------------------------------------------------------- entry */

int main(int argc, char **argv)
{
    int wargc = 0;
    wchar_t **wargv;
    char **uargv;
    int i;
    ParsedArgs parsed;
    App app;
    AppOptions opts;
    RECT rc;
    WNDCLASSEXW wc;
    HINSTANCE inst = GetModuleHandleW(NULL);
    double freq_d;
    LARGE_INTEGER freq, prev, now;
    bool running = true;

    (void)argc;
    (void)argv;

    mc_logf("==== Minecraft C ====");
    set_dpi_aware();

    wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargc < 1) {
        wargc = 1;
    }
    uargv = (char **)calloc((size_t)wargc, sizeof(char *));
    if (uargv == NULL) {
        return 1;
    }
    for (i = 0; i < wargc; ++i) {
        uargv[i] = wide_to_utf8(wargv != NULL ? wargv[i] : L"MinecraftC");
        if (uargv[i] == NULL) {
            uargv[i] = (char *)"MinecraftC";
        }
    }
    parse_args(wargc, uargv, &parsed);
    g_win_w = parsed.width;
    g_win_h = parsed.height;

    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"MinecraftCWindow";
    if (!RegisterClassExW(&wc)) {
        mc_logf("platform: RegisterClassEx failed");
        return 1;
    }

    rc.left = 0;
    rc.top = 0;
    rc.right = g_win_w;
    rc.bottom = g_win_h;
    AdjustWindowRectEx(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0);

    g_app = &app;
    memset(&app, 0, sizeof(app));
    app.dpi_scale = 1.0f;
    app.hwnd = CreateWindowExW(0, L"MinecraftCWindow", MC_TITLE,
                               WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                               rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, inst, NULL);
    if (app.hwnd == NULL) {
        mc_logf("platform: CreateWindowEx failed (%lu)", (unsigned long)GetLastError());
        show_error_box("无法创建窗口。");
        return 1;
    }
    app.hdc = GetDC(app.hwnd);
    if (!create_gl_context(app.hwnd, app.hdc, &app.glrc)) {
        show_error_box("无法创建 OpenGL 3.3 上下文。\n驱动信息见 mc.log。");
        return 1;
    }
    if (glp_wglSwapIntervalEXT != NULL) {
        glp_wglSwapIntervalEXT(parsed.screenshot != NULL ? 0 : 1);
    }
    glGetError();

    app_apply_size(&app, g_win_w, g_win_h);
    app.dpi_scale = window_dpi(app.hwnd);
    /* The design canvas is in dp, so the initial client area follows the DPI. */
    if (app.dpi_scale > 1.01f) {
        RECT wr;
        RECT cr;
        int frame_w;
        int frame_h;
        int cw = (int)(1280.0f * app.dpi_scale + 0.5f);
        int ch = (int)(800.0f * app.dpi_scale + 0.5f);
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wr, 0);
        if (cw > (wr.right - wr.left) - 80) {
            cw = (wr.right - wr.left) - 80;
        }
        if (ch > (wr.bottom - wr.top) - 80) {
            ch = (wr.bottom - wr.top) - 80;
        }
        GetWindowRect(app.hwnd, &wr);
        GetClientRect(app.hwnd, &cr);
        frame_w = (wr.right - wr.left) - (cr.right - cr.left);
        frame_h = (wr.bottom - wr.top) - (cr.bottom - cr.top);
        SetWindowPos(app.hwnd, NULL, 0, 0, cw + frame_w, ch + frame_h,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        app_apply_size(&app, cw, ch);
    }

    opts.argc = parsed.launcher_argc;
    opts.argv = parsed.launcher_argv;
    opts.screenshot_path = parsed.screenshot;
    opts.frames = parsed.frames;
    opts.full_token = parsed.full_token;
    opts.pointer_x = parsed.pointer_x;
    opts.pointer_y = parsed.pointer_y;
    opts.pointer_valid = parsed.pointer_valid;
    opts.open_dialog = parsed.open_dialog;
    opts.selftest = parsed.selftest;
    opts.chatdemo = parsed.chatdemo;
    opts.sinv_demo = parsed.sinv_demo;
    opts.mobs_demo = parsed.mobs_demo;
    opts.start_third = parsed.start_third;
    opts.start_saves = parsed.start_saves;
    opts.save_test = parsed.save_test;
    opts.entity_gallery = parsed.entity_gallery;
    opts.host_lan = parsed.host_lan;
    opts.host_port = parsed.host_port;
    memcpy(opts.host_ip, parsed.host_ip, sizeof(opts.host_ip));
    opts.focus_index = parsed.focus_index;
    opts.start_login = parsed.start_login;
    opts.login_mode = parsed.login_mode;
    opts.trace = parsed.trace;
    opts.start_world = parsed.start_world;
    opts.world_test = parsed.world_test;
    opts.inv_test = parsed.inv_test;
    opts.inv_ui_test = parsed.inv_ui_test;
    opts.inventory_demo = parsed.inventory_demo;
    opts.start_inventory = parsed.start_inventory;
    opts.roundtrip = parsed.roundtrip;
    opts.start_servers = parsed.start_servers;
    opts.join_addr = parsed.join_addr;
    opts.username = parsed.username;
    opts.uuid = parsed.uuid;
    opts.show_loading = parsed.show_loading;
    opts.loading_failed = parsed.loading_failed;
    opts.start_pause = parsed.start_pause;
    opts.pause_panel = parsed.pause_panel;
    opts.fake_code = parsed.fake_code;
    opts.msa_probe = parsed.msa_probe;
    opts.fake_account = parsed.fake_account;
    opts.fake_error = parsed.fake_error;
    opts.start_settings = parsed.start_settings;
    opts.dev_warning = parsed.dev_warning;
    opts.dev_mode = parsed.dev_mode;

    if (!app_init(&app, &opts)) {
        show_error_box("渲染器初始化失败。\nShader 或字体错误见 mc.log。");
        return 1;
    }

    ShowWindow(app.hwnd, SW_SHOW);
    UpdateWindow(app.hwnd);
    SetForegroundWindow(app.hwnd);

    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prev);
    freq_d = (double)freq.QuadPart;
    mc_logf("loop: start");

    while (running && !app.want_quit) {
        MSG msg;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running || app.want_quit) {
            break;
        }
        if (IsIconic(app.hwnd)) {
            Sleep(16);
            continue;
        }
        QueryPerformanceCounter(&now);
        if (app.screenshot_mode) {
            app.dt = 1.0f / 60.0f;
            app.time += app.dt;
        } else {
            double elapsed = (double)(now.QuadPart - prev.QuadPart) / freq_d;
            if (elapsed < 0.0005) {
                Sleep(1);
                continue;
            }
            app.dt = (float)(elapsed > 0.05 ? 0.05 : elapsed);
            app.time += app.dt;
            prev = now;
        }
        app_frame(&app);
        SwapBuffers(app.hdc);
    }

    mc_logf("loop: end (running=%d want_quit=%d frames=%d)", (int)running,
            (int)app.want_quit, app.frame_index);
    app_shutdown(&app);
    if (app.glrc != NULL) {
        wglMakeCurrent(NULL, NULL);
        wglDeleteContext(app.glrc);
    }
    if (app.hdc != NULL) {
        ReleaseDC(app.hwnd, app.hdc);
    }
    mc_logf("==== exit ====");
    return 0;
}
