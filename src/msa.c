#include "msa.h"

#include "http.h"
#include "json.h"
#include "log.h"
#include "trace.h"

#include <shellapi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* Public client id of the Xbox Live app: this is the client that the device
 * code flow is registered for, and it has no secret to embed. */
#define MSA_CLIENT_ID "00000000402b5328"
#define MSA_SCOPE "service::user.auth.xboxlive.com::MBI_SSL"

#define MSA_HOST L"login.live.com"
#define MSA_DEVICE_PATH L"/oauth20_connect.srf"
#define MSA_TOKEN_PATH L"/oauth20_token.srf"

static MsaHttpOps g_ops;

void msa_set_http_ops(const MsaHttpOps *ops)
{
    if (ops != NULL) {
        g_ops = *ops;
    }
}

static bool x_post(const wchar_t *host, const wchar_t *path, const char *ctype,
                   const char *body, size_t len, const wchar_t *extra, HttpResult *out)
{
    if (g_ops.post != NULL) {
        return g_ops.post(host, path, ctype, body, len, extra, out);
    }
    return http_post(host, path, ctype, body, len, extra, out);
}

static bool x_get(const wchar_t *host, const wchar_t *path, const wchar_t *extra, HttpResult *out)
{
    if (g_ops.get != NULL) {
        return g_ops.get(host, path, extra, out);
    }
    return http_get(host, path, extra, out);
}

static void lock(MsaSession *s)
{
    EnterCriticalSection(&s->cs);
}

static void unlock(MsaSession *s)
{
    LeaveCriticalSection(&s->cs);
}

/* Opens the default browser. The shell needs a valid working directory: when
 * the game is started from a shortcut whose directory no longer exists (or from
 * an unusual host), ShellExecute fails with "access denied" and looks like it
 * needs admin rights. So the exe's own folder is passed explicitly and a
 * "cmd /c start" fallback covers the rest. */
bool msa_open_url(const char *utf8_url)
{
    wchar_t wurl[2048];
    wchar_t wdir[MAX_PATH];
    SHELLEXECUTEINFOW sei;
    DWORD err;

    if (utf8_url == NULL || utf8_url[0] == 0) {
        return false;
    }
    MultiByteToWideChar(CP_UTF8, 0, utf8_url, -1, wurl, 2048);

    wdir[0] = 0;
    if (GetModuleFileNameW(NULL, wdir, MAX_PATH) > 0) {
        wchar_t *slash = wcsrchr(wdir, L'\\');
        if (slash != NULL) {
            *slash = 0;
        }
    }

    memset(&sei, 0, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    sei.lpVerb = L"open";
    sei.lpFile = wurl;
    sei.lpDirectory = wdir[0] != 0 ? wdir : NULL;
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) {
        mc_logf("msa: browser opened");
        return true;
    }
    err = GetLastError();
    mc_logf("msa: ShellExecuteEx failed (%lu), trying cmd start", (unsigned long)err);

    {
        wchar_t cmd[4096];
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        _snwprintf(cmd, 4096, L"cmd.exe /c start \"\" \"%ls\"", wurl);
        cmd[4095] = 0;
        memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        memset(&pi, 0, sizeof(pi));
        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, wdir, &si,
                           &pi)) {
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            mc_logf("msa: browser opened via cmd start");
            return true;
        }
        mc_logf("msa: cmd start failed (%lu)", (unsigned long)GetLastError());
    }
    return false;
}

static void set_phase(MsaSession *s, MsaPhase phase, const char *step)
{
    lock(s);
    s->phase = phase;
    if (step != NULL) {
        _snprintf(s->step, sizeof(s->step), "%s", step);
        s->step[sizeof(s->step) - 1] = 0;
    }
    unlock(s);
    mc_logf("msa: %s (%s)", msa_phase_text(phase), step != NULL ? step : "");
}

static void set_error(MsaSession *s, const char *msg)
{
    lock(s);
    s->phase = MSA_FAILED;
    _snprintf(s->error, sizeof(s->error), "%s", msg != NULL ? msg : "未知错误");
    s->error[sizeof(s->error) - 1] = 0;
    _snprintf(s->step, sizeof(s->step), "登录失败");
    unlock(s);
    mc_logf("msa: failed: %s", msg != NULL ? msg : "?");
}

static bool cancelled(MsaSession *s)
{
    return s->cancel != 0;
}

/* Sleeps in slices so a cancel is noticed quickly. Returns false if cancelled. */
static bool sleep_ms(MsaSession *s, int ms)
{
    int left = ms;
    while (left > 0) {
        int slice = left > 100 ? 100 : left;
        if (cancelled(s)) {
            return false;
        }
        Sleep((DWORD)slice);
        left -= slice;
    }
    return !cancelled(s);
}

/* ------------------------------------------------------- device code step */

static bool request_device_code(MsaSession *s)
{
    char enc_scope[256];
    char body[512];
    HttpResult r;
    char err[256];

    set_phase(s, MSA_REQUESTING, "正在向微软申请验证码…");

    http_url_encode(MSA_SCOPE, enc_scope, sizeof(enc_scope));
    _snprintf(body, sizeof(body),
              "client_id=%s&scope=%s&response_type=device_code", MSA_CLIENT_ID, enc_scope);
    body[sizeof(body) - 1] = 0;

    memset(&r, 0, sizeof(r));
    if (!x_post(MSA_HOST, MSA_DEVICE_PATH, "application/x-www-form-urlencoded", body,
                   strlen(body), NULL, &r)) {
        set_error(s, r.error[0] != 0 ? r.error : "无法连接 login.live.com");
        http_free(&r);
        return false;
    }
    if (r.status != 200) {
        if (!json_string(r.body, "error_description", err, sizeof(err))) {
            _snprintf(err, sizeof(err), "HTTP %d", r.status);
        }
        set_error(s, err);
        http_free(&r);
        return false;
    }

    lock(s);
    json_string(r.body, "user_code", s->user_code, sizeof(s->user_code));
    json_string(r.body, "device_code", s->device_code, sizeof(s->device_code));
    json_string(r.body, "verification_uri", s->verify_uri, sizeof(s->verify_uri));
    {
        double v = 0.0;
        if (json_number(r.body, "interval", &v)) {
            s->interval = (int)v;
        }
        if (json_number(r.body, "expires_in", &v)) {
            s->expires_in = (int)v;
        }
    }
    if (s->interval < 1) {
        s->interval = 5;
    }
    if (s->expires_in < 60) {
        s->expires_in = 900;
    }
    s->deadline_ms = GetTickCount64() + (ULONGLONG)s->expires_in * 1000ull;
    s->polls = 0;
    unlock(s);

    if (s->verify_uri[0] == 0) {
        _snprintf(s->verify_uri, sizeof(s->verify_uri), "https://www.microsoft.com/link");
    }
    mc_logf("msa: code=%s uri=%s interval=%d expires=%ds", s->user_code, s->verify_uri, s->interval,
            s->expires_in);
    http_free(&r);
    return true;
}

/* ------------------------------------------------------------ token poll */

static bool poll_for_token(MsaSession *s)
{
    set_phase(s, MSA_WAITING, "等待你在浏览器中完成授权…");

    for (;;) {
        char body[4096];
        HttpResult r;
        char err[64];
        int interval;

        lock(s);
        interval = s->interval;
        unlock(s);

        if (!sleep_ms(s, interval * 1000)) {
            return false;
        }
        if (GetTickCount64() > s->deadline_ms) {
            set_error(s, "验证码已过期，请重新登录");
            return false;
        }

        _snprintf(body, sizeof(body),
                  "client_id=%s&grant_type=urn:ietf:params:oauth:grant-type:device_code"
                  "&device_code=%s",
                  MSA_CLIENT_ID, s->device_code);
        body[sizeof(body) - 1] = 0;

        memset(&r, 0, sizeof(r));
        lock(s);
        s->polls++;
        unlock(s);

        if (!x_post(MSA_HOST, MSA_TOKEN_PATH, "application/x-www-form-urlencoded", body,
                       strlen(body), NULL, &r)) {
            mc_logf("msa: poll transport error: %s", r.error);
            http_free(&r);
            continue; /* transient: keep polling until the deadline */
        }
        if (r.status == 200) {
            char scope[256];
            lock(s);
            json_string(r.body, "access_token", s->msa_token, sizeof(s->msa_token));
            unlock(s);
            scope[0] = 0;
            json_string(r.body, "scope", scope, sizeof(scope));
            http_free(&r);
            mc_logf("msa: authorized, msa token length=%u scope=%s",
                    (unsigned)strlen(s->msa_token), scope[0] != 0 ? scope : "?");
            return s->msa_token[0] != 0;
        }

        err[0] = 0;
        json_string(r.body, "error", err, sizeof(err));
        if (strcmp(err, "authorization_pending") == 0) {
            http_free(&r);
            continue;
        }
        if (strcmp(err, "slow_down") == 0) {
            lock(s);
            s->interval += 5;
            unlock(s);
            http_free(&r);
            continue;
        }
        if (strcmp(err, "expired_token") == 0) {
            set_error(s, "验证码已过期，请重新登录");
        } else if (strcmp(err, "authorization_declined") == 0) {
            set_error(s, "你在浏览器中拒绝了授权");
        } else if (strcmp(err, "bad_verification_code") == 0) {
            set_error(s, "验证码无效");
        } else {
            json_string(r.body, "error_description", s->error, sizeof(s->error));
            set_error(s, s->error[0] != 0 ? s->error : "微软返回了未知错误");
        }
        http_free(&r);
        return false;
    }
}

/* --------------------------------------------------- Xbox -> Minecraft */

/* Short, human readable reason for a failed call: transport error, or the
 * server's own error text plus the HTTP status. This is what the floating
 * window shows, so a failure is diagnosable without opening mc.log. */
static void failure_detail(const HttpResult *r, char *out, size_t cap)
{
    char detail[300];

    out[0] = 0;
    if (r->status == 0) {
        _snprintf(out, cap, "网络层：%s", r->error[0] != 0 ? r->error : "未知错误");
        out[cap - 1] = 0;
        return;
    }
    detail[0] = 0;
    if (!json_string(r->body, "error_description", detail, sizeof(detail)) &&
        !json_string(r->body, "Message", detail, sizeof(detail)) &&
        !json_string(r->body, "error", detail, sizeof(detail)) &&
        !json_string(r->body, "Redirect", detail, sizeof(detail))) {
        detail[0] = 0;
    }
    if (detail[0] != 0) {
        _snprintf(out, cap, "HTTP %d：%s", r->status, detail);
    } else {
        _snprintf(out, cap, "HTTP %d", r->status);
    }
    out[cap - 1] = 0;
}

static void xsts_error_text(int xerr, char *out, size_t cap)
{
    switch (xerr) {
    case 2148916233:
        _snprintf(out, cap, "该微软账户还没有 Xbox 档案，请先在 xbox.com 创建");
        break;
    case 2148916235:
        _snprintf(out, cap, "该账户所在地区不支持 Xbox Live");
        break;
    case 2148916236:
    case 2148916237:
        _snprintf(out, cap, "需要先在 xbox.com 完成成人验证");
        break;
    case 2148916238:
        _snprintf(out, cap, "未成年账户需要家长在 Microsoft 家庭中同意");
        break;
    default:
        _snprintf(out, cap, "Xbox 认证失败（XErr %d）", xerr);
        break;
    }
    out[cap - 1] = 0;
}

static bool xbox_and_minecraft(MsaSession *s)
{
    char *json = NULL;
    size_t json_cap = 32768;
    HttpResult r;
    char xbl_token[MSA_TOKEN_MAX];
    char xsts_token[MSA_TOKEN_MAX];
    char uhs[128];

    set_phase(s, MSA_SIGNING_IN, "正在换取 Xbox Live 令牌…");

    json = (char *)malloc(json_cap);
    if (json == NULL) {
        set_error(s, "内存不足");
        return false;
    }

    /* 1. Xbox Live user token.
     *
     * The MSA ticket can be handed to Xbox Live in a few shapes. The documented
     * one is "d=<token>"; some deployments only accept the bare token, and the
     * legacy ticket form uses "t=". When the service answers 400/401 with an
     * empty body (which is also what an intercepting proxy looks like), trying
     * the other shapes costs nothing and tells us -- via the trace buffer --
     * which one the service actually accepted. */
    {
        static const char *TICKET_PREFIX[4] = {"d=", "d=", "", "t="};
        static const char *TICKET_NAME[4] = {"d= + 契约头", "d= 无契约头", "无前缀", "t="};
        static const int USE_CONTRACT[4] = {1, 0, 1, 1};
        char last_detail[320];
        int last_status = 0;
        int attempt;
        char ticket[MSA_TOKEN_MAX + 8];
        bool got = false;

        last_detail[0] = 0;
        for (attempt = 0; attempt < 4 && !got; ++attempt) {
            lock(s);
            _snprintf(ticket, sizeof(ticket), "%s%s", TICKET_PREFIX[attempt], s->msa_token);
            unlock(s);
            ticket[sizeof(ticket) - 1] = 0;

            trace_add("[msa] Xbox Live 认证尝试 %d/3（票据 %s）", attempt + 1,
                      TICKET_NAME[attempt]);
            lock(s);
            _snprintf(json, json_cap,
                      "{\"Properties\":{\"AuthMethod\":\"RPS\","
                      "\"SiteName\":\"user.auth.xboxlive.com\",\"RpsTicket\":\"%s\"},"
                      "\"RelyingParty\":\"http://auth.xboxlive.com\",\"TokenType\":\"JWT\"}",
                      ticket);
            unlock(s);
            json[json_cap - 1] = 0;

            memset(&r, 0, sizeof(r));
            if (!x_post(L"user.auth.xboxlive.com", L"/user/authenticate", "application/json",
                        json, strlen(json),
                        USE_CONTRACT[attempt] ? L"x-xbl-contract-version: 1\r\n" : NULL, &r)) {
                set_error(s, r.error[0] != 0 ? r.error : "无法连接 Xbox Live");
                http_free(&r);
                free(json);
                return false;
            }
            if (r.status == 200 && json_string(r.body, "Token", xbl_token, sizeof(xbl_token)) &&
                json_string(r.body, "uhs", uhs, sizeof(uhs))) {
                got = true;
                trace_add("[msa] Xbox Live 通过（票据 %s）", TICKET_NAME[attempt]);
                http_free(&r);
                break;
            }
            last_status = r.status;
            failure_detail(&r, last_detail, sizeof(last_detail));
            if (r.status == 200) {
                _snprintf(last_detail, sizeof(last_detail), "返回里没有 Token/uhs");
                last_detail[sizeof(last_detail) - 1] = 0;
            }
            mc_logf("msa: xbl attempt %d http=%d %s", attempt + 1, r.status,
                    r.body != NULL && r.body[0] != 0 ? r.body : "(空响应)");
            if (r.status != 400 && r.status != 401) {
                http_free(&r);
                break; /* worth reporting right away, e.g. 5xx */
            }
            http_free(&r);
        }
        if (!got) {
            char msg[700];
            if (last_status == 401 && (last_detail[0] == 0 || strstr(last_detail, "HTTP 401") != NULL)) {
                _snprintf(msg, sizeof(msg),
                          "Xbox Live 拒绝了令牌（HTTP 401，空响应）。可能是代理/安全软件拦截了 "
                          "user.auth.xboxlive.com，或该账户未开通 Xbox；详见总输出。");
            } else {
                _snprintf(msg, sizeof(msg), "Xbox Live 认证失败（%s）",
                          last_detail[0] != 0 ? last_detail : "未知错误");
            }
            msg[sizeof(msg) - 1] = 0;
            set_error(s, msg);
            free(json);
            return false;
        }
    }
    if (cancelled(s)) {
        free(json);
        return false;
    }

    /* 2. XSTS token */
    set_phase(s, MSA_SIGNING_IN, "正在换取 XSTS 授权…");
    _snprintf(json, json_cap,
              "{\"Properties\":{\"SandboxId\":\"RETAIL\",\"UserTokens\":[\"%s\"]},"
              "\"RelyingParty\":\"rp://api.minecraftservices.com/\",\"TokenType\":\"JWT\"}",
              xbl_token);
    json[json_cap - 1] = 0;

    memset(&r, 0, sizeof(r));
    if (!x_post(L"xsts.auth.xboxlive.com", L"/xsts/authorize", "application/json", json,
                   strlen(json), L"x-xbl-contract-version: 1\r\n", &r) ||
        r.status != 200) {
        char msg[640];
        double xerr = 0.0;
        if (r.body != NULL && json_number(r.body, "XErr", &xerr)) {
            xsts_error_text((int)xerr, msg, sizeof(msg));
            mc_logf("msa: xsts XErr=%d body=%s", (int)xerr, r.body);
        } else {
            char detail[320];
            failure_detail(&r, detail, sizeof(detail));
            _snprintf(msg, sizeof(msg), "XSTS 授权失败（%s）", detail);
            msg[sizeof(msg) - 1] = 0;
            mc_logf("msa: xsts failed http=%d %s", r.status,
                    r.body != NULL ? r.body : r.error);
        }
        set_error(s, msg);
        http_free(&r);
        free(json);
        return false;
    }
    if (!json_string(r.body, "Token", xsts_token, sizeof(xsts_token))) {
        set_error(s, "XSTS 返回的数据无法解析");
        http_free(&r);
        free(json);
        return false;
    }
    if (json_string(r.body, "uhs", uhs, sizeof(uhs))) {
        lock(s);
        _snprintf(s->xuid, sizeof(s->xuid), "%s", uhs);
        unlock(s);
    }
    http_free(&r);
    if (cancelled(s)) {
        free(json);
        return false;
    }

    /* 3. Minecraft services: exchange the Xbox token for a game token */
    set_phase(s, MSA_SIGNING_IN, "正在登录 Minecraft 服务…");
    _snprintf(json, json_cap, "{\"identityToken\":\"XBL3.0 x=%s;%s\"}", uhs, xsts_token);
    json[json_cap - 1] = 0;

    memset(&r, 0, sizeof(r));
    if (!x_post(L"api.minecraftservices.com", L"/authentication/login_with_xbox",
                   "application/json", json, strlen(json), NULL, &r) ||
        r.status != 200) {
        char msg[640];
        char detail[320];
        failure_detail(&r, detail, sizeof(detail));
        mc_logf("msa: mc login failed http=%d %s", r.status, r.body != NULL ? r.body : r.error);
        _snprintf(msg, sizeof(msg), "Minecraft 服务拒绝登录（%s）", detail);
        msg[sizeof(msg) - 1] = 0;
        set_error(s, msg);
        http_free(&r);
        free(json);
        return false;
    }
    lock(s);
    json_string(r.body, "access_token", s->mc_token, sizeof(s->mc_token));
    unlock(s);
    http_free(&r);
    free(json);

    if (cancelled(s)) {
        return false;
    }

    /* 4. Profile: id (uuid, no dashes) + name */
    set_phase(s, MSA_SIGNING_IN, "正在读取玩家档案…");
    {
        wchar_t header[MSA_TOKEN_MAX + 64];
        _snwprintf(header, MSA_TOKEN_MAX + 64, L"Authorization: Bearer %hs\r\n", s->mc_token);
        header[MSA_TOKEN_MAX + 63] = 0;

        memset(&r, 0, sizeof(r));
        if (!x_get(L"api.minecraftservices.com", L"/minecraft/profile", header, &r) ||
            r.status != 200) {
            char msg[640];
            char detail[320];
            failure_detail(&r, detail, sizeof(detail));
            mc_logf("msa: profile failed http=%d %s", r.status,
                    r.body != NULL ? r.body : r.error);
            _snprintf(msg, sizeof(msg), "读取玩家档案失败（%s）", detail);
            msg[sizeof(msg) - 1] = 0;
            set_error(s, msg);
            http_free(&r);
            return false;
        }
        lock(s);
        json_string(r.body, "name", s->username, sizeof(s->username));
        json_string(r.body, "id", s->uuid, sizeof(s->uuid));
        unlock(s);
        http_free(&r);
    }

    if (s->username[0] == 0) {
        set_error(s, "玩家档案里没有名字");
        return false;
    }
    set_phase(s, MSA_SUCCESS, "登录成功");
    return true;
}

/* --------------------------------------------------------------- thread */

static DWORD WINAPI msa_worker(LPVOID param)
{
    MsaSession *s = (MsaSession *)param;

    if (!request_device_code(s)) {
        return 0;
    }
    if (cancelled(s)) {
        return 0;
    }
    if (!poll_for_token(s)) {
        return 0;
    }
    if (cancelled(s)) {
        return 0;
    }
    xbox_and_minecraft(s);
    return 0;
}

/* ------------------------------------------------------------ public API */

void msa_init(MsaSession *s)
{
    memset(s, 0, sizeof(*s));
    InitializeCriticalSection(&s->cs);
    s->inited = true;
    s->phase = MSA_IDLE;
    s->interval = 5;
    s->expires_in = 900;
}

void msa_shutdown(MsaSession *s)
{
    if (!s->inited) {
        return;
    }
    msa_cancel(s);
    if (s->thread != NULL) {
        WaitForSingleObject(s->thread, 3000);
        CloseHandle(s->thread);
        s->thread = NULL;
    }
    s->running = false;
    DeleteCriticalSection(&s->cs);
    s->inited = false;
}

bool msa_begin(MsaSession *s)
{
    if (!s->inited) {
        return false;
    }
    lock(s);
    if (s->running) {
        unlock(s);
        return false;
    }
    s->running = true;
    InterlockedExchange(&s->cancel, 0);
    s->phase = MSA_REQUESTING;
    s->user_code[0] = 0;
    s->verify_uri[0] = 0;
    s->device_code[0] = 0;
    s->msa_token[0] = 0;
    s->mc_token[0] = 0;
    s->username[0] = 0;
    s->uuid[0] = 0;
    s->xuid[0] = 0;
    s->error[0] = 0;
    s->polls = 0;
    s->interval = 5;
    s->expires_in = 900;
    _snprintf(s->step, sizeof(s->step), "正在连接微软…");
    unlock(s);

    s->thread = CreateThread(NULL, 0, msa_worker, s, 0, NULL);
    if (s->thread == NULL) {
        lock(s);
        s->running = false;
        s->phase = MSA_FAILED;
        _snprintf(s->error, sizeof(s->error), "无法创建登录线程");
        unlock(s);
        return false;
    }
    return true;
}

void msa_cancel(MsaSession *s)
{
    if (!s->inited) {
        return;
    }
    InterlockedExchange(&s->cancel, 1);
    lock(s);
    if (s->phase == MSA_REQUESTING || s->phase == MSA_WAITING || s->phase == MSA_SIGNING_IN) {
        s->phase = MSA_CANCELLED;
        _snprintf(s->step, sizeof(s->step), "已取消");
    }
    unlock(s);
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    size_t n;
    if (cap == 0) {
        return;
    }
    if (src == NULL) {
        src = "";
    }
    n = strlen(src);
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

void msa_snapshot(MsaSession *s, MsaSnapshot *out)
{
    memset(out, 0, sizeof(*out));
    if (!s->inited) {
        out->phase = MSA_IDLE;
        return;
    }
    lock(s);
    out->phase = s->phase;
    copy_str(out->user_code, sizeof(out->user_code), s->user_code);
    copy_str(out->verify_uri, sizeof(out->verify_uri), s->verify_uri);
    copy_str(out->username, sizeof(out->username), s->username);
    copy_str(out->uuid, sizeof(out->uuid), s->uuid);
    copy_str(out->mc_token, sizeof(out->mc_token), s->mc_token);
    copy_str(out->error, sizeof(out->error), s->error);
    copy_str(out->step, sizeof(out->step), s->step);
    out->polls = s->polls;
    {
        ULONGLONG now = GetTickCount64();
        if (s->deadline_ms > now) {
            out->seconds_left = (int)((s->deadline_ms - now) / 1000ull);
        } else {
            out->seconds_left = 0;
        }
    }
    unlock(s);
}

void msa_debug_seed(MsaSession *s, const char *code, const char *uri)
{
    if (!s->inited) {
        return;
    }
    lock(s);
    s->phase = MSA_WAITING;
    copy_str(s->user_code, sizeof(s->user_code), code != NULL ? code : "ABCD-1234");
    copy_str(s->verify_uri, sizeof(s->verify_uri),
             uri != NULL ? uri : "https://www.microsoft.com/link");
    s->deadline_ms = GetTickCount64() + 900000ull;
    s->polls = 0;
    _snprintf(s->step, sizeof(s->step), "等待你在浏览器中完成授权…");
    unlock(s);
}

void msa_debug_seed_error(MsaSession *s, const char *msg)
{
    if (!s->inited) {
        return;
    }
    lock(s);
    s->phase = MSA_FAILED;
    copy_str(s->error, sizeof(s->error), msg != NULL ? msg : "测试错误");
    _snprintf(s->step, sizeof(s->step), "登录失败");
    unlock(s);
}

const char *msa_phase_text(MsaPhase p)
{
    switch (p) {
    case MSA_IDLE:
        return "idle";
    case MSA_REQUESTING:
        return "requesting-code";
    case MSA_WAITING:
        return "waiting-for-user";
    case MSA_SIGNING_IN:
        return "signing-in";
    case MSA_SUCCESS:
        return "success";
    case MSA_FAILED:
        return "failed";
    case MSA_CANCELLED:
        return "cancelled";
    default:
        return "?";
    }
}
